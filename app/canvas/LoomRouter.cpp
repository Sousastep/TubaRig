// SPDX-License-Identifier: GPL-2.0-or-later
#include "LoomRouter.h"
#include <limits>
#include <string_view>

namespace tubarig
{
namespace
{
using Point = CordGeometry::Vec2;
using Box = CordGeometry::Box;
using Cord = CordGeometry::Cord;
using Index = std::size_t;
using Router = LoomRouter;
using Style = LoomRouter::Style;

void resetRoute (CordRoute& route, Point a)
{
    auto points = std::move (route.points);
    points.clear();
    route = {};
    route.points = std::move (points);
    route.points.push_back ({ a });
    route.bounds = { a.x, a.y, 0, 0 };
}

Point direction (Point a, Point b)
{
    const float length = std::hypot (b.x - a.x, b.y - a.y);
    return length > 0 ? Point { (b.x - a.x) / length, (b.y - a.y) / length } : Point {};
}

// Without a tangent the cable joins straight at p.
void appendPoint (CordRoute& route, Point p, Point tangent = {})
{
    const auto a = route.points.back().position;
    const float length = route.length + std::hypot (p.x - a.x, p.y - a.y);
    if (length <= route.length)
        return;
    route.length = length;
    route.points.push_back ({ p, length, tangent });
    auto& b = route.bounds;
    const float right = std::max (b.x + b.width, p.x), bottom = std::max (b.y + b.height, p.y);
    b.x = std::min (b.x, p.x);
    b.y = std::min (b.y, p.y);
    b.width = right - b.x;
    b.height = bottom - b.y;
}

Point mid (Point a, Point b) { return { (a.x + b.x) / 2, (a.y + b.y) / 2 }; }

// de Casteljau, with a control-polygon flatness test and a hard eight-chord cap.
void cubic (CordRoute& route, Point a, Point b, Point c, Point d, bool smooth, int depth = 3)
{
    const float x = d.x - a.x, y = d.y - a.y;
    const auto deviation = [&] (Point p) { return std::abs ((p.x - a.x) * y - (p.y - a.y) * x); };
    if (depth == 0 || std::max (deviation (b), deviation (c)) <= 0.2f * std::hypot (x, y))
        return appendPoint (route, d, smooth ? direction (c, d) : Point {});
    const auto ab = mid (a, b), bc = mid (b, c), cd = mid (c, d);
    const auto l = mid (ab, bc), r = mid (bc, cd), m = mid (l, r);
    cubic (route, a, ab, l, m, smooth, depth - 1);
    cubic (route, m, r, cd, d, smooth, depth - 1);
}

constexpr Point down { 0, 1 };

// How much of a strand's drop its two rounded ends take.
struct Bends { float leave, arrive; };
Bends bendsOf (const Style& style, float drop)
{
    return { std::min (style.leave, drop * style.share), std::min (style.arrive, drop * style.share) };
}

// A vertical / diagonal / vertical run with its two corners rounded, from the route's last point.
void bend (CordRoute& route, Point b, const Style& style)
{
    const auto tangent = [&] (Point t) { return style.smooth ? t : Point {}; };
    const Point turn = route.points.back().position;
    const float x = turn.x;
    const auto radius = bendsOf (style, b.y - turn.y);
    const Point first { x, turn.y + radius.leave }, last { b.x, b.y - radius.arrive };
    const float dx = last.x - x, dy = last.y - first.y;
    const float length = std::hypot (dx, dy);
    const float out = std::min (0.45f, radius.leave / length), in = std::min (0.45f, radius.arrive / length);
    const Point leave { x + dx * out, first.y + dy * out };
    const Point arrive { b.x - dx * in, last.y - dy * in };
    cubic (route, turn, mid (turn, first), mid (first, leave), leave, style.smooth);
    appendPoint (route, arrive, tangent (direction (leave, arrive)));
    const Point end { b.x, b.y - 1 };
    cubic (route, arrive, mid (arrive, last), mid (last, end), end, style.smooth);
    appendPoint (route, b, tangent (down));
}

void strand (CordRoute& route, Point a, Point b, float x, float spread, float branch, const Style& style)
{
    const Point tangent = style.smooth ? down : Point {};
    const Point start { a.x, a.y + Router::escape }, lane { x, start.y + spread };
    route.points.front().tangent = tangent;
    appendPoint (route, start, tangent);
    cubic (route, start, { a.x, start.y + spread / 2 }, { x, lane.y - spread / 2 }, lane, style.smooth);
    appendPoint (route, { x, branch }, tangent);
    route.branchDistance = route.length;
    bend (route, b, style);
}

// A cord on its own: straight, or in a smooth style leaving and arriving straight down.
void alone (CordRoute& route, Point b, const Style& style)
{
    const Point a = route.points.back().position;
    if (style.smooth && b.y - a.y >= 16)
    {
        route.points.front().tangent = down;
        return bend (route, b, style);
    }
    if (style.smooth)
        route.points.front().tangent = direction (a, b);
    appendPoint (route, b, route.points.front().tangent);
}

struct Lane
{
    Index wire;
    Point dest;
    float x = 0, branch = 0;
};
struct Group
{
    Point source;
    int bundle;
    std::vector<Lane> lanes;
};

// Sweep banks by ascending commonEnd. Insert each box once as its top
// enters the sweep. A segment tree over compressed X intervals answers
// "does any box here extend below the spread?" in O(log V) per lane.
// Odd slots are exact edges, even slots the open intervals between them.
class Obstacles
{
public:
    Obstacles (std::span<const Box> boxes, float dx, float dy)
    {
        for (const auto& box : boxes)
        {
            auto r = box.bounds;
            r.x -= dx;
            r.y -= dy;
            r.width += 2 * dx;
            r.height += 2 * dy;
            edges.push_back (r.x);
            edges.push_back (r.x + r.width);
            pending.push_back (r);
        }
        std::sort (edges.begin(), edges.end());
        std::sort (pending.begin(), pending.end(), [] (CordRect a, CordRect b) { return a.y > b.y; });
        base = 2 * edges.size() + 1;
        bottom.resize (2 * base, std::numeric_limits<float>::lowest());
    }

    void advance (float end)
    {
        while (! pending.empty() && pending.back().y < end)
        {
            const auto r = pending.back();
            pending.pop_back();
            const auto mark = [&] (Index i) { bottom[i] = std::max (bottom[i], r.y + r.height); };
            Index l = slot (r.x), h = slot (r.x + r.width) + 1;
            while (l < h)
            {
                if (l % 2)
                    mark (l++);
                if (h % 2)
                    mark (--h);
                l /= 2;
                h /= 2;
            }
        }
    }

    bool blocked (float x, float top) const
    {
        for (Index i = slot (x); i; i /= 2)
            if (bottom[i] > top)
                return true;
        return false;
    }

private:
    Index slot (float x) const
    {
        const auto it = std::lower_bound (edges.begin(), edges.end(), x);
        return base + 2 * Index (it - edges.begin()) + Index (it != edges.end() && *it == x);
    }
    Index base;
    std::vector<float> edges, bottom;
    std::vector<CordRect> pending;
};

float placeBank (const Obstacles& padded, const Obstacles& solid, std::vector<Group>& groups, float commonEnd, const Style& style)
{
    float width = -style.gutter, center = 0;
    for (const auto& g : groups)
    {
        width += style.gutter + style.pitch * float (g.lanes.size() - 1);
        center += g.source.x;
    }
    float cursor = center / float (groups.size()) - width / 2;
    for (auto& g : groups)
    {
        for (auto& lane : g.lanes)
        {
            lane.x = cursor;
            cursor += style.pitch;
        }
        cursor += style.gutter - style.pitch;
    }

    const float y = groups.front().source.y + Router::escape;
    // Minimise hidden trunks first, then clearance violations. Ties favour
    // the nearest offset, left before right, regardless of drag history.
    std::pair<Index, Index> best { std::numeric_limits<Index>::max(), 0 };
    float shift = 0, spread = 0;
    for (float offset : { 0.f, -12.f, 12.f, -24.f, 24.f, -36.f, 36.f, -Router::maxOffset, Router::maxOffset })
    {
        float reach = 0;
        for (const auto& g : groups)
            for (const auto& lane : g.lanes)
                reach = std::max (reach, std::abs (lane.x + offset - g.source.x));
        const float fan = std::min (std::clamp (0.6f * reach, 18.f, 48.f), commonEnd - y - 12);
        const float top = y + fan;
        std::pair<Index, Index> cost {};
        for (const auto& g : groups)
            for (const auto& lane : g.lanes)
                if (padded.blocked (lane.x + offset, top))
                {
                    ++cost.second;
                    if (solid.blocked (lane.x + offset, top))
                        ++cost.first;
                }
        if (cost < best)
        {
            best = cost;
            shift = offset;
            spread = fan;
        }
        if (cost.second == 0)
            break;
    }
    for (auto& g : groups)
        for (auto& lane : g.lanes)
            lane.x += shift;
    return spread;
}

struct Bank
{
    Index source;
    float minimum, commonEnd;
    std::vector<Group> groups;
};

void collectBank (std::span<const Box> boxes, std::span<const Cord> wires, Index source,
                  std::span<const Index> members, std::span<const Index> targets,
                  std::span<CordRoute> routes, std::vector<Bank>& work, const Style& style)
{
    std::map<int, std::vector<Lane>> outlets;
    for (auto i : members)
    {
        const auto& c = wires[i];
        const Point a = CordGeometry::port (boxes[source], c.fromPort, false);
        const Point b = CordGeometry::port (boxes[targets[i]], c.toPort, true);
        resetRoute (routes[i], a);
        if (b.y - a.y >= 48)
            outlets[c.fromPort].push_back ({ i, b });
        else
            alone (routes[i], b, style);
    }
    std::vector<Group> groups;
    float minimum = std::numeric_limits<float>::max();
    for (auto& [port, lanes] : outlets)
    {
        if (lanes.size() == 1)
        {
            alone (routes[lanes.front().wire], lanes.front().dest, style);
            continue;
        }
        for (const auto& lane : lanes)
            minimum = std::min (minimum, lane.dest.y);
        const int bundle = int (lanes.front().wire);
        // orderLanes has the last word; this settles its ties.
        const auto key = [&] (const Lane& l)
        {
            const auto& c = wires[l.wire];
            return std::tie (l.dest.x, l.dest.y, c.to, c.toPort, l.wire);
        };
        std::sort (lanes.begin(), lanes.end(), [&] (const Lane& a, const Lane& b) { return key (a) < key (b); });
        groups.push_back ({ CordGeometry::port (boxes[source], port, false), bundle, std::move (lanes) });
    }
    if (groups.empty())
        return;
    const float top = groups.front().source.y;
    const float commonEnd = std::min (top + Router::maxTrunk, minimum - std::min (style.landing + 8, (minimum - top) / 2));
    work.push_back ({ source, minimum, commonEnd, std::move (groups) });
}

// Order the strands by their direction from the end of the trunk, from flat left over straight
// down to flat right. The flattest leave first, so they get the outer lanes: a high inlet lies
// outside a lower one that is as far to the side, and a far one outside a near one that is as low.
void orderLanes (Group& g, float commonEnd, const Style& style)
{
    const float left = g.lanes.front().x, middle = (left + g.lanes.back().x) / 2;
    // A strand is straight between its two rounded corners. Every inlet is below commonEnd.
    const auto slope = [&] (const Lane& l)
    {
        const float drop = l.dest.y - commonEnd;
        const auto radius = bendsOf (style, drop);
        return (l.dest.x - middle) / (drop - radius.leave - radius.arrive);
    };
    std::stable_sort (g.lanes.begin(), g.lanes.end(), [&] (const Lane& a, const Lane& b) { return slope (a) < slope (b); });
    for (Index k = 0; k < g.lanes.size(); ++k)
        g.lanes[k].x = left + style.pitch * float (k);
}

// Where a strand must leave its lane to pass `height` at another's inlet; `otherwise` if it
// doesn't get that far. It is straight from branch + leave to dest - arrive.
float branchToPass (const Lane& l, const Lane& other, float height, Bends radius, float otherwise)
{
    const float t = (other.dest.x - l.x) / (l.dest.x - l.x);
    if (t <= 0 || t >= 1)
        return otherwise;
    return (height - (l.dest.y - radius.arrive) * t) / (1 - t) - radius.leave;
}

void routeGroup (Group& g, float commonEnd, float minimum, float spread, std::span<CordRoute> routes, const Style& style)
{
    const auto radiusOf = [&] (const Lane& l) { return bendsOf (style, l.dest.y - commonEnd); };
    orderLanes (g, commonEnd, style);
    // Work inward from either edge. A nearer inlet takes precedence
    // over staggering when the two constraints conflict.
    for (bool left : { true, false })
    {
        // First propagate inlet deadlines outward. Otherwise a far outer
        // lane could still be on the trunk when an inner one has to turn.
        float deadline = std::numeric_limits<float>::max();
        for (Index k = 0; k < g.lanes.size(); ++k)
        {
            auto& l = g.lanes[left ? g.lanes.size() - 1 - k : k];
            if ((l.dest.x < l.x) != left)
                continue;
            l.branch = std::min (l.dest.y - std::min (style.landing, (l.dest.y - commonEnd) * 2 / 3), deadline);
            for (Index j = 0; j < k; ++j)  // over the inlets of the lanes further in
            {
                const auto& inner = g.lanes[left ? g.lanes.size() - 1 - j : j];
                const float over = inner.dest.y - radiusOf (inner).arrive - style.pitch;
                l.branch = std::min (l.branch, branchToPass (l, inner, over, radiusOf (l), l.branch));
            }
            l.branch = std::max (commonEnd, l.branch);
            deadline = l.branch - 4;
        }
        float next = commonEnd;
        for (Index k = 0; k < g.lanes.size(); ++k)
        {
            auto& l = g.lanes[left ? k : g.lanes.size() - 1 - k];
            if ((l.dest.x < l.x) != left)
                continue;
            float desired = commonEnd + std::min (0.35f * (l.dest.y - minimum), 96.f);
            for (Index j = 0; j < k; ++j)  // under the inlets of the lanes further out
            {
                const auto& outer = g.lanes[left ? j : g.lanes.size() - 1 - j];
                desired = std::max (desired, branchToPass (l, outer, outer.dest.y + 2, radiusOf (l), desired));
            }
            l.branch = std::min (l.branch, std::max (desired, next));
            next = l.branch + 4;
        }
    }
    for (Index k = 0; k < g.lanes.size(); ++k)
    {
        const auto& l = g.lanes[k];
        auto& r = routes[l.wire];
        r.bundle = g.bundle;
        r.lane = int (k);
        r.laneCount = int (g.lanes.size());
        strand (r, g.source, l.dest, l.x, spread, l.branch, style);
    }
}

// Whether any strands of a group cross after leaving their trunk.
bool tangled (const Group& g, std::span<const CordRoute> routes)
{
    const auto side = [] (Point a, Point b, Point p) { return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x); };
    const auto firstOf = [] (const CordRoute& r)
    {
        const auto it = std::find_if (r.points.begin(), r.points.end(), [&] (const RoutePoint& p) { return p.distance >= r.branchDistance; });
        return Index (it - r.points.begin());
    };
    for (Index i = 0; i < g.lanes.size(); ++i)
        for (Index j = i + 1; j < g.lanes.size(); ++j)
        {
            // Both only ever go down: walk them together, from chord to chord
            const auto &p = routes[g.lanes[i].wire], &q = routes[g.lanes[j].wire];
            for (Index m = firstOf (p) + 1, n = firstOf (q) + 1; m < p.points.size() && n < q.points.size();)
            {
                const auto a = p.points[m - 1].position, b = p.points[m].position, c = q.points[n - 1].position, d = q.points[n].position;
                if (side (a, b, c) * side (a, b, d) < 0 && side (c, d, a) * side (c, d, b) < 0)
                    return true;
                b.y < d.y ? ++m : ++n;
            }
        }
    return false;
}

void routeBank (Bank& bank, const Obstacles& padded, const Obstacles& solid, std::span<CordRoute> routes, const Style& style)
{
    const float spread = placeBank (padded, solid, bank.groups, bank.commonEnd, style);
    for (auto& g : bank.groups)
    {
        // As wide a bend as the style likes, tighter where that would tangle the strands
        auto fitted = style;
        routeGroup (g, bank.commonEnd, bank.minimum, spread, routes, fitted);
        while (fitted.leave > Style {}.leave && tangled (g, routes))
        {
            fitted.leave = std::max (Style {}.leave, fitted.leave / 2);
            for (const auto& l : g.lanes)
                resetRoute (routes[l.wire], g.source);
            routeGroup (g, bank.commonEnd, bank.minimum, spread, routes, fitted);
        }
    }
}

// ---- Wraparounds: cords that head upwards ----

// Up to a wrapDrop above still goes straight: tall boxes packed closely can overlap that much.
bool headsUp (Point a, Point b) { return b.y < a.y - Router::wrapDrop; }

// The turns of one wraparound: along `low` under the outlet, up (or down) `x`, along `high` over the inlet.
struct Wrap
{
    Point a, b;
    float x, low, high;
};

float overlap (float a0, float a1, float b0, float b1)
{
    return std::min (std::max (a0, a1), std::max (b0, b1)) - std::max (std::min (a0, a1), std::min (b0, b1));
}

// Two wraparounds would run on top of each other (closer than a lane apart) somewhere.
bool together (float p, float a0, float a1, float q, float b0, float b1, float pitch)
{
    return std::abs (p - q) < pitch - 0.01f && overlap (a0, a1, b0, b1) > 0;
}

// What crossing the boxes costs, in canvas units of detour: going under a box is worth a long way
// round, passing close to one a short way.
float obstruction (std::span<const Box> boxes, Index from, Index to, const Wrap& w)
{
    float cost = 0;
    const auto hits = [&] (CordRect r, float dx, float dy)
    {
        const float left = r.x - dx, right = r.x + r.width + dx, top = r.y - dy, bottom = r.y + r.height + dy;
        const auto row = [&] (float y, float x) { return y > top && y < bottom && overlap (x, w.x, left, right) > 0; };
        return int (w.x > left && w.x < right && std::max (w.low, w.high) > top && std::min (w.low, w.high) < bottom)
             + int (row (w.low, w.a.x)) + int (row (w.high, w.b.x));
    };
    for (Index i = 0; i < boxes.size(); ++i)
    {
        const auto r = boxes[i].bounds;
        if (const int solid = hits (r, 0, 0))
            cost += float (solid) * (i == from || i == to ? 10000.f : 400.f);  // never back through its own boxes
        else if (i != from && i != to)
            cost += 40.f * float (hits (r, Router::clearanceX, Router::clearanceY));
    }
    return cost;
}

void roundCorner (CordRoute& route, Point corner, Point next, const Style& style)
{
    const auto from = route.points.back().position;
    const float in = std::hypot (corner.x - from.x, corner.y - from.y), out = std::hypot (next.x - corner.x, next.y - corner.y);
    const float radius = std::min ({ style.leave, in, out / 2 });
    if (radius <= 0)
        return appendPoint (route, corner);
    const auto towards = [&] (Point p, float length, float distance)
    { return Point { corner.x + (p.x - corner.x) * distance / length, corner.y + (p.y - corner.y) * distance / length }; };
    const Point start = towards (from, in, radius), end = towards (next, out, radius);
    constexpr float handle = 1 - 0.5523f;  // a quarter circle
    appendPoint (route, start, style.smooth ? direction (from, corner) : Point {});
    cubic (route, start, towards (from, in, radius * handle), towards (next, out, radius * handle), end, style.smooth);
}

void routeWraps (std::span<const Box> boxes, std::span<const Cord> wires, std::span<const Index> sources,
                 std::span<const Index> targets, std::span<const Index> wraps, std::span<CordRoute> routes, const Style& style)
{
    // In wire order, each clear of the ones before it. All of them every time: one that moves can
    // free or take another's lane, and there are few.
    std::vector<Wrap> placed;
    std::vector<std::pair<float, float>> lanes;  // x, and the way to step aside
    for (auto i : wraps)
    {
        const auto from = sources[i], to = targets[i];
        const auto s = boxes[from].bounds, d = boxes[to].bounds;
        const Point a = CordGeometry::port (boxes[from], wires[i].fromPort, false);
        const Point b = CordGeometry::port (boxes[to], wires[i].toPort, true);

        Wrap best {};
        float bestCost = std::numeric_limits<float>::max();
        bool blocked = false;
        const auto consider = [&] (float x, float side)
        {
            Wrap w { a, b, x, a.y + Router::wrapDrop, b.y - Router::wrapDrop };
            // Step aside from the lanes already taken, outwards; the rows away from their boxes
            for (int step = 0; step < 24; ++step)
            {
                bool moved = false;
                for (const auto& p : placed)
                {
                    if (together (w.x, w.low, w.high, p.x, p.low, p.high, style.pitch))
                    {
                        w.x += side * style.pitch;
                        moved = true;
                    }
                    if (together (w.low, w.a.x, w.x, p.low, p.a.x, p.x, style.pitch) || together (w.low, w.a.x, w.x, p.high, p.b.x, p.x, style.pitch))
                    {
                        w.low += style.pitch;
                        moved = true;
                    }
                    if (together (w.high, w.b.x, w.x, p.high, p.b.x, p.x, style.pitch) || together (w.high, w.b.x, w.x, p.low, p.a.x, p.x, style.pitch))
                    {
                        w.high -= style.pitch;
                        moved = true;
                    }
                }
                if (! moved)
                    break;
            }
            const float length = std::abs (w.x - a.x) + std::abs (w.x - b.x) + std::abs (w.low - w.high) + (w.low - a.y) + (b.y - w.high);
            if (length >= bestCost)
                return;
            if (const float inTheWay = obstruction (boxes, from, to, w); length + inTheWay < bestCost)
            {
                bestCost = length + inTheWay;
                blocked = inTheWay > 0;
                best = w;
            }
        };

        constexpr float m = Router::wrapMargin;
        lanes = { { s.x - m, -1.f }, { s.x + s.width + m, 1.f }, { d.x - m, -1.f }, { d.x + d.width + m, 1.f },
                  { std::min (s.x, d.x) - m, -1.f }, { std::max (s.x + s.width, d.x + d.width) + m, 1.f } };
        for (auto [x, side] : lanes)
            consider (x, side);
        // Something in the way: try beside each box it could meet, too
        if (blocked)
            for (const auto& box : boxes)
                if (const auto r = box.bounds; r.y < a.y + 2 * Router::wrapDrop && r.y + r.height > b.y - 2 * Router::wrapDrop)
                {
                    consider (r.x - m, -1);
                    consider (r.x + r.width + m, 1);
                }

        placed.push_back (best);
        auto& route = routes[i];
        resetRoute (route, a);
        if (style.smooth)
            route.points.front().tangent = down;
        const Point turns[] { { a.x, best.low }, { best.x, best.low }, { best.x, best.high }, { b.x, best.high }, b };
        for (Index k = 0; k < 4; ++k)
            roundCorner (route, turns[k], turns[k + 1], style);
        appendPoint (route, b, style.smooth ? down : Point {});
    }
}

void buildBanks (std::span<const Box> boxes, std::span<const Cord> wires, std::span<CordRoute> routes,
                 std::span<const int> moved, std::span<const CordRect> previous, const Style& style)
{
    std::map<std::string_view, Index> ids;
    for (Index i = 0; i < boxes.size(); ++i)
        ids.emplace (boxes[i].id, i);
    std::vector<char> dirty (boxes.size(), char (previous.size() != boxes.size()));
    for (int i : moved)
        dirty[Index (i)] = 1;
    std::vector<Index> sources (wires.size()), targets (wires.size()), wraps;
    std::map<Index, std::vector<Index>> banks;
    for (Index i = 0; i < wires.size(); ++i)
    {
        const auto from = ids.find (wires[i].from), to = ids.find (wires[i].to);
        if (from == ids.end() || to == ids.end())
        {
            routes[i] = {};
            continue;
        }
        sources[i] = from->second;
        targets[i] = to->second;
        if (headsUp (CordGeometry::port (boxes[from->second], wires[i].fromPort, false),
                     CordGeometry::port (boxes[to->second], wires[i].toPort, true)))
            wraps.push_back (i);
        else
            banks[from->second].push_back (i);
    }
    routeWraps (boxes, wires, sources, targets, wraps, routes, style);
    std::vector<Bank> work;
    for (const auto& [source, members] : banks)
    {
        bool affected = dirty[source] != 0;
        for (auto i : members)
            affected |= dirty[targets[i]] != 0;
        // A moved label can obstruct a previously clear bank or reveal a
        // shifted bank. Include the clearance halo at both search limits.
        if (! affected && members.size() > 1)
        {
            const auto src = boxes[source].bounds;
            const float pad = Router::maxOffset + Router::clearanceX + float (members.size()) * std::max (style.gutter, style.pitch) / 2;
            const auto near = [&] (CordRect r)
            {
                return r.x <= src.x + src.width + pad && r.x + r.width >= src.x - pad
                    && r.y < src.y + src.height + Router::maxTrunk + Router::clearanceY
                    && r.y + r.height > src.y + src.height - Router::clearanceY;
            };
            for (int i : moved)
                affected |= near (previous[Index (i)]) || near (boxes[Index (i)].bounds);
        }
        if (affected)
            collectBank (boxes, wires, source, members, targets, routes, work, style);
    }
    if (work.empty())
        return;
    std::sort (work.begin(), work.end(), [&] (const Bank& a, const Bank& b)
    {
        return std::tie (a.commonEnd, boxes[a.source].id) < std::tie (b.commonEnd, boxes[b.source].id);
    });
    Obstacles padded (boxes, Router::clearanceX, Router::clearanceY), solid (boxes, 0, 0);
    for (auto& bank : work)
    {
        padded.advance (bank.commonEnd);
        solid.advance (bank.commonEnd);
        routeBank (bank, padded, solid, routes, style);
    }
}
}

void LoomRouter::rebuild (std::span<const Box> boxes, std::span<const Cord> wires, std::span<CordRoute> routes)
{
    buildBanks (boxes, wires, routes, {}, {}, style);
    previous.clear();
    for (const auto& box : boxes)
        previous.push_back (box.bounds);
}

void LoomRouter::updateBoxes (std::span<const Box> boxes, std::span<const Cord> wires,
                              std::span<const int> moved, std::span<CordRoute> routes)
{
    if (previous.size() != boxes.size())
        return rebuild (boxes, wires, routes);
    buildBanks (boxes, wires, routes, moved, previous, style);
    for (int i : moved)
        previous[Index (i)] = boxes[Index (i)].bounds;
}

void LoomRouter::preview (std::span<const Box> boxes, std::span<const Cord> wires,
                          const PendingWire& pending, CordRoute& result) const
{
    // The end that isn't on a port is a box of no height at the pointer
    std::vector<Box> temporary;
    const auto idOf = [&] (int box) { return Index (box) < boxes.size() ? boxes[Index (box)].id : std::string(); };
    const auto portOf = [&] (int box, int port) { return Index (box) < boxes.size() ? port : 0; };
    Cord cord { idOf (pending.fromBox), portOf (pending.fromBox, pending.fromPort), idOf (pending.toBox), portOf (pending.toBox, pending.toPort) };
    const Point a = Index (pending.fromBox) < boxes.size() ? CordGeometry::port (boxes[Index (pending.fromBox)], pending.fromPort, false) : pending.fromPos;
    const Point b = Index (pending.toBox) < boxes.size() ? CordGeometry::port (boxes[Index (pending.toBox)], pending.toPort, true) : pending.toPos;
    if (Index (pending.fromBox) >= boxes.size() && Index (pending.toBox) >= boxes.size())
    {
        resetRoute (result, a);
        alone (result, b, style);
        return;
    }
    if (cord.from.empty() || cord.to.empty())
    {
        const auto end = cord.from.empty() ? a : b;
        temporary.assign (boxes.begin(), boxes.end());
        temporary.push_back ({ "", { end.x - 4.5f, end.y, 9, 0 } });
        boxes = temporary;
    }

    // Only the cords that can move its path: the other wraparounds, or its siblings
    std::map<std::string_view, Index> ids;
    for (Index i = 0; i < boxes.size(); ++i)
        ids.emplace (boxes[i].id, i);
    std::vector<Cord> siblings;
    for (const auto& wire : wires)
    {
        const auto from = ids.find (wire.from), to = ids.find (wire.to);
        if (from != ids.end() && to != ids.end()
            && (headsUp (a, b) ? headsUp (CordGeometry::port (boxes[from->second], wire.fromPort, false), CordGeometry::port (boxes[to->second], wire.toPort, true))
                               : wire.from == cord.from))
            siblings.push_back (wire);
    }
    siblings.push_back (std::move (cord));
    std::vector<CordRoute> routes (siblings.size());
    buildBanks (boxes, siblings, routes, {}, {}, style);
    result = std::move (routes.back());
}
} // namespace tubarig
