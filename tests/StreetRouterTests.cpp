// SPDX-License-Identifier: GPL-2.0-or-later
// The headless target globs tests only. LoomRouterTests already supplies CordGeometry.cpp.
#include "app/canvas/StreetRouter.cpp"
#include "engine/graph/LayoutModels.h"
#include <gtest/gtest.h>
#include <random>
#include <set>

namespace tubarig
{
namespace
{
using G = CordGeometry;

G::Box box (const char* id, float x, float y, int ins = 1, int outs = 1, float width = 60) { return { id, { x, y, width, 20 }, ins, outs }; }

bool sameOutlet (const G& g, std::size_t i, std::size_t j)
{
    return g.cords()[i].from == g.cords()[j].from && g.cords()[i].fromPort == g.cords()[j].fromPort;
}
bool sameInlet (const G& g, std::size_t i, std::size_t j)
{
    return g.cords()[i].to == g.cords()[j].to && g.cords()[i].toPort == g.cords()[j].toPort;
}

// From port to port, along the axes but for the rounded bends, with distances that add up.
void checkRoutes (const G& g)
{
    for (std::size_t i = 0; i < g.cords().size(); ++i)
    {
        SCOPED_TRACE (i);
        const auto& wire = g.cords()[i];
        const auto& r = *g.route (int (i));
        const auto a = G::port (g.boxes()[g.boxIndices().at (wire.from)], wire.fromPort, false);
        const auto b = G::port (g.boxes()[g.boxIndices().at (wire.to)], wire.toPort, true);
        ASSERT_GE (r.points.size(), 2u);
        EXPECT_LE (r.points.size(), 10u);
        EXPECT_TRUE (equal (r.points.front().position, a));
        EXPECT_TRUE (equal (r.points.back().position, b));
        EXPECT_EQ (r.points.back().distance, r.length);
        for (std::size_t k = 1; k < r.points.size(); ++k)
        {
            const auto &p = r.points[k - 1], &q = r.points[k];
            const float dx = std::abs (q.position.x - p.position.x), dy = std::abs (q.position.y - p.position.y);
            ASSERT_GT (q.distance, p.distance);
            EXPECT_NEAR (q.distance - p.distance, std::hypot (dx, dy), 0.01f);
            // Across the axes only in a bend, whose ends have tangents
            if (dx > 0.02f && dy > 0.02f)
            {
                EXPECT_LE (std::max (dx, dy), StreetRouter::radius + 0.02f);
                EXPECT_NEAR (std::abs (p.tangent.x) + std::abs (p.tangent.y), 1, 1.e-5f);
                EXPECT_NEAR (std::abs (q.tangent.x) + std::abs (q.tangent.y), 1, 1.e-5f);
            }
        }
        // Out downwards, in from above
        EXPECT_GT (r.points[1].position.y, a.y);
        EXPECT_LT (r.points[r.points.size() - 2].position.y, b.y);
    }
}

// How many pairs of cables from different outlets lie along each other, closer than `gap`, for more
// than 8 units (those of one inlet may share the way in).
int overlaps (const G& g, float gap)
{
    int count = 0;
    for (std::size_t i = 0; i < g.cords().size(); ++i)
        for (std::size_t j = i + 1; j < g.cords().size(); ++j)
        {
            if (sameOutlet (g, i, j) || sameInlet (g, i, j))
                continue;
            float along = 0;
            const auto &p = g.route (int (i))->points, &q = g.route (int (j))->points;
            for (std::size_t m = 1; m < p.size(); ++m)
                for (std::size_t n = 1; n < q.size(); ++n)
                {
                    const auto a = p[m - 1].position, b = p[m].position, c = q[n - 1].position, d = q[n].position;
                    const auto shared = [] (float a0, float a1, float b0, float b1) { return std::min (std::max (a0, a1), std::max (b0, b1)) - std::max (std::min (a0, a1), std::min (b0, b1)); };
                    if (equal (a.y, b.y) && equal (c.y, d.y) && std::abs (a.y - c.y) < gap)
                        along = std::max (along, shared (a.x, b.x, c.x, d.x));
                    if (equal (a.x, b.x) && equal (c.x, d.x) && std::abs (a.x - c.x) < gap)
                        along = std::max (along, shared (a.y, b.y, c.y, d.y));
                }
            count += along > 8 ? 1 : 0;
        }
    return count;
}

void compareRebuild (const G& g)
{
    StreetRouter fresh;
    G reference;
    reference.rebuild (g.boxes(), g.cords(), 4, &fresh);
    ASSERT_EQ (reference.crossingCount(), g.crossingCount());
    for (std::size_t i = 0; i < g.cords().size(); ++i)
    {
        const auto &a = *g.route (int (i)), &b = *reference.route (int (i));
        ASSERT_EQ (a.points.size(), b.points.size());
        for (std::size_t k = 0; k < a.points.size(); ++k)
            EXPECT_TRUE (equal (a.points[k].position, b.points[k].position));
        EXPECT_EQ (a.bundle, b.bundle);
    }
}

class StreetRouterTest : public testing::Test
{
protected:
    StreetRouter router;
    G rig, bindings;

    void SetUp() override
    {
        const auto dir = yup::File (TUBARIG_FIXTURES_DIR).getChildFile ("biomes");
        BindingModel bindingModel;
        RigModel rigModel;
        ASSERT_TRUE (RigModel::fromJsonString (dir.getChildFile ("dense_rig.tubarig.json").loadFileAsString(), rigModel).wasOk());
        ASSERT_TRUE (BindingModel::fromJsonString (dir.getChildFile ("dense_bindings.tubabind.json").loadFileAsString(), bindingModel).wasOk());
        const auto load = [&] (G& g, const layout::Graph& graph)
        {
            std::vector<G::Box> boxes;
            std::vector<G::Cord> cords;
            for (const auto& n : graph.nodes)
                boxes.push_back ({ n.id, { n.x, n.y, n.w, layout::boxHeight }, n.numInputs, n.numOutputs });
            for (const auto& e : graph.edges)
                cords.push_back ({ boxes[std::size_t (e.from)].id, e.fromPort, boxes[std::size_t (e.to)].id, e.toPort, G::Style::control });
            g.rebuild (std::move (boxes), std::move (cords), 4, &router);
        };
        load (rig, layout::rigGraph (rigModel));
        load (bindings, layout::bindingGraph (bindingModel, &rigModel));
    }
};

TEST_F (StreetRouterTest, DensePatchesKeepTheirLanes)
{
    for (const auto* g : { &rig, &bindings })
    {
        checkRoutes (*g);
        EXPECT_EQ (overlaps (*g, 1), 0);
        EXPECT_LE (overlaps (*g, StreetRouter::pitch - 0.5f), 2);
    }
}

// Streets keep off the boxes they pass over, where there is room.
TEST_F (StreetRouterTest, BoxTopsHaveAir)
{
    for (const auto* g : { &rig, &bindings })
    {
        int over = 0, tight = 0;
        for (std::size_t i = 0; i < g->cords().size(); ++i)
        {
            const auto& p = g->route (int (i))->points;
            for (std::size_t k = 1; k < p.size(); ++k)
            {
                const auto a = p[k - 1].position, b = p[k].position;
                if (! equal (a.y, b.y))
                    continue;
                for (const auto& box : g->boxes())
                {
                    const auto r = box.bounds;
                    const float gap = r.y - a.y;
                    if (std::min (std::max (a.x, b.x), r.x + r.width) - std::max (std::min (a.x, b.x), r.x) < 4 || gap < 0 || gap > 24)
                        continue;
                    ++over;
                    tight += gap < 7.5f ? 1 : 0;
                }
            }
        }
        EXPECT_GT (over, 20);
        EXPECT_LE (tight, 4);  // about 43 and 30 when every street ran 6 above its inlet
    }
}

TEST (StreetRouter, ArrivesWithAirAboveTheInlet)
{
    StreetRouter router;
    G g;
    const auto gapOver = [&] (float top)
    {
        g.rebuild ({ box ("from", 0, 0), box ("to", 100, top) }, { { "from", 0, "to", 0 } }, 4, &router);
        for (const auto& p : g.route (0)->points)
            if (p.position.x > 50)
                return top - p.position.y;
        return 0.f;
    };
    EXPECT_NEAR (gapOver (150), StreetRouter::airAbove, 0.01f);
    EXPECT_NEAR (gapOver (44), 12, 0.01f);  // little room: halfway
}

TEST_F (StreetRouterTest, DraggingMatchesARebuild)
{
    auto dragged = bindings.boxes()[bindings.boxIndices().at ("right fan")];
    std::vector<double> times;
    for (int i = 0; i < 25; ++i)
    {
        dragged.bounds.x += 7;
        dragged.bounds.y += 3;
        bindings.updateBoxes ({ dragged }, &router);
        times.push_back (bindings.lastRebuildMs());
        if (i % 6 == 0)
            compareRebuild (bindings);
    }
    checkRoutes (bindings);
    std::sort (times.begin(), times.end());
    std::cout << "drag median " << times[12] << " ms\n";
    EXPECT_LT (times[12], 40.0);  // about 20 in Debug, 1.5 in Release
}

TEST (StreetRouter, OneOutletsCablesAreATree)
{
    // A column of inlets below and left of the outlet: one avenue beside it, a turn for each
    StreetRouter router;
    G g;
    g.rebuild ({ box ("from", 100, 0), box ("a", 60, 50), box ("b", 60, 90), box ("c", 60, 130), box ("d", 60, 170) },
               { { "from", 0, "a", 0 }, { "from", 0, "b", 0 }, { "from", 0, "c", 0 }, { "from", 0, "d", 0 } }, 4, &router);
    checkRoutes (g);
    std::set<float> avenues;
    for (int i = 1; i < 4; ++i)
    {
        const auto& r = *g.route (i);
        EXPECT_EQ (r.bundle, 0);
        EXPECT_GT (r.branchDistance, 40);
        EXPECT_TRUE (g.runs()[std::size_t (i)].occlusions.empty());
        avenues.insert (r.bounds.x);
    }
    EXPECT_EQ (avenues, (std::set<float> { 60 - StreetRouter::beside }));
    // They part at junctions, corners without a tangent. The last one turns on its own.
    const auto junctions = [&] (int i)
    {
        const auto& p = g.route (i)->points;
        return std::count_if (p.begin() + 1, p.end() - 1, [] (const RoutePoint& q) { return q.tangent.x == 0 && q.tangent.y == 0; });
    };
    EXPECT_EQ (junctions (0), 1);
    EXPECT_EQ (junctions (1), 1);
    EXPECT_EQ (junctions (2), 1);
    EXPECT_EQ (junctions (3), 0);
}

TEST (StreetRouter, GoesRoundABoxInTheWay)
{
    StreetRouter router;
    G g;
    g.rebuild ({ box ("from", 0, 0), box ("wall", -10, 60, 1, 1, 90), box ("to", 120, 120) }, { { "from", 0, "to", 0 } }, 4, &router);
    checkRoutes (g);
    EXPECT_TRUE (g.runs()[0].occlusions.empty());
    // One right in the way and too wide to go round is passed under, straight
    g.rebuild ({ box ("from", 0, 0), box ("wall", -400, 60, 1, 1, 800), box ("to", 0, 120) }, { { "from", 0, "to", 0 } }, 4, &router);
    checkRoutes (g);
    EXPECT_EQ (g.runs()[0].occlusions.size(), 1u);
}

TEST (StreetRouter, UpwardsAndIntoItself)
{
    StreetRouter router;
    G g;
    g.rebuild ({ box ("low", 0, 200, 2), box ("high", 20, 0), box ("level", 200, 200) },
               { { "low", 0, "high", 0 }, { "low", 0, "low", 1 }, { "low", 0, "level", 0 }, { "high", 0, "gone", 0 } }, 4, &router);
    EXPECT_TRUE (g.route (3)->points.empty());
    g.rebuild (g.boxes(), { g.cords().begin(), g.cords().end() - 1 }, 4, &router);
    checkRoutes (g);
    // Never back through the box it leaves or enters
    for (std::size_t i = 0; i < 3; ++i)
        for (float d = 1; d < g.runs()[i].length - 1; ++d)
        {
            const auto p = g.sampleAtDistance (int (i), d).position;
            for (const auto& b : g.boxes())
                if (b.id == g.cords()[i].from || b.id == g.cords()[i].to)
                    EXPECT_FALSE (p.x > b.bounds.x && p.x < b.bounds.x + b.bounds.width && p.y > b.bounds.y && p.y < b.bounds.y + b.bounds.height);
        }
}

TEST (StreetRouter, PreviewIsWhatWiringGives)
{
    StreetRouter router;
    G g;
    g.rebuild ({ box ("a", 0, 0, 1, 2), box ("b", 120, 90, 2), box ("c", -90, 60) }, { { "a", 0, "b", 0 }, { "a", 1, "c", 0 } }, 4, &router);
    CordRoute preview;
    router.preview (g.boxes(), g.cords(), { 0, 0, 1, 1 }, preview);
    auto cords = g.cords();
    cords.push_back ({ "a", 0, "b", 1 });
    g.rebuild (g.boxes(), cords, 4, &router);
    const auto& wired = *g.route (2);
    ASSERT_EQ (preview.points.size(), wired.points.size());
    for (std::size_t k = 0; k < preview.points.size(); ++k)
        EXPECT_TRUE (equal (preview.points[k].position, wired.points[k].position));
    // To and from the pointer
    router.preview (g.boxes(), g.cords(), { 0, 0, -1, 0, {}, { 40, 77 } }, preview);
    EXPECT_TRUE (equal (preview.points.back().position, { 40, 77 }));
    router.preview (g.boxes(), g.cords(), { -1, 0, 1, 0, { 33, 12 }, {}, false }, preview);
    EXPECT_TRUE (equal (preview.points.front().position, { 33, 12 }));
}

TEST (StreetRouter, RandomPatches)
{
    std::mt19937 random (7);
    const auto pick = [&] (int n) { return int (random() % unsigned (n)); };
    StreetRouter router;
    int crowded = 0;
    for (int patch = 0; patch < 60; ++patch)
    {
        SCOPED_TRACE (patch);
        std::vector<G::Box> boxes;
        std::vector<G::Cord> cords;
        for (int i = 0; i < 14; ++i)
            boxes.push_back ({ "b" + std::to_string (i), { float (pick (600)), float (pick (12) * 45), float (40 + pick (160)), 20 }, 1 + pick (3), 1 + pick (3) });
        for (int i = 0; i < 18; ++i)
        {
            const auto &from = boxes[std::size_t (pick (14))], &to = boxes[std::size_t (pick (14))];
            cords.push_back ({ from.id, pick (from.numOutputs), to.id, pick (to.numInputs) });
        }
        G g;
        g.rebuild (boxes, cords, 4, &router);
        checkRoutes (g);
        crowded += overlaps (g, 1);
    }
    // Of 1080 cables; boxes lie on top of each other here, so some might have no room
    std::cout << crowded << " pairs on top of each other\n";
    EXPECT_LE (crowded, 5);
}
}
} // namespace tubarig
