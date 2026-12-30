// SPDX-License-Identifier: GPL-2.0-or-later
#include "app/canvas/CordGeometry.h"
#include <gtest/gtest.h>

namespace tubarig
{
namespace
{
using G = CordGeometry;
using Style = G::Style;

// Zero-height test terminals put both ports exactly at the requested point.
G::Box pin (const char* id, float x, float y) { return { id, { x - 4.5f, y, 9, 0 } }; }

TEST (BiomeGeometry, SharedCollinearGuardedAndShort)
{
    G g;
    g.rebuild ({ pin ("a", 0, 0), pin ("b", 100, 0), pin ("c", 100, 100), pin ("d", 3, -10),
                 pin ("e", 3, 10), pin ("f", 50, -2), pin ("g", 50, 2) },
               { { "a", 0, "b", 0 }, { "a", 0, "c", 0 }, { "b", 0, "a", 0 },
                 { "d", 0, "e", 0 }, { "f", 0, "g", 0 }, { "a", 0, "a", 0 } }, 5);
    for (const auto& path : g.runs())
        EXPECT_TRUE (path.crossings.empty());
    EXPECT_FLOAT_EQ (g.runs().back().length, 0);
}

TEST (BiomeGeometry, PortsAndOwnBoxes)
{
    G g;
    g.rebuild ({ { "bottom", { 0, 200, 109, 20 }, 0, 3 }, { "top", { 0, 0, 109, 20 }, 2, 0 } },
               { { "bottom", 1, "top", 1, Style::dotted, true, true } });
    const auto& path = g.runs().front();
    EXPECT_FLOAT_EQ (path.a.x, 54.5f);
    EXPECT_FLOAT_EQ (path.a.y, 220);
    EXPECT_FLOAT_EQ (path.b.x, 104.5f);
    EXPECT_FLOAT_EQ (path.b.y, 0);
    EXPECT_TRUE (path.occlusions.empty());
    EXPECT_TRUE (g.cords().front().uncompensated);
    EXPECT_TRUE (g.cords().front().faded);
}

TEST (BiomeGeometry, ReversedAndShallow)
{
    G g;
    g.rebuild ({ pin ("a", 128, 0), pin ("b", -128, 0), pin ("c", -128, -1),
                 pin ("d", 128, 1), pin ("e", 64, 100), pin ("f", 64, -300) },
               { { "a", 0, "b", 0 }, { "c", 0, "d", 0 }, { "e", 0, "f", 0 } });
    const auto& hits = g.runs()[0].crossings;
    ASSERT_EQ (hits.size(), 2u);
    EXPECT_EQ (hits[0].other, 2u);
    EXPECT_FLOAT_EQ (hits[0].t, 0.25f);
    EXPECT_FLOAT_EQ (hits[0].sinAngle, 1);
    EXPECT_FLOAT_EQ (hits[1].t, 0.5f);
    EXPECT_FLOAT_EQ (G::halfGap (2, 2, 1.25f, hits[1].sinAngle), 10);
    ASSERT_EQ (g.runs()[1].crossings.size(), 2u);
    EXPECT_EQ (g.runs()[1].crossings.front().other, 0u);
    EXPECT_FLOAT_EQ (g.runs()[1].crossings.front().sinAngle, hits[1].sinAngle);
}

TEST (BiomeGeometry, MergeOcclusionsAndSubtractGaps)
{
    G g;
    g.rebuild ({ pin ("a", 100, 0), pin ("b", 0, 0), { "one", { 20, -5, 40, 10 } },
                 { "two", { 50, -10, 20, 20 } } }, { { "a", 0, "b", 0 } });
    auto gaps = g.runs()[0].occlusions;
    ASSERT_EQ (gaps.size(), 1u);
    EXPECT_FLOAT_EQ (gaps[0].enter, 0.3f);
    EXPECT_FLOAT_EQ (gaps[0].exit, 0.8f);
    gaps.push_back ({ 0.7f, 0.9f });
    gaps.push_back ({ -1, 0.1f });
    std::vector<G::Interval> visible;
    G::visibleSegments (gaps, visible);
    ASSERT_EQ (visible.size(), 2u);
    EXPECT_FLOAT_EQ (visible[0].enter, 0.1f);
    EXPECT_FLOAT_EQ (visible[0].exit, 0.3f);
    EXPECT_FLOAT_EQ (visible[1].enter, 0.9f);
    EXPECT_FLOAT_EQ (visible[1].exit, 1);
}

TEST (BiomeGeometry, OrderIndependentOfInput)
{
    std::vector<G::Cord> cords { { "a", 0, "b", 0, Style::mod }, { "z", 0, "b", 0, Style::dashed },
                                 { "a", 0, "b", 0, Style::doubled }, { "z", 0, "a", 0, Style::audio } };
    for (int pass = 0; pass < 2; ++pass)
    {
        G g;
        g.rebuild ({ pin ("a", 0, 0), pin ("b", 20, 0), pin ("z", 50, 0) }, cords);
        std::vector<Style> styles;
        for (auto i : g.order())
        {
            EXPECT_EQ (g.runs()[i].rank, styles.size());
            styles.push_back (g.cords()[i].style);
        }
        EXPECT_EQ (styles, (std::vector<Style> { Style::audio, Style::doubled, Style::dashed, Style::mod }));
        std::reverse (cords.begin(), cords.end());
    }
}

TEST (BiomeGeometry, DragUpdatesBothPartnersAndStationaryOcclusion)
{
    G g;
    g.rebuild ({ pin ("a", 0, 0), pin ("b", 256, 0), pin ("c", 64, -80), pin ("d", 64, 80),
                 { "box", { 80, -10, 40, 20 } } }, { { "a", 0, "b", 0 }, { "c", 0, "d", 0 } });
    ASSERT_EQ (g.runs()[0].crossings.size(), 1u);
    ASSERT_EQ (g.runs()[0].occlusions.size(), 1u);
    g.updateBoxes ({ pin ("c", 320, -80), pin ("d", 320, 80), { "box", { 300, -10, 40, 20 } } });
    EXPECT_TRUE (g.runs()[0].crossings.empty());
    EXPECT_TRUE (g.runs()[1].crossings.empty());
    EXPECT_TRUE (g.runs()[0].occlusions.empty());
    EXPECT_EQ (g.runs()[1].occlusions.size(), 1u);
    g.updateBoxes ({ pin ("c", 64, -80) });
    ASSERT_EQ (g.runs()[0].crossings.size(), 1u);
    EXPECT_FLOAT_EQ (g.runs()[0].crossings[0].t, 0.75f);
    EXPECT_EQ (g.runs()[1].crossings.size(), 1u);
}

// Each crossing knows where it lands on the other cord: the two records mirror each other and
// name the same point (renderers cut the cord below along the one above).
void expectOtherTMirrorsAndMeets (const G& g)
{
    std::size_t seen = 0;
    for (std::size_t i = 0; i < g.runs().size(); ++i)
        for (const auto& c : g.runs()[i].crossings)
        {
            const auto& mine = g.runs()[i];
            const auto& theirs = g.runs()[c.other];
            const auto back = std::find_if (theirs.crossings.begin(), theirs.crossings.end(),
                                            [&] (const G::Crossing& x) { return x.other == i && std::abs (x.t - c.otherT) < 1.0e-5f; });
            ASSERT_NE (back, theirs.crossings.end());
            EXPECT_NEAR (back->otherT, c.t, 1.0e-5f);
            EXPECT_FLOAT_EQ (back->sinAngle, c.sinAngle);
            const auto p = g.sampleAtDistance (int (i), c.t * mine.length).position;
            const auto q = g.sampleAtDistance (int (c.other), c.otherT * theirs.length).position;
            EXPECT_NEAR (p.x, q.x, 0.01f);
            EXPECT_NEAR (p.y, q.y, 0.01f);
            ++seen;
        }
    EXPECT_GT (seen, 0u);
}

TEST (BiomeGeometry, CrossingsKnowWhereTheyLandOnTheOtherCord)
{
    G g;
    g.rebuild ({ pin ("a", 0, 0), pin ("b", 256, 40), pin ("c", 64, -80), pin ("d", 150, 90),
                 pin ("e", 200, -60), pin ("f", 30, 120) },
               { { "a", 0, "b", 0 }, { "c", 0, "d", 0 }, { "e", 0, "f", 0 } });
    expectOtherTMirrorsAndMeets (g);
    // and still after a drag moves one partner
    g.updateBoxes ({ pin ("c", 90, -90) });
    expectOtherTMirrorsAndMeets (g);
}

// A biome may set the outer ports in from the corners: evenly spread between them, on the edges.
TEST (BiomeGeometry, PortsKeepTheirInset)
{
    const G::Box box { "a", { 100, 50, 90, 34 }, 3, 1, 15.0f };
    for (int i = 0; i < 3; ++i)
    {
        const auto p = G::port (box, i, true);
        EXPECT_FLOAT_EQ (p.x, 115.0f + 30.0f * float (i));
        EXPECT_FLOAT_EQ (p.y, 50.0f);
    }
    EXPECT_FLOAT_EQ (G::port (box, 0, false).x, 115.0f);
    EXPECT_FLOAT_EQ (G::port (box, 0, false).y, 84.0f);
}
} // namespace
} // namespace tubarig
