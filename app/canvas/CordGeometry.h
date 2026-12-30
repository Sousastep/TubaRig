// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <set>
#include <span>
#include <unordered_map>
#include <string>
#include <tuple>
#include <vector>

namespace tubarig
{
class CordRouteProvider;
struct CordPoint { float x, y; };
struct CordRect { float x, y, width, height; };
/** `tangent`: the unit direction of a curved route here ({} for a corner of a straight one); see
    RouteCurve.h. */
struct RoutePoint { CordPoint position; float distance = 0.0f; CordPoint tangent {}; };
struct CordRoute
{
    std::vector<RoutePoint> points;
    CordRect bounds {};
    float length = 0.0f;
    int bundle = -1, lane = 0, laneCount = 1;
    float branchDistance = -1.0f;
};
struct RouteSample { CordPoint position, tangent; };
struct PendingWire
{
    int fromBox = -1, fromPort = 0, toBox = -1, toPort = 0;
    CordPoint fromPos {}, toPos {};
    bool draggingFromOutput = true;
};

/** Canvas units throughout. Runs and crossing partners use the original Canvas
    cord indices. Only order() is sorted. Build on content change, never in paint. */
class CordGeometry
{
public:
    using Index = std::size_t;
    using Vec2 = CordPoint;
    using Rect = CordRect;
    struct Box
    {
        std::string id;
        Rect bounds;
        int numInputs = 1, numOutputs = 1;
        float portInset = 4.5f;  // from the left and right edges to the first and last port
    };
    enum class Style { audio, control, dotted, dashed, doubled, mod };
    struct Cord
    {
        std::string from;
        int fromPort;
        std::string to;
        int toPort;
        Style style = Style::audio;
        bool uncompensated = false, faded = false;
    };
    /** A crossing with cord `other`: at t along this cord (normalized) and otherT along the other
        (normalized by its length), so a renderer can follow the cord above through the crossing. */
    struct Crossing { Index other; float t, sinAngle, otherT = 0.0f; };
    struct Interval { float enter, exit; };
    struct Run
    {
        Vec2 a {}, b {};
        float length = 0;
        Index rank = 0;
        std::vector<Crossing> crossings;
        std::vector<Interval> occlusions;
    };

    const auto& runs() const noexcept { return paths; }
    const auto& order() const noexcept { return sorted; }
    const auto& cords() const noexcept { return wires; }
    const auto& boxIndices() const noexcept { return indices; }
    const auto& boxes() const noexcept { return nodes; }
    /** Bumped by every rebuild() (cords, ports or box sizes may have changed; updateBoxes only moves). */
    std::size_t rebuildCount() const noexcept { return rebuilds; }

    static float halfGap (float upper, float lower, float clearance, float sinAngle) noexcept
    {
        return std::min ((0.5f * (upper + lower) + clearance) / std::max (std::abs (sinAngle), 0.25f), 10.0f);
    }

    // Supply occlusions plus projected crossing gaps in normalized t. Reuse
    // scratch vectors across cords. Dash phase at each start is enter * length.
    static void visibleSegments (std::vector<Interval>& hidden, std::vector<Interval>& visible)
    {
        merge (hidden);
        visible.clear();
        float start = 0;
        for (auto gap : hidden)
        {
            if (start < gap.enter)
                visible.push_back ({ start, gap.enter });
            start = gap.exit;
        }
        if (start < 1)
            visible.push_back ({ start, 1 });
    }

    void rebuild (std::vector<Box> boxes, std::vector<Cord> cords, float terminalGuard = 4.0f,
                  CordRouteProvider* provider = nullptr)
    {
        if (provider)
            return rebuildRouted (std::move (boxes), std::move (cords), terminalGuard, *provider);
        if (! routes.empty())
            clearRoutes();
        prepare (std::move (boxes), std::move (cords), terminalGuard);
        for (Index i = 0; i < wires.size(); ++i)
            insertRun (i);
        for (auto& path : paths)
            sortCrossings (path);
    }

    // Straight geometry has no route storage. Times cover routed rebuilds and drags only.
    const CordRoute* route (int i) const noexcept
    {
        return Index (i) < routes.size() ? &routes[Index (i)] : nullptr;
    }
    Index routeSegmentCount() const noexcept;
    Index crossingCount() const noexcept;
    double lastRebuildMs() const noexcept { return elapsed; }
    RouteSample sampleAtDistance (int i, float distance) const noexcept;
    int nearestCord (Vec2 point, float maxDistanceCanvas, float tieBandCanvas,
                     int preferredCord = -1, std::vector<int>* tiedOut = nullptr) const;
    std::vector<int> cordsTouching (Rect rect, const std::string& ignoreBox = {}) const;

private:
    void prepare (std::vector<Box> boxes, std::vector<Cord> cords, float terminalGuard)
    {
        ++rebuilds;
        nodes = std::move (boxes);
        wires = std::move (cords);
        guard = std::max (0.0f, terminalGuard);
        grid.clear();
        indices.clear();
        incident.clear();
        paths.clear();
        paths.resize (wires.size());
        sorted.resize (wires.size());
        std::iota (sorted.begin(), sorted.end(), Index {});
        const auto key = [this] (Index i)
        {
            const auto& c = wires[i];
            const int layer = c.style == Style::audio ? 0 : c.style == Style::mod ? 2 : 1;
            return std::tuple<int, const std::string&, int, const std::string&, int, Style, Index>
                { layer, c.from, c.fromPort, c.to, c.toPort, c.style, i };
        };
        std::sort (sorted.begin(), sorted.end(), [&] (Index a, Index b) { return key (a) < key (b); });
        for (Index i = 0; i < nodes.size(); ++i)
        {
            indices.emplace (nodes[i].id, i);
            boxCells (nodes[i].bounds, [&] (Cell cell) { grid[cell].boxes.insert (i); });
        }
        for (Index i = 0; i < wires.size(); ++i)
        {
            paths[sorted[i]].rank = i;
            incident[wires[i].from].insert (i);
            incident[wires[i].to].insert (i);
        }
    }

public:
    // Pass only moved boxes, including their current port counts. Topology
    // changes need rebuild(). Remove all old segments before adding any new ones.
    void updateBoxes (const std::vector<Box>& moved, CordRouteProvider* provider = nullptr)
    {
        if (provider || ! routes.empty())
            return updateRouted (moved, provider);
        std::set<Index> changed, reclip, resort;
        for (const auto& box : moved)
        {
            const auto it = indices.find (box.id);
            if (it == indices.end())
                continue;
            const auto i = it->second;
            const auto collect = [&] (const Bucket& bucket)
            {
                reclip.insert (bucket.cords.begin(), bucket.cords.end());
            };
            boxCells (nodes[i].bounds, [&] (Cell cell)
            {
                auto& bucket = grid.at (cell);
                collect (bucket);
                bucket.boxes.erase (i);
                prune (cell, bucket);
            });
            nodes[i] = box;
            boxCells (box.bounds, [&] (Cell cell)
            {
                auto& bucket = grid[cell];
                collect (bucket);
                bucket.boxes.insert (i);
            });
            if (const auto found = incident.find (box.id); found != incident.end())
                changed.insert (found->second.begin(), found->second.end());
        }
        for (auto i : changed)
        {
            auto& path = paths[i];
            runCells (path, [&] (Cell cell)
            {
                auto& bucket = grid.at (cell);
                bucket.cords.erase (i);
                prune (cell, bucket);
            });
            for (auto hit : path.crossings)
                std::erase_if (paths[hit.other].crossings, [i] (Crossing c) { return c.other == i; });
            path.crossings.clear();
            reclip.erase (i);
        }
        for (auto i : changed)
        {
            insertRun (i);
            resort.insert (i);
            for (auto hit : paths[i].crossings)
                resort.insert (hit.other);
        }
        for (auto i : resort)
            sortCrossings (paths[i]);
        for (auto i : reclip)
            clipRun (i);
    }

private:
    using Cell = std::pair<int, int>;
    struct Bucket { std::set<Index> boxes, cords; };
    std::map<Cell, Bucket> grid;
    std::map<std::string, Index> indices;
    std::map<std::string, std::set<Index>> incident;
    std::vector<Box> nodes;
    std::vector<Cord> wires;
    std::vector<Run> paths;
    std::vector<Index> sorted;
    float guard = 4;
    std::size_t rebuilds = 0;

    struct Handle { Index cord, segment; };
    struct Segment
    {
        Vec2 a, b;
        float start, end;
        Index stamp = 0;
    };
    std::vector<CordRoute> routes;
    std::vector<std::vector<Segment>> segments;
    std::unordered_map<int, std::vector<Handle>> buckets;
    Index serial = 0;
    double elapsed = 0;
    static int keyFor (Cell c) { return c.first * (2 * edge + 1) + c.second; }
    void clearRoutes();
    void rebuildRouted (std::vector<Box>, std::vector<Cord>, float, CordRouteProvider&);
    void updateRouted (const std::vector<Box>&, CordRouteProvider*);
    void indexRoute (Index);
    void crossSegments (Handle, Handle);
    void clipRoute (Index);
    template<class Fn> void visitSegments (Index, Fn) const;

    void prune (Cell cell, const Bucket& bucket)
    {
        if (bucket.boxes.empty() && bucket.cords.empty())
            grid.erase (cell);
    }

    static void merge (std::vector<Interval>& gaps)
    {
        std::sort (gaps.begin(), gaps.end(), [] (Interval a, Interval b) { return a.enter < b.enter; });
        Index n = 0;
        for (auto gap : gaps)
        {
            gap.enter = std::max (0.0f, gap.enter);
            gap.exit = std::min (1.0f, gap.exit);
            if (gap.exit <= gap.enter)
                continue;
            if (n && gap.enter <= gaps[n - 1].exit)
                gaps[n - 1].exit = std::max (gaps[n - 1].exit, gap.exit);
            else
                gaps[n++] = gap;
        }
        gaps.resize (n);
    }

    static void sortCrossings (Run& path)
    {
        std::sort (path.crossings.begin(), path.crossings.end(), [] (Crossing a, Crossing b)
        {
            return std::tie (a.t, a.other) < std::tie (b.t, b.other);
        });
    }

    static constexpr double cellSize = 64;
    // Outlying coordinates share the edge buckets to bound traversal.
    static constexpr int edge = 4096;
    static int cellOf (double value)
    {
        return static_cast<int> (std::clamp (std::floor (value / cellSize), -double (edge), double (edge)));
    }

    template<class Fn>
    static void boxCells (Rect r, Fn visit)
    {
        for (int x = cellOf (double (r.x)); x <= cellOf (double (r.x + r.width)); ++x)
            for (int y = cellOf (double (r.y)); y <= cellOf (double (r.y + r.height)); ++y)
                visit (Cell { x, y });
    }

    // Clip to each column before walking its rows, so long diagonals take
    // linear space. Include both sides of a boundary at an exact corner.
    template<class Fn>
    static void runCells (const Run& path, Fn visit)
    {
        if (path.length != 0)
            segmentCells (path.a, path.b, visit);
    }

    template<class Fn>
    static void segmentCells (Vec2 a, Vec2 b, Fn visit)
    {
        if (a.x > b.x)
            std::swap (a, b);
        const int first = cellOf (double (a.x)), last = cellOf (double (b.x));
        const double dx = double (b.x) - double (a.x);
        double y = double (a.y);
        for (int x = first; x <= last; ++x)
        {
            const double end = x == last ? double (b.y)
                : double (a.y) + (double (b.y) - double (a.y)) * (((x + 1) * cellSize - double (a.x)) / dx);
            for (int row = cellOf (std::min (y, end)); row <= cellOf (std::max (y, end)); ++row)
                visit (Cell { x, row });
            y = end;
        }
    }

public:
    static Vec2 port (const Box& box, int index, bool input)
    {
        const auto r = box.bounds;
        const int count = input ? box.numInputs : box.numOutputs;
        const float span = count <= 1 ? 0.0f : (r.width - 2.0f * box.portInset) * float (index) / float (count - 1);
        return { r.x + box.portInset + span, input ? r.y : r.y + r.height };
    }

private:
    void insertRun (Index i)
    {
        const auto& wire = wires[i];
        const auto from = indices.find (wire.from), to = indices.find (wire.to);
        if (from == indices.end() || to == indices.end())
            return;
        auto& path = paths[i];
        path.a = port (nodes[from->second], wire.fromPort, false);
        path.b = port (nodes[to->second], wire.toPort, true);
        path.length = std::hypot (path.b.x - path.a.x, path.b.y - path.a.y);
        std::set<Index> candidates;
        runCells (path, [&] (Cell cell)
        {
            auto& bucket = grid[cell];
            candidates.insert (bucket.cords.begin(), bucket.cords.end());
            bucket.cords.insert (i);
        });
        for (auto j : candidates)
            intersect (i, j);
        clipRun (i);
    }

    void intersect (Index i, Index j)
    {
        auto& a = paths[i];
        auto& b = paths[j];
        const double ax = double (a.b.x) - double (a.a.x), ay = double (a.b.y) - double (a.a.y);
        const double bx = double (b.b.x) - double (b.a.x), by = double (b.b.y) - double (b.a.y);
        const double dx = double (b.a.x) - double (a.a.x), dy = double (b.a.y) - double (a.a.y);
        const double det = ax * by - ay * bx;
        if (det == 0)
            return;
        const double t = (dx * by - dy * bx) / det, u = (dx * ay - dy * ax) / det;
        if (std::min (t, 1 - t) * double (a.length) <= double (guard)
            || std::min (u, 1 - u) * double (b.length) <= double (guard))
            return;
        const auto sine = float (std::min (1.0, std::abs (det) / (double (a.length) * double (b.length))));
        a.crossings.push_back ({ j, float (t), sine, float (u) });
        b.crossings.push_back ({ i, float (u), sine, float (t) });
    }

    static bool clipSegment (Vec2 a, Vec2 b, Rect r, double& enter, double& exit, bool inclusive = false)
    {
        // Liang-Barsky: clip p*t <= q against each half-plane.
        const auto clip = [&] (double p, double q)
        {
            if (p == 0)
                return q >= 0;
            if (p < 0)
                enter = std::max (enter, q / p);
            else
                exit = std::min (exit, q / p);
            return inclusive ? enter <= exit : enter < exit;
        };
        const double x = double (a.x), y = double (a.y);
        const double dx = double (b.x) - x, dy = double (b.y) - y;
        return clip (-dx, x - double (r.x)) && clip (dx, double (r.x + r.width) - x)
            && clip (-dy, y - double (r.y)) && clip (dy, double (r.y + r.height) - y);
    }

    void clipRun (Index i)
    {
        auto& path = paths[i];
        path.occlusions.clear();
        std::set<Index> candidates;
        runCells (path, [&] (Cell cell)
        {
            const auto& boxes = grid.at (cell).boxes;
            candidates.insert (boxes.begin(), boxes.end());
        });
        for (auto j : candidates)
        {
            const auto& box = nodes[j];
            if (box.id == wires[i].from || box.id == wires[i].to)
                continue;
            double enter = 0, exit = 1;
            if (clipSegment (path.a, path.b, box.bounds, enter, exit))
                path.occlusions.push_back ({ float (enter), float (exit) });
        }
        merge (path.occlusions);
    }
};

class CordRouteProvider
{
public:
    virtual ~CordRouteProvider() = default;
    virtual void rebuild (std::span<const CordGeometry::Box>, std::span<const CordGeometry::Cord>,
                          std::span<CordRoute>) = 0;
    virtual void updateBoxes (std::span<const CordGeometry::Box>, std::span<const CordGeometry::Cord>,
                              std::span<const int> movedBoxes, std::span<CordRoute>) = 0;
    virtual void preview (std::span<const CordGeometry::Box>, std::span<const CordGeometry::Cord>,
                          const PendingWire&, CordRoute&) const = 0;
};
} // namespace tubarig
