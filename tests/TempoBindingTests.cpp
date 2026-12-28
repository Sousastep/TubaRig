// SPDX-License-Identifier: GPL-2.0-or-later
// Tempo binding blocks (PLAN_TEMPO 8c): EngineInput, TapTempo, Subdivision, Clock, ControlLFO,
// Transport; ticked against a TempoClock directly, and through Engine::process (RTSan).

#include "engine/bindings/BindingEdits.h"
#include "engine/bindings/BindingModel.h"
#include "engine/bindings/blocks/TempoBindingBlocks.h"
#include "engine/core/Subdivision.h"
#include "engine/graph/Engine.h"
#include "engine/graph/RigEdits.h"
#include "engine/tempo/TempoClock.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <thread>

using namespace tubarig;

namespace
{
using Settings = std::map<std::string, std::string>;

/** Bindings ticked as the Engine does: the clock's view of the device block, then the
    bindings' tempo commands applied before the block runs (advance). */
struct Harness
{
    explicit Harness (double sampleRate = 48000.0)
        : rate (sampleRate)
    {
        clock.prepare (rate);
    }

    void add (const std::string& id, const std::string& type, Settings settings = {})
    {
        d.blocks.push_back ({ id, type, {} });
        d.blocks.back().settings.values = std::move (settings);
    }

    void wire (const std::string& from, int fromPort, const std::string& to, int toPort) { d.wires.push_back ({ from, to, fromPort, toPort }); }

    void setting (const std::string& id, const std::string& key, const std::string& value)
    {
        for (auto& b : d.blocks)
            if (b.id == id)
                b.settings.values[key] = value;
    }

    /** Compiles (again): block instances carry over by id and type, as in the Engine. */
    void compile()
    {
        auto r = BindingCompiler::compile (d, state, plan);
        ASSERT_EQ (r.error, "");
        program = std::move (r.program);
    }

    /** One device block of n samples. Returns the clock's context the bindings saw. */
    TempoContext tick (int n)
    {
        const TempoContext t = clock.peek (n);
        BindingEnvironment env;
        env.tempo = &t;
        env.analysis = &analysis;
        env.tempoSink = &sink;
        env.time = static_cast<double> (clock.getSampleCount()) / rate;
        env.samples = n;
        sink.clear();
        program->tick (pad, static_cast<float> (n / rate), nullptr, env);
        for (int i = 0; i < sink.count; ++i)
            clock.apply (sink.commands[static_cast<std::size_t> (i)]);
        afterCommands = clock.peek (n);
        clock.advance (n);
        return t;
    }

    void ticks (int count, int n)
    {
        for (int i = 0; i < count; ++i)
            tick (n);
    }

    Signal out (const std::string& id, int port) const { return program->getOutput (id, port); }

    void press (GamepadButton b, bool down)
    {
        if (down)
            pad.buttons |= 1u << static_cast<unsigned> (b);
        else
            pad.buttons &= ~(1u << static_cast<unsigned> (b));
    }

    /** One block with the button held, then released for the next. */
    void tap (GamepadButton b, int n)
    {
        press (b, true);
        tick (n);
        press (b, false);
    }

    double rate;
    TempoClock clock;
    BindingDescription d;
    BindingCompiler::State state;
    RenderPlan plan;
    std::unique_ptr<BindingProgram> program;
    ControllerState pad;
    AnalysisContext analysis;
    TempoCommandSink sink;
    TempoContext afterCommands;  // the clock over the last block after the bindings' commands
};

double frac (double x) { return x - std::floor (x); }
} // namespace

//==============================================================================
TEST (TempoBindings, RegisteredWithInfo)
{
    for (const char* type : { "EngineInput", "TapTempo", "Subdivision", "Clock", "ControlLFO", "Transport" })
    {
        const auto* info = bedits::infoForType (type);
        ASSERT_NE (info, nullptr) << type;
        EXPECT_STREQ (info->group, "Tempo") << type;
        EXPECT_STRNE (info->description, "") << type;
        BlockConfig c;
        EXPECT_EQ (BindingRegistry::create (type)->configure ({}, c), "") << type;
    }
    // Choice defaults that aren't the first choice
    BindingModel b;
    b.addBlock ("clock", "Clock");
    b.addBlock ("lfo", "ControlLFO");
    EXPECT_EQ (bedits::summary (b.findBlock ("clock")), "1/8");
    EXPECT_EQ (bedits::summary (b.findBlock ("lfo")), "free sine");
    // Bad settings are refused
    BlockConfig c;
    BindingSettings s;
    s.values = { { "subdiv", "1/7" } };
    EXPECT_NE (BindingRegistry::create ("Clock")->configure (s, c), "");
    s.values = { { "signal", "nope" } };
    EXPECT_NE (BindingRegistry::create ("EngineInput")->configure (s, c), "");
}

//==============================================================================
TEST (TempoBindings, EngineInputReadsTempoAndAnalysis)
{
    Harness h;
    const char* signals[] = { "tempo", "beat_phase", "bar_phase", "beat", "bar", "playing", "envelope", "pitch_hz", "pitch_conf", "onset" };
    for (const char* s : signals)
        h.add (s, "EngineInput", { { "signal", s } });
    h.compile();

    h.clock.setBpm (137.0);
    h.clock.setBeatsPerBar (3);
    h.analysis = { 55.0f, 0.9f, 0.1f, true, -1 };
    auto t = h.tick (64);  // the first block: beat 1 of bar 1 starts on sample 0
    EXPECT_FLOAT_EQ (h.out ("tempo", 0).x, 137.0f);
    EXPECT_TRUE (h.out ("beat", 0).on());
    EXPECT_TRUE (h.out ("beat", 1).on());
    EXPECT_TRUE (h.out ("bar", 1).on());
    EXPECT_TRUE (h.out ("beat_phase", 1).on());
    EXPECT_TRUE (h.out ("playing", 0).on());
    EXPECT_FALSE (h.out ("playing", 1).on());     // already playing: no event
    EXPECT_NEAR (h.out ("envelope", 0).x, 40.0f / 60.0f, 1e-5f);  // -20 dBFS over -60..0
    EXPECT_FLOAT_EQ (h.out ("pitch_hz", 0).x, 55.0f);
    EXPECT_FLOAT_EQ (h.out ("pitch_conf", 0).x, 0.9f);
    EXPECT_FALSE (h.out ("onset", 1).on());

    // Phases follow the clock; triggers only on their events
    for (int i = 0; i < 100; ++i)
    {
        t = h.tick (64);
        EXPECT_NEAR (h.out ("beat_phase", 0).x, frac (t.beatAtBlockStart), 1e-6);
        EXPECT_NEAR (h.out ("bar_phase", 0).x, frac (t.beatAtBlockStart / 3.0), 1e-6);
        EXPECT_EQ (h.out ("beat", 1).on(), t.beatSample >= 0);
        EXPECT_EQ (h.out ("bar", 0).on(), t.barSample >= 0);
    }

    // Analysis events: an onset; stop and play the transport
    h.analysis = { 41.2f, 0.95f, 1.0f, false, -1 };
    h.tick (64);
    EXPECT_FLOAT_EQ (h.out ("envelope", 0).x, 1.0f);
    h.analysis.onset = 12;
    h.tick (64);
    EXPECT_TRUE (h.out ("onset", 0).on());
    EXPECT_TRUE (h.out ("onset", 1).on());
    h.analysis.onset = -1;
    h.tick (64);
    EXPECT_FALSE (h.out ("onset", 1).on());

    h.clock.stop();
    h.tick (64);
    EXPECT_FALSE (h.out ("playing", 0).on());
    h.clock.play();
    h.tick (64);
    EXPECT_TRUE (h.out ("playing", 1).on());
    EXPECT_TRUE (h.out ("bar", 1).on());  // play restarts at bar 1
}

//==============================================================================
TEST (TempoBindings, TapTempoSetsExactBpmAndBeatOne)
{
    constexpr int n = 64;
    const auto run = [] (Settings settings, std::initializer_list<int> gapsInBlocks, Harness& h)
    {
        h.add ("a", "Button");
        h.add ("tap", "TapTempo", std::move (settings));
        h.wire ("a", 1, "tap", 0);
        h.compile();
        h.ticks (225, n);  // 0.3 s: beat 0.6 at 120 BPM, so the run starts on bar line 0
        h.tap (GamepadButton::south, n);
        EXPECT_TRUE (h.out ("tap", 1).on());
        EXPECT_FLOAT_EQ (h.out ("tap", 0).x, 120.0f);  // one tap: no tempo yet
        for (const int gap : gapsInBlocks)
        {
            h.ticks (gap - 1, n);
            EXPECT_FALSE (h.out ("tap", 1).on());
            h.tap (GamepadButton::south, n);
        }
    };

    // 0.6 s apart (450 blocks of 64 at 48 kHz): exactly 100 BPM; the 4th tap is beat 3 of bar 1
    {
        Harness h;
        run ({}, { 450, 450, 450 }, h);
        EXPECT_DOUBLE_EQ (h.clock.getBpm(), 100.0);
        EXPECT_FLOAT_EQ (h.out ("tap", 0).x, 100.0f);
        EXPECT_DOUBLE_EQ (h.afterCommands.beatAtBlockStart, 3.0);  // on sample 0 of the tapping block
        EXPECT_EQ (h.afterCommands.beatSample, 0);
        EXPECT_EQ (h.afterCommands.barSample, -1);
        // Beat 1 of the next bar falls one beat (0.6 s) after the last tap
        h.ticks (449, n);
        EXPECT_EQ (h.clock.peek (n).barSample, 0);
    }
    // Not a whole BPM: 28864 samples apart = 99.778 BPM, or 100 rounded
    for (const bool round : { false, true })
    {
        Harness h;
        run ({ { "round_bpm", round ? "1" : "0" } }, { 451, 451, 451 }, h);
        EXPECT_NEAR (h.clock.getBpm(), round ? 100.0 : 60.0 * 48000.0 / 28864.0, 1e-9);
    }
    // max_taps: the average of the last max_taps taps (2 = the last interval only)
    for (const int taps : { 2, 4 })
    {
        Harness h;
        run ({ { "max_taps", std::to_string (taps) } }, { 450, 450, 375 }, h);
        const double interval = taps == 2 ? 375.0 : (450.0 + 450.0 + 375.0) / 3.0;
        EXPECT_NEAR (h.clock.getBpm(), 60.0 * 48000.0 / (interval * n), 1e-9) << taps;
    }
    // trimmed_mean: the shortest and longest quarter of the intervals are left out, at least one of each
    const auto expectTrimmed = [&] (const char* taps, std::initializer_list<int> gaps, double interval)
    {
        Harness h;
        run ({ { "average", "trimmed_mean" }, { "max_taps", taps } }, gaps, h);
        EXPECT_NEAR (h.clock.getBpm(), 60.0 * 48000.0 / (interval * n), 1e-9) << taps << " taps, " << gaps.size() << " intervals";
    };
    expectTrimmed ("4", { 450, 460, 300 }, 450.0);                     // 1 off each end: the middle one
    expectTrimmed ("4", { 450, 470 }, 460.0);                          // too few to trim: the plain mean
    expectTrimmed ("4", { 300, 450, 452, 600 }, 452.0);                // of the last max_taps taps only
    expectTrimmed ("16", { 700, 440, 450, 460, 452, 300, 448, 600 }, (450.0 + 460.0 + 452.0 + 448.0) / 4.0);  // 8: 2 off each end
    // A gap past timeout_s starts a new run: no tempo from it
    {
        Harness h;
        run ({ { "timeout_s", "1" } }, { 1000, 1000 }, h);  // 1.33 s apart
        EXPECT_DOUBLE_EQ (h.clock.getBpm(), 120.0);
    }
}

//==============================================================================
TEST (TempoBindings, SubdivisionTables)
{
    Harness h;
    h.add ("sub", "Subdivision");
    h.compile();
    h.clock.setBpm (137.0);
    h.clock.setBeatsPerBar (3);

    // Each table, longest first, as in PLAN_TEMPO §1.3 (lengths in quarter-note beats; 3/4)
    const std::vector<std::pair<const char*, std::vector<double>>> tables {
        { "all", { 12, 6, 3, 2, 1, 0.5, 0.25, 0.125, 3, 1.5, 0.75, 0.375, 4.0 / 3, 2.0 / 3, 1.0 / 3, 1.0 / 6, 0.8, 0.4, 0.2 } },
        { "straight", { 12, 6, 3, 2, 1, 0.5, 0.25, 0.125 } },
        { "dotted", { 3, 1.5, 0.75, 0.375 } },
        { "triplet", { 4.0 / 3, 2.0 / 3, 1.0 / 3, 1.0 / 6 } },
        { "quintuplet", { 0.8, 0.4, 0.2 } },
    };
    for (const auto& [table, beats] : tables)
    {
        h.setting ("sub", "table", table);
        for (const int offset : { 0, 2 })
        {
            h.setting ("sub", "offset", std::to_string (offset));
            h.compile();
            for (int i = -2; i < static_cast<int> (beats.size()) + 2; ++i)
            {
                h.program->unwired = { static_cast<float> (i), 0.0f };
                h.tick (64);
                const int k = std::clamp (i + offset, 0, static_cast<int> (beats.size()) - 1);
                const double b = beats[static_cast<std::size_t> (k)];
                EXPECT_FLOAT_EQ (h.out ("sub", 2).x, static_cast<float> (b)) << table << " " << i;
                EXPECT_FLOAT_EQ (h.out ("sub", 0).x, static_cast<float> (b * 60000.0 / 137.0)) << table << " " << i;
                EXPECT_FLOAT_EQ (h.out ("sub", 1).x, static_cast<float> (137.0 / (60.0 * b))) << table << " " << i;
                // `subdiv` is the index in the full table, naming the same length
                const int global = h.out ("sub", 3).index();
                EXPECT_EQ (subdivisionBeats (global, 3.0), b) << table << " " << i;
            }
        }
    }
    EXPECT_EQ (subdivisionInTable (2, 1), 9);  // dotted 1/4.
}

//==============================================================================
// Every beat, bar and (swung) subdivision trigger fires on the tick whose block holds the
// event's first sample: none missed, none twice, at any rate and block size
TEST (TempoBindings, ClockTriggersExactAcrossBlockSizes)
{
    for (const double rate : { 44100.0, 48000.0, 96000.0 })
        for (const int n : { 1, 7, 64, 333, 2048 })
            for (const double swing : { 0.0, 0.5 })
            {
                Harness h (rate);
                h.add ("clock", "Clock", { { "subdiv", "1/8" }, { "swing", std::to_string (swing * 100.0) } });
                h.compile();
                h.clock.setBpm (137.0);
                const double bps = 137.0 / (60.0 * rate);
                const auto total = static_cast<std::int64_t> (6.0 * rate);

                // Analytic events (beats): the first sample whose position reaches them
                const auto firstSample = [&] (double e) { return static_cast<std::int64_t> (std::ceil ((e - 1e-9) / bps)); };
                std::vector<std::int64_t> beats, bars, subs;
                for (int k = 0;; ++k)
                {
                    const double off = 0.5 + swing * 2.0 / 3.0 * 0.5;  // the swung second eighth
                    const auto a = firstSample (k), b = firstSample (k + off);
                    if (a >= total)
                        break;
                    beats.push_back (a);
                    if (k % 4 == 0)
                        bars.push_back (a);
                    subs.push_back (a);
                    if (b < total)
                        subs.push_back (b);
                }

                // Each trigger tick must hold the next expected event, in order
                std::size_t nb = 0, nbar = 0, ns = 0;
                bool ok = true;
                const auto check = [&] (bool fired, const std::vector<std::int64_t>& want, std::size_t& next, std::int64_t pos, int len)
                {
                    const bool due = next < want.size() && want[next] < pos + len;
                    if (fired != due || (due && want[next] < pos))
                        ok = false;
                    if (due)
                        ++next;
                };
                for (std::int64_t pos = 0; pos < total && ok; pos += n)
                {
                    const int len = static_cast<int> (std::min<std::int64_t> (n, total - pos));
                    h.tick (len);
                    check (h.out ("clock", 2).on(), beats, nb, pos, len);
                    check (h.out ("clock", 3).on(), bars, nbar, pos, len);
                    check (h.out ("clock", 4).on(), subs, ns, pos, len);
                }
                EXPECT_TRUE (ok) << rate << " Hz, block " << n << ", swing " << swing;
                EXPECT_EQ (nb, beats.size());
                EXPECT_EQ (nbar, bars.size());
                EXPECT_EQ (ns, subs.size());
            }
}

TEST (TempoBindings, ClockPhasesResetAndRecompile)
{
    Harness h;
    h.add ("a", "Button");
    h.add ("clock", "Clock", { { "subdiv", "1/4" } });
    h.wire ("a", 1, "clock", 0);
    h.compile();
    int beats = 0;
    for (int i = 0; i < 1000; ++i)
    {
        const auto t = h.tick (64);
        EXPECT_NEAR (h.out ("clock", 0).x, frac (t.beatAtBlockStart), 1e-6);
        EXPECT_NEAR (h.out ("clock", 1).x, frac (t.beatAtBlockStart / 4.0), 1e-6);
        if (i == 500)
            h.compile();  // a recompile mid-run: no beat lost or doubled
        beats += h.out ("clock", 2).on() ? 1 : 0;
    }
    EXPECT_EQ (beats, 3);  // 64000 samples at 120 BPM = 2.67 beats: beats 0, 1, 2

    // Reset: this block becomes beat 0 (all three trigger), phases count from it
    h.ticks (37, 64);
    h.tap (GamepadButton::south, 64);
    EXPECT_TRUE (h.out ("clock", 2).on());
    EXPECT_TRUE (h.out ("clock", 3).on());
    EXPECT_TRUE (h.out ("clock", 4).on());
    EXPECT_FLOAT_EQ (h.out ("clock", 0).x, 0.0f);
    h.ticks (375 - 1, 64);  // 0.5 s = one beat later
    EXPECT_FALSE (h.out ("clock", 2).on());
    h.tick (64);
    EXPECT_TRUE (h.out ("clock", 2).on());
    EXPECT_NEAR (h.out ("clock", 0).x, 0.0f, 1e-6f);
}

//==============================================================================
// sync_mode on a live subdivision change (PLAN_TEMPO §1.4.1). saw_up shows the phase itself
TEST (TempoBindings, ControlLfoSyncModes)
{
    constexpr int n = 64;
    for (const char* mode : { "off", "lock", "cycle" })
    {
        Harness h;
        h.add ("lfo", "ControlLFO", { { "sync", "sync" }, { "sync_mode", mode }, { "subdiv", "1/4" }, { "shape", "saw_up" } });
        h.compile();

        // Locked to the beat (1/4 = one cycle per beat), through a tempo change
        for (int i = 0; i < 487; ++i)
        {
            if (i == 200)
                h.clock.setBpm (97.3);
            const auto t = h.tick (n);
            ASSERT_NEAR (h.out ("lfo", 0).x, frac (t.beatAtBlockStart), 1e-5) << mode;
        }

        // Switch to 1/8 mid-beat
        h.setting ("lfo", "subdiv", "1/8");
        h.compile();
        auto t = h.tick (n);
        const double b = t.beatAtBlockStart;
        const double oldPhase = frac (b), inPhase = frac (b / 0.5);
        ASSERT_GT (std::abs (oldPhase - inPhase), 0.1);
        const std::string m = mode;
        EXPECT_NEAR (h.out ("lfo", 0).x, m == "lock" ? inPhase : oldPhase, 1e-5) << mode;

        // Then: lock stays in phase; off keeps its offset at the new rate; cycle until the bar
        const double offset = frac (oldPhase - inPhase);
        bool snapped = false, barPassed = false;
        for (int i = 0; i < 2000; ++i)
        {
            t = h.tick (n);
            // cycle: back in phase on the first block that starts at or after the bar line
            if (m == "cycle" && ! snapped && (barPassed || t.barSample == 0))
                snapped = true;
            barPassed = barPassed || t.barSample > 0;
            const double want = frac (t.beatAtBlockStart / 0.5 + (m == "off" || (m == "cycle" && ! snapped) ? offset : 0.0));
            const double got = static_cast<double> (h.out ("lfo", 0).x);
            ASSERT_NEAR (std::min (std::abs (got - want), 1.0 - std::abs (got - want)), 0.0, 1e-5) << mode << " tick " << i;
        }
        if (m == "cycle")
            EXPECT_TRUE (snapped);
    }
}

TEST (TempoBindings, ControlLfoFreeShapesResetAndStateSurvivesRecompile)
{
    constexpr int n = 64;
    Harness h;
    h.add ("a", "Button");
    h.add ("lfo", "ControlLFO", { { "rate_hz", "2" }, { "shape", "saw_up" } });
    h.wire ("a", 1, "lfo", 0);
    h.compile();
    h.ticks (100, n);  // 100 x 64 / 48000 s x 2 Hz = 0.2667 cycles
    EXPECT_NEAR (h.out ("lfo", 0).x, 99.0 * n / 48000.0 * 2.0, 1e-5);
    h.compile();  // state carries over: no restart
    h.tick (n);
    EXPECT_NEAR (h.out ("lfo", 0).x, 100.0 * n / 48000.0 * 2.0, 1e-5);
    h.tap (GamepadButton::south, n);  // reset
    EXPECT_FLOAT_EQ (h.out ("lfo", 0).x, 0.0f);

    // Shapes at a quarter cycle, with the phase setting
    const std::pair<const char*, double> shapes[] = { { "sine", 0.5 }, { "tri", 0.5 }, { "saw_up", 0.25 }, { "saw_down", 0.75 }, { "square", 1.0 } };
    for (const auto& [shape, want] : shapes)
    {
        Harness s;
        s.add ("lfo", "ControlLFO", { { "shape", shape }, { "phase", "0.25" } });
        s.compile();
        s.tick (n);
        EXPECT_NEAR (s.out ("lfo", 0).x, want, 1e-6) << shape;
    }

    // Synced: holds while the transport is stopped
    Harness sync;
    sync.add ("lfo", "ControlLFO", { { "sync", "sync" }, { "shape", "saw_up" } });
    sync.compile();
    sync.ticks (200, n);
    sync.clock.stop();
    sync.tick (n);
    const float held = sync.out ("lfo", 0).x;
    sync.ticks (100, n);
    EXPECT_FLOAT_EQ (sync.out ("lfo", 0).x, held);
}

//==============================================================================
TEST (TempoBindings, TransportSetsBeatsPerBarFromItsValue)
{
    Harness h;
    h.add ("a", "Button");
    h.add ("mt", "MultiTap", { { "max_taps", "7" }, { "min_taps", "3" }, { "default_value", "4" } });
    h.add ("t", "Transport", { { "action", "beats_per_bar" } });
    h.wire ("a", 0, "mt", 0);
    h.wire ("mt", 7, "t", 0);
    h.wire ("mt", 5, "t", 1);
    h.compile();
    h.ticks (10, 64);
    for (int i = 0; i < 5; ++i)
    {
        h.tap (GamepadButton::south, 64);
        h.ticks (20, 64);
    }
    EXPECT_EQ (h.clock.peek (64).beatsPerBar, 4.0);
    h.ticks (400, 64);
    EXPECT_EQ (h.clock.peek (64).beatsPerBar, 5.0);

    h.d.wires.pop_back();  // no value: nothing to set
    h.compile();
    h.press (GamepadButton::south, true);
    h.ticks (600, 64);
    EXPECT_EQ (h.clock.peek (64).beatsPerBar, 5.0);
}

//==============================================================================
TEST (TempoBindings, TransportActionsOnSampleZero)
{
    Harness h;
    h.add ("a", "Button");
    h.add ("t", "Transport", { { "action", "stop" } });
    h.wire ("a", 1, "t", 0);
    h.compile();
    h.ticks (100, 64);
    const double before = h.clock.getBeatPosition();
    h.tap (GamepadButton::south, 64);
    EXPECT_FALSE (h.clock.isPlaying());
    EXPECT_DOUBLE_EQ (h.clock.getBeatPosition(), before);  // stopped at sample 0 of that block

    const auto act = [&h] (const char* action)
    {
        h.setting ("t", "action", action);
        h.compile();
        h.tick (64);  // released for a block, so the next press is a press
        h.tap (GamepadButton::south, 64);
    };
    act ("play");
    EXPECT_TRUE (h.clock.isPlaying());
    EXPECT_DOUBLE_EQ (h.afterCommands.beatAtBlockStart, 0.0);
    EXPECT_EQ (h.afterCommands.barSample, 0);
    act ("toggle_play");
    EXPECT_FALSE (h.clock.isPlaying());
    act ("toggle_play");
    EXPECT_TRUE (h.clock.isPlaying());
    h.ticks (50, 64);
    act ("align_beat_1");
    EXPECT_DOUBLE_EQ (h.afterCommands.beatAtBlockStart, 4.0);  // the next bar line, now
    EXPECT_EQ (h.afterCommands.barSample, 0);
    // tap: the clock's own tap (two taps 0.5 s apart = 120 BPM; from 97 first)
    h.clock.setBpm (97.0);
    act ("tap");
    h.ticks (374, 64);
    h.tap (GamepadButton::south, 64);
    EXPECT_NEAR (h.clock.getBpm(), 120.0, 1e-9);
}

//==============================================================================
// All six, through Engine::process (under RTSan in the rtsan build): taps and transport
// from the pad, Subdivision -> delay time, ControlLFO -> gain, EngineInput pitch
TEST (TempoBindings, AllSixThroughTheEngine)
{
    constexpr double rate = 48000.0;
    constexpr int block = 64;
    RigModel model;
    edits::addBlock (model, "Input", {}, 0, 0);
    edits::addBlock (model, "Gain", {}, 0, 50);
    edits::addBlock (model, "Delay", {}, 0, 100);
    edits::addBlock (model, "Output", {}, 0, 150);
    edits::connect (model, "input", 0, "gain", 0);
    edits::connect (model, "gain", 0, "delay", 0);
    edits::connect (model, "delay", 0, "output", 0);
    Engine engine;
    engine.prepare (rate, block);

    BindingModel b;
    b.addBlock ("a", "Button");
    b.addBlock ("x", "Button");
    b.set ("x", "button", "x");
    b.addBlock ("tap", "TapTempo");
    b.addBlock ("transport", "Transport");
    b.set ("transport", "action", "toggle_play");
    b.addBlock ("sub", "Subdivision");
    b.set ("sub", "table", "straight");
    b.set ("sub", "offset", 5);  // 1/8
    b.addBlock ("time", "Target");
    b.set ("time", "node", "delay");
    b.set ("time", "param", "time_ms");
    b.addBlock ("clock", "Clock");
    b.addBlock ("lfo", "ControlLFO");
    b.set ("lfo", "sync", "sync");
    b.addBlock ("scale", "Scale");
    b.set ("scale", "out_min", -12);
    b.set ("scale", "out_max", 0);
    b.addBlock ("gain", "Target");
    b.set ("gain", "node", "gain");
    b.set ("gain", "param", "gain_db");
    b.addBlock ("pitch", "EngineInput");
    b.set ("pitch", "signal", "pitch_hz");
    b.addBlock ("onset", "EngineInput");
    b.set ("onset", "signal", "onset");
    b.connect ("a", 1, "tap", 0);
    b.connect ("x", 1, "transport", 0);
    b.connect ("sub", 0, "time", 0);
    b.connect ("onset", 1, "clock", 0);
    b.connect ("clock", 4, "lfo", 0);
    b.connect ("lfo", 0, "scale", 0);
    b.connect ("scale", 0, "gain", 0);
    engine.setBindings (BindingDescription::fromModel (b));
    std::this_thread::sleep_for (std::chrono::milliseconds (50));
    ASSERT_EQ (engine.setRigNow (RigDescription::fromModel (model)), "");
    ASSERT_EQ (engine.getBindingError(), "");

    // A 55 Hz harmonic tone in, for the analysis
    ControllerState pad;
    double phase = 0.0;
    std::int64_t sample = 0;
    const auto run = [&] (int blocks)
    {
        float in[block], l[block], r[block];
        const float* ins[] = { in };
        float* outs[] = { l, r };
        for (int k = 0; k < blocks; ++k)
        {
            for (auto& v : in)
            {
                v = static_cast<float> (0.3 * std::sin (phase) + 0.15 * std::sin (2.0 * phase) + 0.1 * std::sin (3.0 * phase));
                phase += 2.0 * 3.141592653589793 * 55.0 / rate;
                ++sample;
            }
            engine.process (ins, 1, outs, 2, block, &pad);
        }
    };
    const auto param = [&engine] (const char* node, const char* id)
    {
        for (const auto& n : engine.getNodes())
            if (n.id == node)
                return n.node->getParam (n.node->findParam (id));
        return -1.0f;
    };
    const auto press = [&] (GamepadButton button)
    {
        pad.buttons |= 1u << static_cast<unsigned> (button);
        run (1);
        pad.buttons = 0;
    };

    run (750);  // 1 s
    EXPECT_NEAR (param ("delay", "time_ms"), 250.0f, 0.01f);  // 1/8 at 120 BPM
    EXPECT_NEAR (engine.getBindingValues().at ("pitch")[0].x, 55.0f, 1.0f);
    const float g = param ("gain", "gain_db");
    EXPECT_GE (g, -12.0f);
    EXPECT_LE (g, 0.0f);

    // Four taps 0.6 s apart: 100 BPM; the delay follows (1/8 = 300 ms)
    for (int i = 0; i < 4; ++i)
    {
        press (GamepadButton::south);
        if (i < 3)
            run (449);
    }
    EXPECT_NEAR (engine.getTempoSnapshot().bpm, 100.0, 1e-9);
    run (2);
    EXPECT_NEAR (param ("delay", "time_ms"), 300.0f, 0.01f);

    // Transport toggle: stops on sample 0 of the pressing block
    const auto before = engine.getTempoSnapshot();
    press (GamepadButton::west);
    const auto after = engine.getTempoSnapshot();
    EXPECT_FALSE (after.playing);
    EXPECT_DOUBLE_EQ (after.beatPhase, before.beatPhase);
    EXPECT_EQ (after.beatCount, before.beatCount);
    run (1);
    press (GamepadButton::west);
    EXPECT_TRUE (engine.getTempoSnapshot().playing);
    run (100);
}
