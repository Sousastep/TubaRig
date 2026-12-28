// SPDX-License-Identifier: GPL-2.0-or-later
#include "CurveRouter.h"
#include <numbers>

namespace tubarig
{
namespace
{
using Mode = CurveRouter::Mode;

constexpr float pi = std::numbers::pi_v<float>;

// Preserve the scratch vector across previews and drags. Accumulate the actual
// chords, not the analytic length: clipping and picking interpolate those chords.
void append (CordRoute& route, CordPoint p, CordPoint tangent)
{
    const auto prev = route.points.back().position;
    const float next = route.length + std::hypot (p.x - prev.x, p.y - prev.y);
    if (next <= route.length)
        return;
    route.length = next;
    route.points.push_back ({ p, next, tangent });
}

CordPoint unit (float x, float y)
{
    const float len = std::hypot (x, y);
    return len > 0 ? CordPoint { x / len, y / len } : CordPoint {};
}

// Chords short enough to stay within .3 u of a curve whose second derivative
// (over t = 0..1) is at most `bend`. The cubics drawn through them are far closer.
int chordsFor (float bend)
{
    return std::clamp (int (std::ceil (std::sqrt (bend / (8 * .3f)))), 5, CurveRouter::maxSegments);
}

// n chords of offset (t), relative to the start: small numbers keep the
// differenced tangents accurate wherever the box is. Offsets are defined a
// little beyond 0..1.
template<class Offset>
void trace (CordRoute& route, CordPoint a, CordPoint b, int n, Offset offset)
{
    const auto tangent = [&] (float t)
    {
        const auto before = offset (t - .002f), after = offset (t + .002f);
        return unit (after.x - before.x, after.y - before.y);
    };
    route.points.front().tangent = tangent (0);
    for (int i = 1; i < n; ++i)
    {
        const float t = float (i) / float (n);
        const auto p = offset (t);
        append (route, { a.x + p.x, a.y + p.y }, tangent (t));
    }
    append (route, b, tangent (1));
}

void straight (CordRoute& route, CordPoint a, CordPoint b)
{
    const auto along = unit (b.x - a.x, b.y - a.y);
    route.points.front().tangent = along;
    append (route, b, along);
}

// Cables sharing a socket run their crossbars side by side.
void pipe (CordRoute& route, CordPoint a, CordPoint b, float spread)
{
    const float dx = b.x - a.x, dy = b.y - a.y;
    const float shift = std::clamp (1.25f * spread, -.25f * std::abs (dy), .25f * std::abs (dy));
    const float mid = std::midpoint (a.y, b.y) + shift;
    const float r = std::min ({ 24.f, std::abs (dx) * .5f, std::abs (dy) * .5f - std::abs (shift) });
    if (r < .5f)
        return straight (route, a, b);
    const float rx = std::copysign (r, dx), ry = std::copysign (r, dy);
    // A clamped fillet can consume the entire stem or crossbar. Share the
    // exact coordinate at that join, even with fractional drag positions.
    const bool fullHeight = r == .5f * std::abs (dy) - std::abs (shift);
    const bool fullWidth = r == .5f * std::abs (dx);
    const float top = fullHeight && shift * dy <= 0 ? a.y : mid - ry;
    const float bottom = fullHeight && shift * dy >= 0 ? b.y : mid + ry;
    const float left = fullWidth ? std::midpoint (a.x, b.x) : a.x + rx;
    const float right = fullWidth ? left : b.x - rx;
    const int steps = r < 4 ? 2 : r < 12 ? 3 : 5;
    const CordPoint stem { 0, std::copysign (1.f, dy) }, bar { std::copysign (1.f, dx), 0 };
    route.points.front().tangent = stem;
    append (route, { a.x, top }, stem);
    for (int i = 1; i < steps; ++i)
    {
        const float angle = pi * .5f * float (i) / float (steps);
        append (route, { a.x + rx * (1 - std::cos (angle)), mid - ry * (1 - std::sin (angle)) },
                { bar.x * std::sin (angle), stem.y * std::cos (angle) });
    }
    append (route, { left, mid }, bar);
    append (route, { right, mid }, bar);
    for (int i = 1; i < steps; ++i)
    {
        const float angle = pi * .5f * float (i) / float (steps);
        append (route, { b.x - rx * (1 - std::sin (angle)), mid + ry * (1 - std::cos (angle)) },
                { bar.x * std::cos (angle), stem.y * std::sin (angle) });
    }
    append (route, { b.x, bottom }, stem);
    append (route, b, stem);
}

// A normalized inverted cosh hung below the chord. Fade from sideways fan to
// extra slack as the line turns horizontal.
void rope (CordRoute& route, CordPoint a, CordPoint b, float spread)
{
    const float dx = b.x - a.x, dy = b.y - a.y;
    const float width = std::abs (dx), span = std::hypot (dx, dy);
    const float sag = std::min (74.f, .16f * width + std::min (4.f, .12f * width));
    const float fan = spread * std::min (1.f, span / 64);
    const float slack = sag + std::abs (fan);
    if (slack < .2f)
        return straight (route, a, b);
    constexpr float scale = 1.543080635f; // cosh(1)
    trace (route, a, b, chordsFor (11.4f * slack), [&] (float t)
    {
        const float drop = (scale - std::cosh (2 * t - 1)) / (scale - 1);
        return CordPoint { dx * t + drop * fan * -dy / span, dy * t + drop * (sag + fan * dx / span) };
    });
}

// A medusa's tentacle: it leaves its bell and meets the next one straight down,
// stiff at both ends and free in the middle, where a slow current carries it.
// The current is a field over the canvas, so neighbours sway together and never
// braid; tentacles sharing a socket hang at different lengths.
void filament (CordRoute& route, CordPoint a, CordPoint b, float spread)
{
    const float dx = b.x - a.x, dy = b.y - a.y;
    const float width = std::abs (dx), span = std::hypot (dx, dy);
    // Vertical handles. For nearly aligned returns bow to one side while y is
    // strictly monotone, avoiding a retraced loop.
    const float reach = std::min (150.f, .32f * span + .12f * std::max (0.f, dy))
                      * (1 + std::clamp (.04f * spread, -.4f, .4f));
    const float tight = std::clamp ((64 - width) / 16, 0.f, 1.f)
                      * std::clamp (-2 * dy / std::max (1.f, width), 0.f, 1.f);
    const float handle = std::lerp (reach, .42f * dy, tight);
    const float bow = std::clamp (-.28f * (dy + .5f * width), 0.f, 32.f) * std::max (0.f, 1 - width / 48);
    const float sway = std::clamp (.03f * (span - 90), 0.f, 6.f);
    if (width == 0 && bow == 0 && sway == 0)
        return straight (route, a, b);
    const float turns = 2 * pi * 1.5f * span / 210;
    const float bend = 6 * std::hypot (dx, dy - 3 * handle) + 32 * bow + sway * (turns * turns + 2 * pi * pi);
    trace (route, a, b, chordsFor (bend), [&] (float t)
    {
        const float u = t * t * (3 - 2 * t), v = t * (1 - t);
        const float x = dx * u + 16 * v * v * bow;
        const float y = dy * u + 3 * v * (1 - 2 * t) * handle;
        const float free = std::sin (pi * t), drift = sway * free * free;
        const float px = a.x + x, py = a.y + y;
        return CordPoint { x + drift * std::sin (2 * pi * (py / 210 + px / 900)),
                           y + drift * .6f * std::sin (2 * pi * (px / 260 + py / 1100)) };
    });
}

// The living biomes' cables: the chord plus a displacement along its normal,
// b (t) * (fan + reach * shape (t)). The envelope b = 16 t^2 (1 - t)^2 is flat at both
// ends, so the cable leaves and arrives along the chord, and its projection on the
// chord never turns back. `peak`, `slope` and `bow` bound |shape| and its derivatives.
template<class Shape>
void swell (CordRoute& route, CordPoint a, CordPoint b, float spread, float reach,
            float peak, float slope, float bow, Shape shape)
{
    const float dx = b.x - a.x, dy = b.y - a.y, span = std::hypot (dx, dy);
    const float fan = std::clamp (spread, -12.f, 12.f) * std::min (1.f, span / 64);
    const float bend = 32 * (std::abs (fan) + reach * peak) + 6.2f * reach * slope + reach * bow;
    const float nx = -dy / span, ny = dx / span;
    trace (route, a, b, chordsFor (bend), [&] (float t)
    {
        const float v = t * (1 - t), g = 16 * v * v * (fan + reach * shape (t));
        return CordPoint { dx * t + nx * g, dy * t + ny * g };
    });
    // Exactly along the chord, not differenced
    route.points.front().tangent = route.points.back().tangent = unit (dx, dy);
}

// A climbing vine: one lazy, lopsided bow.
void vine (CordRoute& route, CordPoint a, CordPoint b, float spread)
{
    constexpr float turn = 2 * pi;
    const float reach = std::min (15.f, .105f * std::hypot (b.x - a.x, b.y - a.y));
    swell (route, a, b, spread, reach, 1.2f, .55f * turn, .55f * turn * turn,
           [] (float t) { return .65f + .55f * std::sin (2 * pi * t); });
}

// A hypha: small, even, searching waves.
void hypha (CordRoute& route, CordPoint a, CordPoint b, float spread)
{
    constexpr float turn = 2 * pi;
    const float reach = std::min (9.f, .075f * std::hypot (b.x - a.x, b.y - a.y));
    swell (route, a, b, spread, reach, 1, 2 * turn, 4 * turn * turn,
           [] (float t) { return std::sin (4 * pi * t); });
}

// A stream: a broad S from bank to bank.
void stream (CordRoute& route, CordPoint a, CordPoint b, float spread)
{
    const float reach = std::min (22.f, .14f * std::hypot (b.x - a.x, b.y - a.y));
    swell (route, a, b, spread, reach, 2, 4, 0, [] (float t) { return 2 * (2 * t - 1); });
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
    if (std::hypot (b.x - a.x, b.y - a.y) < 1)
        straight (route, a, b);
    else
        switch (mode)
        {
            case Mode::rope: rope (route, a, b, spread); break;
            case Mode::liquidGlass: filament (route, a, b, spread); break;
            case Mode::pipe: pipe (route, a, b, spread); break;
            case Mode::vine: vine (route, a, b, spread); break;
            case Mode::hypha: hypha (route, a, b, spread); break;
            case Mode::stream: stream (route, a, b, spread); break;
        }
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
    const auto* route = geometry.route (cord);
    return route && route->points.size() > 1 ? routeSample (*route, distance) : geometry.sampleAtDistance (cord, distance);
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
        fans[{ a, w.fromPort, false }].push_back (i);
        fans[{ b, w.toPort, true }].push_back (i);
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
        Index count = 0;
        for (const auto& w : wires)
            if (input ? w.to == box.id && w.toPort == port : w.from == box.id && w.fromPort == port)
                ++count;
        spread += offsetFor (count, count + 1);
        return CordGeometry::port (box, port, input);
    };
    const auto a = endpoint (pending.fromBox, pending.fromPort, false, pending.fromPos);
    const auto b = endpoint (pending.toBox, pending.toPort, true, pending.toPos);
    curve (result, mode, a, b, spread);
}
} // namespace tubarig
