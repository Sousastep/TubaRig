// SPDX-License-Identifier: GPL-2.0-or-later
#include "CurveRouter.h"
#include <numbers>

namespace tubarig
{
namespace
{
using Mode = CurveRouter::Mode;

// Preserve the scratch vector across previews and drags. Accumulate the actual
// chords, not the analytic length: clipping and picking interpolate those chords.
void append (CordRoute& route, CordPoint p)
{
    const auto prev = route.points.back().position;
    const float next = route.length + std::hypot (p.x - prev.x, p.y - prev.y);
    if (next <= route.length)
        return;
    route.length = next;
    route.points.push_back ({ p, next });
}

void pipe (CordRoute& route, CordPoint a, CordPoint b)
{
    const float dx = b.x - a.x, dy = b.y - a.y;
    const float r = std::min ({ 24.f, std::abs (dx) * .5f, std::abs (dy) * .5f });
    if (r < .5f)
        return;
    const float rx = std::copysign (r, dx), ry = std::copysign (r, dy);
    const float mid = std::midpoint (a.y, b.y);
    // A clamped fillet can consume the entire stem or crossbar. Share the
    // exact coordinate at that join, even with fractional drag positions.
    const bool fullHeight = r == .5f * std::abs (dy);
    const bool fullWidth = r == .5f * std::abs (dx);
    const float top = fullHeight ? a.y : mid - ry;
    const float bottom = fullHeight ? b.y : mid + ry;
    const float left = fullWidth ? std::midpoint (a.x, b.x) : a.x + rx;
    const float right = fullWidth ? left : b.x - rx;
    const int steps = r < 4 ? 2 : r < 12 ? 3 : 5;
    append (route, { a.x, top });
    for (int i = 1; i < steps; ++i)
    {
        const float angle = std::numbers::pi_v<float> * .5f * float (i) / float (steps);
        append (route, { a.x + rx * (1 - std::cos (angle)), mid - ry * (1 - std::sin (angle)) });
    }
    append (route, { left, mid });
    append (route, { right, mid });
    for (int i = 1; i < steps; ++i)
    {
        const float angle = std::numbers::pi_v<float> * .5f * float (i) / float (steps);
        append (route, { b.x - rx * (1 - std::sin (angle)), mid + ry * (1 - std::cos (angle)) });
    }
    append (route, { b.x, bottom });
}

void curve (CordRoute& route, Mode mode, CordPoint a, CordPoint b, float spread)
{
    route.points.clear();
    route.points.reserve (CurveRouter::maxSegments + 1);
    route.points.push_back ({ a, 0 });
    route.length = 0;
    route.bundle = -1;
    route.lane = 0;
    route.laneCount = 1;
    route.branchDistance = -1;
    const float dx = b.x - a.x, dy = b.y - a.y;
    const float width = std::abs (dx), span = std::hypot (dx, dy);
    if (span >= 1 && mode == Mode::pipe)
        pipe (route, a, b);
    else if (span >= 1 && mode == Mode::rope)
    {
        // A normalized inverted cosh hung below the chord. Fade from
        // sideways fan to extra slack as the line turns horizontal.
        const float sag = std::min (74.f, .16f * width + std::min (4.f, .12f * width));
        const float fan = spread * std::min (1.f, span / 64);
        const int n = sag + std::abs (fan) < .2f ? 1 : span < 64 ? 5 : span < 240 ? 9 : 13;
        constexpr float scale = 1.543080635f; // cosh(1)
        for (int i = 1; i < n; ++i)
        {
            const float t = float (i) / float (n);
            const float drop = (scale - std::cosh (2 * t - 1)) / (scale - 1);
            append (route, { std::lerp (a.x, b.x, t) + drop * fan * -dy / span,
                             std::lerp (a.y, b.y, t) + drop * (sag + fan * dx / span) });
        }
    }
    else if (span >= 1)
    {
        // Cubic with vertical handles. For nearly aligned returns bow to
        // one side while y is strictly monotone, avoiding a retraced loop.
        const float reach = std::min (144.f, .42f * span);
        const float tight = std::clamp ((64 - width) / 16, 0.f, 1.f)
                          * std::clamp (-2 * dy / std::max (1.f, width), 0.f, 1.f);
        const float handle = std::lerp (reach, .42f * dy, tight);
        const float bow = std::clamp (-.28f * (dy + .5f * width), 0.f, 32.f) * std::max (0.f, 1 - width / 48);
        const int n = width == 0 && bow == 0 ? 1 : span < 48 ? 7 : span < 180 ? 11 : 15;
        for (int i = 1; i < n; ++i)
        {
            const float t = float (i) / float (n), u = t * t * (3 - 2 * t);
            const float v = t * (1 - t);
            append (route, { std::lerp (a.x, b.x, u) + 16 * v * v * bow,
                             std::lerp (a.y, b.y, u) + 3 * v * (1 - 2 * t) * handle });
        }
    }
    append (route, b);
    float left = a.x, top = a.y, right = left, bottom = top;
    for (const auto& point : route.points)
    {
        left = std::min (left, point.position.x);
        top = std::min (top, point.position.y);
        right = std::max (right, point.position.x);
        bottom = std::max (bottom, point.position.y);
    }
    route.bounds = { left, top, right - left, bottom - top };
}

float offsetFor (std::size_t index, std::size_t count)
{
    return (float (index) - .5f * float (count - 1)) * std::min (6.f, 16.f / float (count));
}
}

RouteSample CurveRouter::tickSample (const CordGeometry& geometry, int cord, float distance) noexcept
{
    auto center = geometry.sampleAtDistance (cord, distance);
    const auto a = geometry.sampleAtDistance (cord, distance - 3).position;
    const auto b = geometry.sampleAtDistance (cord, distance + 3).position;
    const float length = std::hypot (b.x - a.x, b.y - a.y);
    if (length > 0)
        center.tangent = { (b.x - a.x) / length, (b.y - a.y) / length };
    return center;
}

void CurveRouter::draw (Index i, std::span<const Box> boxes, std::span<const Cord> wires, CordRoute& route) const
{
    const auto& link = links[i];
    curve (route, mode, CordGeometry::port (boxes[link.from], wires[i].fromPort, false),
           CordGeometry::port (boxes[link.to], wires[i].toPort, true), link.spread);
}

void CurveRouter::rebuild (std::span<const Box> boxes, std::span<const Cord> wires, std::span<CordRoute> routes)
{
    std::unordered_map<std::string, Index> ids;
    for (Index i = 0; i < boxes.size(); ++i)
        ids.emplace (boxes[i].id, i);
    incident.assign (boxes.size(), {});
    links.assign (wires.size(), { boxes.size(), boxes.size() });
    std::map<std::tuple<Index, int, bool>, std::vector<Index>> fans;
    for (Index i = 0; i < wires.size(); ++i)
    {
        const auto& w = wires[i];
        const auto src = ids.find (w.from), dst = ids.find (w.to);
        if (src == ids.end() || dst == ids.end())
        {
            routes[i] = {};
            continue;
        }
        const auto a = src->second, b = dst->second;
        links[i] = { a, b };
        incident[a].push_back (i);
        if (a != b)
            incident[b].push_back (i);
        if (mode == Mode::rope)
        {
            fans[{ a, w.fromPort, false }].push_back (i);
            fans[{ b, w.toPort, true }].push_back (i);
        }
    }
    for (const auto& entry : fans)
    {
        const auto& group = entry.second;
        for (Index k = 0; k < group.size(); ++k)
            links[group[k]].spread += offsetFor (k, group.size());
    }
    for (Index i = 0; i < wires.size(); ++i)
        if (links[i].from < boxes.size())
            draw (i, boxes, wires, routes[i]);
}

void CurveRouter::updateBoxes (std::span<const Box> boxes, std::span<const Cord> wires,
                               std::span<const int> moved, std::span<CordRoute> routes)
{
    if (boxes.size() != incident.size() || wires.size() != links.size())
        return rebuild (boxes, wires, routes);
    for (int id : moved)
        if (Index (id) < incident.size())
            for (Index i : incident[Index (id)])
                draw (i, boxes, wires, routes[i]);
}

void CurveRouter::preview (std::span<const Box> boxes, std::span<const Cord> wires,
                           const PendingWire& pending, CordRoute& result) const
{
    // Canvas already orders both drag directions from outlet to inlet.
    float spread = 0;
    const auto endpoint = [&] (int id, int port, bool input, CordPoint pointer)
    {
        if (Index (id) >= boxes.size())
            return pointer;
        const auto& box = boxes[Index (id)];
        if (mode == Mode::rope)
        {
            Index count = 0;
            for (const auto& w : wires)
                if (input ? w.to == box.id && w.toPort == port : w.from == box.id && w.fromPort == port)
                    ++count;
            spread += offsetFor (count, count + 1);
        }
        return CordGeometry::port (box, port, input);
    };
    const auto a = endpoint (pending.fromBox, pending.fromPort, false, pending.fromPos);
    const auto b = endpoint (pending.toBox, pending.toPort, true, pending.toPos);
    curve (result, mode, a, b, spread);
}
} // namespace tubarig
