// SPDX-License-Identifier: GPL-2.0-or-later
// The headless target globs tests/*.cpp only. Compile the same pure sources as the app.
#include "app/canvas/CordGeometry.cpp"
#include "app/canvas/LoomRouter.cpp"
#include "engine/graph/LayoutModels.h"
#include <gtest/gtest.h>

namespace tubarig
{
namespace
{
using G = CordGeometry;
G::Box terminal (const char* id, float x, float y) { return { id, { x - 4.5f, y, 9, 0 } }; }

void checkPoint (G::Vec2 p, G::Vec2 expected)
{
    EXPECT_FLOAT_EQ (p.x, expected.x);
    EXPECT_FLOAT_EQ (p.y, expected.y);
}

void checkRoutes (const G& g)
{
    std::size_t total = 0;
    for (std::size_t i = 0; i < g.cords().size(); ++i)
    {
        SCOPED_TRACE (i);
        const auto& wire = g.cords()[i];
        const auto& a = g.boxes()[g.boxIndices().at (wire.from)];
        const auto& b = g.boxes()[g.boxIndices().at (wire.to)];
        const auto* route = g.route (int (i));
        ASSERT_NE (route, nullptr);
        const auto& pts = route->points;
        ASSERT_GE (pts.size(), 2u);
        EXPECT_LE (pts.size(), 40u);
        total += pts.size() - 1;
        checkPoint (pts.front().position, { layout::portX (a.bounds.x, a.bounds.width, wire.fromPort, a.numOutputs),
                                           a.bounds.y + a.bounds.height });
        checkPoint (pts.back().position, { layout::portX (b.bounds.x, b.bounds.width, wire.toPort, b.numInputs), b.bounds.y });
        EXPECT_EQ (pts.front().distance, 0);
        EXPECT_EQ (pts.back().distance, route->length);
        EXPECT_EQ (g.runs()[i].length, route->length);
        for (std::size_t k = 1; k < pts.size(); ++k)
        {
            const auto p = pts[k - 1], q = pts[k];
            ASSERT_GT (q.distance, p.distance);
            const float dx = q.position.x - p.position.x, dy = q.position.y - p.position.y;
            const float length = std::hypot (dx, dy);
            EXPECT_TRUE (std::isfinite (length));
            ASSERT_GT (length, 0);
            EXPECT_FLOAT_EQ (q.distance, p.distance + length);
            const auto sample = g.sampleAtDistance (int (i), (p.distance + q.distance) / 2);
            EXPECT_NEAR (sample.position.x, (p.position.x + q.position.x) / 2, 0.0002f);
            EXPECT_NEAR (sample.position.y, (p.position.y + q.position.y) / 2, 0.0002f);
            checkPoint (sample.tangent, { dx / length, dy / length });
            EXPECT_NEAR (std::hypot (sample.tangent.x, sample.tangent.y), 1.f, 1.e-6f);
        }
        const auto end = g.sampleAtDistance (int (i), route->length + 1);
        checkPoint (end.position, pts.back().position);
        if (route->bundle >= 0)
        {
            checkPoint (end.tangent, { 0, 1 });
            // After departure, independent branches can cross on their way to different rows.
            for (const auto& hit : g.runs()[i].crossings)
                if (hit.t * route->length < route->branchDistance)
                    EXPECT_NE (g.route (int (hit.other))->bundle, route->bundle);
        }
    }
    EXPECT_EQ (g.routeSegmentCount(), total);
}

void compareRebuild (const G& g)
{
    LoomRouter fresh;
    G reference;
    reference.rebuild (g.boxes(), g.cords(), 4, &fresh);
    ASSERT_EQ (reference.crossingCount(), g.crossingCount());
    for (std::size_t i = 0; i < g.runs().size(); ++i)
    {
        const auto& a = g.runs()[i];
        const auto& b = reference.runs()[i];
        const auto& route = *g.route (int (i));
        const auto& expected = *reference.route (int (i));
        ASSERT_EQ (route.points.size(), expected.points.size());
        EXPECT_EQ (route.bundle, expected.bundle);
        EXPECT_EQ (route.lane, expected.lane);
        EXPECT_EQ (route.branchDistance, expected.branchDistance);
        for (std::size_t j = 0; j < route.points.size(); ++j)
            checkPoint (route.points[j].position, expected.points[j].position);
        ASSERT_EQ (a.crossings.size(), b.crossings.size());
        for (std::size_t j = 0; j < a.crossings.size(); ++j)
        {
            EXPECT_EQ (a.crossings[j].other, b.crossings[j].other);
            EXPECT_FLOAT_EQ (a.crossings[j].t, b.crossings[j].t);
            EXPECT_FLOAT_EQ (a.crossings[j].sinAngle, b.crossings[j].sinAngle);
        }
        ASSERT_EQ (a.occlusions.size(), b.occlusions.size());
        for (std::size_t j = 0; j < a.occlusions.size(); ++j)
        {
            EXPECT_FLOAT_EQ (a.occlusions[j].enter, b.occlusions[j].enter);
            EXPECT_FLOAT_EQ (a.occlusions[j].exit, b.occlusions[j].exit);
        }
    }
}

class LoomRouterTest : public testing::Test
{
protected:
    LoomRouter router;
    G g;

    void SetUp() override
    {
        const auto dir = yup::File (TUBARIG_FIXTURES_DIR).getChildFile ("biomes");
        BindingModel bindings;
        RigModel rig;
        ASSERT_TRUE (RigModel::fromJsonString (dir.getChildFile ("dense_rig.tubarig.json").loadFileAsString(), rig).wasOk());
        ASSERT_TRUE (BindingModel::fromJsonString (dir.getChildFile ("dense_bindings.tubabind.json").loadFileAsString(), bindings).wasOk());
        const auto graph = layout::bindingGraph (bindings, &rig);
        ASSERT_EQ (graph.nodes.size(), 64u);
        ASSERT_EQ (graph.edges.size(), 69u);
        std::vector<G::Box> boxes;
        std::vector<G::Cord> cords;
        for (const auto& n : graph.nodes)
            boxes.push_back ({ n.id, { n.x, n.y, n.w, layout::boxHeight }, n.numInputs, n.numOutputs });
        for (const auto& e : graph.edges)
            cords.push_back ({ boxes[std::size_t (e.from)].id, e.fromPort, boxes[std::size_t (e.to)].id, e.toPort, G::Style::control });
        g.rebuild (std::move (boxes), std::move (cords), 4, &router);
    }
};

TEST_F (LoomRouterTest, DenseFan)
{
    checkRoutes (g);
    std::map<int, std::map<int, int>> lanes;
    std::set<int> bundles;
    std::vector<int> ties;
    for (std::size_t i = 0; i < g.cords().size(); ++i)
    {
        const auto& c = g.cords()[i];
        if (c.from != "right fan")
            continue;
        SCOPED_TRACE (c.to);
        const int index = int (i);
        const auto& r = *g.route (index);
        ASSERT_GE (r.bundle, 0);
        bundles.insert (r.bundle);
        ASSERT_TRUE (lanes[c.fromPort].emplace (r.lane, index).second);
        const auto& path = g.runs()[i];
        const auto branch = g.sampleAtDistance (index, r.branchDistance);
        checkPoint (branch.tangent, { 0, 1 });
        const auto lane = g.sampleAtDistance (index, r.branchDistance - 6);
        checkPoint (lane.position, { branch.position.x, branch.position.y - 6 });
        for (auto gap : path.occlusions)
            EXPECT_FALSE (gap.enter * r.length < r.branchDistance - 6 && gap.exit * r.length > r.branchDistance - 6);
        for (float zoom : { 0.55f, 1.f, 1.8f })
        {
            EXPECT_EQ (g.nearestCord (lane.position, 5 / zoom, 0.35f / zoom, -1, &ties), index);
            EXPECT_EQ (ties, (std::vector<int> { index }));
            const G::Vec2 socket { path.a.x, path.a.y + 4 };
            EXPECT_EQ (g.nearestCord (socket, 5 / zoom, 0.35f / zoom, index, &ties), index);
            ASSERT_EQ (int (ties.size()), r.laneCount);
            for (int sibling : ties)
                EXPECT_EQ (g.route (sibling)->bundle, r.bundle);
            EXPECT_TRUE (std::is_sorted (ties.begin(), ties.end(), [&] (int a, int b)
            {
                const auto& p = g.runs()[std::size_t (a)];
                const auto& q = g.runs()[std::size_t (b)];
                return std::tie (p.b.x, p.rank) < std::tie (q.b.x, q.rank);
            }));
        }
    }
    EXPECT_EQ (bundles.size(), 4u);
    ASSERT_EQ (lanes.size(), 4u);
    float previous = 0, first = 0, mean = 0;
    for (int port = 2; port <= 5; ++port)
    {
        const auto& group = lanes.at (port);
        ASSERT_EQ (group.size(), port == 2 || port == 5 ? 5u : 6u);
        mean += g.runs()[std::size_t (group.at (0))].a.x / 4;
        for (const auto& [number, index] : group)
        {
            const auto* r = g.route (index);
            EXPECT_EQ (int (group.size()), r->laneCount);
            const float x = g.sampleAtDistance (index, r->branchDistance).position.x;
            if (port == 2 && number == 0)
                first = x;
            else
                EXPECT_FLOAT_EQ (x - previous, number == 0 ? 10.f : 6.f);
            previous = x;
        }
    }
    EXPECT_FLOAT_EQ ((first + previous) / 2, mean);
    EXPECT_GT (g.crossingCount(), 0u);
}

TEST_F (LoomRouterTest, DragAndReorder)
{
    for (auto id : { "right fan", "delay2 feedback" })
    {
        auto box = g.boxes()[g.boxIndices().at (id)];
        box.bounds.x -= 180;
        g.updateBoxes ({ box }, &router);
        compareRebuild (g);
        checkRoutes (g);
        std::vector<double> times;
        for (int i = 0; i < 51; ++i)
        {
            box.bounds.x += 1;
            g.updateBoxes ({ box }, &router);
            times.push_back (g.lastRebuildMs());
        }
        std::sort (times.begin(), times.end());
        std::cout << id << " drag median " << times[25] << " ms, p95 " << times[48] << " ms\n";
        EXPECT_LT (times[25], 2.0);
        EXPECT_LT (times[48], 5.0);
        compareRebuild (g);
    }
    EXPECT_EQ (g.rebuildCount(), 1u);
}

TEST (LoomRouter, StraightExceptionsAndPreview)
{
    G g;
    LoomRouter router;
    g.rebuild ({ terminal ("source", 0, 0), terminal ("up", 40, -80), terminal ("short", 50, 47),
                 terminal ("a", 80, 48), terminal ("b", 80, 48), terminal ("lone", -90, 120) },
               { { "source", 0, "up", 0 }, { "source", 0, "short", 0 }, { "source", 0, "b", 0 },
                 { "lone", 0, "up", 0 }, { "up", 0, "lone", 0 } }, 4, &router);
    for (int i = 0; i < 5; ++i)
    {
        const bool up = i == 0 || i == 3;  // these wrap around
        EXPECT_EQ (g.route (i)->bundle, -1);
        EXPECT_EQ (g.route (i)->points.size() > 2u, up);
    }
    CordRoute preview;
    PendingWire pending { 0, 0, 3, 0 };
    router.preview (g.boxes(), g.cords(), pending, preview);
    EXPECT_EQ (preview.laneCount, 2);
    EXPECT_EQ (preview.lane, 0);
    auto wires = g.cords();
    wires.push_back ({ "source", 0, "a", 0 });
    g.rebuild (g.boxes(), wires, 4, &router);
    checkRoutes (g);
    const auto* committed = g.route (5);
    ASSERT_EQ (preview.points.size(), committed->points.size());
    for (std::size_t k = 0; k < preview.points.size(); ++k)
        checkPoint (preview.points[k].position, committed->points[k].position);
    pending.toBox = -1;
    pending.toPos = { -20, 100 };
    router.preview (g.boxes(), g.cords(), pending, preview);
    EXPECT_EQ (preview.laneCount, 3);
    checkPoint (preview.points.back().position, pending.toPos);
    pending = { -1, 0, 3, 0, { 20, 12 }, {}, false };
    router.preview (g.boxes(), g.cords(), pending, preview);
    checkPoint (preview.points.front().position, pending.fromPos);
    checkPoint (preview.points.back().position, { 80, 48 });
    g.updateBoxes ({ terminal ("a", 50, 46) }, &router);
    EXPECT_EQ (g.route (2)->bundle, -1);
    compareRebuild (g);
}

// Out of the outlet downwards, into the inlet from above, and through neither of its own boxes.
void checkWrap (const G& g, int i)
{
    SCOPED_TRACE (i);
    const auto& r = *g.route (i);
    const auto& wire = g.cords()[std::size_t (i)];
    const auto from = g.boxes()[g.boxIndices().at (wire.from)].bounds, to = g.boxes()[g.boxIndices().at (wire.to)].bounds;
    EXPECT_EQ (r.bundle, -1);
    ASSERT_GT (r.points.size(), 4u);
    const auto& pts = r.points;
    EXPECT_FLOAT_EQ (pts[1].position.x, pts[0].position.x);
    EXPECT_GT (pts[1].position.y, pts[0].position.y);
    EXPECT_FLOAT_EQ (pts[pts.size() - 2].position.x, pts.back().position.x);
    EXPECT_LT (pts[pts.size() - 2].position.y, pts.back().position.y);
    for (float d = 1; d < r.length - 1; ++d)
    {
        const auto p = g.sampleAtDistance (i, d).position;
        for (const auto& b : { from, to })
            EXPECT_FALSE (p.x > b.x && p.x < b.x + b.width && p.y > b.y && p.y < b.y + b.height) << p.x << ", " << p.y;
    }
}

// How far two routes run on top of each other, apart from the first `skip` units at either end.
float shared (const G& g, int i, int j, float skip)
{
    float total = 0;
    const auto &a = *g.route (i), &b = *g.route (j);
    for (float d = skip; d < a.length - skip; ++d)
    {
        const auto p = g.sampleAtDistance (i, d);
        for (float e = skip; e < b.length - skip; ++e)
        {
            const auto q = g.sampleAtDistance (j, e);
            if (std::hypot (p.position.x - q.position.x, p.position.y - q.position.y) < 1
                && std::abs (p.tangent.x * q.tangent.x + p.tangent.y * q.tangent.y) > 0.98f)
            {
                ++total;
                break;
            }
        }
    }
    return total;
}

TEST (LoomRouter, UpwardCordsWrapAround)
{
    LoomRouter router;
    G g;
    // As in the report: an outlet at the lower left, an inlet at the upper right, the boxes nearly over each other
    const G::Box low { "low", { 20, 160, 58, 30 }, 2, 1 }, high { "high", { 76, 20, 42, 30 }, 2, 1 };
    g.rebuild ({ low, high }, { { "low", 0, "high", 0 } }, 4, &router);
    checkRoutes (g);
    checkWrap (g, 0);

    // Beside each other, on the same row: still down, up between them and over
    const G::Box right { "right", { 200, 160, 58, 30 }, 2, 1 };
    g.rebuild ({ low, right }, { { "low", 0, "right", 0 } }, 4, &router);
    checkWrap (g, 0);
    EXPECT_LT (g.route (0)->bounds.x + g.route (0)->bounds.width, 206);  // no further than the inlet
    EXPECT_GE (g.route (0)->bounds.x, 24);

    // Straight above, and a box into itself
    g.rebuild ({ low, { "above", { 20, 20, 58, 30 }, 1, 1 } }, { { "low", 0, "above", 0 }, { "low", 0, "low", 1 } }, 4, &router);
    checkRoutes (g);
    checkWrap (g, 0);
    checkWrap (g, 1);

    // Level, or a little above (tall boxes packed closely overlap): straight, as before
    for (const float y : { 190.0f, 180.0f })
    {
        g.rebuild ({ low, { "level", { 200, y, 58, 30 }, 1, 1 } }, { { "low", 0, "level", 0 } }, 4, &router);
        EXPECT_EQ (g.route (0)->points.size(), 2u);
    }
}

TEST (LoomRouter, WrapsGoRoundOtherBoxes)
{
    LoomRouter router;
    G g;
    const G::Box low { "low", { 0, 200, 60, 30 }, 1, 1 }, high { "high", { 0, 0, 60, 30 }, 1, 1 };
    G::Box wall { "wall", { -40, 90, 38, 30 } };
    g.rebuild ({ low, high, wall }, { { "low", 0, "high", 0 } }, 4, &router);
    checkWrap (g, 0);
    EXPECT_TRUE (g.runs()[0].occlusions.empty());
    EXPECT_GT (g.route (0)->bounds.x + g.route (0)->bounds.width, 60) << "round the right: the wall is on the left";
    // Walls on both sides: outside one of them
    wall.bounds = { -60, 90, 180, 30 };
    g.updateBoxes ({ wall }, &router);
    compareRebuild (g);
    checkWrap (g, 0);
    EXPECT_TRUE (g.runs()[0].occlusions.empty());
    wall.bounds = { 400, 90, 180, 30 };
    g.updateBoxes ({ wall }, &router);
    compareRebuild (g);
    EXPECT_LT (g.route (0)->bounds.x, 0);
}

TEST (LoomRouter, WrapsKeepApartAndPreviewsMatch)
{
    LoomRouter router;
    G g;
    const std::vector<G::Box> boxes { { "low", { 0, 200, 100, 30 }, 1, 3 }, { "a", { 0, 0, 60, 30 }, 2, 1 }, { "b", { 90, 0, 60, 30 }, 2, 1 },
                                      { "side", { 160, 200, 60, 30 }, 1, 1 }, { "below", { 0, 320, 60, 30 }, 1, 1 } };
    const std::vector<G::Cord> wires { { "low", 0, "a", 0 }, { "low", 1, "a", 1 }, { "low", 2, "b", 0 }, { "side", 0, "b", 1 },
                                       { "low", 0, "b", 1 }, { "low", 0, "below", 0 }, { "side", 0, "a", 1 } };
    g.rebuild (boxes, wires, 4, &router);
    checkRoutes (g);
    const std::vector<int> up { 0, 1, 2, 3, 4, 6 };
    for (int i : up)
    {
        checkWrap (g, i);
        for (int j : up)
            if (i < j)
                EXPECT_LT (shared (g, i, j, 26), 3) << i << " and " << j;
    }

    // While dragging: the path the cord then gets, from either end
    auto fewer = wires;
    fewer.pop_back();
    g.rebuild (boxes, fewer, 4, &router);
    CordRoute preview;
    router.preview (g.boxes(), g.cords(), { 3, 0, 1, 1 }, preview);
    g.rebuild (boxes, wires, 4, &router);
    ASSERT_EQ (preview.points.size(), g.route (6)->points.size());
    for (std::size_t k = 0; k < preview.points.size(); ++k)
        checkPoint (preview.points[k].position, g.route (6)->points[k].position);
    for (const auto& pending : { PendingWire { 3, 0, -1, 0, {}, { 40, 60 }, true }, PendingWire { -1, 0, 1, 0, { 240, 400 }, {}, false } })
    {
        router.preview (g.boxes(), g.cords(), pending, preview);
        EXPECT_GT (preview.points.size(), 4u);
        if (pending.toBox < 0)
            checkPoint (preview.points.back().position, pending.toPos);
        else
            checkPoint (preview.points.front().position, pending.fromPos);
    }

    // Moving boxes one at a time gives what a rebuild gives
    for (const float dx : { 37.0f, -120.0f, 400.0f })
        for (const char* id : { "low", "a", "side" })
        {
            auto box = g.boxes()[g.boxIndices().at (id)];
            box.bounds.x += dx;
            g.updateBoxes ({ box }, &router);
            compareRebuild (g);
            checkRoutes (g);
        }
}

TEST (LoomRouter, StraightAndRoutedQueries)
{
    G g;
    LoomRouter router;
    for (bool routed : { true, false })
    {
        g.rebuild ({ terminal ("a", 0, 0), terminal ("b", 100, 0), terminal ("c", 50, -80),
                     terminal ("d", 50, 80), terminal ("e", 2, -20), terminal ("f", 2, 20) },
                   { { "a", 0, "b", 0 }, { "c", 0, "d", 0 }, { "e", 0, "f", 0 }, { "missing", 0, "b", 0 } },
                   4, routed ? &router : nullptr);
        EXPECT_EQ (g.route (0) != nullptr, routed);
        EXPECT_EQ (g.routeSegmentCount(), 3u);
        ASSERT_EQ (g.crossingCount(), 1u);
        EXPECT_FLOAT_EQ (g.runs()[0].crossings.front().t, 0.5f);
        std::vector<int> ties;
        EXPECT_EQ (g.nearestCord ({ 50, 0 }, 5, 0.35f, -1, &ties), 1);
        EXPECT_EQ (ties, (std::vector<int> { 1 }));
        EXPECT_EQ (g.nearestCord ({ 50, 0.3f }, 5, 0.35f, 0), 0);
        EXPECT_EQ (g.nearestCord ({ 50, 0.4f }, 5, 0.35f, 0), 1);
        EXPECT_EQ (g.nearestCord ({ 101, 0 }, 0.5f, 1, 0, &ties), -1);
        EXPECT_TRUE (ties.empty());
        EXPECT_EQ (g.cordsTouching ({ 45, -3, 10, 10 }), (std::vector<int> { 1, 0 }));
        EXPECT_EQ (g.cordsTouching ({ 45, -3, 10, 10 }, "c"), (std::vector<int> { 0 }));
        checkPoint (g.sampleAtDistance (0, 17).position, { 17, 0 });
        EXPECT_EQ (g.route (-1), nullptr);
    }
}

// The strands of one outlet leave in order of direction, so they don't cross on the way.
TEST (LoomRouter, HigherInletsTakeTheOuterLanes)
{
    LoomRouter router;
    G g;
    for (const float side : { -1.f, 1.f })
    {
        SCOPED_TRACE (side);
        const auto lanes = [&] (std::vector<G::Vec2> inlets)
        {
            std::vector<G::Box> boxes { terminal ("src", 0, 0) };
            std::vector<G::Cord> wires;
            for (const auto p : inlets)
            {
                const auto id = std::to_string (wires.size());
                boxes.push_back (terminal (id.c_str(), side * p.x, p.y));
                wires.push_back ({ "src", 0, id, 0 });
            }
            g.rebuild (boxes, wires, 4, &router);
            checkRoutes (g);
            EXPECT_EQ (g.crossingCount(), 0u);
            std::vector<int> outward;  // 0 is the outermost
            for (int i = 0; i < int (wires.size()); ++i)
                outward.push_back (side < 0 ? g.route (i)->lane : g.route (i)->laneCount - 1 - g.route (i)->lane);
            return outward;
        };
        // As in the report: a high box to the side, and a lower one a little farther out
        EXPECT_EQ (lanes ({ { 180, 140 }, { 200, 500 }, { 0, 400 } }), (std::vector<int> { 0, 1, 2 }));
        // One above the other: the higher outside
        EXPECT_EQ (lanes ({ { 200, 400 }, { 200, 200 }, { 200, 300 } }), (std::vector<int> { 2, 0, 1 }));
        // A row, level or nearly: the farther outside, or it would have to cross the nearer
        EXPECT_EQ (lanes ({ { 100, 200 }, { 200, 200 }, { 300, 200 } }), (std::vector<int> { 2, 1, 0 }));
        EXPECT_EQ (lanes ({ { 100, 200 }, { 300, 210 } }), (std::vector<int> { 1, 0 }));
        // Nearly in line: the farther leaves early enough to pass over the nearer
        lanes ({ { 31, 101 }, { 276, 276 } });
        lanes ({ { 154, 359 }, { 301, 533 } });
    }
}

class BundleStyles : public testing::TestWithParam<LoomRouter::Style> {};
std::string styleName (const testing::TestParamInfo<LoomRouter::Style>& info)
{
    constexpr const char* names[] { "Loom", "Vines", "Mycelium", "River" };
    return names[info.index];
}
INSTANTIATE_TEST_SUITE_P (All, BundleStyles, testing::Values (LoomRouter::Style {}, bundles::vines, bundles::mycelium, bundles::river),
                          styleName);

// A few layouts still can't be drawn without a crossing; ordered by x alone, two thirds had one.
TEST_P (BundleStyles, ScatteredFansRarelyCross)
{
    LoomRouter router (GetParam());
    G g;
    unsigned seed = 1;
    const auto random = [&] (int from, int to)
    {
        seed = seed * 1664525u + 1013904223u;
        return float (from + int ((seed >> 8) % unsigned (to - from)));
    };
    int crossed = 0;
    for (int run = 0; run < 1000; ++run)
    {
        std::vector<G::Box> boxes { terminal ("src", 0, 0) };
        std::vector<G::Cord> wires;
        for (int i = 0; i < 2 + run % 6; ++i)
        {
            const auto id = std::to_string (i);
            const float x = random (-400, 400);
            boxes.push_back (terminal (id.c_str(), x, random (100, 600)));
            wires.push_back ({ "src", 0, id, 0 });
        }
        g.rebuild (boxes, wires, 4, &router);
        crossed += g.crossingCount() > 0;
    }
    EXPECT_LT (crossed, 30);
}

// Calm cables: nothing that heads down ever turns back up or past its inlet, and a smooth one
// has no corners.
TEST_P (BundleStyles, StrandsNeverWander)
{
    LoomRouter router (GetParam());
    G g;
    const std::vector<G::Box> boxes { terminal ("src", 0, 0), terminal ("a", -300, 180), terminal ("b", -40, 420), terminal ("c", 25, 300),
                                      terminal ("d", 260, 90), terminal ("lone", 500, 0), terminal ("e", 640, 260), terminal ("f", 500, 200),
                                      terminal ("near", 520, 30), terminal ("up", 700, -200) };
    g.rebuild (boxes, { { "src", 0, "a", 0 }, { "src", 0, "b", 0 }, { "src", 0, "c", 0 }, { "src", 0, "d", 0 },
                        { "lone", 0, "e", 0 }, { "a", 0, "b", 0 }, { "a", 0, "near", 0 }, { "f", 0, "up", 0 } }, 4, &router);
    checkRoutes (g);
    for (int i = 0; i < 8; ++i)
    {
        SCOPED_TRACE (i);
        const auto& r = *g.route (i);
        const bool wraps = i >= 6;
        for (std::size_t k = 1; k < r.points.size(); ++k)
        {
            const auto &p = r.points[k - 1], &q = r.points[k];
            if (! wraps)
            {
                EXPECT_GE (q.position.y, p.position.y);
                if (p.distance >= r.branchDistance)
                    EXPECT_GE ((q.position.x - p.position.x) * (r.points.back().position.x - p.position.x), -.001f);
            }
            if (! GetParam().smooth)
                continue;
            for (const auto* end : { &p, &q })
                EXPECT_NEAR (std::hypot (end->tangent.x, end->tangent.y), 1.f, 1.e-4f);
            // The chord stays within its ends' directions: no kink between it and either
            const float length = q.distance - p.distance;
            const float along = ((q.position.x - p.position.x) * p.tangent.x + (q.position.y - p.position.y) * p.tangent.y) / length;
            EXPECT_GT (along, .9f);
        }
    }
}

TEST_P (BundleStyles, DraggingGivesWhatARebuildGives)
{
    LoomRouter router (GetParam());
    G g;
    g.rebuild ({ { "src", { 0, 0, 120, 34 }, 1, 2 }, { "a", { -220, 160, 90, 34 }, 1, 1 }, { "b", { 10, 190, 100, 34 }, 2, 1 },
                 { "c", { 190, 150, 95, 34 }, 1, 1 }, { "wall", { -90, 90, 60, 34 }, 0, 0 } },
               { { "src", 0, "a", 0 }, { "src", 0, "b", 0 }, { "src", 0, "c", 0 }, { "src", 1, "b", 1 }, { "src", 1, "c", 0 }, { "b", 0, "src", 0 } },
               4, &router);
    for (const char* id : { "src", "a", "b", "wall" })
        for (int k = 0; k < 12; ++k)
        {
            auto box = g.boxes()[g.boxIndices().at (id)];
            box.bounds.x += 9;
            box.bounds.y += k % 2 ? 7.f : -4.f;
            g.updateBoxes ({ box }, &router);
            LoomRouter fresh (GetParam());
            G reference;
            reference.rebuild (g.boxes(), g.cords(), 4, &fresh);
            for (int i = 0; i < 6; ++i)
            {
                const auto &a = *g.route (i), &b = *reference.route (i);
                ASSERT_EQ (a.points.size(), b.points.size());
                for (std::size_t p = 0; p < a.points.size(); ++p)
                {
                    checkPoint (a.points[p].position, b.points[p].position);
                    checkPoint (a.points[p].tangent, b.points[p].tangent);
                }
            }
        }
}

TEST_F (LoomRouterTest, SmoothStylesDragQuickly)
{
    for (const auto& style : { bundles::vines, bundles::mycelium, bundles::river })
    {
        LoomRouter smooth (style);
        G h;
        h.rebuild (g.boxes(), g.cords(), 4, &smooth);
        auto box = h.boxes()[h.boxIndices().at ("right fan")];
        std::vector<double> times;
        for (int i = 0; i < 51; ++i)
        {
            box.bounds.x += 1;
            h.updateBoxes ({ box }, &smooth);
            times.push_back (h.lastRebuildMs());
        }
        std::sort (times.begin(), times.end());
        std::cout << "drag median " << times[25] << " ms\n";
        EXPECT_LT (times[25], 4.0);
    }
}

TEST (LoomRouter, ShiftWholeBankAndRestore)
{
    LoomRouter router;
    G g;
    G::Box label { "label", { -21, 40, 2, 90 } };
    g.rebuild ({ { "src", { -14.5f, -20, 29, 20 }, 1, 2 },
                 terminal ("a", -60, 240), terminal ("b", -30, 240),
                 terminal ("c", 30, 240), terminal ("d", 60, 240), label },
               { { "src", 0, "a", 0 }, { "src", 0, "b", 0 }, { "src", 1, "c", 0 }, { "src", 1, "d", 0 } }, 4, &router);
    const auto lane = [&] (int i) { return g.sampleAtDistance (i, g.route (i)->branchDistance).position; };
    // The leftmost trunk at -11 clears the actual label by 8, inside the halo.
    EXPECT_EQ (lane (0).x, 1);
    EXPECT_EQ (lane (2).x - lane (1).x, 10);
    label.bounds = { -50, 35, 100, 120 };
    g.updateBoxes ({ label }, &router);
    compareRebuild (g);
    // Both extremes hide two trunks. Prefer the left one on a tie.
    for (int i = 0; i < 4; ++i)
    {
        ASSERT_GE (g.route (i)->bundle, 0);
        EXPECT_EQ (g.route (i)->lane, i % 2);
        EXPECT_EQ (g.runs()[std::size_t (i)].occlusions.empty(), i < 2);
    }
    EXPECT_EQ (lane (0).x, -59);
    EXPECT_EQ (lane (3).x, -37);
    checkRoutes (g);
    // Complete coverage gives no advantage to shifting away from centre.
    label.bounds = { -80, 60, 160, 40 };
    g.updateBoxes ({ label }, &router);
    compareRebuild (g);
    EXPECT_EQ (lane (0).x, -11);
    for (int i = 0; i < 4; ++i)
    {
        EXPECT_GE (g.route (i)->bundle, 0);
        EXPECT_FALSE (g.runs()[std::size_t (i)].occlusions.empty());
    }
    label.bounds.x = 100;
    g.updateBoxes ({ label }, &router);
    compareRebuild (g);
    checkPoint (lane (0), { -11, 160 });
    checkPoint (lane (1), { -5, 164 });
    checkPoint (lane (2), { 5, 164 });
    checkPoint (lane (3), { 11, 160 });
    EXPECT_EQ (g.cordsTouching ({ -18, 0, 18, 85 }), (std::vector<int> { 0, 1 }));
    EXPECT_EQ (g.cordsTouching ({ -18, 0, 18, 85 }, "a"), (std::vector<int> { 1 }));
    EXPECT_EQ (g.nearestCord ({ -10, 6 }, 5, 0.35f), 1);
    EXPECT_EQ (g.nearestCord ({ -10, 6 }, 5, 0.35f, 0), 0);
}

TEST (LoomRouter, ClearanceAtSearchLimit)
{
    LoomRouter router;
    G g;
    G::Box label { "label", { 80, 165, 10, 20 } };
    g.rebuild ({ terminal ("src", 0, 0), terminal ("a", -80, 240), terminal ("b", 80, 240),
                 { "wall", { -100, 60, 127, 40 } }, label },
               { { "src", 0, "a", 0 }, { "src", 0, "b", 0 } }, 4, &router);
    const auto left = [&] { return g.sampleAtDistance (0, g.route (0)->branchDistance).position.x; };
    EXPECT_EQ (left(), 45);
    // Only the halo reaches the last candidate, five units below the trunk.
    label.bounds.x = 60;
    g.updateBoxes ({ label }, &router);
    compareRebuild (g);
    EXPECT_EQ (left(), 33);
    label.bounds.x = 80;
    g.updateBoxes ({ label }, &router);
    compareRebuild (g);
    EXPECT_EQ (left(), 45);
}

// Known distances independent of Loom's flattening or lane placement.
class Elbow final : public CordRouteProvider
{
public:
    void rebuild (std::span<const G::Box>, std::span<const G::Cord>, std::span<CordRoute> routes) override
    {
        routes[0].points = { { { 0, 0 }, 0 }, { { 0, 100 }, 100 }, { { 300, 100 }, 400 } };
        routes[0].length = 400;
        routes[1].points = { { { 200, 0 }, 0 }, { { 200, 200 }, 200 } };
        routes[1].length = 200;
        routes[2].points = { { { 50, 0 }, 0 }, { { 50, 200 }, 200 } };
        routes[2].length = 200;
    }
    void updateBoxes (std::span<const G::Box>, std::span<const G::Cord>, std::span<const int>,
                      std::span<CordRoute>) override {}
    void preview (std::span<const G::Box>, std::span<const G::Cord>, const PendingWire&, CordRoute&) const override {}
};

TEST (LoomRouter, ArcLengthCrossingsAndClips)
{
    G g;
    Elbow provider;
    g.rebuild ({ terminal ("a", 0, 0), terminal ("b", 300, 100), terminal ("c", 200, 0),
                 terminal ("d", 200, 200), terminal ("e", 50, 0), terminal ("f", 50, 200),
                 { "over", { -10, 80, 30, 30 } }, { "over2", { 10, 90, 30, 20 } } },
               { { "a", 0, "b", 0 }, { "c", 0, "d", 0 }, { "e", 0, "f", 0 } }, 4, &provider);
    ASSERT_EQ (g.crossingCount(), 2u);
    const auto& p = g.runs()[0];
    ASSERT_EQ (p.crossings.size(), 2u);
    EXPECT_EQ (p.crossings[0].other, 2u);
    EXPECT_FLOAT_EQ (p.crossings[0].t, 0.375f);
    EXPECT_FLOAT_EQ (p.crossings[1].t, 0.75f);
    EXPECT_FLOAT_EQ (p.crossings[1].sinAngle, 1);
    for (auto partner : { 1u, 2u })
    {
        const auto& hits = g.runs()[partner].crossings;
        ASSERT_EQ (hits.size(), 1u);
        EXPECT_EQ (hits.front().other, 0u);
        EXPECT_FLOAT_EQ (hits.front().t, 0.5f);
    }
    ASSERT_EQ (p.occlusions.size(), 1u);
    EXPECT_FLOAT_EQ (p.occlusions[0].enter, 0.2f);
    EXPECT_FLOAT_EQ (p.occlusions[0].exit, 0.35f);
    EXPECT_EQ (g.nearestCord ({ 15, 100 }, 2, 0), -1);
    g.updateBoxes ({ { "over", { 600, 50, 20, 20 } }, { "over2", { 610, 100, 20, 20 } } }, &provider);
    EXPECT_TRUE (p.occlusions.empty());
    EXPECT_EQ (g.nearestCord ({ 15, 100 }, 2, 0), 0);
    EXPECT_EQ (g.cordsTouching ({ -20, 50, 110, 110 }), (std::vector<int> { 0, 2 }));
    EXPECT_EQ (g.nearestCord ({ 100, 100 }, 1, 0), 0);
    EXPECT_EQ (g.nearestCord ({ 150, 50 }, 1, 0), -1);
    checkPoint (g.sampleAtDistance (0, 101).position, { 1, 100 });
}

TEST (LoomRouter, TallHudBoxes)
{
    LoomRouter router;
    G g;
    G::Box src { "src", { 0, 0, 120, 30 }, 1, 2 };
    G::Box a { "a", { -120, 140, 90, 30 }, 1, 1 };
    G::Box b { "b", { 10, 140, 100, 30 }, 2, 1 };
    G::Box c { "c", { 140, 140, 95, 30 }, 1, 1 };
    G::Box d { "d", { 260, 140, 90, 30 }, 1, 0 };
    G::Box mid { "mid", { -100, 70, 320, 30 }, 0, 0 };

    g.rebuild ({ src, a, b, c, d, mid },
               { { "src", 0, "a", 0 }, { "src", 0, "b", 0 }, { "src", 0, "c", 0 }, { "src", 1, "b", 1 } },
               4, &router);
    checkRoutes (g);
    compareRebuild (g);

    // 3-way fan from outlet 0 bundles cleanly with 30 u tall boxes and clips behind mid.
    for (int i = 0; i < 3; ++i)
    {
        const auto* r = g.route (i);
        ASSERT_NE (r, nullptr);
        EXPECT_GE (r->bundle, 0);
        EXPECT_EQ (r->laneCount, 3);
        const auto& run = g.runs()[std::size_t (i)];
        ASSERT_FALSE (run.occlusions.empty());
        const auto gap = run.occlusions.front();
        EXPECT_GT (gap.enter, 0.0f);
        EXPECT_LT (gap.enter, gap.exit);
        EXPECT_LT (gap.exit, 1.0f);
        const auto hidden = g.sampleAtDistance (i, (gap.enter + gap.exit) * 0.5f * r->length).position;
        EXPECT_EQ (g.nearestCord (hidden, 2.0f, 0.0f), -1);
    }

    // Incremental updates match full rebuilds when moving occluder, source, or target.
    mid.bounds.x = 500;
    g.updateBoxes ({ mid }, &router);
    checkRoutes (g);
    compareRebuild (g);
    for (int i = 0; i < 3; ++i)
        EXPECT_TRUE (g.runs()[std::size_t (i)].occlusions.empty());

    src.bounds.x = 40;
    g.updateBoxes ({ src }, &router);
    checkRoutes (g);
    compareRebuild (g);

    b.bounds.y = 170;
    g.updateBoxes ({ b }, &router);
    checkRoutes (g);
    compareRebuild (g);

    // Pending wire preview from 30 u source outlet to 30 u target inlet matches committed route.
    CordRoute preview;
    PendingWire pending { 0, 0, 4, 0 };
    router.preview (g.boxes(), g.cords(), pending, preview);
    EXPECT_EQ (preview.laneCount, 4);
    checkPoint (preview.points.front().position, { layout::portX (src.bounds.x, src.bounds.width, 0, src.numOutputs), src.bounds.y + 30.0f });
    checkPoint (preview.points.back().position, { layout::portX (d.bounds.x, d.bounds.width, 0, d.numInputs), d.bounds.y });

    auto wires = g.cords();
    wires.push_back ({ "src", 0, "d", 0 });
    g.rebuild (g.boxes(), wires, 4, &router);
    checkRoutes (g);
    const auto* committed = g.route (4);
    ASSERT_NE (committed, nullptr);
    ASSERT_EQ (preview.points.size(), committed->points.size());
    for (std::size_t k = 0; k < preview.points.size(); ++k)
        checkPoint (preview.points[k].position, committed->points[k].position);

    // Free-end pending preview preserves 30 u source outlet y and lands on pointer.
    pending.toBox = -1;
    pending.toPos = { 210.0f, 220.0f };
    router.preview (g.boxes(), g.cords(), pending, preview);
    EXPECT_EQ (preview.laneCount, 5);
    checkPoint (preview.points.front().position, { layout::portX (src.bounds.x, src.bounds.width, 0, src.numOutputs), src.bounds.y + 30.0f });
    checkPoint (preview.points.back().position, pending.toPos);
}
}
}
