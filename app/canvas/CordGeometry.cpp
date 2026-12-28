// SPDX-License-Identifier: GPL-2.0-or-later
#include "CordGeometry.h"
#include <chrono>
#include <limits>

namespace tubarig
{
namespace
{
using Clock = std::chrono::steady_clock;

float distanceTo (CordPoint p, CordPoint a, CordPoint b)
{
    const float x = b.x - a.x, y = b.y - a.y, square = x * x + y * y;
    const float t = square > 0 ? std::clamp (((p.x - a.x) * x + (p.y - a.y) * y) / square, 0.f, 1.f) : 0;
    return std::hypot (p.x - a.x - t * x, p.y - a.y - t * y);
}
}

CordGeometry::Index CordGeometry::routeSegmentCount() const noexcept
{
    Index count = 0;
    if (routes.empty())
    {
        for (const auto& path : paths)
            count += path.length > 0;
    }
    else
        for (const auto& list : segments)
            count += list.size();
    return count;
}

CordGeometry::Index CordGeometry::crossingCount() const noexcept
{
    Index count = 0;
    for (const auto& path : paths)
        count += path.crossings.size();
    return count / 2;
}

void CordGeometry::clearRoutes()
{
    buckets.clear();
    segments.clear();
    routes.clear();
    elapsed = 0;
}

void CordGeometry::rebuildRouted (std::vector<Box> boxesIn, std::vector<Cord> cordsIn, float terminalGuard,
                                  CordRouteProvider& provider)
{
    const auto start = Clock::now();
    prepare (std::move (boxesIn), std::move (cordsIn), terminalGuard);
    clearRoutes();
    routes.resize (wires.size());
    segments.resize (wires.size());
    provider.rebuild (nodes, wires, routes);
    for (Index i = 0; i < wires.size(); ++i)
        indexRoute (i);
    for (auto& path : paths)
        sortCrossings (path);
    elapsed = std::chrono::duration<double, std::milli> (Clock::now() - start).count();
}

void CordGeometry::updateRouted (const std::vector<Box>& moved, CordRouteProvider* provider)
{
    const auto start = Clock::now();
    if (! provider || routes.size() != wires.size())
    {
        for (const auto& box : moved)
            if (const auto it = indices.find (box.id); it != indices.end())
                nodes[it->second] = box;
        return rebuild (std::move (nodes), std::move (wires), guard, provider);
    }

    std::vector<int> ids;
    std::vector<char> reclip (paths.size()), dirty (paths.size()), resort (paths.size());
    const auto collect = [&] (Cell cell)
    {
        if (auto it = buckets.find (keyFor (cell)); it != buckets.end())
            for (auto h : it->second)
                reclip[h.cord] = 1;
    };
    for (const auto& box : moved)
    {
        const auto it = indices.find (box.id);
        if (it == indices.end())
            continue;
        const Index i = it->second;
        ids.push_back (int (i));
        boxCells (nodes[i].bounds, [&] (Cell cell)
        {
            collect (cell);
            auto& bucket = grid.at (cell);
            bucket.boxes.erase (i);
            prune (cell, bucket);
        });
        nodes[i] = box;
        boxCells (box.bounds, [&] (Cell cell)
        {
            collect (cell);
            grid[cell].boxes.insert (i);
        });
    }
    provider->updateBoxes (nodes, wires, ids, routes);

    // A destination can reorder every sibling. Compare against the old index
    // before removing anything, so providers need no separate dirty-list API.
    for (Index i = 0; i < paths.size(); ++i)
    {
        const auto& pts = routes[i].points;
        const auto& old = segments[i];
        const auto sameEnd = [] (const Segment& s, RoutePoint p)
        {
            return s.b.x == p.position.x && s.b.y == p.position.y && s.end == p.distance;
        };
        dirty[i] = pts.size() != old.size() + 1
            || pts.front().position.x != paths[i].a.x || pts.front().position.y != paths[i].a.y
            || ! std::equal (old.begin(), old.end(), pts.begin() + 1, sameEnd);
    }
    for (auto it = buckets.begin(); it != buckets.end();)
    {
        std::erase_if (it->second, [&] (Handle h) { return dirty[h.cord]; });
        if (it->second.empty())
            it = buckets.erase (it);
        else
            ++it;
    }
    for (Index i = 0; i < paths.size(); ++i)
        if (dirty[i])
            paths[i].crossings.clear();
        else
            std::erase_if (paths[i].crossings, [&] (Crossing c) { return dirty[c.other]; });
    for (Index i = 0; i < paths.size(); ++i)
    {
        if (dirty[i])
        {
            indexRoute (i);
            resort[i] = 1;
            for (auto hit : paths[i].crossings)
                resort[hit.other] = 1;
        }
        else if (reclip[i])
            clipRoute (i);
    }
    for (Index i = 0; i < paths.size(); ++i)
        if (resort[i])
            sortCrossings (paths[i]);
    elapsed = std::chrono::duration<double, std::milli> (Clock::now() - start).count();
}

void CordGeometry::indexRoute (Index i)
{
    auto& path = paths[i];
    const auto& pts = routes[i].points;
    path.a = pts.empty() ? Vec2 {} : pts.front().position;
    path.b = pts.empty() ? Vec2 {} : pts.back().position;
    path.length = routes[i].length;
    auto& list = segments[i];
    list.clear();
    list.reserve (pts.size());
    for (Index k = 1; k < pts.size(); ++k)
    {
        const auto a = pts[k - 1], b = pts[k];
        const Handle current { i, list.size() };
        list.push_back ({ a.position, b.position, a.distance, b.distance });
        ++serial;
        segmentCells (a.position, b.position, [&] (Cell cell)
        {
            auto& bucket = buckets[keyFor (cell)];
            for (auto h : bucket)
            {
                if (h.cord == i)
                    continue;
                auto& other = segments[h.cord][h.segment];
                if (other.stamp == serial)
                    continue;
                other.stamp = serial;
                crossSegments (current, h);
            }
            bucket.push_back (current);
        });
    }
    clipRoute (i);
}

void CordGeometry::crossSegments (Handle first, Handle second)
{
    const auto& a = segments[first.cord][first.segment];
    const auto& b = segments[second.cord][second.segment];
    const double ax = double (a.b.x) - double (a.a.x), ay = double (a.b.y) - double (a.a.y);
    const double bx = double (b.b.x) - double (b.a.x), by = double (b.b.y) - double (b.a.y);
    const double det = ax * by - ay * bx;
    if (det == 0)
        return;
    const double dx = double (b.a.x) - double (a.a.x), dy = double (b.a.y) - double (a.a.y);
    const double t = (dx * by - dy * bx) / det, u = (dx * ay - dy * ax) / det;
    // Half-open segments count a crossing on a bend once. Shared vertices
    // (including the escape and the first spread vertex) are not crossings.
    if (t < 0 || t >= 1 || u < 0 || u >= 1 || (t == 0 && u == 0))
        return;
    auto& p = paths[first.cord];
    auto& q = paths[second.cord];
    const double s = double (a.start) + t * double (a.end - a.start);
    const double r = double (b.start) + u * double (b.end - b.start);
    if (std::min (s, double (p.length) - s) <= double (guard)
        || std::min (r, double (q.length) - r) <= double (guard))
        return;
    const float sine = float (std::min (1., std::abs (det) / (std::hypot (ax, ay) * std::hypot (bx, by))));
    p.crossings.push_back ({ second.cord, float (s / double (p.length)), sine, float (r / double (q.length)) });
    q.crossings.push_back ({ first.cord, float (r / double (q.length)), sine, float (s / double (p.length)) });
}

void CordGeometry::clipRoute (Index i)
{
    auto& path = paths[i];
    path.occlusions.clear();
    for (const auto& s : segments[i])
    {
        segmentCells (s.a, s.b, [&] (Cell cell)
        {
            const auto it = grid.find (cell);
            if (it == grid.end())
                return;
            for (auto j : it->second.boxes)
            {
                const auto& box = nodes[j];
                if (box.id == wires[i].from || box.id == wires[i].to)
                    continue;
                double enter = 0, exit = 1;
                if (clipSegment (s.a, s.b, box.bounds, enter, exit))
                {
                    const auto at = [&] (double t) { return std::lerp (s.start, s.end, float (t)) / path.length; };
                    path.occlusions.push_back ({ at (enter), at (exit) });
                }
            }
        });
    }
    merge (path.occlusions);
}

RouteSample CordGeometry::sampleAtDistance (int cord, float distance) const noexcept
{
    const Index i = Index (cord);
    if (i >= paths.size())
        return {};
    const auto& p = paths[i];
    if (p.length <= 0)
        return { p.a, {} };
    distance = std::clamp (distance, 0.f, p.length);
    Segment s { p.a, p.b, 0, p.length };
    if (! routes.empty())
    {
        const auto& list = segments[i];
        auto it = std::lower_bound (list.begin(), list.end(), distance,
                                    [] (const Segment& seg, float d) { return seg.end < d; });
        if (it == list.end())
            return {};
        s = *it;
    }
    const float t = (distance - s.start) / (s.end - s.start);
    const float x = s.b.x - s.a.x, y = s.b.y - s.a.y, len = std::hypot (x, y);
    return { { std::lerp (s.a.x, s.b.x, t), std::lerp (s.a.y, s.b.y, t) }, { x / len, y / len } };
}

template<class Fn>
void CordGeometry::visitSegments (Index i, Fn visit) const
{
    if (routes.empty())
    {
        if (paths[i].length > 0)
            visit (paths[i].a, paths[i].b);
    }
    else
        for (const auto& s : segments[i])
            visit (s.a, s.b);
}

int CordGeometry::nearestCord (Vec2 point, float radius, float band, int preferred, std::vector<int>* ties) const
{
    if (ties)
        ties->clear();
    if (radius < 0)
        return -1;
    std::vector<float> distances (paths.size(), std::numeric_limits<float>::infinity());
    float best = radius;
    const auto consider = [&] (Index i, Vec2 a, Vec2 b)
    {
        const float d = distanceTo (point, a, b);
        distances[i] = std::min (distances[i], d);
        best = std::min (best, d);
    };
    // Trim away pieces under unrelated boxes. A hidden continuation must
    // not win a near-edge hover over another, visible strand.
    const auto visible = [&] (Index i, const Segment& s)
    {
        const auto& path = paths[i];
        if (path.occlusions.empty())
            return consider (i, s.a, s.b);
        const auto at = [&] (float d)
        {
            const float t = (d - s.start) / (s.end - s.start);
            return Vec2 { std::lerp (s.a.x, s.b.x, t), std::lerp (s.a.y, s.b.y, t) };
        };
        float start = s.start;
        for (auto gap : path.occlusions)
        {
            const float enter = gap.enter * path.length;
            if (enter >= s.end)
                break;
            if (enter > start)
                consider (i, at (start), at (enter));
            start = std::max (start, gap.exit * path.length);
            if (start >= s.end)
                return;
        }
        consider (i, at (start), s.b);
    };
    boxCells ({ point.x - radius, point.y - radius, 2 * radius, 2 * radius }, [&] (Cell cell)
    {
        if (routes.empty())
        {
            if (auto it = grid.find (cell); it != grid.end())
                for (auto i : it->second.cords)
                    visible (i, { paths[i].a, paths[i].b, 0, paths[i].length });
        }
        else if (auto it = buckets.find (keyFor (cell)); it != buckets.end())
            for (auto h : it->second)
            {
                const auto& s = segments[h.cord][h.segment];
                visible (h.cord, s);
            }
    });
    const float limit = std::min (radius, best + std::max (0.f, band));
    int winner = -1;
    for (Index i : sorted)
        if (distances[i] <= limit)
        {
            winner = int (i);
            if (winner == preferred)
                break;
        }
    if (ties && winner >= 0)
    {
        const Index w = Index (winner);
        for (Index i : sorted)
            if (distances[i] <= limit
                && ((wires[i].from == wires[w].from && wires[i].fromPort == wires[w].fromPort)
                    || (wires[i].to == wires[w].to && wires[i].toPort == wires[w].toPort)
                    || (! routes.empty() && routes[w].bundle >= 0 && routes[i].bundle == routes[w].bundle)))
                ties->push_back (int (i));
        std::sort (ties->begin(), ties->end(), [&] (int a, int b)
        {
            const auto& p = paths[Index (a)];
            const auto& q = paths[Index (b)];
            return std::tie (p.b.x, p.rank) < std::tie (q.b.x, q.rank);
        });
    }
    return winner;
}

std::vector<int> CordGeometry::cordsTouching (Rect rect, const std::string& ignore) const
{
    const Vec2 center { rect.x + rect.width / 2, rect.y + rect.height / 2 };
    std::vector<std::pair<float, int>> hits;
    for (Index i = 0; i < paths.size(); ++i)
    {
        if (! ignore.empty() && (wires[i].from == ignore || wires[i].to == ignore))
            continue;
        bool touches = false;
        float nearest = std::numeric_limits<float>::infinity();
        visitSegments (i, [&] (Vec2 a, Vec2 b)
        {
            double enter = 0, exit = 1;
            touches = touches || clipSegment (a, b, rect, enter, exit, true);
            nearest = std::min (nearest, distanceTo (center, a, b));
        });
        if (touches)
            hits.emplace_back (nearest, int (i));
    }
    std::sort (hits.begin(), hits.end());
    std::vector<int> result;
    for (auto hit : hits)
        result.push_back (hit.second);
    return result;
}
} // namespace tubarig
