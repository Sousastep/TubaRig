// SPDX-License-Identifier: GPL-2.0-or-later
// 8h2: Looper variants (Dual-head, Overdub), the Overdub looper, the LooperState binding block.
#include "engine/bindings/BindingProgram.h"
#include "engine/blocks/Delay/LooperBlock.h"
#include "engine/blocks/Performance/OverdubLooperBlock.h"
#include "engine/graph/BlockRegistry.h"
#include "engine/graph/RigEdits.h"
#include "engine/tempo/TempoClock.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

using namespace tubarig;

namespace
{
constexpr double sr = 48000.0;
constexpr double pi = 3.141592653589793;

/** A deterministic, non-repeating input: a sum of incommensurate sines. */
float source (std::int64_t s)
{
    const double t = static_cast<double> (s) / sr;
    return static_cast<float> (0.3 * std::sin (2.0 * pi * 111.3 * t) + 0.2 * std::sin (2.0 * pi * 437.9 * t + 1.0) + 0.1 * std::sin (2.0 * pi * 1733.1 * t));
}

/** An Overdub looper run block by block with its own clock (120 BPM 4/4 playing, so a beat is
    24000 samples and a bar 96000); its tempo commands apply after each block, as the Engine does. */
struct LoopRun
{
    explicit LoopRun (std::vector<std::pair<const char*, float>> params, int blockSize = 1000)
        : block (blockSize)
    {
        node = BlockRegistry::getInstance().create ("Looper", "Overdub");
        for (const auto& [id, v] : params)
            set (id, v);
        node->prepareNode (sr, block);
        clock.prepare (sr);
        in.allocate (2, block);
        loop.allocate (2, block);
        dry.allocate (2, block);
    }

    OverdubLooperBlock& looper() { return static_cast<OverdubLooperBlock&> (*node); }
    void set (const char* id, float v) { node->setParam (node->findParam (id), v); }

    /** Runs to sample `to`. `input (s)` is the input (both channels); `before (pos)` runs before
        each block. Appends to `out`. */
    void runTo (std::int64_t to, const std::function<float (std::int64_t)>& given = {}, const std::function<void (std::int64_t)>& before = {})
    {
        if (given)
            input = given;
        while (pos < to)
        {
            if (before)
                before (pos);
            const int n = static_cast<int> (std::min<std::int64_t> (block, to - pos));
            for (int i = 0; i < n; ++i)
            {
                in.channel (0)[i] = input (pos + i);
                in.channel (1)[i] = input (pos + i);
            }
            AudioPorts audio;
            audio.inputs[0] = &in;
            audio.numInputs = 1;
            audio.outputs[0] = &dry;  // port 0 the dry, port 1 the loop
            audio.outputs[1] = &loop;
            audio.numOutputs = 2;
            ControlPorts control;
            ctx = clock.advance (n);
            control.tempo = &ctx;
            sink.clear();
            control.tempoSink = &sink;
            node->processNode (audio, control, n);
            for (int k = 0; k < sink.count; ++k)
                clock.apply (sink.commands[static_cast<std::size_t> (k)]);
            sink.clear();
            out.insert (out.end(), loop.channel (0), loop.channel (0) + n);
            pos += n;
            states.push_back (looper().getLooperStatus().state);
        }
    }

    /** A press: button on for one block at `at` (block-aligned), off after. */
    void press (std::int64_t at, std::int64_t holdSamples = 0)
    {
        runTo (at);
        set ("button", 1.0f);
        runTo (at + std::max<std::int64_t> (block, holdSamples));
        set ("button", 0.0f);
    }

    std::function<float (std::int64_t)> input = source;  // the input (the last one given to runTo)
    int block;
    EffectNodePtr node;
    TempoClock clock;
    TempoContext ctx;
    TempoCommandSink sink;
    ChannelBuffer in, loop, dry;
    std::int64_t pos = 0;
    std::vector<float> out;
    std::vector<LooperState> states;
};

float maxAbs (const std::vector<float>& v, std::size_t from, std::size_t to)
{
    float m = 0.0f;
    for (std::size_t i = from; i < std::min (to, v.size()); ++i)
        m = std::max (m, std::abs (v[i]));
    return m;
}

/** Largest |out[s] - expected(s)| over [from, to). */
float maxError (const std::vector<float>& out, std::int64_t from, std::int64_t to, const std::function<float (std::int64_t)>& expected)
{
    float m = 0.0f;
    for (auto s = from; s < to; ++s)
        m = std::max (m, std::abs (out[static_cast<std::size_t> (s)] - expected (s)));
    return m;
}

constexpr std::int64_t bar = 96000, seam = 480;
} // namespace

TEST (LooperVariants, DualHeadIsTheDefaultAndBothAreInPerformance)
{
    const auto variants = variantsOf ("Looper");
    ASSERT_EQ (variants, (std::vector<std::string> { "Dual-head", "Overdub" }));
    const auto* byDefault = findCatalogEntry ("Looper", "");
    ASSERT_NE (byDefault, nullptr);
    EXPECT_EQ (byDefault->variant, "Dual-head");  // rigs saved before 8h2 (no variant) load the jb.looper port
    EXPECT_NE (dynamic_cast<LooperBlock*> (BlockRegistry::getInstance().create ("Looper", "").get()), nullptr);
    for (const auto& v : variants)
    {
        const auto* e = findCatalogEntry ("Looper", v);
        EXPECT_EQ (e->category, "Performance") << v;
        EXPECT_EQ (e->numOutputs, 4) << v;  // loop + dry: a variant swap keeps the cords
        EXPECT_EQ (e->tailPolicy, TailPolicy::ringOut) << v;
    }
}

TEST (OverdubLooper, BarQuantizedFixedLengthRecordsAndLoopsExactly)
{
    // 1 bar, quantize Bar: a press at 0.3 bar arms; recording runs bar 1 -> bar 2, then the
    // loop plays it back from bar 2 on, sample for sample (but its first 10 ms, the seam)
    LoopRun r ({ { "looper_length", 1.0f }, { "quantize", 2.0f } });
    r.press (30000);
    EXPECT_EQ (r.states.back(), LooperState::armed);
    r.runTo (bar + 1000);
    EXPECT_EQ (r.states.back(), LooperState::recording);
    r.runTo (2 * bar + 1000);
    EXPECT_EQ (r.states.back(), LooperState::playing);
    EXPECT_NEAR (r.looper().getLoopSamples(), static_cast<double> (bar), 1.0e-6);
    r.runTo (4 * bar);

    EXPECT_EQ (maxAbs (r.out, 0, static_cast<std::size_t> (2 * bar)), 0.0f);
    for (const std::int64_t pass : { 2, 3 })
        EXPECT_LT (maxError (r.out, pass * bar + seam + 300, (pass + 1) * bar - 4, [] (std::int64_t s) { return source (s % bar + bar); }), 2.0e-5f) << pass;
    // The start fades in over 5 ms, then is the seam crossfade: no step anywhere
    float worst = 0.0f;
    for (std::size_t s = static_cast<std::size_t> (2 * bar) + 1; s < r.out.size(); ++s)
        worst = std::max (worst, std::abs (r.out[s] - r.out[s - 1]));
    EXPECT_LT (worst, 0.1f);

    const auto st = r.looper().getLooperStatus();
    EXPECT_TRUE (st.hasLoop);
    EXPECT_EQ (st.activeBars, 1);
    EXPECT_GE (st.loopStarts, 3u);  // the record start and two passes
}

TEST (OverdubLooper, SeamIsSmooth)
{
    // A 111.3 Hz tone doesn't fit the 1-bar loop: without the seam crossfade the wrap would step
    LoopRun r ({ { "looper_length", 1.0f }, { "quantize", 0.0f } }, 64);
    const auto tone = [] (std::int64_t s) { return 0.5f * static_cast<float> (std::sin (2.0 * pi * 111.3 * static_cast<double> (s) / sr)); };
    r.set ("button", 1.0f);
    r.runTo (64, tone);
    r.set ("button", 0.0f);
    r.runTo (4 * bar, tone);
    float steady = 0.0f, atSeam = 0.0f;
    for (std::size_t s = 2; s < r.out.size(); ++s)
    {
        const float d2 = std::abs (r.out[s] - 2.0f * r.out[s - 1] + r.out[s - 2]);
        const auto inLoop = static_cast<std::int64_t> (s) % bar;
        if (static_cast<std::int64_t> (s) > bar + 1000)
            (inLoop < 2 * seam || inLoop > bar - 100 ? atSeam : steady) = std::max (inLoop < 2 * seam || inLoop > bar - 100 ? atSeam : steady, d2);
    }
    EXPECT_GT (steady, 0.0f);
    EXPECT_LT (atSeam, 1.5f * steady);
}

TEST (OverdubLooper, OverdubLayersUndoAndRedo)
{
    // Record 1 bar (Free), overdub a second source for one pass at 50 % feedback, then undo and redo
    const auto second = [] (std::int64_t s) { return 0.25f * static_cast<float> (std::sin (2.0 * pi * 250.0 * static_cast<double> (s) / sr)); };
    std::function<float (std::int64_t)> input = source;
    LoopRun r ({ { "looper_length", 1.0f }, { "quantize", 0.0f }, { "overdub_fb", 50.0f } });
    r.press (0);                        // record from 0, closes at bar 1
    r.runTo (bar + 10000, input);
    const auto silentThen = [&] (std::int64_t s) { return s >= bar + 10000 ? second (s) : 0.0f; };  // (continuous at the punch out)
    r.input = silentThen;
    r.press (bar + 10000);              // overdub one whole pass...
    r.runTo (2 * bar + 10000);
    EXPECT_EQ (r.states.back(), LooperState::overdubbing);
    r.press (2 * bar + 10000);          // ...punch out
    r.runTo (4 * bar);
    EXPECT_EQ (r.states.back(), LooperState::playing);
    EXPECT_TRUE (r.looper().getLooperStatus().canUndo);  // the layer committed (the head copied the rest)

    // Pass 4: old x 0.5 + the overdub (away from the 10 ms punch fades)
    const auto layered = [&] (std::int64_t s) { return 0.5f * source (s % bar) + second (s % bar + bar); };
    EXPECT_LT (maxError (r.out, 3 * bar + 12000, 4 * bar - 4, [&] (std::int64_t s) { return s % bar >= 10000 + 600 ? layered (s) : 0.5f * source (s % bar) + second (s % bar + 2 * bar); }), 3.0e-5f);

    // Hold 1 s: the press's own punch-in is discarded, then undo: the plain loop again
    r.press (4 * bar, 60000);
    r.runTo (6 * bar);
    EXPECT_TRUE (r.looper().getLooperStatus().canRedo);
    EXPECT_FALSE (r.looper().getLooperStatus().canUndo);
    EXPECT_LT (maxError (r.out, 5 * bar + 1000, 6 * bar - 4, [] (std::int64_t s) { return source (s % bar); }), 2.0e-5f);

    // Hold again: redo
    r.press (6 * bar, 60000);
    r.runTo (8 * bar);
    EXPECT_TRUE (r.looper().getLooperStatus().canUndo);
    EXPECT_LT (maxError (r.out, 7 * bar + 12000, 8 * bar - 4, [&] (std::int64_t s) { return s % bar >= 10000 + 600 ? layered (s) : 0.5f * source (s % bar) + second (s % bar + 2 * bar); }), 3.0e-5f);

    // No step at any of it
    float worst = 0.0f;
    std::size_t at = 0;
    for (std::size_t s = static_cast<std::size_t> (bar) + 1; s < r.out.size(); ++s)
        if (std::abs (r.out[s] - r.out[s - 1]) > worst)
        {
            worst = std::abs (r.out[s] - r.out[s - 1]);
            at = s;
        }
    EXPECT_LT (worst, 0.1f) << at;
}

TEST (OverdubLooper, DoubleTapStopsHoldClearsPressPlaysFromTheTop)
{
    LoopRun r ({ { "looper_length", 1.0f }, { "quantize", 2.0f } });
    r.press (0);  // on a bar line: records at once
    r.runTo (bar + 20000);
    ASSERT_EQ (r.states.back(), LooperState::playing);

    // Double tap: the first press (a quantized punch-in, still pending) is cancelled, then stop
    r.press (bar + 20000);
    r.press (bar + 30000);
    EXPECT_EQ (r.states.back(), LooperState::stopped);
    r.runTo (2 * bar + 50000);
    EXPECT_EQ (maxAbs (r.out, static_cast<std::size_t> (bar + 31000 + 960), r.out.size()), 0.0f);  // faded within 20 ms
    EXPECT_TRUE (r.looper().getLooperStatus().hasLoop);
    EXPECT_FALSE (r.looper().getLooperStatus().canUndo);  // nothing was overdubbed

    // A press plays from the top, on the next bar line
    r.press (2 * bar + 50000);
    r.runTo (3 * bar + 40000);
    EXPECT_EQ (maxAbs (r.out, static_cast<std::size_t> (2 * bar + 50000), static_cast<std::size_t> (3 * bar)), 0.0f);
    EXPECT_LT (maxError (r.out, 3 * bar + seam + 300, 3 * bar + 40000, [] (std::int64_t s) { return source (s % bar); }), 2.0e-5f);

    // Stop, then hold 1 s while stopped: the press's play is undone, then clear
    r.press (3 * bar + 40000);
    r.press (3 * bar + 45000);
    r.press (4 * bar + 10000, 60000);
    r.runTo (5 * bar + 10000);
    EXPECT_FALSE (r.looper().getLooperStatus().hasLoop);
    EXPECT_EQ (r.states.back(), LooperState::stopped);
    EXPECT_EQ (maxAbs (r.out, static_cast<std::size_t> (4 * bar + 10000), r.out.size()), 0.0f);
}

TEST (OverdubLooper, AutoLengthOnTheGridPicksTheNearestBar)
{
    // Close press at 2.1 bars: the 2-bar line has passed: closes at once, plays on the grid
    {
        LoopRun r ({ { "quantize", 2.0f } });  // Auto
        r.press (0);
        r.press (2 * bar + 9600);
        r.runTo (5 * bar);
        EXPECT_NEAR (r.looper().getLoopBeats(), 8.0, 1.0e-9);
        EXPECT_EQ (r.looper().getLooperStatus().activeBars, 2);
        EXPECT_LT (maxError (r.out, 2 * bar + 10600 + 300, 4 * bar - 4, [] (std::int64_t s) { return source (s % (2 * bar)); }), 2.0e-5f);
    }
    // At 2.7 bars: waits for the 3-bar line
    {
        LoopRun r ({ { "quantize", 2.0f } });
        r.press (0);
        r.press (2 * bar + 67200);
        r.runTo (3 * bar - 1000);
        EXPECT_EQ (r.states.back(), LooperState::recording);
        r.runTo (6 * bar);
        EXPECT_NEAR (r.looper().getLoopBeats(), 12.0, 1.0e-9);
        EXPECT_LT (maxError (r.out, 3 * bar + seam + 300, 6 * bar - 4, [] (std::int64_t s) { return source (s % (3 * bar)); }), 2.0e-5f);
    }
}

TEST (OverdubLooper, AutoLengthWithTheTransportStoppedSetsTheTempo)
{
    // Stopped at 100 BPM: record from 1000, close at 120000 (2.4792 s). The nearest bar count
    // is 1 (2.4 s at 100 BPM), so the tempo becomes 4 beats in 2.4792 s = 96.81 BPM, the
    // transport starts with beat 1 at the loop start, and the loop plays on that grid
    LoopRun r ({ { "quantize", 2.0f } });
    r.clock.setBpm (100.0);
    r.clock.stop();
    r.press (1000);
    r.press (120000);
    const double seconds = 119000.0 / sr;
    EXPECT_NEAR (r.clock.getBpm(), 4.0 * 60.0 / seconds, 1.0e-9);
    EXPECT_TRUE (r.clock.isPlaying());
    EXPECT_EQ (r.looper().getLooperStatus().activeBars, 1);
    r.runTo (120000 + 3 * 119000);
    // Beat 0 is the close sample; every bar line is a loop start
    EXPECT_NEAR (r.ctx.beatAtBlockStart + r.ctx.beatsPerSample * r.block, static_cast<double> (r.pos - 120000) * 4.0 / 119000.0, 1.0e-6);
    // (each pass's first 10 ms is the seam crossfade, and its last samples interpolate into it)
    for (int pass = 0; pass < 3; ++pass)
        EXPECT_LT (maxError (r.out, 120000 + pass * 119000 + seam + 300, 120000 + (pass + 1) * 119000 - 4,
                             [] (std::int64_t s) { return source ((s - 120000) % 119000 + 1000); }),
                   2.0e-5f)
            << pass;
}

TEST (OverdubLooper, StaysOnTheGridAcrossBlockSizesAndRates)
{
    // 2 bars at 137 BPM, quantize Beat, a press mid-beat: every pass's sample is the grid's
    for (const int block : { 1, 7, 64, 333, 2048 })
    {
        LoopRun r ({ { "looper_length", 2.0f }, { "quantize", 1.0f } }, block);
        r.clock.setBpm (137.0);
        const double spb = sr * 60.0 / 137.0;  // samples per beat
        r.press (10000 / block * block);
        r.runTo (static_cast<std::int64_t> (14.0 * spb), [] (std::int64_t s) { return s == static_cast<std::int64_t> (std::ceil (2.5 * sr * 60.0 / 137.0)) ? 1.0f : 0.0f; });
        // The click at beat 2.5 (recorded in the loop starting on beat 1) comes back 8 beats later
        const double expected = std::ceil (2.5 * spb) + 8.0 * spb;
        double sum = 0.0, moment = 0.0;
        for (auto s = static_cast<std::int64_t> (expected) - 6; s <= static_cast<std::int64_t> (expected) + 6; ++s)
        {
            sum += static_cast<double> (r.out[static_cast<std::size_t> (s)]);
            moment += static_cast<double> (r.out[static_cast<std::size_t> (s)]) * static_cast<double> (s);
        }
        EXPECT_NEAR (moment / sum, expected, 1.0e-3) << block;
    }
}

TEST (OverdubLooper, BypassStopsAndKeepsTheLoop)
{
    LoopRun r ({ { "looper_length", 1.0f }, { "quantize", 0.0f } });
    r.press (0);
    r.runTo (bar + 20000);
    r.set ("bypass", 1.0f);
    r.runTo (bar + 40000);
    EXPECT_EQ (r.states.back(), LooperState::stopped);
    EXPECT_TRUE (r.looper().getLooperStatus().hasLoop);
}

TEST (LooperStateBinding, ReadsEitherVariant)
{
    const auto block = BindingRegistry::create ("LooperState");
    ASSERT_NE (block, nullptr);
    ASSERT_EQ (block->info().outputs.size(), 5u);
    EXPECT_EQ (block->info().outputs[0].type, PortType::index);
    EXPECT_EQ (block->info().outputs[3].type, PortType::trigger);

    LoopRun r ({ { "looper_length", 1.0f }, { "quantize", 0.0f } });
    BlockConfig config;
    config.looper = &r.looper();
    ControllerState pad;
    const TickContext ctx { pad, 0.001f, nullptr, nullptr, noTempo, noAnalysis, nullptr, 0.0, 64, nullptr };
    Signal out[5];
    int starts = 0;
    const auto tick = [&]
    {
        block->tick (config, nullptr, out, ctx);
        starts += out[3].on() ? 1 : 0;
    };
    tick();
    EXPECT_EQ (out[0].index(), 0);
    EXPECT_FALSE (out[2].on());

    r.press (0);
    tick();
    EXPECT_EQ (out[0].index(), static_cast<int> (LooperState::recording));
    EXPECT_TRUE (out[2].on());
    EXPECT_EQ (starts, 1);  // the record start
    for (std::int64_t at = 1000; at < 3 * bar; at += 1000)
    {
        r.runTo (at);
        tick();
        if (at == bar + 48000)
        {
            EXPECT_EQ (out[0].index(), static_cast<int> (LooperState::playing));
            EXPECT_NEAR (out[1].x, 0.5f, 0.02f);
            EXPECT_FALSE (out[2].on());
        }
    }
    EXPECT_EQ (starts, 3);  // record start, the close, the next pass

    // The Dual-head looper too
    auto dual = BlockRegistry::getInstance().create ("Looper", "Dual-head");
    config.looper = dynamic_cast<const LooperSource*> (dual.get());
    ASSERT_NE (config.looper, nullptr);
    tick();
    EXPECT_EQ (out[0].index(), 0);
    EXPECT_FALSE (out[3].on());  // a different looper: no trigger from the switch

    // Unresolved: reads stopped
    config.looper = nullptr;
    tick();
    EXPECT_EQ (out[0].index(), 0);
    EXPECT_EQ (out[1].x, 0.0f);
}
