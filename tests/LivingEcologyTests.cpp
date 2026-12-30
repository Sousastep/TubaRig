// SPDX-License-Identifier: GPL-2.0-or-later
// The headless target globs tests only. LoomRouterTests already supplies CordGeometry.cpp.
#include "app/canvas/LivingEcology.cpp"
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <string>

namespace tubarig
{
namespace
{
using namespace ecology;
using G = CordGeometry;

G::Box box (const std::string& id, float x, float y, float w, float h = 34.0f, int in = 1, int out = 1)
{
    return { id, { x, y, w, h }, in, out };
}

bool insideBox (CordPoint p, const G::Box& b)
{
    return p.x > b.bounds.x && p.x < b.bounds.x + b.bounds.width && p.y > b.bounds.y && p.y < b.bounds.y + b.bounds.height;
}

// Mossgrove's bottom root curls sit at the box's lower corners (the two tabs of generateBoxSites).
bool touchesRootCurls (const Site& s, const G::Box& b)
{
    const float W = b.bounds.width, H = b.bounds.height;
    const CordRect tabs[] { { -4.0f, -4.0f, 5.0f, 2.0f }, { W - 1.0f, H + 2.0f, 5.0f, 2.0f } };
    const auto ink = siteEnvelope (World::mossgrove, s, H);
    for (const auto& t : tabs)
        if (rectsOverlap (ink, t))
            return true;
    return false;
}

constexpr World worlds[] { World::mossgrove, World::sporeglow, World::clearwater };
} // namespace

TEST (LivingEcology, SitesSpanWidthAndClearPorts)
{
    const struct { float w; int lo, hi; } classes[] { { 40.0f, 1, 2 }, { 45.0f, 1, 2 }, { 120.0f, 2, 4 }, { 220.0f, 4, 7 }, { 240.0f, 4, 7 } };
    for (const auto world : worlds)
    {
        std::set<std::string> layouts;
        for (const auto& c : classes)
        {
            EXPECT_GE (siteBudget (c.w), c.lo);
            EXPECT_LE (siteBudget (c.w), c.hi);
            for (int i = 0; i < 6; ++i)
            {
                const auto b = box ("box-" + std::to_string (i), 10.0f, 20.0f, c.w, 34.0f, 1 + i % 2, 1 + i % 3);
                const auto sites = generateBoxSites (world, b);
                const auto again = generateBoxSites (world, b);
                ASSERT_EQ (sites.size(), again.size());   // stable for an id and size
                EXPECT_LE (static_cast<int> (sites.size()), 2 * siteBudget (c.w));
                std::string key;
                for (std::size_t k = 0; k < sites.size(); ++k)
                {
                    const auto& s = sites[k];
                    EXPECT_EQ (s.x, again[k].x);
                    EXPECT_GE (s.x, 7.0f - 0.01f);
                    EXPECT_LE (s.x, c.w - 7.0f + 0.01f);
                    EXPECT_TRUE (std::isfinite (s.scale) && std::isfinite (s.period) && s.period > 0.0 && 3600.0 / s.period == std::round (3600.0 / s.period));
                    EXPECT_TRUE (clearOfPorts (siteEnvelope (world, s, b.bounds.height), b));
                    if (world == World::mossgrove)
                        EXPECT_FALSE (touchesRootCurls (s, b));
                    for (std::size_t j = k + 1; j < sites.size(); ++j)
                        if (sites[j].edge == s.edge)
                            EXPECT_GE (std::abs (sites[j].x - s.x), 11.0f - 0.01f);   // siblings
                    key += std::to_string (static_cast<int> (s.x)) + ",";
                }
                layouts.insert (key);
                if (c.w >= 220.0f && sites.size() >= 3)
                {
                    float lo = 1.0e9f, hi = -1.0e9f;
                    for (const auto& s : sites) { lo = std::min (lo, s.x); hi = std::max (hi, s.x); }
                    EXPECT_LT (lo, c.w * 0.4f);          // something on the left,
                    EXPECT_GT (hi, c.w * 0.6f);          // something on the right.
                    EXPECT_GT (hi - lo, c.w * 0.4f);
                }
            }
        }
        EXPECT_GE (layouts.size(), 5u);   // individual layouts, not one stamped pattern
    }
    EXPECT_TRUE (generateBoxSites (World::mossgrove, box ("tiny", 0, 0, 6.0f)).empty());
}

TEST (LivingEcology, ClearwaterCondensationRareBriefDrip)
{
    Site s;
    s.edge = Edge::bottom;
    s.variant = variant::drop;
    s.period = 20.0;
    s.phase = 0.0f;
    s.fallRoom = 34.0f;
    s.scale = 1.0f;
    const float H = 34.0f;
    const int n = 400;
    int calm = 0, neck = 0, fall = 0, splash = 0;
    float prevFall = -1.0f;
    float prevRing = -1.0f;
    for (int i = 0; i < n; ++i)
    {
        const double t = s.period * (static_cast<double> (i) + 0.5) / n;
        const auto d = evalDroplet (s, H, t, false);
        using P = DropState::Phase;
        switch (d.phase)
        {
            case P::condense: case P::bead: ++calm; break;
            case P::neck: ++neck; break;
            case P::fall:
                ++fall;
                EXPECT_GE (d.fall, prevFall);   // monotonic downward
                EXPECT_LE (d.fall, 34.0f + 0.001f);
                prevFall = d.fall;
                break;
            case P::splash:
                ++splash;
                EXPECT_GE (d.ringRadius[0], prevRing);   // expands
                prevRing = d.ringRadius[0];
                EXPECT_LE (d.ringAlpha[0], 0.85f);
                break;
        }
    }
    EXPECT_GT (calm, n * 0.75);
    EXPECT_GT (neck, 0);
    EXPECT_LE (neck, n * 6 / 100);
    EXPECT_GT (fall, 0);
    EXPECT_GT (splash, 0);
    // The rings are gone at the wrap
    const auto wrapEnd = evalDroplet (s, H, s.period - 0.001, false);
    EXPECT_NEAR (wrapEnd.ringAlpha[0], 0.0f, 0.01f);
    EXPECT_NEAR (wrapEnd.ringAlpha[1], 0.0f, 0.02f);
    const auto wrapStart = evalDroplet (s, H, s.period, false);
    EXPECT_EQ (wrapStart.ringAlpha[0], 0.0f);
    EXPECT_EQ (wrapStart.ringAlpha[1], 0.0f);

    // At t = 0 every generated lower drop is calm, never mid-drip
    for (int i = 0; i < 24; ++i)
    {
        const auto b = box ("w" + std::to_string (i), 0, 0, 120.0f + 4.0f * static_cast<float> (i));
        for (const auto& site : generateBoxSites (World::clearwater, b))
        {
            const auto d = evalDroplet (site, b.bounds.height, 0.0, false);
            EXPECT_TRUE (d.phase == DropState::Phase::condense || d.phase == DropState::Phase::bead) << "box " << i;
        }
    }
    // Reduce Motion / Visuals: a still bead
    EXPECT_EQ (evalDroplet (s, H, 17.0, true).phase, DropState::Phase::bead);
}

TEST (LivingEcology, SporeglowGrowthAndTumble)
{
    Site s;
    s.variant = variant::dome;
    s.period = 20.0;
    s.phase = 0.0f;
    s.seed = 0.5f;
    s.sign = 1.0f;
    const float H = 34.0f;
    const auto sprout = evalMushroom (s, 0.5, false);
    const auto mature = evalMushroom (s, 10.0, false);
    EXPECT_LT (sprout.grow, 1.0f);
    EXPECT_NEAR (mature.grow, 1.0f, 1e-6f);
    EXPECT_FALSE (mature.released);
    EXPECT_LT (evalMushroom (s, 0.0, false).grow, 0.01f);
    // senesce: leaning, then detach
    EXPECT_GT (evalMushroom (s, 15.8, false).lean, 0.0f);
    EXPECT_FALSE (evalMushroom (s, 15.8, false).released);

    float prevY = -1.0e9f, prevAlpha = 2.0f;
    bool sawPuff = false, sawTumble = false;
    const CordPoint origin { 100.0f, 50.0f };
    for (int i = 0; i < 400; ++i)
    {
        const double t = 20.0 * i / 400.0;
        Affine cap;
        CapState life;
        std::array<Spore, 8> sp {};
        if (tumblingCap (s, origin, H, t, 1.0f, cap, life))
        {
            sawTumble = true;
            if (life.q > 0.3f)
                EXPECT_GE (life.offset.y, prevY - 0.001f);   // downward (after its small initial hop)
            EXPECT_LE (life.alpha, prevAlpha + 0.001f);  // fading
            prevY = life.offset.y;
            prevAlpha = life.alpha;
        }
        if (sporePuff (s, origin, H, t, 1.0f, sp) > 0)
            sawPuff = true;
    }
    EXPECT_TRUE (sawTumble);
    EXPECT_TRUE (sawPuff);
    EXPECT_GT (prevY, 50.0f);   // reached well down into the background
    EXPECT_LT (prevAlpha, 0.2f);
    // nothing tumbles once faded, and the stub of a released cap is no longer attached
    Affine cap; CapState life;
    EXPECT_FALSE (tumblingCap (s, origin, H, 19.99, 1.0f, cap, life));
    EXPECT_FALSE (tumblingCap (s, origin, H, 5.0, 1.0f, cap, life));
    // still mode never releases
    EXPECT_FALSE (evalMushroom (s, 17.0, true).released);
}

TEST (LivingEcology, MossgroveGrowthAndFlutterDrift)
{
    Site s;
    s.variant = variant::broad;
    s.period = 20.0;
    s.phase = 0.0f;
    s.seed = 0.5f;
    s.sign = 1.0f;
    const float H = 34.0f;
    const CordPoint origin { 100.0f, 50.0f };
    const float canvasBottom = 600.0f;
    const float fallTo = leafFallDistance (origin.y, canvasBottom);
    EXPECT_GE (fallTo, 160.0f);
    EXPECT_LE (fallTo, 500.0f);
    EXPECT_EQ (leafFallDistance (std::nanf (""), 0.0f), 160.0f);

    EXPECT_LT (evalLeaf (s, 0.5, fallTo, false).grow, 1.0f);       // bud / unfurl
    EXPECT_NEAR (evalLeaf (s, 10.0, fallTo, false).grow, 1.0f, 1e-6f);   // mature
    EXPECT_EQ (evalLeaf (s, 10.0, fallTo, false).warm, 0.0f);
    const auto warming = evalLeaf (s, 15.7, fallTo, false);        // warm / loosen
    EXPECT_GT (warming.warm, 0.0f);
    EXPECT_FALSE (warming.released);
    EXPECT_FALSE (evalLeaf (s, 10.0, fallTo, true).released);

    float minX = 1.0e9f, maxX = -1.0e9f, startX = 0.0f, prevAlpha = 2.0f, lastY = 0.0f;
    bool first = true, sawFlight = false;
    int yReversals = 0;
    for (int i = 0; i < 800; ++i)
    {
        const double t = 20.0 * i / 800.0;
        Affine blade;
        LeafState life;
        if (! flyingLeaf (s, origin, H, t, 1.0f, canvasBottom, blade, life))
            continue;
        sawFlight = true;
        const float x = life.drift.x, y = life.drift.y;
        ASSERT_TRUE (std::isfinite (blade.tx) && std::isfinite (blade.ty));
        if (first)
        {
            startX = x;
            first = false;
        }
        minX = std::min (minX, x);
        maxX = std::max (maxX, x);
        if (y < lastY - 0.5f)
            ++yReversals;
        lastY = y;
        EXPECT_LE (life.alpha, prevAlpha + 0.001f);
        prevAlpha = life.alpha;
    }
    ASSERT_TRUE (sawFlight);
    EXPECT_LT (minX, startX);    // flutters both ways of where it started
    EXPECT_GT (maxX, startX);
    EXPECT_EQ (yReversals, 0);
    EXPECT_GT (lastY, fallTo * 0.5f);   // drifts down toward the bottom
    EXPECT_LT (prevAlpha, 0.2f);        // and fades out
    Affine b; LeafState l;
    EXPECT_FALSE (flyingLeaf (s, origin, H, 5.0, 1.0f, canvasBottom, b, l));
    EXPECT_FALSE (flyingLeaf (s, origin, H, 19.999999, 1.0f, canvasBottom, b, l) && l.alpha > 0.01f);
}

TEST (LivingEcology, CrittersNavigateAndInteract)
{
    std::vector<G::Box> boxes;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            boxes.push_back (box ("b" + std::to_string (r * 4 + c), 40.0f + 190.0f * static_cast<float> (c), 40.0f + 120.0f * static_cast<float> (r), 140.0f));
    std::vector<G::Cord> cords;
    for (int i = 0; i < 15; ++i)
        cords.push_back ({ "b" + std::to_string (i), 0, "b" + std::to_string (i + 1), 0 });
    G geo;
    geo.rebuild (boxes, cords);
    const CordRect view { 0.0f, 0.0f, 900.0f, 560.0f };

    for (const auto world : { World::mossgrove, World::sporeglow, World::clearwater })
    {
        SiteTable table;
        table.sync (world, geo);
        const EventSource source = [&] (double from, double to, CordRect region, std::vector<WorldEvent>& out)
        {
            collectEvents (world, table, from, to, region, view.y + view.height, 1.0f, out);
        };
        const CritterKind kinds[] { CritterKind::squirrel, CritterKind::moth, CritterKind::koi };
        for (const auto kind : kinds)
        {
            CritterInput in;
            in.kind = kind;
            in.view = view;
            in.geo = &geo;
            in.signature = geometrySignature (geo);

            // Time 0: deterministic, in an open spot
            CritterState a, b;
            in.t = 0.0;
            updateCritter (a, in, source);
            updateCritter (b, in, source);
            ASSERT_TRUE (a.pose.visible);
            EXPECT_EQ (a.pose.at.x, b.pose.at.x);
            EXPECT_EQ (a.pose.at.y, b.pose.at.y);
            for (const auto& bx : boxes)
                EXPECT_FALSE (insideBox (a.pose.at, bx));

            // Minutes of strolling in 0.25 s ticks (every 20th: keep it quick)
            int moved = 0;
            CordPoint first = a.pose.at;
            for (int i = 0; i <= 720; ++i)
            {
                in.t = 0.25 * i * 5.0;   // ~15 minutes
                updateCritter (a, in, source);
                const auto& p = a.pose;
                ASSERT_TRUE (std::isfinite (p.at.x) && std::isfinite (p.at.y)) << "t=" << in.t;
                EXPECT_TRUE (std::isfinite (p.alpha) && std::isfinite (p.heading) && std::isfinite (p.speed));
                if (p.visible)
                {
                    for (const auto& bx : boxes)
                        EXPECT_FALSE (insideBox (p.at, bx)) << "kind " << int (kind) << " t=" << in.t;
                    if (std::hypot (p.at.x - first.x, p.at.y - first.y) > 5.0f)
                        ++moved;
                }
                for (int k = 0; k < a.particleCount; ++k)
                    EXPECT_TRUE (finite (a.particles[static_cast<std::size_t> (k)].at));
            }
            EXPECT_GT (moved, 0);   // it does explore

            // Rewinding to 0 returns the resting pose of a fresh animal
            in.t = 0.0;
            CritterState c;
            updateCritter (c, in, source);
            EXPECT_EQ (c.pose.at.x, b.pose.at.x);
            EXPECT_EQ (c.pose.at.y, b.pose.at.y);

            // No ornaments (Visuals / far zoom), and no event source at all
            in.ornaments = false;
            in.t = 61.0;
            CritterState d;
            updateCritter (d, in, {});
            EXPECT_TRUE (finite (d.pose.at));
        }
    }
}

TEST (LivingEcology, CrittersHandleEmptyAndDegenerateViews)
{
    G empty;
    empty.rebuild ({}, {});
    const EventSource none = [] (double, double, CordRect, std::vector<WorldEvent>&) {};
    for (const auto kind : { CritterKind::squirrel, CritterKind::moth, CritterKind::koi })
    {
        CritterInput in;
        in.kind = kind;
        in.geo = &empty;
        in.view = { 0.0f, 0.0f, 800.0f, 600.0f };
        for (const double t : { 0.0, 1.0, 75.0, 3599.0 })
        {
            CritterState st;
            in.t = t;
            updateCritter (st, in, none);
            EXPECT_TRUE (st.pose.visible);
            EXPECT_TRUE (finite (st.pose.at));
        }
        const float nan = std::nanf ("");
        const CordRect bad[] { { 0, 0, 0.5f, 0.5f }, { nan, 0, 100, 100 }, { 0, 0, -5, 100 }, { 0, 0, std::numeric_limits<float>::infinity(), 100 } };
        for (const auto& v : bad)
        {
            CritterState st;
            in.view = v;
            in.t = 3.0;
            updateCritter (st, in, none);
            EXPECT_FALSE (st.pose.visible);
        }
        CritterState st;
        in.view = { 0.0f, 0.0f, 800.0f, 600.0f };
        in.zoom = nan;
        updateCritter (st, in, none);
        EXPECT_FALSE (st.pose.visible);
        in.zoom = 1.0f;
        in.t = std::numeric_limits<double>::quiet_NaN();
        updateCritter (st, in, none);
        EXPECT_TRUE (finite (st.pose.at));
    }
}
// ---------------------------------------------------------------------------------------------
// The six background explorers (Step 7D): jellyfish, guineaPig, inchworm, scoutRobot, cyberLadybug, surveyDrone
namespace
{
constexpr CritterKind explorerKinds[] { CritterKind::jellyfish, CritterKind::guineaPig, CritterKind::inchworm,
                                        CritterKind::scoutRobot, CritterKind::cyberLadybug, CritterKind::surveyDrone };

struct Patch
{
    std::vector<G::Box> boxes;
    G geo;
    CordRect view { 0.0f, 0.0f, 900.0f, 560.0f };
    Patch()
    {
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c)
                boxes.push_back (box ("b" + std::to_string (r * 4 + c), 40.0f + 190.0f * static_cast<float> (c), 40.0f + 120.0f * static_cast<float> (r), 140.0f));
        std::vector<G::Cord> cords;
        for (int i = 0; i < 15; ++i)
            cords.push_back ({ "b" + std::to_string (i), 0, "b" + std::to_string (i + 1), 0 });
        // Long diagonals and verticals, so there are crossings to visit
        for (const auto& [a, b] : { std::pair { 0, 13 }, { 3, 12 }, { 1, 14 }, { 2, 8 }, { 4, 11 }, { 7, 9 } })
            cords.push_back ({ "b" + std::to_string (a), 0, "b" + std::to_string (b), 0 });
        geo.rebuild (boxes, cords);
    }
    CritterInput input (CritterKind k) const
    {
        CritterInput in;
        in.kind = k;
        in.view = view;
        in.geo = &geo;
        in.signature = geometrySignature (geo);
        return in;
    }
};

bool poseFinite (const CritterPose& p)
{
    for (const float v : { p.at.x, p.at.y, p.alpha, p.scale, p.facing, p.heading, p.speed, p.rest, p.stride, p.bob, p.bank, p.pulse,
                           p.arch, p.hop, p.wingOpen, p.lookAngle, p.blink, p.scanPhase, p.attention })
        if (! std::isfinite (v))
            return false;
    for (const auto& s : p.spine)
        if (! finite (s))
            return false;
    return true;
}

bool particlesSane (const CritterState& st)
{
    if (st.particleCount < 0 || st.particleCount > static_cast<int> (st.particles.size()))
        return false;
    for (int k = 0; k < st.particleCount; ++k)
    {
        const auto& q = st.particles[static_cast<std::size_t> (k)];
        if (! finite (q.at) || ! std::isfinite (q.radius) || ! std::isfinite (q.angle) || ! std::isfinite (q.alpha) || q.alpha < 0.0f || q.alpha > 1.0f)
            return false;
    }
    return true;
}

float dist (CordPoint a, CordPoint b) { return std::hypot (a.x - b.x, a.y - b.y); }
} // namespace

TEST (LivingEcology, ExplorersStayFiniteClearAndMoveForFifteenMinutes)
{
    const Patch patch;
    const EventSource none = [] (double, double, CordRect, std::vector<WorldEvent>&) {};
    std::vector<double> times;
    for (double t = 0.0; t <= 900.0; t += 2.5)
        times.push_back (t);
    for (int m = 1; m <= 15; ++m)
        for (const double d : { -0.01, 0.0, 0.01 })
            times.push_back (60.0 * m + d);
    std::sort (times.begin(), times.end());

    for (const auto kind : explorerKinds)
    {
        ASSERT_TRUE (isExplorer (kind));
        CritterState st;
        auto in = patch.input (kind);
        int movedMinutes = 0;
        std::set<long long> minutesMoved;
        CordPoint prev {};
        double prevT = 0.0;
        bool havePrev = false;
        float maxSpeed = 0.0f;
        for (const double t : times)
        {
            in.t = t;
            updateCritter (st, in, none);
            const auto& p = st.pose;
            ASSERT_TRUE (poseFinite (p)) << "kind " << int (kind) << " t=" << t;
            ASSERT_TRUE (particlesSane (st)) << "kind " << int (kind) << " t=" << t;
            if (! p.visible)
            {
                havePrev = false;
                continue;
            }
            for (const auto& bx : patch.boxes)
                EXPECT_FALSE (insideBox (p.at, bx)) << "kind " << int (kind) << " t=" << t;
            EXPECT_LE (p.speed, 1000.0f);
            if (havePrev && t > prevT)
            {
                const float d = dist (p.at, prev);
                if (d > 0.5f)
                    minutesMoved.insert (static_cast<long long> (t / 60.0));
                if (t - prevT <= 0.25)   // only the dense steps around the minute boundaries
                    maxSpeed = std::max (maxSpeed, d / static_cast<float> (t - prevT));
            }
            prev = p.at;
            prevT = t;
            havePrev = true;
        }
        movedMinutes = static_cast<int> (minutesMoved.size());
        EXPECT_GT (movedMinutes, 3) << "kind " << int (kind);
        EXPECT_LT (maxSpeed, 2000.0f) << "kind " << int (kind);   // no teleporting across a minute boundary
    }
}

TEST (LivingEcology, ExplorersRestDeterministicallyAtTimeZero)
{
    const Patch patch;
    const EventSource none = [] (double, double, CordRect, std::vector<WorldEvent>&) {};
    for (const auto kind : explorerKinds)
    {
        auto in = patch.input (kind);
        in.t = 0.0;
        CritterState a, b;
        updateCritter (a, in, none);
        updateCritter (b, in, none);
        ASSERT_TRUE (a.pose.visible) << "kind " << int (kind);
        EXPECT_EQ (a.pose.at.x, b.pose.at.x);
        EXPECT_EQ (a.pose.at.y, b.pose.at.y);
        EXPECT_EQ (a.pose.at.x, a.still.home.x);
        EXPECT_EQ (a.pose.at.y, a.still.home.y);
        EXPECT_EQ (a.pose.rest, 1.0f);
        EXPECT_EQ (a.pose.speed, 0.0f);
        EXPECT_EQ (a.particleCount, 0);
        EXPECT_EQ (a.pose.scanPhase, -1.0f);
        EXPECT_TRUE (poseFinite (a.pose));
        for (const auto& bx : patch.boxes)
            EXPECT_FALSE (insideBox (a.pose.at, bx));

        // After live motion, going back to 0 gives the same still frame
        for (const double t : { 5.0, 14.0, 23.5 })
        {
            in.t = t;
            updateCritter (a, in, none);
        }
        in.t = 0.0;
        updateCritter (a, in, none);
        EXPECT_EQ (a.pose.at.x, b.pose.at.x) << "kind " << int (kind);
        EXPECT_EQ (a.pose.at.y, b.pose.at.y);
        EXPECT_EQ (a.pose.heading, b.pose.heading);
        EXPECT_EQ (a.pose.rest, 1.0f);
        EXPECT_EQ (a.pose.speed, 0.0f);
        EXPECT_EQ (a.particleCount, 0);
        EXPECT_EQ (a.pose.scanPhase, -1.0f);

        // Time 60 starts the next minute where the first began
        CritterState c;
        in.t = 60.0;
        updateCritter (c, in, none);
        ASSERT_TRUE (c.pose.visible);
        EXPECT_LT (dist (c.pose.at, b.pose.at), 2.0f) << "kind " << int (kind);
        EXPECT_TRUE (poseFinite (c.pose));
    }
}

TEST (LivingEcology, SpinesOfInchwormAndJellyfishStayNearTheBody)
{
    const Patch patch;
    const EventSource none = [] (double, double, CordRect, std::vector<WorldEvent>&) {};
    for (const auto kind : { CritterKind::inchworm, CritterKind::jellyfish })
    {
        CritterState st;
        auto in = patch.input (kind);
        bool sawMoving = false, sawResting = false;
        for (double t = 0.0; t <= 300.0; t += 0.5)
        {
            in.t = t;
            updateCritter (st, in, none);
            if (! st.pose.visible)
                continue;
            const float limit = 3.0f * critterReach (kind, st.pose.scale) + 20.0f;
            for (const auto& s : st.pose.spine)
            {
                ASSERT_TRUE (finite (s)) << "t=" << t;
                EXPECT_LE (dist (s, st.pose.at), limit) << "kind " << int (kind) << " t=" << t;
            }
            (st.pose.rest > 0.99f ? sawResting : sawMoving) = true;
        }
        EXPECT_TRUE (sawMoving) << "kind " << int (kind);
        EXPECT_TRUE (sawResting) << "kind " << int (kind);
    }
}

TEST (LivingEcology, ExplorersHandleEmptyAndDegenerateInput)
{
    G empty;
    empty.rebuild ({}, {});
    const EventSource none = [] (double, double, CordRect, std::vector<WorldEvent>&) {};
    const float nan = std::nanf ("");
    for (const auto kind : explorerKinds)
    {
        CritterInput in;
        in.kind = kind;
        in.geo = &empty;
        in.signature = geometrySignature (empty);
        for (const CordRect view : { CordRect { 0.0f, 0.0f, 800.0f, 600.0f }, CordRect { 0.0f, 0.0f, 8.0f, 8.0f } })
        {
            in.view = view;
            for (const double t : { 0.0, 1.0, 59.99, 60.0, 60.01, 3599.0, std::numeric_limits<double>::quiet_NaN() })
            {
                CritterState st;
                in.t = t;
                updateCritter (st, in, none);
                if (st.pose.visible)
                    EXPECT_TRUE (poseFinite (st.pose)) << "kind " << int (kind) << " t=" << t;
                EXPECT_TRUE (particlesSane (st));
            }
        }
        in.view = { 0.0f, 0.0f, 800.0f, 600.0f };
        for (const float zoom : { 0.0f, -1.0f, nan })
        {
            CritterState st;
            in.zoom = zoom;
            in.t = 12.0;
            updateCritter (st, in, none);
            EXPECT_FALSE (st.pose.visible) << "zoom " << zoom;
            EXPECT_TRUE (particlesSane (st));
        }
        in.zoom = 1.0f;
        in.geo = nullptr;   // no geometry at all
        CritterState st;
        in.t = 30.0;
        updateCritter (st, in, none);
        if (st.pose.visible)
            EXPECT_TRUE (poseFinite (st.pose));
    }
}

TEST (LivingEcology, ExplorersAttenuateOnTheVisualsCanvas)
{
    const Patch patch;
    const EventSource none = [] (double, double, CordRect, std::vector<WorldEvent>&) {};
    for (const auto kind : explorerKinds)
    {
        for (const float motion : { 1.0f, 0.5f })
        {
            CritterState st;
            auto in = patch.input (kind);
            in.motion = motion;
            float peak = 0.0f;
            for (double t = 1.0; t <= 240.0; t += 0.75)
            {
                in.t = t;
                updateCritter (st, in, none);
                ASSERT_TRUE (poseFinite (st.pose)) << "kind " << int (kind) << " motion " << motion << " t=" << t;
                ASSERT_TRUE (particlesSane (st));
                for (const float v : { st.pose.pulse, st.pose.arch, st.pose.hop, st.pose.bob })
                {
                    EXPECT_LE (std::abs (v), 64.0f);
                    peak = std::max (peak, std::abs (v));
                }
            }
            EXPECT_TRUE (std::isfinite (peak));
        }
        // Nonsense motion falls back to something finite
        CritterState st;
        auto in = patch.input (kind);
        in.t = 31.0;
        in.motion = std::nanf ("");
        updateCritter (st, in, none);
        if (st.pose.visible)
            EXPECT_TRUE (poseFinite (st.pose));
    }
}

namespace
{
constexpr CritterKind allKinds[] { CritterKind::squirrel, CritterKind::moth, CritterKind::koi, CritterKind::jellyfish, CritterKind::guineaPig,
                                   CritterKind::inchworm, CritterKind::scoutRobot, CritterKind::cyberLadybug, CritterKind::surveyDrone };
const EventSource noEvents = [] (double, double, CordRect, std::vector<WorldEvent>&) {};
// A gap between box columns 0 and 1 and between rows 0 and 1 of Patch.
constexpr CordPoint clearPoint { 205.0f, 100.0f };

bool actionFinite (const CritterPose& p)
{
    return poseFinite (p) && finite (p.actionTarget) && finite (p.actionTangent) && std::isfinite (p.actionPhase) && std::isfinite (p.actionAge)
           && std::isfinite (p.actionDuration);
}
} // namespace

TEST (LivingEcology, SeededBiomeSwitchContinuity)
{
    const Patch patch;
    for (const auto kind : allKinds)
    {
        auto in = patch.input (kind);
        CritterState st;
        seedCritter (st, clearPoint, 0.5f);
        in.t = 24.5;
        updateCritter (st, in, noEvents);
        ASSERT_TRUE (st.pose.visible) << "kind " << int (kind);
        EXPECT_LT (dist (st.pose.at, clearPoint), 2.0f) << "kind " << int (kind);
        EXPECT_EQ (st.pose.alpha, 1.0f) << "kind " << int (kind);   // no fade blink
        EXPECT_TRUE (actionFinite (st.pose));
        EXPECT_TRUE (particlesSane (st));

        // Smooth afterwards: no teleport across 0.1 s steps, and it moves on in the end
        CordPoint prev = st.pose.at;
        float farthest = 0.0f;
        for (int i = 1; i <= 200; ++i)
        {
            in.t = 24.5 + 0.1 * i;
            updateCritter (st, in, noEvents);
            ASSERT_TRUE (actionFinite (st.pose)) << "kind " << int (kind) << " t=" << in.t;
            ASSERT_TRUE (particlesSane (st));
            EXPECT_EQ (st.pose.alpha, 1.0f) << "kind " << int (kind) << " t=" << in.t;
            EXPECT_LT (dist (st.pose.at, prev), 60.0f) << "kind " << int (kind) << " t=" << in.t;
            for (const auto& bx : patch.boxes)
                EXPECT_FALSE (insideBox (st.pose.at, bx)) << "kind " << int (kind) << " t=" << in.t;
            prev = st.pose.at;
            farthest = std::max (farthest, dist (prev, clearPoint));
        }
        EXPECT_GT (farthest, 5.0f) << "kind " << int (kind);   // roaming resumes

        // Seeded inside a box: nudged out of it
        CritterState inBox;
        seedCritter (inBox, { 110.0f, 57.0f }, 0.0f);
        in.t = 24.5;
        updateCritter (inBox, in, noEvents);
        ASSERT_TRUE (inBox.pose.visible) << "kind " << int (kind);
        for (const auto& bx : patch.boxes)
            EXPECT_FALSE (insideBox (inBox.pose.at, bx)) << "kind " << int (kind);

        // t = 0: a calm rest at the seeded point; unseeded stays on its own still home
        CritterState rest, plain, plain2;
        seedCritter (rest, clearPoint, 0.0f);
        in.t = 0.0;
        updateCritter (rest, in, noEvents);
        updateCritter (plain, in, noEvents);
        updateCritter (plain2, in, noEvents);
        ASSERT_TRUE (rest.pose.visible);
        EXPECT_LT (dist (rest.pose.at, clearPoint), 2.0f) << "kind " << int (kind);
        EXPECT_EQ (rest.pose.rest, 1.0f);
        EXPECT_EQ (rest.pose.speed, 0.0f);
        EXPECT_EQ (rest.particleCount, 0);
        EXPECT_EQ (plain.pose.at.x, plain2.pose.at.x);
        EXPECT_EQ (plain.pose.at.y, plain2.pose.at.y);
        if (isExplorer (kind))
            EXPECT_EQ (plain.pose.at.x, plain.still.home.x);
    }
    CritterState bad;
    seedCritter (bad, { std::nanf (""), 0.0f }, 0.0f);
    EXPECT_FALSE (bad.hasSeed);
}

TEST (LivingEcology, ClickToFeedFullLifecycle)
{
    const Patch patch;
    const CordPoint spots[] { { 205.0f, 100.0f }, { 205.0f, 230.0f }, { 395.0f, 100.0f }, { 395.0f, 230.0f }, { 585.0f, 100.0f } };
    for (const auto kind : allKinds)
        for (const double startT : { 10.0, 3599.0 })   // the second feeds across the clock wrap
        {
            auto in = patch.input (kind);
            CritterState st;
            in.t = startT;
            updateCritter (st, in, noEvents);
            ASSERT_TRUE (st.pose.visible) << "kind " << int (kind);

            // The queue holds maxFood; one more replaces the oldest
            for (int i = 0; i < CritterState::maxFood; ++i)
                ASSERT_TRUE (dropCritterFood (st, spots[i], startT));
            int active = 0;
            for (const auto& f : st.foods)
                active += f.active ? 1 : 0;
            EXPECT_EQ (active, CritterState::maxFood);
            ASSERT_TRUE (dropCritterFood (st, spots[4], startT + 0.5));
            active = 0;
            bool hasNew = false;
            for (const auto& f : st.foods)
            {
                active += f.active ? 1 : 0;
                hasNew = hasNew || (f.active && f.at.x == spots[4].x && f.at.y == spots[4].y);
            }
            EXPECT_EQ (active, CritterState::maxFood);
            EXPECT_TRUE (hasNew);
            EXPECT_FALSE (dropCritterFood (st, { std::nanf (""), 1.0f }, startT));

            bool sprinted = false, ate = false, rampedEat = false;
            CordPoint prev = st.pose.at;
            double t = startT;
            for (int i = 0; i < 2400; ++i)   // 4 minutes at 0.1 s
            {
                t = startT + 0.1 * i;
                in.t = std::fmod (t, 3600.0);
                updateCritter (st, in, noEvents);
                const auto& p = st.pose;
                ASSERT_TRUE (actionFinite (p)) << "kind " << int (kind) << " t=" << t;
                ASSERT_TRUE (particlesSane (st));
                for (int k = 0; k < CritterState::maxFood; ++k)
                    if (st.foods[static_cast<std::size_t> (k)].active)
                    {
                        EXPECT_TRUE (finite (foodCentre (st, kind, k, 1.0f)));
                        const float e = st.foods[static_cast<std::size_t> (k)].eaten;
                        EXPECT_GE (e, 0.0f);
                        EXPECT_LE (e, 1.0f);
                        if (p.action == CritterAction::eatFood && e > 0.2f && e < 0.9f)
                            rampedEat = true;
                    }
                sprinted = sprinted || p.action == CritterAction::sprintToFood;
                ate = ate || p.action == CritterAction::eatFood;
                if (p.visible)
                {
                    EXPECT_LT (dist (p.at, prev), 120.0f) << "kind " << int (kind) << " t=" << t;   // never teleports
                    for (const auto& bx : patch.boxes)
                        EXPECT_FALSE (insideBox (p.at, bx)) << "kind " << int (kind) << " t=" << t;
                }
                prev = p.at;
            }
            EXPECT_TRUE (sprinted) << "kind " << int (kind);
            EXPECT_TRUE (ate) << "kind " << int (kind);
            EXPECT_TRUE (rampedEat) << "kind " << int (kind);
            for (const auto& f : st.foods)
                EXPECT_FALSE (f.active) << "kind " << int (kind) << " start " << startT;   // all consumed
            EXPECT_EQ (st.pose.action, CritterAction::roam) << "kind " << int (kind);
        }
}

TEST (LivingEcology, ObjectAndCableInspections)
{
    const Patch patch;
    for (const auto kind : allKinds)
    {
        auto in = patch.input (kind);
        bool box = false, cable = false;
        // Different homes (a hand-over point each) see different boxes and cables
        for (const CordPoint seed : { CordPoint { 205.0f, 100.0f }, { 205.0f, 230.0f }, { 395.0f, 100.0f }, { 395.0f, 230.0f }, { 585.0f, 300.0f },
                                      { 300.0f, 330.0f }, { 700.0f, 100.0f }, { 120.0f, 120.0f } })
        {
            CritterState st;
            seedCritter (st, seed, 0.0f);
            for (double t = 24.5; t <= 24.5 + 480.0 && ! (box && cable); t += 0.25)
            {
                in.t = t;
                updateCritter (st, in, noEvents);
                const auto& p = st.pose;
                ASSERT_TRUE (actionFinite (p)) << "kind " << int (kind) << " t=" << t;
                ASSERT_TRUE (particlesSane (st));
                if (p.action != CritterAction::inspectBox && p.action != CritterAction::inspectCable)
                    continue;
                EXPECT_NEAR (std::hypot (p.actionTangent.x, p.actionTangent.y), 1.0f, 1.0e-3f) << "kind " << int (kind) << " t=" << t;
                EXPECT_GE (p.actionAge, 0.0f);
                box = box || p.action == CritterAction::inspectBox;
                cable = cable || p.action == CritterAction::inspectCable;
            }
            if (box && cable)
                break;
        }
        EXPECT_TRUE (box) << "kind " << int (kind);
        EXPECT_TRUE (cable) << "kind " << int (kind);
    }
}

TEST (LivingEcology, CriticallyDampedSpring)
{
    for (const CordPoint target : { CordPoint { 100.0f, 0.0f }, CordPoint { 60.0f, -40.0f } })
    {
        CordPoint pos { 0.0f, 0.0f }, vel {};
        float prev = dist (pos, target);
        for (int i = 0; i < 300; ++i)
        {
            pos = stepCriticallyDamped (pos, target, vel, 8.0f, 1.0f / 60.0f);
            ASSERT_TRUE (finite (pos) && finite (vel));
            const float d = dist (pos, target);
            EXPECT_LE (d, prev + 1.0e-4f);   // monotonic, so no overshoot
            // Never crosses the target along the start direction
            EXPECT_GE (pos.x * target.x + pos.y * target.y, -1.0e-3f);
            EXPECT_LE (pos.x * target.x + pos.y * target.y, target.x * target.x + target.y * target.y + 1.0e-2f);
            prev = d;
        }
        EXPECT_LT (prev, 0.01f);
    }

    const CordPoint start { 3.0f, 4.0f }, target { 10.0f, -2.0f };
    for (const float dt : { 0.0f, 1.0e-9f, 1.0e-4f, 1.0e6f, -1.0f, std::numeric_limits<float>::infinity(), std::nanf ("") })
    {
        CordPoint vel { 1.0f, 1.0f };
        const auto out = stepCriticallyDamped (start, target, vel, 6.0f, dt);
        EXPECT_TRUE (finite (out) && finite (vel)) << "dt " << dt;
        EXPECT_LE (dist (out, target), dist (start, target) + 1.0e-3f) << "dt " << dt;
    }
    {
        CordPoint vel {};
        EXPECT_LT (dist (stepCriticallyDamped (start, target, vel, 6.0f, 1.0e6f), target), 1.0e-3f);   // huge dt lands on it
    }
    for (const float omega : { 0.0f, -3.0f, std::nanf (""), std::numeric_limits<float>::infinity() })
    {
        CordPoint vel {};
        const auto out = stepCriticallyDamped (start, target, vel, omega, 0.1f);
        EXPECT_TRUE (finite (out) && finite (vel)) << "omega " << omega;
        EXPECT_EQ (out.x, start.x);
        EXPECT_EQ (out.y, start.y);
    }
    CordPoint vel { 2.0f, 2.0f };
    const float nan = std::nanf ("");
    EXPECT_TRUE (finite (stepCriticallyDamped ({ nan, 0.0f }, target, vel, 6.0f, 0.1f)));
    EXPECT_TRUE (finite (vel));
    vel = { nan, 0.0f };
    EXPECT_TRUE (finite (stepCriticallyDamped (start, target, vel, 6.0f, 0.1f)));
    EXPECT_TRUE (finite (vel));
}

// A box dragged about far from the animal, its cables with it, changes nothing for the animal: every
// pose is the one it has with the patch left alone.
TEST (LivingEcology, EditsElsewhereDontDisturbTheAnimal)
{
    for (const auto kind : allKinds)
    {
        Patch still, edited;
        // Off on its own to the right, out of any animal's reach, wired to the patch's right column
        for (auto* p : { &still, &edited })
        {
            p->boxes.push_back (box ("far", 1500.0f, 40.0f, 140.0f));
            p->boxes.push_back (box ("far2", 1500.0f, 400.0f, 140.0f));
            p->geo.rebuild (p->boxes, { { "far", 0, "far2", 0 } });
        }
        CritterState a, b;
        seedCritter (a, { 205.0f, 230.0f }, 0.0f);
        seedCritter (b, { 205.0f, 230.0f }, 0.0f);
        auto inA = still.input (kind), inB = edited.input (kind);
        for (int i = 1; i <= 3600; ++i)  // two minutes at 30 a second
        {
            inA.t = inB.t = 10.0 + i / 30.0;
            auto far = edited.boxes[16];
            far.bounds.x += 40.0f * std::sin (static_cast<float> (i) * 0.05f);
            edited.geo.updateBoxes ({ far });
            inB.signature = geometrySignature (edited.geo);
            updateCritter (a, inA, noEvents);
            updateCritter (b, inB, noEvents);
            ASSERT_EQ (a.pose.at.x, b.pose.at.x) << "kind " << int (kind) << " frame " << i;
            ASSERT_EQ (a.pose.at.y, b.pose.at.y) << "kind " << int (kind) << " frame " << i;
            ASSERT_EQ (a.pose.heading, b.pose.heading) << "kind " << int (kind) << " frame " << i;
        }
    }
}

// Boxes dragged at, over and round the animal, and cables sweeping past it: it makes way, but never
// jumps nor blinks from one frame to the next, and it walks on afterwards.
TEST (LivingEcology, DraggedBoxesNeverMakeTheAnimalJump)
{
    for (const auto kind : allKinds)
        for (const CordPoint seed : { CordPoint { 205.0f, 100.0f }, { 395.0f, 230.0f }, { 300.0f, 330.0f } })
            for (const int start : { 15, 200, 500, 900 })
            {
                Patch patch;
                CritterState st;
                seedCritter (st, seed, 0.0f);
                auto in = patch.input (kind);
                CritterPose prev;
                CordPoint resumed {};
                float walked = 0.0f;
                for (int i = 0; i < start + 900; ++i)
                {
                    in.t = 24.5 + i / 30.0;
                    if (i >= start && i < start + 90)
                    {
                        // Held by the pointer: from above left of where it was when the drag began, across
                        // it, then in a small circle over it
                        const int f = i - start;
                        if (f == 0)
                            resumed = st.pose.at;
                        auto& b = patch.boxes[5];
                        const float turn = static_cast<float> (f) * 0.15f;
                        const CordPoint c = f < 45 ? CordPoint { resumed.x - 160.0f + 4.0f * static_cast<float> (f), resumed.y - 90.0f + 2.0f * static_cast<float> (f) }
                                                   : CordPoint { resumed.x + 30.0f * std::cos (turn), resumed.y + 30.0f * std::sin (turn) };
                        b.bounds.x = std::round (c.x - 70.0f);
                        b.bounds.y = std::round (c.y - 17.0f);
                        patch.geo.updateBoxes ({ b });
                        in.signature = geometrySignature (patch.geo);
                    }
                    updateCritter (st, in, noEvents);
                    const auto& p = st.pose;
                    ASSERT_TRUE (actionFinite (p)) << "kind " << int (kind) << " frame " << i;
                    ASSERT_TRUE (p.visible);
                    ASSERT_EQ (p.alpha, 1.0f) << "kind " << int (kind) << " start " << start << " frame " << i;
                    if (i > 0)
                    {
                        const float step = dist (p.at, prev.at);
                        ASSERT_LT (step, 12.0f) << "kind " << int (kind) << " start " << start << " frame " << i;
                        if (i > start + 90)
                            walked += step;
                    }
                    prev = p;
                }
                EXPECT_GT (walked, 5.0f) << "kind " << int (kind) << " start " << start;
            }
}

// At rest (Reduce Motion) it keeps its place while boxes move elsewhere, and leaves it to a box.
TEST (LivingEcology, TheStillAnimalKeepsItsPlaceThroughEdits)
{
    for (const auto kind : allKinds)
    {
        Patch patch;
        CritterState st;
        auto in = patch.input (kind);
        updateCritter (st, in, noEvents);
        ASSERT_TRUE (st.pose.visible);
        const auto home = st.pose.at;
        auto& b = patch.boxes[dist (home, { 110.0f, 57.0f }) > 300.0f ? 0 : 15];
        const auto was = b.bounds;
        for (int i = 1; i <= 10; ++i)
        {
            b.bounds.x = was.x + static_cast<float> (2 * i);
            patch.geo.updateBoxes ({ b });
            in.signature = geometrySignature (patch.geo);
            updateCritter (st, in, noEvents);
            EXPECT_EQ (st.pose.at.x, home.x) << "kind " << int (kind);
            EXPECT_EQ (st.pose.at.y, home.y) << "kind " << int (kind);
        }
        b.bounds.x = home.x - 70.0f;
        b.bounds.y = home.y - 17.0f;
        patch.geo.updateBoxes ({ b });
        in.signature = geometrySignature (patch.geo);
        updateCritter (st, in, noEvents);
        EXPECT_FALSE (insideBox (st.pose.at, b)) << "kind " << int (kind);
    }
}

// The koi turns, whatever it does (strolls, stops, inspections, sprints, meals, boxes dragged at it):
// no part of its body flips to the other side from one frame to the next.
TEST (LivingEcology, KoiTurnsInsteadOfFlipping)
{
    for (const CordPoint seed : { CordPoint { 205.0f, 100.0f }, { 395.0f, 230.0f }, { 300.0f, 330.0f }, { 585.0f, 300.0f } })
    {
        Patch patch;
        CritterState st;
        seedCritter (st, seed, 0.0f);
        auto in = patch.input (CritterKind::koi);
        CritterPose prev;
        float turned = 0.0f, across = 0.0f, up = 0.0f;
        bool box = false, cable = false, ate = false;
        for (int i = 0; i < 30 * 300; ++i)  // five minutes at 30 a second
        {
            in.t = 24.5 + i / 30.0;
            if (i % 2700 == 2000)
                dropCritterFood (st, { 395.0f, 100.0f }, in.t);
            if (i > 5000 && i < 5100)
            {
                patch.boxes[5].bounds.x += i < 5050 ? 3.0f : -3.0f;
                patch.geo.updateBoxes ({ patch.boxes[5] });
                in.signature = geometrySignature (patch.geo);
            }
            updateCritter (st, in, noEvents);
            const auto& p = st.pose;
            ASSERT_TRUE (actionFinite (p)) << i;
            box = box || p.action == CritterAction::inspectBox;
            cable = cable || p.action == CritterAction::inspectCable;
            ate = ate || p.action == CritterAction::eatFood;
            EXPECT_NEAR (dist (p.spine[0], p.at), 0.0f, 0.01f + dist ({}, st.slip.at)) << i;
            if (i > 0)
            {
                const float turn = std::remainder (p.heading - prev.heading, tau);
                ASSERT_LT (std::abs (turn), 0.45f) << "seed " << seed.x << " frame " << i << " action " << int (p.action);
                for (std::size_t j = 0; j < p.spine.size(); ++j)
                    ASSERT_LT (dist (p.spine[j], prev.spine[j]), 12.0f) << "seed " << seed.x << " frame " << i << " station " << j;
                turned += std::abs (turn);
            }
            // Under way it swims the way it goes
            if (p.action == CritterAction::roam && p.speed > 10.0f && ! st.slip.active)
            {
                across += 1.0f;
                const CordPoint v { p.at.x - prev.at.x, p.at.y - prev.at.y };
                up += v.x * std::cos (p.heading) + v.y * std::sin (p.heading) > 0.0f ? 1.0f : 0.0f;
            }
            prev = p;
        }
        EXPECT_TRUE (ate);
        EXPECT_TRUE (box || cable);
        EXPECT_GT (turned, 1.0f);
        EXPECT_GT (up, 0.85f * across) << "seed " << seed.x;
    }
}

// Food dropped on any empty spot is eaten: behind other boxes, in narrow gaps, in a closed pocket.
TEST (LivingEcology, FoodIsReachedWhereverItIsDropped)
{
    Patch patch;
    // A tight cluster: 12 u between columns, 8 u between rows; and a pocket with boxes all round
    patch.boxes.clear();
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 3; ++c)
            patch.boxes.push_back (box ("t" + std::to_string (r * 3 + c), 300.0f + 92.0f * static_cast<float> (c), 150.0f + 42.0f * static_cast<float> (r), 80.0f));
    patch.boxes.push_back (box ("n", 40.0f, 400.0f, 120.0f));
    patch.boxes.push_back (box ("s", 40.0f, 474.0f, 120.0f));
    patch.boxes.push_back (box ("w", 10.0f, 400.0f, 32.0f, 108.0f));
    patch.boxes.push_back (box ("e", 158.0f, 400.0f, 32.0f, 108.0f));
    patch.geo.rebuild (patch.boxes, {});
    const CordPoint spots[] { { 386.0f, 250.0f }, { 340.0f, 188.0f }, { 478.0f, 272.0f }, { 100.0f, 454.0f }, { 5.0f, 5.0f }, { 895.0f, 555.0f }, { 440.0f, 330.0f } };
    for (const auto kind : allKinds)
        for (const auto spot : spots)
        {
            auto in = patch.input (kind);
            CritterState st;
            in.t = 10.0;
            updateCritter (st, in, noEvents);
            ASSERT_TRUE (st.pose.visible);
            ASSERT_TRUE (dropCritterFood (st, spot, in.t));
            bool ate = false;
            CordPoint prev = st.pose.at;
            for (int i = 1; i <= 30 * 90; ++i)
            {
                in.t = 10.0 + i / 30.0;
                updateCritter (st, in, noEvents);
                ASSERT_TRUE (actionFinite (st.pose));
                ASSERT_LT (dist (st.pose.at, prev), 12.0f) << "kind " << int (kind) << " spot " << spot.x << " " << spot.y << " frame " << i;
                prev = st.pose.at;
                if (st.pose.action == CritterAction::eatFood)
                {
                    ate = true;
                    EXPECT_LT (dist (st.pose.actionTarget, spot), 14.0f) << "kind " << int (kind) << " spot " << spot.x << " " << spot.y;
                }
            }
            EXPECT_TRUE (ate) << "kind " << int (kind) << " spot " << spot.x << " " << spot.y;
            EXPECT_FALSE (anyFood (st));
            EXPECT_GT (dist (st.pose.at, spot), kind == CritterKind::inchworm ? 20.0f : 40.0f) << "it stayed there: kind " << int (kind) << " spot " << spot.x << " " << spot.y;
        }
}

// Where the view follows it (the deepest zoom) it treks across the patch, with no jump from one
// minute to the next; below that it uses the view it is in, and stays there.
TEST (LivingEcology, TreksAcrossThePatch)
{
    for (const auto kind : allKinds)
        for (const bool follow : { true, false })
        {
            const Patch patch;
            auto in = patch.input (kind);
            CritterState st;
            seedCritter (st, clearPoint, 0.0f);
            if (follow)
            {
                in.zoom = 4.0f;
                in.view = { clearPoint.x - 150.0f, clearPoint.y - 95.0f, 300.0f, 190.0f };
            }
            float x0 = 1.0e9f, x1 = -1.0e9f, y0 = 1.0e9f, y1 = -1.0e9f, scrolled = 0.0f;
            CordPoint prev = clearPoint;
            for (int i = 0; i < 30 * 600; ++i)
            {
                in.t = 24.5 + i / 30.0;
                updateCritter (st, in, noEvents);
                const auto& p = st.pose;
                ASSERT_TRUE (p.visible);
                ASSERT_TRUE (actionFinite (p));
                ASSERT_EQ (p.alpha, 1.0f) << "kind " << int (kind) << " follow " << follow << " frame " << i;
                ASSERT_LT (dist (p.at, prev), 6.0f) << "kind " << int (kind) << " follow " << follow << " frame " << i;
                for (const auto& b : patch.boxes)
                    ASSERT_FALSE (insideBox (p.at, b)) << "kind " << int (kind) << " follow " << follow << " frame " << i;
                prev = p.at;
                x0 = std::min (x0, p.at.x), x1 = std::max (x1, p.at.x), y0 = std::min (y0, p.at.y), y1 = std::max (y1, p.at.y);
                if (follow)
                {
                    // As the canvas: the animal is kept off the outer fifth of the view
                    const float x = std::clamp (in.view.x, p.at.x - 240.0f, p.at.x - 60.0f), y = std::clamp (in.view.y, p.at.y - 152.0f, p.at.y - 38.0f);
                    scrolled += dist ({ x, y }, { in.view.x, in.view.y });
                    in.view.x = x;
                    in.view.y = y;
                }
                else
                {
                    ASSERT_TRUE (contains (in.view, p.at)) << "kind " << int (kind) << " frame " << i << " at " << p.at.x << " " << p.at.y;
                }
            }
            RecordProperty (std::string (nameOf (kind)) + (follow ? "_follow" : "_view"), std::to_string (x1 - x0) + " x " + std::to_string (y1 - y0) + " scrolled " + std::to_string (scrolled));
            EXPECT_GT (x1 - x0, 350.0f) << "kind " << int (kind) << " follow " << follow;
            EXPECT_GT (y1 - y0, 200.0f) << "kind " << int (kind) << " follow " << follow;
            if (follow)
                EXPECT_GT (scrolled, 600.0f) << "kind " << int (kind);  // in ten minutes
        }
}
} // namespace tubarig
