// SPDX-License-Identifier: GPL-2.0-or-later
#include "StreetRouter.h"
#include <array>
#include <limits>
#include <string_view>

namespace tubarig
{
namespace
{
using Point = CordPoint;
using Box = CordGeometry::Box;
using Cord = CordGeometry::Cord;
using Index = std::size_t;
using Router = StreetRouter;

// What a route costs, in canvas units of detour. Going in at the side of a box reads worse than under it.
constexpr float bendCost = 12, crossingCost = 10, conflictCost = 600, closeCost = 15;
constexpr float underCost = 30, underLength = 2.5f, underLevel = 6, ownBoxCost = 5000, hiddenBend = 300;
constexpr float sharing = 0.7f;   // of a length shared with the outlet's other cables, how much is free
constexpr float nearEdge = 4;     // closer than this to a box is too close
constexpr float onEdge = 3;       // a street this close along the top of a box is as bad as one behind it
constexpr float crowdAbove = 35, crowdBelow = 20;  // a street right along the top or bottom of a box; less farther off
constexpr float same = 0.01f;

bool equal (float a, float b) { return std::abs (a - b) < same; }
bool equal (Point a, Point b) { return equal (a.x, b.x) && equal (a.y, b.y); }
float distance (Point a, Point b) { return std::abs (a.x - b.x) + std::abs (a.y - b.y); }  // along an axis
Point direction (Point a, Point b)
{
    const auto sign = [] (float d) { return d > same ? 1.f : d < -same ? -1.f : 0.f; };
    return { sign (b.x - a.x), sign (b.y - a.y) };
}
bool sameWay (Point a, Point b) { return a.x == b.x && a.y == b.y; }

// The corners of a route, ends included: every piece runs along an axis, and none goes on straight.
struct Path
{
    std::array<Point, 6> points {};
    Index count = 0;

    void add (Point p)
    {
        if (count > 0 && equal (points[count - 1], p))
            return;
        if (count > 1 && sameWay (direction (points[count - 2], points[count - 1]), direction (points[count - 1], p)))
            --count;
        points[count++] = p;
    }
    float length() const
    {
        float sum = 0;
        for (Index k = 1; k < count; ++k)
            sum += distance (points[k - 1], points[k]);
        return sum;
    }
};

// How far two routes from one outlet go together.
float common (const Path& a, const Path& b)
{
    float sum = 0;
    for (Index k = 1; k < a.count && k < b.count; ++k)
    {
        if (! sameWay (direction (a.points[k - 1], a.points[k]), direction (b.points[k - 1], b.points[k])))
            break;
        const float p = distance (a.points[k - 1], a.points[k]), q = distance (b.points[k - 1], b.points[k]);
        sum += std::min (p, q);
        if (! equal (p, q))
            break;
    }
    return sum;
}

// A piece of a routed cable, or the way in and out of a port.
struct Track
{
    float at, low, high;
    int net, inlet;   // the outlet and inlet it belongs to; -1: none
    bool last, port;  // the piece into the inlet; a port's way, not a cable
};

// Tracks of one direction, by where they are across it.
class Tracks
{
public:
    void add (const Track& t) { buckets[cell (t.at)].push_back (t); }

    template<class Fn>
    void visit (float from, float to, Fn fn) const
    {
        for (int c = cell (from); c <= cell (to); ++c)
            if (const auto it = buckets.find (c); it != buckets.end())
                for (const auto& t : it->second)
                    if (t.at > from && t.at < to)
                        fn (t);
    }

private:
    static int cell (float v) { return int (std::floor (std::clamp (v, -1.e6f, 1.e6f) / 32)); }
    std::unordered_map<int, std::vector<Track>> buckets;
};

struct Wire
{
    Index cord, from, to;
    Point a, b;
    int net, inlet;
};

// A route in the making: down to street y1, along to avenue x, along that to street y2, and in.
// `step1`, `stepX`, `step2`: which way each may step aside; 0 holds it.
struct Plan
{
    float y1, x, y2;
    float step1, stepX, step2;
};

class City
{
public:
    City (std::span<const Box> boxesIn, std::span<const Cord> cords, std::span<CordRoute> routes) : boxes (boxesIn)
    {
        std::map<std::string_view, Index> ids;
        for (Index i = 0; i < boxes.size(); ++i)
            ids.emplace (boxes[i].id, i);
        std::map<std::pair<Index, int>, int> outlets, inlets;
        const auto number = [] (auto& map, Index box, int port) { return map.emplace (std::pair { box, port }, int (map.size())).first->second; };
        for (Index i = 0; i < cords.size(); ++i)
        {
            routes[i] = {};
            const auto from = ids.find (cords[i].from), to = ids.find (cords[i].to);
            if (from == ids.end() || to == ids.end())
                continue;
            wires.push_back ({ i, from->second, to->second,
                               CordGeometry::port (boxes[from->second], cords[i].fromPort, false),
                               CordGeometry::port (boxes[to->second], cords[i].toPort, true),
                               number (outlets, from->second, cords[i].fromPort), number (inlets, to->second, cords[i].toPort) });
        }
        // Where a street over or under each box likes to be: `airAbove` or `airBelow` away, or halfway
        // to the next box when that is nearer
        for (const auto& box : boxes)
        {
            const auto b = box.bounds;
            float over = 2 * Router::airAbove, under = 2 * Router::airBelow;
            for (const auto& other : boxes)
                if (const auto o = other.bounds; o.x < b.x + b.width && o.x + o.width > b.x)
                {
                    if (const float gap = b.y - (o.y + o.height); gap >= 0)
                        over = std::min (over, gap);
                    if (const float gap = o.y - (b.y + b.height); gap >= 0)
                        under = std::min (under, gap);
                }
            above.push_back (b.y - std::max (over / 2, Router::stub));
            below.push_back (b.y + b.height + std::max (under / 2, Router::stub));
        }
        nets.resize (outlets.size());
        ends.resize (inlets.size());
        paths.resize (cords.size());

        // Nothing may run along the way in or out of a port, wired or not: it would seem to join it
        const auto numberOf = [] (const auto& map, Index box, int port)
        {
            const auto it = map.find ({ box, port });
            return it != map.end() ? it->second : -1;
        };
        for (Index i = 0; i < boxes.size(); ++i)
        {
            for (int p = 0; p < boxes[i].numInputs; ++p)
            {
                const auto at = CordGeometry::port (boxes[i], p, true);
                avenues.add ({ at.x, at.y - Router::stub, at.y, -1, numberOf (inlets, i, p), true, true });
            }
            for (int p = 0; p < boxes[i].numOutputs; ++p)
            {
                const auto at = CordGeometry::port (boxes[i], p, false);
                avenues.add ({ at.x, at.y, at.y + Router::stub, numberOf (outlets, i, p), -1, false, true });
            }
        }

        // The shortest first: they have the least choice, and the longer ones extend their streets
        const auto key = [&] (const Wire& w)
        {
            const auto& c = cords[w.cord];
            return std::tuple<float, const std::string&, int, const std::string&, int, Index> { distance (w.a, w.b), c.from, c.fromPort, c.to, c.toPort, w.cord };
        };
        std::sort (wires.begin(), wires.end(), [&] (const Wire& p, const Wire& q) { return key (p) < key (q); });
        for (const auto& w : wires)
            route (w);
        for (const auto& w : wires)
            finish (w, routes[w.cord]);
    }

private:
    std::span<const Box> boxes;
    std::vector<float> above, below;       // by box
    std::vector<Wire> wires;
    std::vector<Path> paths;               // by cord
    std::vector<std::vector<Index>> nets;  // the cords of each outlet, and of each inlet
    std::vector<std::vector<Index>> ends;
    Tracks streets, avenues;

    static Path pathOf (const Wire& w, const Plan& p)
    {
        Path path;
        for (const Point q : { w.a, Point { w.a.x, p.y1 }, Point { p.x, p.y1 }, Point { p.x, p.y2 }, Point { w.b.x, p.y2 }, w.b })
            path.add (q);
        return path;
    }

    float sharedWith (const Wire& w, const Path& path) const
    {
        float best = 0;
        for (const auto i : nets[Index (w.net)])
            best = std::max (best, common (path, paths[i]));
        return best;
    }

    // Whether a piece would lie on, or too near beside, another cable.
    bool taken (const Wire& w, Point p, Point q, bool last) const
    {
        const bool level = equal (p.y, q.y);
        const float at = level ? p.y : p.x;
        const float low = level ? std::min (p.x, q.x) : std::min (p.y, q.y), high = level ? std::max (p.x, q.x) : std::max (p.y, q.y);
        bool hit = false;
        (level ? streets : avenues).visit (at - Router::pitch + same, at + Router::pitch - same, [&] (const Track& t)
        {
            // Pieces in line, end to end, would read as one cable (which those of one outlet are)
            const float gap = t.net == w.net && equal (t.at, at) ? same : -3;
            if (hit || std::min (high, t.high) - std::max (low, t.low) <= gap)
                return;
            if (t.port ? (t.net == w.net || t.inlet == w.inlet) : (last && t.last && t.inlet == w.inlet))
                return;
            hit = true;
        });
        return hit;
    }

    // The cost of the boxes in the way, counted up to `limit`.
    float obstruction (const Wire& w, const Path& path, float limit) const
    {
        Point low = path.points[0], high = low;
        for (Index k = 1; k < path.count; ++k)
        {
            const auto p = path.points[k];
            low = { std::min (low.x, p.x), std::min (low.y, p.y) };
            high = { std::max (high.x, p.x), std::max (high.y, p.y) };
        }
        low = { low.x - nearEdge, low.y - Router::airBelow };
        high = { high.x + nearEdge, high.y + Router::airAbove };
        float cost = 0;
        for (Index i = 0; i < boxes.size() && cost < limit; ++i)
        {
            const auto r = boxes[i].bounds;
            if (r.x >= high.x || r.y >= high.y || r.x + r.width <= low.x || r.y + r.height <= low.y)
                continue;
            const bool own = i == w.from || i == w.to;
            for (Index k = 1; k < path.count; ++k)
            {
                const auto p = path.points[k - 1], q = path.points[k];
                const float left = std::min (p.x, q.x), right = std::max (p.x, q.x), top = std::min (p.y, q.y), bottom = std::max (p.y, q.y);
                if (equal (p.y, q.y) && right > r.x && left < r.x + r.width)
                {
                    if (const float gap = r.y - p.y; gap >= 0 && gap < Router::airAbove)
                        cost += crowdAbove * (1 - gap / Router::airAbove);
                    else if (const float under = p.y - (r.y + r.height); under >= 0 && under < Router::airBelow)
                        cost += crowdBelow * (1 - under / Router::airBelow);
                }
                if (left >= r.x + r.width + nearEdge || right <= r.x - nearEdge || top >= r.y + r.height + nearEdge || bottom <= r.y - nearEdge)
                    continue;
                const float across = std::min (right, r.x + r.width) - std::max (left, r.x), down = std::min (bottom, r.y + r.height) - std::max (top, r.y);
                const bool level = equal (p.y, q.y);
                const bool inside = level ? (across > 0 && p.y > r.y - onEdge && p.y < r.y + r.height + onEdge) : (down > 0 && p.x > r.x && p.x < r.x + r.width);
                if (inside)
                    cost += own ? ownBoxCost : underCost + (level ? underLevel * across : underLength * down);
                else if (! own)
                    cost += closeCost;
                if (k > 1 && ! own && p.x > r.x && p.x < r.x + r.width && p.y > r.y && p.y < r.y + r.height)
                    cost += hiddenBend;
            }
        }
        return cost;
    }

    float crossings (const Wire& w, const Path& path, float shared) const
    {
        float cost = 0, start = 0;
        for (Index k = 1; k < path.count; ++k)
        {
            auto p = path.points[k - 1];
            const auto q = path.points[k];
            const float length = distance (p, q), skip = std::max (0.f, shared - start);
            start += length;
            if (skip >= length)
                continue;
            const auto d = direction (p, q);
            p = { p.x + d.x * skip, p.y + d.y * skip };
            const bool level = equal (p.y, q.y);
            const float at = level ? p.y : p.x;
            (level ? avenues : streets).visit (level ? std::min (p.x, q.x) + same : std::min (p.y, q.y) + same,
                                              level ? std::max (p.x, q.x) - same : std::max (p.y, q.y) - same, [&] (const Track& t)
            {
                if (! t.port && at > t.low + same && at < t.high - same)
                    cost += t.net == w.net ? 4 * crossingCost : crossingCost;  // across its own tree reads worst
            });
        }
        return cost;
    }

    void route (const Wire& w)
    {
        Path best;
        float bestCost = std::numeric_limits<float>::max();
        int bestConflicts = 0;
        const float drop = w.b.y - w.a.y;
        const float out = w.a.y + (drop > 0 ? std::min (Router::stub, drop / 2) : Router::stub);
        const float in = w.b.y - (drop > 0 ? std::min (Router::stub, drop / 2) : Router::stub);
        // Where its streets like to be, with some air to its own boxes
        float leave = drop > 0 ? std::max (out, std::min (below[w.from], w.a.y + drop / 2)) : below[w.from];
        float arrive = drop > 0 ? std::min (in, std::max (above[w.to], w.b.y - drop / 2)) : above[w.to];

        const auto consider = [&] (Plan plan)
        {
            Path path;
            float shared = 0;
            int conflicts = 0;
            for (int attempt = 0; attempt < 10; ++attempt)
            {
                path = pathOf (w, plan);
                shared = sharedWith (w, path);
                if (path.length() - sharing * shared + bendCost * float (path.count - 2) >= bestCost)
                    return;
                // Which of its three runs lie on another cable?
                conflicts = 0;
                bool moved = false;
                float start = 0;
                for (Index k = 1; k < path.count; ++k)
                {
                    auto p = path.points[k - 1];
                    const auto q = path.points[k];
                    const float length = distance (p, q), skip = std::max (0.f, shared - start);
                    start += length;
                    if (skip >= length)
                        continue;
                    const auto d = direction (p, q);
                    if (! taken (w, { p.x + d.x * skip, p.y + d.y * skip }, q, k + 1 == path.count))
                        continue;
                    ++conflicts;
                    const auto step = [&] (float& value, float by)
                    {
                        value += by * Router::pitch;
                        moved |= by != 0;
                    };
                    if (d.y == 0)
                    {
                        if (equal (p.y, plan.y1) && plan.step1 != 0)
                            step (plan.y1, plan.step1);
                        else if (equal (p.y, plan.y2))
                            step (plan.y2, plan.step2);
                    }
                    else if (equal (p.x, plan.x) && ! (equal (plan.x, w.a.x) || equal (plan.x, w.b.x)))
                        step (plan.x, plan.stepX);
                }
                // A single street is both of them
                if (equal (plan.x, w.a.x))
                    plan.y1 = plan.y2;
                if (! moved)
                    break;
            }
            float cost = path.length() - sharing * shared + bendCost * float (path.count - 2) + conflictCost * float (conflicts);
            // Of streets as good, the one nearest the inlet: then the outlet's cables share the longest trunk
            cost += 0.02f * std::abs (plan.y2 - arrive);
            if (cost >= bestCost)
                return;
            cost += obstruction (w, path, bestCost - cost);
            if (cost >= bestCost)
                return;
            cost += crossings (w, path, shared);
            if (cost < bestCost)
            {
                bestCost = cost;
                bestConflicts = conflicts;
                best = path;
            }
        };

        // Once with air at both ends. If that puts it on top of another cable (one ending right over
        // this inlet, say), again with the streets close to the boxes, which leaves more room.
        for (const bool close : { false, true })
        {
            if (close)
            {
                if (bestConflicts == 0)
                    break;
                leave = out;
                arrive = in;
            }
            // One street, at any height between the two boxes
            const float left = std::min (w.a.x, w.b.x), right = std::max (w.a.x, w.b.x);
            const auto street = [&] (float y, float step)
            {
                if (y >= out - same && y <= in + same)
                    consider ({ y, w.a.x, y, 0, 0, step });
            };
            if (drop > 4)
            {
                street (arrive, -1);
                street (leave, 1);
                street (in, -1);
                street (out, 1);
                street ((out + in) / 2, -1);
                for (const auto i : nets[Index (w.net)])
                    for (Index k = 1; k < paths[i].count; ++k)
                        if (equal (paths[i].points[k - 1].y, paths[i].points[k].y))
                            street (paths[i].points[k].y, 0);
                for (Index i = 0; i < boxes.size(); ++i)
                    if (const auto r = boxes[i].bounds; r.x < right + nearEdge && r.x + r.width > left - nearEdge && r.y < in && r.y + r.height > out)
                    {
                        street (above[i], -1);
                        street (below[i], 1);
                    }
            }

            // Two streets and an avenue between them, beside a box. The first street may be one this
            // outlet has already.
            std::vector<float> first;
            for (const auto i : nets[Index (w.net)])
                if (const auto& p = paths[i]; p.count > 2 && std::find_if (first.begin(), first.end(), [&] (float y) { return equal (y, p.points[1].y); }) == first.end())
                    first.push_back (p.points[1].y);
            const auto avenue = [&] (float x, float step)
            {
                consider ({ leave, x, arrive, 1, step, -1 });
                for (const float y : first)
                    consider ({ y, x, arrive, 0, step, -1 });
            };
            for (const auto i : nets[Index (w.net)])
                for (Index k = 2; k + 1 < paths[i].count; ++k)
                    if (const auto p = paths[i].points[k - 1], q = paths[i].points[k]; equal (p.x, q.x))
                    {
                        // Along another cable of this outlet, and off it
                        consider ({ paths[i].points[1].y, p.x, arrive, 0, 0, -1 });
                    }
            // The least detour first: most of the others then need no closer look
            std::vector<std::tuple<float, float, float>> sides;  // detour, x, and the way to step aside
            const auto side = [&] (float x, float step)
            {
                sides.push_back ({ std::max ({ 0.f, left - x, x - right }), x, step });
            };
            const float top = std::min (leave, arrive), bottom = std::max (leave, arrive);
            for (Index i = 0; i < boxes.size(); ++i)
                if (const auto r = boxes[i].bounds; i == w.from || i == w.to || (r.y < bottom + nearEdge && r.y + r.height > top - nearEdge))
                {
                    side (r.x - Router::beside, -1);
                    side (r.x + r.width + Router::beside, 1);
                }
            std::sort (sides.begin(), sides.end());
            sides.erase (std::unique (sides.begin(), sides.end()), sides.end());
            float longest = 0;  // of this outlet's cables: no more than that can be shared
            for (const auto i : nets[Index (w.net)])
                longest = std::max (longest, paths[i].length());
            for (const auto& [detour, x, step] : sides)
            {
                const float least = right - left + std::abs (arrive - leave) + 2 * detour;
                if (least - sharing * std::min (least, longest) + 2 * bendCost >= bestCost)
                    break;  // the rest can only be worse
                avenue (x, step);
            }
        }

        for (Index k = 1; k < best.count; ++k)
        {
            const auto p = best.points[k - 1], q = best.points[k];
            const bool last = k + 1 == best.count;
            if (equal (p.y, q.y))
                streets.add ({ p.y, std::min (p.x, q.x), std::max (p.x, q.x), w.net, w.inlet, last, false });
            else
                avenues.add ({ p.x, std::min (p.y, q.y), std::max (p.y, q.y), w.net, w.inlet, last, false });
        }
        paths[w.cord] = best;
        nets[Index (w.net)].push_back (w.cord);
        ends[Index (w.inlet)].push_back (w.cord);
    }

    // Whether another cable of this outlet or inlet goes through the corner k of `path` another way.
    bool junction (const Wire& w, const Path& path, Index k) const
    {
        const auto at = path.points[k];
        const auto in = direction (path.points[k - 1], at), out = direction (at, path.points[k + 1]);
        const auto differs = [&] (Index other)
        {
            const auto& p = paths[other];
            for (Index j = 1; j < p.count; ++j)
            {
                const auto a = p.points[j - 1], b = p.points[j];
                const auto d = direction (a, b);
                const bool on = d.x != 0 ? equal (at.y, a.y) && at.x > std::min (a.x, b.x) + same && at.x < std::max (a.x, b.x) - same
                                         : equal (at.x, a.x) && at.y > std::min (a.y, b.y) + same && at.y < std::max (a.y, b.y) - same;
                if (on)
                    return true;
                if (j + 1 < p.count && equal (at, b))
                    return ! sameWay (in, d) || ! sameWay (out, direction (b, p.points[j + 1]));
            }
            return false;
        };
        const auto &net = nets[Index (w.net)], &end = ends[Index (w.inlet)];
        return std::any_of (net.begin(), net.end(), differs) || std::any_of (end.begin(), end.end(), differs);
    }

    void finish (const Wire& w, CordRoute& route) const
    {
        const auto& path = paths[w.cord];
        route.points.push_back ({ w.a });
        route.bounds = { w.a.x, w.a.y, 0, 0 };
        const auto append = [&] (Point p, Point tangent)
        {
            const float step = std::hypot (p.x - route.points.back().position.x, p.y - route.points.back().position.y);
            if (route.length + step <= route.length)
                return;
            route.length += step;
            route.points.push_back ({ p, route.length, tangent });
            auto& b = route.bounds;
            const float right = std::max (b.x + b.width, p.x), bottom = std::max (b.y + b.height, p.y);
            b.x = std::min (b.x, p.x);
            b.y = std::min (b.y, p.y);
            b.width = right - b.x;
            b.height = bottom - b.y;
        };
        for (Index k = 1; k + 1 < path.count; ++k)
        {
            const auto p = path.points[k - 1], at = path.points[k], q = path.points[k + 1];
            if (junction (w, path, k))
            {
                append (at, {});
                continue;
            }
            const auto in = direction (p, at), out = direction (at, q);
            const float r = std::min ({ Router::radius, distance (p, at) / 2, distance (at, q) / 2 });
            append ({ at.x - in.x * r, at.y - in.y * r }, in);
            append ({ at.x + out.x * r, at.y + out.y * r }, out);
        }
        append (w.b, {});

        const auto& net = nets[Index (w.net)];
        if (net.size() < 2)
            return;
        route.bundle = int (*std::min_element (net.begin(), net.end()));
        for (const auto i : net)
            if (i != w.cord)
                route.branchDistance = std::max (route.branchDistance, std::min (common (path, paths[i]), route.length));
    }
};
}

void StreetRouter::rebuild (std::span<const Box> boxes, std::span<const Cord> cords, std::span<CordRoute> routes)
{
    City (boxes, cords, routes);
}

// Every cable can depend on every other's lane, so all of them each time; CordGeometry finds what changed.
void StreetRouter::updateBoxes (std::span<const Box> boxes, std::span<const Cord> cords, std::span<const int>, std::span<CordRoute> routes)
{
    City (boxes, cords, routes);
}

void StreetRouter::preview (std::span<const Box> boxes, std::span<const Cord> cords, const PendingWire& pending, CordRoute& result) const
{
    const auto known = [&] (int box) { return box >= 0 && Index (box) < boxes.size(); };
    // The end that isn't on a port is a box of no height at the pointer
    std::vector<Box> all (boxes.begin(), boxes.end());
    std::vector<Cord> wires (cords.begin(), cords.end());
    const auto end = [&] (int box, int port, Point at, const char* name)
    {
        if (known (box))
            return std::pair { boxes[Index (box)].id, port };
        all.push_back ({ name, { at.x - 4.5f, at.y, 9, 0 } });
        return std::pair { std::string (name), 0 };
    };
    const auto from = end (pending.fromBox, pending.fromPort, pending.fromPos, "\x01" "from");
    const auto to = end (pending.toBox, pending.toPort, pending.toPos, "\x01" "to");
    wires.push_back ({ from.first, from.second, to.first, to.second });
    std::vector<CordRoute> routes (wires.size());
    City (all, wires, routes);
    result = std::move (routes.back());
}
} // namespace tubarig
