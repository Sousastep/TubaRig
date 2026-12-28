// SPDX-License-Identifier: GPL-2.0-or-later
// The headless target globs tests only. LoomRouterTests already supplies CordGeometry.cpp.
#include "app/canvas/CurveRouter.cpp"
#include <gtest/gtest.h>

namespace tubarig
{
namespace
{
using G = CordGeometry;
G::Box pin (const char* name, float x, float y) { return { name, { x - 4.5f, y, 9, 0 } }; }

void samePoint (CordPoint a, CordPoint b)
{
    EXPECT_EQ (a.x, b.x);
    EXPECT_EQ (a.y, b.y);
}

void check (const CordRoute& r, CordPoint a, CordPoint b)
{
    ASSERT_FALSE (r.points.empty());
    EXPECT_LE (r.points.size(), std::size_t (CurveRouter::maxSegments + 1));
    samePoint (r.points.front().position, a);
    samePoint (r.points.back().position, b);
    float length = 0;
    auto prev = a;
    for (const auto& p : r.points)
    {
        if (&p != &r.points.front())
            EXPECT_GT (p.distance, length);
        length += std::hypot (p.position.x - prev.x, p.position.y - prev.y);
        EXPECT_EQ (p.distance, length);
        EXPECT_GE (p.position.x, r.bounds.x);
        EXPECT_GE (p.position.y, r.bounds.y);
        EXPECT_LE (p.position.x, r.bounds.x + r.bounds.width + .001f);
        EXPECT_LE (p.position.y, r.bounds.y + r.bounds.height + .001f);
        prev = p.position;
    }
    EXPECT_EQ (r.length, length);
}

void sameRoute (const CordRoute& a, const CordRoute& b)
{
    ASSERT_EQ (a.points.size(), b.points.size());
    for (std::size_t i = 0; i < a.points.size(); ++i)
    {
        samePoint (a.points[i].position, b.points[i].position);
        EXPECT_EQ (a.points[i].distance, b.points[i].distance);
    }
    EXPECT_EQ (a.length, b.length);
}

class CurveRouterTest : public testing::TestWithParam<CurveRouter::Mode> {};

// How far the crossed cord of CrossingPickOcclusionAndIncrementalParity (vertical, 350 u, alone at
// its sockets) may stray sideways. The living modes swell off the chord by 16 t^2 (1 - t)^2 reach
// shape (t): at most 1.2 * 15 (vine), 9 (hypha) and 0.573 * 22 (stream), and 0.3 u of chord.
float swayOffVertical (CurveRouter::Mode mode)
{
    switch (mode)
    {
        case Mode::vine: return 18.3f;
        case Mode::hypha: return 9.3f;
        case Mode::stream: return 12.9f;
        case Mode::rope:
        case Mode::liquidGlass:
        case Mode::pipe: break;
    }
    return 7.f;  // a filament may sway off the vertical
}
INSTANTIATE_TEST_SUITE_P (All, CurveRouterTest, testing::Values (Mode::rope, Mode::liquidGlass, Mode::pipe,
                                                                 Mode::vine, Mode::hypha, Mode::stream));

TEST_P (CurveRouterTest, EndpointsLengthsTangentsAndShortSpans)
{
    CurveRouter router (GetParam());
    G g;
    for (float x : { -360.f, -48.f, -1.f, 0.f, .125f, 1.f, 10.f, 96.f, 1120.f })
        for (float y : { -150.f, -1.f, 0.f, .25f, 16.f, 300.f })
        {
            SCOPED_TRACE (testing::Message() << x << "," << y);
            g.rebuild ({ pin ("a", 0, 0), pin ("b", x, y) }, { { "a", 0, "b", 0 } }, 4, &router);
            const auto& r = *g.route (0);
            check (r, {}, { x, y });
            EXPECT_EQ (g.routeSegmentCount(), r.points.size() - 1);
            samePoint (g.sampleAtDistance (0, -1).position, {});
            samePoint (g.sampleAtDistance (0, r.length + 1).position, { x, y });
            for (const auto& p : r.points)
            {
                const auto sample = g.sampleAtDistance (0, p.distance);
                samePoint (sample.position, p.position);
                EXPECT_NEAR (std::hypot (sample.tangent.x, sample.tangent.y), r.length > 0 ? 1.f : 0.f, .00001f);
            }
            if (GetParam() == Mode::pipe)
                for (std::size_t i = 1; i < r.points.size(); ++i)
                {
                    const auto a = r.points[i - 1].position, b = r.points[i].position;
                    EXPECT_GE ((b.x - a.x) * x, 0);
                    EXPECT_GE ((b.y - a.y) * y, 0);
                }
        }
}

TEST_P (CurveRouterTest, TickDirectionIsContinuousAtJoins)
{
    CurveRouter router (GetParam());
    G g;
    g.rebuild ({ pin ("a", 0, 0), pin ("b", 200, 120) }, { { "a", 0, "b", 0 } }, 4, &router);
    for (const auto& p : g.route (0)->points)
    {
        const auto tick = CurveRouter::tickSample (g, 0, p.distance);
        samePoint (tick.position, p.position);
        EXPECT_NEAR (std::hypot (tick.tangent.x, tick.tangent.y), 1.f, .00001f);
        const auto left = CurveRouter::tickSample (g, 0, p.distance - .01f).tangent;
        const auto right = CurveRouter::tickSample (g, 0, p.distance + .01f).tangent;
        EXPECT_GT (left.x * right.x + left.y * right.y, .999f);
    }
}

TEST_P (CurveRouterTest, CrossingPickOcclusionAndIncrementalParity)
{
    CurveRouter router (GetParam()), fresh (GetParam());
    G g, ref;
    std::vector<G::Box> boxes { pin ("a", 0, 0), pin ("b", 240, 120), pin ("c", 93, -100),
                                pin ("d", 93, 250), pin ("e", 290, 130), pin ("cover", -100, -100) };
    std::vector<G::Cord> wires { { "a", 0, "b", 0 }, { "c", 0, "d", 0 } };
    g.rebuild (boxes, wires, 4, &router);
    ASSERT_EQ (g.crossingCount(), 1u);
    const auto& path = g.runs()[0];
    const auto onA = g.sampleAtDistance (0, path.crossings.front().t * path.length).position;
    const auto onB = g.sampleAtDistance (1, g.runs()[1].crossings.front().t * g.runs()[1].length).position;
    EXPECT_NEAR (onA.x, onB.x, .01f);
    EXPECT_NEAR (onA.y, onB.y, .01f);
    EXPECT_NEAR (onA.x, 93.f, swayOffVertical (GetParam()));
    // otherT mirrors the partner's t and names the same point on the routed partner
    EXPECT_FLOAT_EQ (path.crossings.front().otherT, g.runs()[1].crossings.front().t);
    EXPECT_FLOAT_EQ (g.runs()[1].crossings.front().otherT, path.crossings.front().t);
    const auto viaOther = g.sampleAtDistance (1, path.crossings.front().otherT * g.runs()[1].length).position;
    EXPECT_NEAR (onA.x, viaOther.x, .01f);
    EXPECT_NEAR (onA.y, viaOther.y, .01f);
    const auto at = g.sampleAtDistance (0, .29f * path.length).position;
    EXPECT_EQ (g.nearestCord (at, .1f, 0), 0);
    EXPECT_NE (g.nearestCord ({ at.x, at.x * .5f }, .5f, 0), 0);
    boxes[5].bounds = { at.x - 9, at.y - 9, 18, 18 };
    g.updateBoxes ({ boxes[5] }, &router);
    ASSERT_FALSE (g.runs()[0].occlusions.empty());
    EXPECT_EQ (g.nearestCord (at, 2, 0), -1);
    wires.push_back ({ "a", 0, "e", 0 });
    g.rebuild (boxes, wires, 4, &router);
    const auto builds = g.rebuildCount();
    for (int k = 0; k < 12; ++k)
    {
        boxes[0].bounds.x += 7;
        boxes[1].bounds.y -= 22;
        boxes[5].bounds.x += 4;
        g.updateBoxes ({ boxes[0], boxes[1], boxes[5] }, &router);
        ref.rebuild (boxes, wires, 4, &fresh);
        EXPECT_EQ (g.rebuildCount(), builds);
        for (std::size_t i = 0; i < wires.size(); ++i)
        {
            sameRoute (*g.route (int (i)), *ref.route (int (i)));
            const auto& a = g.runs()[i];
            const auto& b = ref.runs()[i];
            ASSERT_EQ (a.crossings.size(), b.crossings.size());
            ASSERT_EQ (a.occlusions.size(), b.occlusions.size());
            for (std::size_t j = 0; j < a.crossings.size(); ++j)
            {
                EXPECT_EQ (a.crossings[j].other, b.crossings[j].other);
                EXPECT_FLOAT_EQ (a.crossings[j].t, b.crossings[j].t);
                EXPECT_FLOAT_EQ (a.crossings[j].sinAngle, b.crossings[j].sinAngle);
                EXPECT_FLOAT_EQ (a.crossings[j].otherT, b.crossings[j].otherT);
            }
            for (std::size_t j = 0; j < a.occlusions.size(); ++j)
            {
                EXPECT_EQ (a.occlusions[j].enter, b.occlusions[j].enter);
                EXPECT_EQ (a.occlusions[j].exit, b.occlusions[j].exit);
            }
        }
    }
}

TEST_P (CurveRouterTest, BothDragDirectionsAndOverlappingBoxes)
{
    CurveRouter router (GetParam());
    G g;
    std::vector<G::Box> boxes { { "a", { 0, 0, 110, 30 }, 2, 2 }, { "b", { 80, 8, 80, 30 }, 2, 2 } };
    std::vector<G::Cord> wires { { "a", 1, "b", 0 } };
    CordRoute preview;
    for (bool forward : { true, false })
    {
        PendingWire p { 0, 1, 1, 1, { -19, -45 }, { 205, 142 }, forward };
        router.preview (boxes, wires, p, preview);
        g.rebuild (boxes, { wires.front(), { "a", 1, "b", 1 } }, 4, &router);
        sameRoute (preview, *g.route (1));
        check (preview, { 105.5f, 30 }, { 155.5f, 8 });
        if (forward)
            p.toBox = -1;
        else
            p.fromBox = -1;
        router.preview (boxes, wires, p, preview);
        check (preview, forward ? CordPoint { 105.5f, 30 } : p.fromPos, forward ? p.toPos : CordPoint { 155.5f, 8 });
        EXPECT_GT (preview.points.size(), 2u);
    }
}

TEST (CurveShapes, HangingSlackAndSharedPortFans)
{
    CurveRouter router (Mode::rope);
    G g;
    g.rebuild ({ pin ("a", 0, 0), pin ("b", 300, 0), pin ("c", 300, 0), pin ("d", 12, 0) },
               { { "a", 0, "b", 0 }, { "a", 0, "c", 0 }, { "a", 0, "d", 0 } }, 4, &router);
    EXPECT_GT (g.route (2)->bounds.height, 1.f);
    EXPECT_GT (g.route (0)->bounds.height, 40.f);
    EXPECT_GT (g.route (1)->bounds.height - g.route (0)->bounds.height, 4.f);
    g.rebuild ({ pin ("a", 0, 0), pin ("b", 0, 0), pin ("c", 0, 150) },
               { { "a", 0, "c", 0 }, { "b", 0, "c", 0 } }, 4, &router);
    EXPECT_LT (g.route (1)->bounds.x, 0);
    EXPECT_GT (g.route (0)->bounds.width, 0);
    g.updateBoxes ({ pin ("c", 150, 150) }, &router);
    const auto a = g.sampleAtDistance (0, .5f * g.route (0)->length).position, b = g.sampleAtDistance (1, .5f * g.route (1)->length).position;
    EXPECT_GT (std::abs ((a.x - b.x) - (a.y - b.y)), 7.f);
}

TEST (CurveShapes, FractionalFilletJoinsAndPreviewReuse)
{
    CurveRouter tube (Mode::pipe);
    CordRoute r;
    const CordPoint a { 200.25f, 28.15f }, b { -3.125f, .1f };
    tube.preview ({}, {}, { -1, 0, -1, 0, a, b }, r);
    check (r, a, b);
    EXPECT_EQ (r.points.size(), 12u);
    tube.preview ({}, {}, { -1, 0, -1, 0, a, a }, r);
    check (r, a, a);
    EXPECT_EQ (r.points.size(), 1u);
}

TEST (CurveShapes, InflectionReturnAndElbows)
{
    CordRoute r;
    CurveRouter liquid (Mode::liquidGlass), tube (Mode::pipe);
    liquid.preview ({}, {}, { -1, 0, -1, 0, {}, { 240, 0 } }, r);
    EXPECT_GT (r.points[1].position.y, 0);
    EXPECT_LT (r.points[r.points.size() - 2].position.y, 0);
    liquid.preview ({}, {}, { -1, 0, -1, 0, {}, { 0, -140 } }, r);
    EXPECT_GT (r.bounds.width, 20);
    tube.preview ({}, {}, { -1, 0, -1, 0, {}, { 240, 160 } }, r);
    ASSERT_EQ (r.points.size(), 14u);
    samePoint (r.points[1].position, { 0, 56 });
    samePoint (r.points[6].position, { 24, 80 });
    samePoint (r.points[7].position, { 216, 80 });
    samePoint (r.points[12].position, { 240, 104 });
}
// What a cable looks like: the painted cubics have no corners, and picking (on the chords) follows
// them to well under a canvas unit.
TEST_P (CurveRouterTest, PaintedCurveHasNoCornersAndStaysOnItsChords)
{
    const CurveRouter router (GetParam());
    CordRoute r;
    for (float x : { -700.f, -130.f, -30.f, 0.f, 12.f, 90.f, 345.f, 900.f })
        for (float y : { -140.f, 23.f, 60.f, 210.f, 640.f })
        {
            SCOPED_TRACE (testing::Message() << x << "," << y);
            router.preview ({}, {}, { -1, 0, -1, 0, { 310, 95 }, { 310 + x, 95 + y } }, r);
            ASSERT_GE (r.points.size(), 2u);
            for (std::size_t k = 0; k + 1 < r.points.size(); ++k)
            {
                const auto c = routeCurve (r, k);
                samePoint (c.a, r.points[k].position);
                samePoint (c.b, r.points[k + 1].position);
                if (k > 0)
                {
                    const auto in = routeCurve (r, k - 1).direction (1), out = c.direction (0);
                    EXPECT_GT (in.x * out.x + in.y * out.y, .9999f);
                }
                const float dx = c.b.x - c.a.x, dy = c.b.y - c.a.y, len = std::hypot (dx, dy);
                for (float t : { .25f, .5f, .75f })
                {
                    const auto p = c.at (t);
                    EXPECT_LT (std::abs ((p.x - c.a.x) * dy - (p.y - c.a.y) * dx) / len, .7f);
                }
            }
        }
}

TEST (RouteCurves, ArcsPartsAndCorners)
{
    // An 18 degree arc of radius 100 stays on its circle
    const auto on = [] (float a) { return CordPoint { 100 * std::cos (a), 100 * std::sin (a) }; };
    const auto along = [] (float a) { return CordPoint { -std::sin (a), std::cos (a) }; };
    const float turn = std::numbers::pi_v<float> / 10;
    const auto arc = RouteCurve::through (on (0), along (0), on (turn), along (turn));
    for (float t : { .2f, .5f, .9f })
        EXPECT_NEAR (std::hypot (arc.at (t).x, arc.at (t).y), 100.f, .001f);
    const auto part = arc.part (.25f, .75f);
    EXPECT_NEAR (part.a.x, arc.at (.25f).x, .001f);
    EXPECT_NEAR (part.b.y, arc.at (.75f).y, .001f);
    EXPECT_NEAR (part.at (.5f).x, arc.at (.5f).x, .001f);
    EXPECT_NEAR (part.at (.5f).y, arc.at (.5f).y, .001f);
    EXPECT_FALSE (arc.isStraight (.001f));
    EXPECT_TRUE (RouteCurve::through ({ 3, 4 }, {}, { 90, 17 }, {}).isStraight (.001f));  // a route without tangents
}

TEST (CurveShapes, PipesOfOneSocketRunSideBySide)
{
    CurveRouter tube (Mode::pipe);
    G g;
    g.rebuild ({ pin ("a", 0, 0), pin ("b", 200, 160), pin ("c", 320, 160) },
               { { "a", 0, "b", 0 }, { "a", 0, "c", 0 } }, 4, &tube);
    const auto bar = [&] (int cord) { return g.sampleAtDistance (cord, .5f * g.route (cord)->length).position.y; };
    EXPECT_GT (std::abs (bar (0) - bar (1)), 6.f);
}
} // namespace
} // namespace tubarig
