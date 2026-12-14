// SPDX-License-Identifier: GPL-2.0-or-later
// LFO phase retrigger on a grid (both variants): Retrigger Off | Every | Once, Retrig grid
// 1/4 | 1/2 | Bar, for dotted (and other) rates that don't divide the bar.
#include "NodeRunner.h"
#include "engine/blocks/Modulators/JbLfoBlock.h"
#include "engine/dsp/TempoSync.h"
#include "engine/graph/RigEdits.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace tubarig;
using tubarig::test::NodeRunner;

namespace
{
constexpr double sr = 48000.0;
constexpr std::size_t beat = 24000;  // 120 BPM at 48 kHz
constexpr float dotted8 = 10.0f;     // the subdivision table's 1/8. (0.75 beats)
constexpr float every = 1.0f, once = 2.0f;
constexpr float gridQuarter = 0.0f, gridHalf = 1.0f, gridBar = 2.0f;

std::vector<float> silence (std::size_t n) { return std::vector<float> (n); }

/** A synced Classic Saw Up: the raw phase, 0..1. */
NodeRunner classicSaw (float subdiv, float retrigger, float grid, int block = 64)
{
    return NodeRunner ("LFO", "Classic",
                       { { "shape", 3.0f }, { "sync", 1.0f }, { "subdiv", subdiv }, { "retrigger", retrigger }, { "retrig_grid", grid } },
                       sr, block);
}

double maxDiff (const std::vector<float>& v, std::size_t a, std::size_t b, std::size_t len)
{
    double m = 0.0;
    for (std::size_t i = 0; i < len; ++i)
        m = std::max (m, std::abs (static_cast<double> (v[a + i]) - static_cast<double> (v[b + i])));
    return m;
}

double frac (double x) { return x - std::floor (x); }
} // namespace

//==============================================================================
TEST (LfoRetrigger, GridLinesCountFromEachBarLine)
{
    using G = tempo::RetriggerGrid;
    // 1/2 in 3/4: beats 0 and 2 of each bar
    EXPECT_DOUBLE_EQ (G::lineStart (1.9, 3.0, 2.0), 0.0);
    EXPECT_DOUBLE_EQ (G::lineStart (2.5, 3.0, 2.0), 2.0);
    EXPECT_DOUBLE_EQ (G::lineStart (3.2, 3.0, 2.0), 3.0);
    EXPECT_DOUBLE_EQ (G::lineStart (5.0, 3.0, 2.0), 5.0);
    // Bar in 3/4, 1/4 in 4/4
    EXPECT_DOUBLE_EQ (G::lineStart (5.9, 3.0, 3.0), 3.0);
    EXPECT_DOUBLE_EQ (G::lineStart (6.0, 3.0, 3.0), 6.0);
    EXPECT_DOUBLE_EQ (G::lineStart (6.99, 4.0, 1.0), 6.0);

    // Through a block in 3/4 at 1/2: restarts on beats 2, 3, 5, 6, 8, 9 (each once)
    NodeRunner r = classicSaw (dotted8, every, gridHalf);
    r.tempoClock.setBeatsPerBar (3);
    const auto out = r.run (silence (beat * 10));
    for (const std::size_t b : { 2u, 3u, 5u, 6u, 8u, 9u })
        EXPECT_LT (out[b * beat + 240], 0.02f) << b;  // 5 ms after the line: near the start
    for (const std::size_t b : { 4u, 7u })  // not a line: 1 beat (1 1/3 cycles) after one
        EXPECT_NEAR (out[b * beat + 240], 1.0 / 3.0 + 240.0 / 18000.0, 0.01) << b;
}

TEST (LfoRetrigger, ClassicEveryRepeatsADottedPatternEachSpan)
{
    for (const int block : { 1, 64, 333 })
        for (const float grid : { gridQuarter, gridHalf, gridBar })
        {
            const std::size_t span = grid == gridQuarter ? beat : grid == gridHalf ? 2 * beat : 4 * beat;
            NodeRunner r = classicSaw (dotted8, every, grid, block);
            const auto out = r.run (silence (beat * 13));
            // Before each line: the span's cycles; just after it, back near 0
            for (std::size_t line = span; line + span <= out.size(); line += span)
            {
                const double lineBeats = static_cast<double> (span) / static_cast<double> (beat);
                EXPECT_NEAR (out[line - 1], frac (lineBeats / 0.75 - 1.0 / 18000.0), 2e-3) << block << " " << grid << " " << line;
                EXPECT_NEAR (out[line + 480], 480.0 / 18000.0, 1e-3) << block << " " << grid << " " << line;
            }
            // The same pattern every span (past the de-click). The saw's wraps fall exactly on a
            // sample here, so rounding can move one by a sample (its de-click differs by < 0.02)
            EXPECT_LT (maxDiff (out, span + 240, 2 * span + 240, span - 480), 0.03) << block << " " << grid;
        }

    // Off: a dotted eighth doesn't repeat each half note
    NodeRunner off = classicSaw (dotted8, 0.0f, gridHalf);
    const auto free = off.run (silence (beat * 6));
    EXPECT_GT (maxDiff (free, 2 * beat + 240, 4 * beat + 240, 2 * beat - 480), 0.2);
}

TEST (LfoRetrigger, ClassicFreeRunningRestartsOnTheLine)
{
    // Free 0.7 Hz saw (sync off), Every on a 1/2 grid: back to 0 on beats 2, 4, ... (a second apart)
    NodeRunner r ("LFO", "Classic", { { "shape", 3.0f }, { "rate_hz", 0.7f }, { "retrigger", every }, { "retrig_grid", gridHalf } }, sr, 64);
    const auto out = r.run (silence (beat * 9));
    for (const std::size_t b : { 2u, 4u, 6u, 8u })
    {
        EXPECT_NEAR (out[b * beat - 1], 0.7, 2e-3) << b;  // a whole second since the last restart
        EXPECT_NEAR (out[b * beat + 480], 0.007, 1e-3) << b;
    }
}

TEST (LfoRetrigger, OnceRestartsOnTheNextLineOnly)
{
    for (const char* variant : { "Classic", "JB" })
    {
        const bool jb = std::string (variant) == "JB";
        NodeRunner r = jb ? NodeRunner ("LFO", "JB", { { "subdiv", dotted8 }, { "retrig_grid", gridHalf } }, sr, 64)
                          : classicSaw (dotted8, 0.0f, gridHalf);
        // The wave from a restart at `from` (beats), at sample s
        const auto expected = [&] (std::size_t s, double from)
        {
            const double p = frac ((static_cast<double> (s) / static_cast<double> (beat) - from) / 0.75);
            return jb ? JbLfoBlock::evalWave (p, 0.0, 0.0, 0.0) : p;
        };

        // Picked at 1.12 beats (a block start), it waits for beat 2, then never again
        constexpr std::size_t picked = 26880;
        r.run (silence (picked));
        r.set ("retrigger", once);
        const auto a = r.run (silence (6 * beat - picked));  // to beat 6
        const auto at = [&] (std::size_t s) { return static_cast<double> (a[s - picked]); };
        EXPECT_NEAR (at (2 * beat - 1), expected (2 * beat - 1, 0.0), 2e-3) << variant;
        for (const std::size_t s : { 2 * beat + 480, 3 * beat, 4 * beat + 480, 5 * beat + 480 })
            EXPECT_NEAR (at (s), expected (s, 2.0), 2e-3) << variant << " " << s;

        // Still Once: nothing. Off, then Once again: the next line (beat 8)
        r.set ("retrigger", 0.0f);
        r.run (silence (64));
        r.set ("retrigger", once);
        const auto b = r.run (silence (4 * beat - 64));  // to beat 10
        const auto bt = [&] (std::size_t s) { return static_cast<double> (b[s - 6 * beat - 64]); };
        EXPECT_NEAR (bt (8 * beat - 1), expected (8 * beat - 1, 2.0), 2e-3) << variant;
        EXPECT_NEAR (bt (8 * beat + 480), expected (8 * beat + 480, 8.0), 2e-3) << variant;
        EXPECT_NEAR (bt (10 * beat - 1), expected (10 * beat - 1, 8.0), 2e-3) << variant;

        // Loaded (or swapped in) as Once: not armed
        NodeRunner loaded = jb ? NodeRunner ("LFO", "JB", { { "subdiv", dotted8 }, { "retrigger", once } }, sr, 64)
                               : classicSaw (dotted8, once, gridBar);
        const auto l = loaded.run (silence (5 * beat));
        const double l4 = static_cast<double> (l[4 * beat + 480]);
        EXPECT_NEAR (l4, expected (4 * beat + 480, 0.0), 2e-3) << variant;
    }
}

TEST (LfoRetrigger, JbEveryRestartsTheGrid)
{
    for (const int block : { 1, 64, 333 })
    {
        NodeRunner r ("LFO", "JB", { { "subdiv", dotted8 }, { "morph", 40.0f }, { "retrigger", every }, { "retrig_grid", gridHalf } }, sr, block);
        const auto out = r.run (silence (beat * 9));
        // Each half-note span plays the grid counted from its line (past the 2.5 ms de-click)
        for (std::size_t line = 2 * beat; line + 2 * beat <= out.size(); line += 2 * beat)
        {
            double worst = 0.0;
            for (std::size_t s = line + 240; s < line + 2 * beat; ++s)
            {
                const double p = frac (static_cast<double> (s - line) / static_cast<double> (beat) / 0.75);
                worst = std::max (worst, std::abs (static_cast<double> (out[s]) - JbLfoBlock::evalWave (p, 0.4, 0.0, 0.0)));
            }
            EXPECT_LT (worst, 1e-4) << block << " " << line;
        }
        // The de-click: no step at the line bigger than the wave's own
        float step = 0.0f;
        for (std::size_t s = 2 * beat - 10; s < 2 * beat + 240; ++s)
            step = std::max (step, std::abs (out[s] - out[s - 1]));
        EXPECT_LT (step, 0.02f) << block;
    }
}

TEST (LfoRetrigger, JbRetriggerSnapsARelock)
{
    // Accel throws it off the grid; back at 0 it would hold 200 ms, then re-lock slowly.
    // Every on a 1/4 grid snaps it onto the restarted grid at the next beat line.
    NodeRunner r ("LFO", "JB", { { "subdiv", 5.0f }, { "accel", 60.0f } }, sr, 64);
    r.run (silence (beat / 2 * 3));  // 0.75 s
    r.set ("accel", 0.0f);
    r.run (silence (2400));  // 50 ms: holding
    auto& node = dynamic_cast<JbLfoBlock&> (r.getNode());
    ASSERT_TRUE (node.isUnlocked());
    r.set ("retrigger", every);
    r.set ("retrig_grid", gridQuarter);
    r.run (silence (beat * 2 - beat / 2 * 3 - 2400 + 480));  // past beat 2
    EXPECT_FALSE (node.isUnlocked());
    EXPECT_NEAR (node.getPhaseError(), 0.0, 1e-9);
}

TEST (LfoRetrigger, ParamsSharedByBothVariants)
{
    for (const char* variant : { "Classic", "JB" })
    {
        const auto* e = findCatalogEntry ("LFO", variant);
        ASSERT_NE (e, nullptr);
        const ParamSpec* r = nullptr;
        const ParamSpec* g = nullptr;
        for (const auto& p : e->params)
        {
            if (std::string (p.id) == "retrigger")
                r = &p;
            if (std::string (p.id) == "retrig_grid")
                g = &p;
        }
        ASSERT_NE (r, nullptr) << variant;
        ASSERT_NE (g, nullptr) << variant;
        EXPECT_STREQ (r->role, "retrigger");
        EXPECT_STREQ (g->role, "retrig_grid");
        EXPECT_STREQ (g->choices, "1/4|1/2|Bar");
        EXPECT_EQ (g->def, 2.0f);
        EXPECT_EQ (std::string (r->choices).rfind ("Off|Every|Once", 0), 0u) << variant;
    }
}
