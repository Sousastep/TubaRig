// SPDX-License-Identifier: GPL-2.0-or-later
// The Loopers' `fx` and `mod fx` inlets (SousaFX's timefxbypass, engine/dsp/LoopFxGuard.h):
// effects still sounding when a recording starts are heard but stay out of the loop.
#include "engine/core/Looper.h"
#include "engine/graph/BlockRegistry.h"
#include "engine/tempo/TempoClock.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

using namespace tubarig;

namespace
{
constexpr double pi = 3.141592653589793;
constexpr double sr = 48000.0;
constexpr double exactBpm = 175.78125;  // a 4/4 bar is exactly 65536 samples (LooperTests)
constexpr std::int64_t bar = 65536;
using Signal = std::function<float (std::int64_t)>;

float sine (std::int64_t s, double hz, double amp) { return static_cast<float> (amp * std::sin (2.0 * pi * hz * static_cast<double> (s) / sr)); }
float tuba (std::int64_t s) { return sine (s, 110.0, 0.3); }
float none (std::int64_t) { return 0.0f; }

/** A two-bar Looper with everything wired: `in` and `fx`, each with its modulation. */
struct FxRun
{
    FxRun (const char* variant, int blockSize) : block (blockSize)
    {
        node = BlockRegistry::getInstance().create ("Looper", variant);
        const bool overdub = std::string (variant) == "Overdub";
        set ("looper_length", 2.0f);
        if (overdub)
            set ("quantize", 0.0f);
        node->prepareNode (sr, block);
        node->prepareInput (1);
        node->prepareInput (3);
        clock.prepare (sr);
        clock.setBpm (exactBpm);
        for (int p = 0; p < 4; ++p)
        {
            ins[p].allocate (p % 2 == 0 ? 2 : 1, block);
            outs[p].allocate (p < 2 ? 2 : 1, block);
        }
    }

    void set (const char* id, float v) { node->setParam (node->findParam (id), v); }
    LooperState state() { return dynamic_cast<LooperSource&> (*node).getLooperStatus().state; }

    void runTo (std::int64_t to)
    {
        while (pos < to)
        {
            const int n = static_cast<int> (std::min<std::int64_t> (block, to - pos));
            AudioPorts audio;
            for (int p = 0; p < 4; ++p)
            {
                const auto& source = p == 0 ? in : p == 1 ? mod : p == 2 ? fx : modFx;
                for (int ch = 0; ch < ins[p].getNumChannels(); ++ch)
                    for (int i = 0; i < n; ++i)
                        ins[p].channel (ch)[i] = source (pos + i);
                audio.inputs[p] = &ins[p];
                audio.connected[p] = true;
                audio.outputs[p] = &outs[p];
            }
            audio.numInputs = audio.numOutputs = 4;
            ControlPorts control;
            ctx = clock.advance (n);
            control.tempo = &ctx;
            node->processNode (audio, control, n);
            for (int p = 0; p < 4; ++p)
                out[p].insert (out[p].end(), outs[p].channel (0), outs[p].channel (0) + n);
            pos += n;
        }
    }

    void press (std::int64_t at)
    {
        runTo (at);
        set ("button", 1.0f);
        runTo (at + 2400);
        set ("button", 0.0f);
    }

    Signal in = tuba, mod = none, fx = none, modFx = none;
    int block;
    EffectNodePtr node;
    TempoClock clock;
    TempoContext ctx;
    ChannelBuffer ins[4], outs[4];
    std::vector<float> out[4];  // dry, loop, mod dry, mod wet
    std::int64_t pos = 0;
};

void expectSame (const std::vector<float>& a, const std::vector<float>& b, std::int64_t from, std::int64_t to, const char* what)
{
    for (auto i = static_cast<std::size_t> (from); i < static_cast<std::size_t> (to); ++i)
        ASSERT_NEAR (a[i], b[i], 1.0e-5f) << what << ", sample " << i;
}

float peak (const std::vector<float>& v, std::int64_t from, std::int64_t to)
{
    float m = 0.0f;
    for (auto i = static_cast<std::size_t> (from); i < static_cast<std::size_t> (to); ++i)
        m = std::max (m, std::abs (v[i]));
    return m;
}

template <typename Test>
void forBoth (Test&& test)
{
    for (const char* variant : { "Dual-head", "Overdub" })
        for (const int block : { 64, 333 })
        {
            SCOPED_TRACE (std::string (variant) + ", block " + std::to_string (block));
            test (variant, block);
        }
}

constexpr std::int64_t start = 20000;
} // namespace

TEST (LooperFx, WhatSoundedBeforeThePressStaysOutUntilSilent)
{
    forBoth ([] (const char* variant, int block)
    {
        // A stutter held into the first half bar, and a new one in the second bar
        const std::int64_t stopped = start + bar / 2, again = start + bar + 10000;
        const auto stutter = [=] (std::int64_t s) { return s < stopped || (s >= again && s < again + 20000) ? sine (s, 370.0, 0.4) : 0.0f; };
        const auto wobble = [=] (std::int64_t s) { return s < stopped || (s >= again && s < again + 20000) ? 0.6f : 0.0f; };

        FxRun guarded (variant, block), without (variant, block);
        guarded.fx = stutter;
        guarded.modFx = wobble;
        for (auto* r : { &guarded, &without })
        {
            r->press (start);
            r->runTo (start + 4 * bar - 100);
        }

        // Always heard, on both dry outlets
        for (std::int64_t s = 0; s < guarded.pos; ++s)
        {
            ASSERT_NEAR (guarded.out[0][static_cast<std::size_t> (s)], tuba (s) + stutter (s), 1.0e-6f) << s;
            ASSERT_NEAR (guarded.out[2][static_cast<std::size_t> (s)], wobble (s), 1.0e-6f) << s;
        }
        // Not in the loop's first bar; the later one is, whole (its first ms aside: a sine starting)
        const std::int64_t pass = 2 * bar;
        expectSame (guarded.out[1], without.out[1], start + pass, again + pass, "the loop's beginning");
        EXPECT_EQ (peak (guarded.out[3], start + pass, again + pass - 4), 0.0f);
        for (std::int64_t s = again + 4; s < again + 19996; ++s)
        {
            const auto i = static_cast<std::size_t> (s + pass);
            ASSERT_NEAR (guarded.out[1][i] - without.out[1][i], stutter (s), 1.0e-4f) << s;
            ASSERT_NEAR (guarded.out[3][i], 0.6f, 1.0e-4f) << s;
        }
    });
}

TEST (LooperFx, SilentAtThePressRecordsFromTheFirstSample)
{
    forBoth ([] (const char* variant, int block)
    {
        const auto late = [] (std::int64_t s) { return s >= start ? sine (s, 370.0, 0.4) : 0.0f; };
        FxRun split (variant, block), mixed (variant, block);
        split.fx = late;
        mixed.in = [=] (std::int64_t s) { return tuba (s) + late (s); };
        for (auto* r : { &split, &mixed })
        {
            r->press (start);
            r->runTo (start + 4 * bar - 100);
        }
        expectSame (split.out[1], mixed.out[1], 0, split.pos, "loop");
        EXPECT_GT (peak (split.out[1], start + 2 * bar, split.pos), 0.5f);
    });
}

TEST (LooperFx, EveryRecordingDecidesAfresh)
{
    // The effects pause in the first recording, so it takes them from then on; the second one
    // starts while they sound, and must leave them out again
    FxRun r ("Dual-head", 64);
    r.in = none;
    const std::int64_t second = start + 6 * bar;
    r.fx = [] (std::int64_t s) { return s < start + 10000 || s > start + bar ? sine (s, 370.0, 0.4) : 0.0f; };
    r.press (start);
    r.runTo (start + 4 * bar);  // the loop's second bar, with the effects in it, has played
    EXPECT_GT (peak (r.out[1], start + 2 * bar, r.pos), 0.3f);
    r.press (r.pos);  // two taps: clear
    r.press (r.pos + 2400);
    r.runTo (second);
    ASSERT_EQ (r.state(), LooperState::stopped);
    r.press (second);
    r.runTo (second + 4 * bar);
    EXPECT_EQ (r.state(), LooperState::playing);
    EXPECT_EQ (peak (r.out[1], second + 100, r.pos), 0.0f);
}

TEST (LooperFx, APunchInLeavesOldEchoesOutAndTheSeamIsClean)
{
    FxRun r ("Overdub", 64), without ("Overdub", 64);
    const std::int64_t punch = start + 2 * bar + 10000, silent = punch + 20000;
    r.fx = [=] (std::int64_t s) { return s > start + 2 * bar + 5000 && s < silent ? sine (s, 370.0, 0.4) : 0.0f; };
    for (auto* x : { &r, &without })
    {
        x->press (start);
        x->press (punch);
        x->press (punch + 60000);
        x->runTo (start + 8 * bar);
    }
    expectSame (r.out[1], without.out[1], 0, r.pos, "loop");
}

TEST (LooperFx, BypassedYouStillHearTheEffects)
{
    forBoth ([] (const char* variant, int block)
    {
        FxRun r (variant, block);
        r.fx = [] (std::int64_t s) { return sine (s, 370.0, 0.4); };
        r.mod = [] (std::int64_t) { return 0.25f; };
        r.modFx = [] (std::int64_t) { return 0.5f; };
        r.runTo (10000);
        r.set ("bypass", 1.0f);
        r.runTo (3 * bar);  // through the fade, the ringing out and the stop
        for (std::int64_t s = 0; s < r.pos; ++s)
        {
            ASSERT_NEAR (r.out[0][static_cast<std::size_t> (s)], tuba (s) + r.fx (s), 1.0e-5f) << s;
            ASSERT_NEAR (r.out[2][static_cast<std::size_t> (s)], 0.75f, 1.0e-5f) << s;
        }
    });
}
