// SPDX-License-Identifier: GPL-2.0-or-later
// Tempo core (PLAN_TEMPO 8a): subdivision table, TempoClock, the Engine's clock.

#include "NodeRunner.h"
#include "engine/core/Subdivision.h"
#include "engine/graph/Engine.h"
#include "engine/presets/TempoMemory.h"
#include "engine/tempo/TempoClock.h"

#include <gtest/gtest.h>

#include <cmath>
#include <string>
#include <vector>

using namespace tubarig;

namespace
{
/** Every beat (and bar) start the clock reports over `seconds`, in absolute samples. */
struct Starts
{
    std::vector<std::int64_t> beats, bars;
};

Starts runClock (TempoClock& clock, int block, std::int64_t total)
{
    Starts s;
    for (std::int64_t pos = 0; pos < total; pos += block)
    {
        const int n = static_cast<int> (std::min<std::int64_t> (block, total - pos));
        const auto c = clock.advance (n);
        if (c.beatSample >= 0)
            s.beats.push_back (pos + c.beatSample);
        if (c.barSample >= 0)
            s.bars.push_back (pos + c.barSample);
    }
    return s;
}

/** The first sample whose analytic position s * bpm / (60 sr) reaches k. */
std::int64_t analyticStart (double k, double bpm, double sr)
{
    return static_cast<std::int64_t> (std::ceil ((k - 1e-9) * 60.0 * sr / bpm));
}
} // namespace

//==============================================================================
TEST (Subdivision, TableNamesAndChoicesAgree)
{
    std::string joined;
    for (const auto& s : subdivisions)
        joined += (joined.empty() ? "" : "|") + std::string (s.name);
    EXPECT_EQ (joined, subdivisionChoiceString());
    EXPECT_STREQ (subdivisions[subdivQuarter].name, "1/4");

    ParamSpec spec { "subdiv", "Subdivision", 0.0f, static_cast<float> (numSubdivisions - 1), static_cast<float> (subdivQuarter), Taper::integer };
    spec.choices = subdivisionChoices;
    for (int i = 0; i < numSubdivisions; ++i)
        EXPECT_EQ (choiceName (spec, static_cast<float> (i)), subdivisions[i].name);
}

TEST (Subdivision, LengthsAtEveryTempoAndMetre)
{
    struct Expect
    {
        const char* name;
        double beats44, beats34;
    };
    const Expect table[] = {
        { "4 bar", 16, 12 }, { "2 bar", 8, 6 }, { "1 bar", 4, 3 }, { "1/2", 2, 2 }, { "1/4", 1, 1 }, { "1/8", 0.5, 0.5 },
        { "1/16", 0.25, 0.25 }, { "1/32", 0.125, 0.125 }, { "1/2.", 3, 3 }, { "1/4.", 1.5, 1.5 }, { "1/8.", 0.75, 0.75 },
        { "1/16.", 0.375, 0.375 }, { "1/2T", 4.0 / 3, 4.0 / 3 }, { "1/4T", 2.0 / 3, 2.0 / 3 }, { "1/8T", 1.0 / 3, 1.0 / 3 },
        { "1/16T", 1.0 / 6, 1.0 / 6 }, { "1/4Q", 0.8, 0.8 }, { "1/8Q", 0.4, 0.4 }, { "1/16Q", 0.2, 0.2 },
    };
    static_assert (sizeof (table) / sizeof (table[0]) == numSubdivisions);

    for (int i = 0; i < numSubdivisions; ++i)
    {
        EXPECT_STREQ (subdivisions[i].name, table[i].name);
        EXPECT_DOUBLE_EQ (subdivisionBeats (i, 4.0), table[i].beats44) << table[i].name;
        EXPECT_DOUBLE_EQ (subdivisionBeats (i, 3.0), table[i].beats34) << table[i].name;
        for (const double bpm : { 60.0, 120.0, 137.0 })
            for (const double bpb : { 3.0, 4.0 })
            {
                const double beats = bpb == 4.0 ? table[i].beats44 : table[i].beats34;
                EXPECT_NEAR (subdivisionSeconds (i, bpm, bpb), beats * 60.0 / bpm, 1e-12);
                EXPECT_NEAR (subdivisionMs (i, bpm, bpb), beats * 60000.0 / bpm, 1e-9);
                EXPECT_NEAR (subdivisionHz (i, bpm, bpb) * subdivisionSeconds (i, bpm, bpb), 1.0, 1e-12);
            }
    }
    // Spot values
    EXPECT_DOUBLE_EQ (subdivisionMs (subdivQuarter, 120.0), 500.0);
    EXPECT_DOUBLE_EQ (subdivisionMs (2, 60.0, 3.0), 3000.0);          // 1 bar of 3/4 at 60
    EXPECT_NEAR (subdivisionMs (14, 137.0), 60000.0 / 137.0 / 3.0, 1e-9);  // 1/8T at 137
    EXPECT_NEAR (subdivisionHz (18, 120.0), 10.0, 1e-12);              // 1/16Q at 120: 5 per beat, 2 beats/s
    // Out of range clamps
    EXPECT_DOUBLE_EQ (subdivisionBeats (-3), 16.0);
    EXPECT_DOUBLE_EQ (subdivisionBeats (99), 0.2);
    static_assert (subdivisionMs (subdivQuarter, 120.0) == 500.0, "usable in constant expressions");
}

//==============================================================================
TEST (TempoClock, BeatAndBarStartsAreExactAtOddBlockSizes)
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
        for (const double bpm : { 137.0, 97.3, 300.0 })
            for (const int block : { 1, 7, 64, 333, 2048 })
            {
                TempoClock clock;
                clock.setBpm (bpm);
                clock.setBeatsPerBar (3);
                clock.prepare (sr);
                const auto total = static_cast<std::int64_t> (sr * 10.0);
                const auto got = runClock (clock, block, total);

                std::vector<std::int64_t> beats, bars;
                for (int k = 0;; ++k)
                {
                    const auto s = analyticStart (k, bpm, sr);
                    if (s >= total)
                        break;
                    beats.push_back (s);
                    if (k % 3 == 0)
                        bars.push_back (s);
                }
                EXPECT_EQ (got.beats, beats) << sr << " Hz, " << bpm << " BPM, block " << block;
                EXPECT_EQ (got.bars, bars) << sr << " Hz, " << bpm << " BPM, block " << block;
            }
}

TEST (TempoClock, ContextPositionIsContinuousAcrossTempoChanges)
{
    TempoClock clock;
    clock.prepare (48000.0);
    auto c = clock.advance (100);
    EXPECT_DOUBLE_EQ (c.beatAtBlockStart, 0.0);
    EXPECT_EQ (c.beatSample, 0);  // the transport start is beat 1
    EXPECT_EQ (c.barSample, 0);
    EXPECT_DOUBLE_EQ (c.beatsPerSample, 120.0 / (60.0 * 48000.0));

    const double before = clock.getBeatPosition();
    const auto generation = clock.getGeneration();
    clock.setBpm (90.0);
    EXPECT_DOUBLE_EQ (clock.getBeatPosition(), before);  // no jump
    EXPECT_EQ (clock.getGeneration(), generation);
    c = clock.advance (480);
    EXPECT_DOUBLE_EQ (c.beatAtBlockStart, before);
    EXPECT_DOUBLE_EQ (c.bpm, 90.0);
    EXPECT_NEAR (clock.getBeatPosition(), before + 480 * 90.0 / (60.0 * 48000.0), 1e-12);

    // Clamped and ignored
    clock.setBpm (1000.0);
    EXPECT_EQ (clock.getBpm(), maxBpm);
    clock.setBpm (1.0);
    EXPECT_EQ (clock.getBpm(), minBpm);
    clock.setBpm (std::nan (""));
    EXPECT_EQ (clock.getBpm(), minBpm);
    clock.setBeatsPerBar (0);
    EXPECT_EQ (clock.getBeatsPerBar(), 1);
    clock.setBeatsPerBar (40);
    EXPECT_EQ (clock.getBeatsPerBar(), 16);
    clock.setSwing (2.0);
    EXPECT_EQ (clock.getSwing(), 1.0);
}

TEST (TempoClock, NoBeatCountedTwiceWhenTheTempoRises)
{
    // A beat just before a speed-up must not start again in the next block
    TempoClock clock;
    clock.prepare (48000.0);
    int beats = 0;
    for (int b = 0; b < 4000; ++b)
    {
        const auto c = clock.advance (7);
        beats += c.beatSample >= 0 ? 1 : 0;
        clock.setBpm (60.0 + (b % 2 == 0 ? 240.0 : 0.0));  // alternate 60 / 300
    }
    EXPECT_EQ (beats, static_cast<int> (std::floor (clock.getBeatPosition())) + 1);
}

TEST (TempoClock, StopFreezesAndPlayRestartsOnBeatOne)
{
    TempoClock clock;
    clock.prepare (48000.0);
    clock.advance (30000);
    const double at = clock.getBeatPosition();
    clock.stop();
    EXPECT_FALSE (clock.isPlaying());
    for (int i = 0; i < 200; ++i)
    {
        const auto c = clock.advance (333);
        EXPECT_FALSE (c.playing);
        EXPECT_EQ (c.beatsPerSample, 0.0);
        EXPECT_EQ (c.beatSample, -1);
        EXPECT_DOUBLE_EQ (c.beatAtBlockStart, at);
    }
    EXPECT_EQ (clock.snapshot().beatCount, static_cast<std::int64_t> (at));

    const auto generation = clock.getGeneration();
    clock.play();
    EXPECT_GT (clock.getGeneration(), generation);
    const auto c = clock.advance (64);
    EXPECT_TRUE (c.playing);
    EXPECT_DOUBLE_EQ (c.beatAtBlockStart, 0.0);
    EXPECT_EQ (c.beatSample, 0);
    EXPECT_EQ (c.barSample, 0);

    clock.togglePlay();
    EXPECT_FALSE (clock.isPlaying());
    clock.apply ({ TempoCommand::Type::togglePlay, 0.0 });
    EXPECT_TRUE (clock.isPlaying());
    clock.advance (100);
    clock.play();  // already playing: no restart
    EXPECT_GT (clock.getBeatPosition(), 0.0);
}

TEST (TempoClock, AlignBeatOneMakesTheNextSampleADownbeat)
{
    TempoClock clock;
    clock.setBeatsPerBar (4);
    clock.prepare (48000.0);
    clock.advance (30000);  // 1.25 beats in
    const auto generation = clock.getGeneration();
    clock.alignBeatOne();
    EXPECT_EQ (clock.getGeneration(), generation + 1);
    const auto c = clock.advance (5);
    EXPECT_DOUBLE_EQ (c.beatAtBlockStart, 4.0);  // the next bar line
    EXPECT_EQ (c.beatSample, 0);
    EXPECT_EQ (c.barSample, 0);
    EXPECT_EQ (c.generation, generation + 1);
    // Next bar exactly 4 beats on
    const auto starts = runClock (clock, 7, 48000 * 3);
    ASSERT_GE (starts.bars.size(), 1u);
    EXPECT_EQ (starts.bars[0], 4 * 24000 - 5);
}

TEST (TempoClock, TapTempoAveragesAlignsAndTimesOut)
{
    constexpr double sr = 48000.0;
    TempoClock clock;
    clock.prepare (sr);
    clock.advance (1000);

    // Taps 23040 samples apart = 125 BPM
    const auto tapThenWait = [&] (int samples) {
        clock.tap();
        clock.advance (samples);
    };
    tapThenWait (23040);
    EXPECT_EQ (clock.getBpm(), 120.0);  // one tap: nothing yet
    tapThenWait (23040);
    EXPECT_DOUBLE_EQ (clock.getBpm(), 125.0);
    tapThenWait (23040);
    tapThenWait (23040);  // 4 taps
    EXPECT_DOUBLE_EQ (clock.getBpm(), 125.0);

    // The run's first tap became beat 1 (bar line 0), so the 4th tap was beat 4 and the
    // next downbeat is one interval after it
    EXPECT_NEAR (clock.getBeatPosition(), 4.0, 1e-9);

    // Rolling average over the last 4 taps (3 intervals): a slower old interval drops out
    clock.advance (96000 * 2);  // time out
    tapThenWait (30000);
    tapThenWait (24000);
    tapThenWait (24000);
    tapThenWait (24000);
    EXPECT_NEAR (clock.getBpm(), 60.0 * sr / ((30000.0 + 24000.0 * 2) / 3.0), 1e-9);
    clock.tap();  // 5th tap: the 30000 interval is gone
    EXPECT_DOUBLE_EQ (clock.getBpm(), 120.0);
    clock.advance (10);

    // Timeout: a tap after more than 2 s starts a new run and changes nothing
    clock.advance (96001);
    clock.setBpm (100.0);
    tapThenWait (19200);
    EXPECT_EQ (clock.getBpm(), 100.0);
    clock.tap();
    EXPECT_DOUBLE_EQ (clock.getBpm(), 150.0);  // 19200 samples = 0.4 s

    // Each tempo-setting tap is a phase jump onto a beat, and it starts there
    const auto c = clock.advance (16);
    EXPECT_EQ (c.beatSample, 0);
    EXPECT_DOUBLE_EQ (c.beatAtBlockStart, std::round (c.beatAtBlockStart));

    // Clamped to 20..300 BPM
    clock.setTapTimeout (10.0);
    clock.advance (48000 * 11);  // a new run
    tapThenWait (48000 * 4);
    clock.tap();
    EXPECT_EQ (clock.getBpm(), minBpm);
}

TEST (TempoClock, SnapshotPhases)
{
    TempoClock clock;
    clock.setBeatsPerBar (3);
    clock.prepare (48000.0);
    clock.advance (24000 * 4 + 12000);  // 4.5 beats at 120
    const auto t = clock.snapshot();
    EXPECT_EQ (t.beatCount, 4);
    EXPECT_NEAR (t.beatPhase, 0.5, 1e-12);
    EXPECT_NEAR (t.barPhase, 1.5 / 3.0, 1e-12);
    EXPECT_EQ (t.beatsPerBar, 3);
    EXPECT_TRUE (t.playing);
}

TEST (TempoClock, NoTempoIsTheTwoSecondBar)
{
    EXPECT_EQ (noTempo.bpm, 120.0);
    EXPECT_EQ (noTempo.beatsPerBar, 4.0);
    EXPECT_TRUE (noTempo.playing);
    EXPECT_DOUBLE_EQ (noTempo.beatsPerBar * 60.0 / noTempo.bpm, 2.0);
    EXPECT_DOUBLE_EQ (noTempo.beatsPerSampleAt (48000.0), 120.0 / (60.0 * 48000.0));
    EXPECT_EQ (ControlPorts {}.tempo, &noTempo);
}

//==============================================================================
namespace
{
TempoContext probeTempo;

/** Records the tempo context a block gets. */
class TempoProbe final : public EffectNode
{
public:
    BlockInfo info() const override
    {
        BlockInfo b;
        b.type = "TestTempoProbe";
        b.inputs = { { "in" } };
        b.outputs = { { "out" } };
        return b;
    }
    void prepare (double, int) override {}
    void reset() noexcept override {}
    void process (AudioPorts& audio, ControlPorts& control, int n) noexcept override
    {
        probeTempo = *control.tempo;
        std::copy_n (audio.inputs[0]->channel (0), n, audio.outputs[0]->channel (0));
    }
};

void registerProbe()
{
    static const bool once = [] {
        BlockRegistry::getInstance().add ({ "TestTempoProbe", "", [] { return EffectNodePtr (std::make_shared<TempoProbe>()); } });
        return true;
    }();
    (void) once;
}

RigDescription probeRig (const char* gain = "0")
{
    RigDescription rig;
    rig.nodes = { { "in", "Input", "", {} },
                  { "probe", "TestTempoProbe", "", {} },
                  { "gain", "Gain", "", { { "gain_db", std::stof (gain) } } },
                  { "out", "Output", "", {} } };
    rig.cords = { { "in", "probe", 0, 0 }, { "probe", "gain", 0, 0 }, { "gain", "out", 0, 0 } };
    return rig;
}
} // namespace

TEST (TempoEngine, BlocksSeeTheClockAndCommandsApplyAtTheNextBlock)
{
    registerProbe();
    constexpr double sr = 48000.0;
    Engine engine;
    engine.prepare (sr, 64);
    ASSERT_EQ (engine.setRigNow (probeRig()), "");

    std::vector<float> in (256, 0.0f), outL (256), outR (256);
    const auto block = [&] (int n) {
        const float* i[] = { in.data() };
        float* o[] = { outL.data(), outR.data() };
        engine.process (i, 1, o, 2, n);
    };

    // A 256-sample device block runs as four 64-sample chunks: the last one starts at 192
    block (256);
    EXPECT_DOUBLE_EQ (probeTempo.beatAtBlockStart, 192 * 120.0 / (60.0 * sr));
    EXPECT_EQ (probeTempo.bpm, 120.0);

    EXPECT_TRUE (engine.setBpm (137.0));
    EXPECT_TRUE (engine.setBeatsPerBar (3));
    EXPECT_TRUE (engine.setSwing (0.25));
    EXPECT_EQ (engine.getTempoSnapshot().bpm, 120.0);  // not yet: the audio thread applies it
    block (64);
    EXPECT_EQ (probeTempo.bpm, 137.0);
    EXPECT_EQ (probeTempo.beatsPerBar, 3.0);
    EXPECT_EQ (probeTempo.swing, 0.25);
    EXPECT_DOUBLE_EQ (probeTempo.beatAtBlockStart, 256 * 120.0 / (60.0 * sr));  // continuous
    auto t = engine.getTempoSnapshot();
    EXPECT_EQ (t.bpm, 137.0);
    EXPECT_EQ (t.beatsPerBar, 3);

    // The clock survives a recompile (a changed rig) and keeps counting
    const auto shown = engine.getTempoSnapshot();
    const double before = static_cast<double> (shown.beatCount) + shown.beatPhase;
    ASSERT_EQ (engine.setRigNow (probeRig ("-3")), "");
    block (64);
    EXPECT_NEAR (probeTempo.beatAtBlockStart, before, 1e-12);

    // Stop / play / align through the queue
    engine.setPlaying (false);
    block (64);
    EXPECT_FALSE (probeTempo.playing);
    EXPECT_FALSE (engine.getTempoSnapshot().playing);
    engine.setPlaying (true);
    block (64);
    EXPECT_TRUE (probeTempo.playing);
    EXPECT_EQ (probeTempo.beatAtBlockStart, 0.0);
    EXPECT_EQ (probeTempo.beatSample, 0);
    engine.alignBeatOne();
    block (64);
    EXPECT_EQ (probeTempo.barSample, 0);
    EXPECT_DOUBLE_EQ (probeTempo.beatAtBlockStart, 3.0);

    // Taps through the queue: 0.5 s apart = 120 BPM
    for (int tap = 0; tap < 3; ++tap)
    {
        engine.tapTempo();
        for (int b = 0; b < 375; ++b)
            block (64);  // 24000 samples
    }
    EXPECT_DOUBLE_EQ (engine.getTempoSnapshot().bpm, 120.0);

    // Power off pauses the clock; the tempo stays. prepare() resets the position, not the tempo.
    engine.setPower (false);
    for (int b = 0; b < 100; ++b)
        block (64);
    t = engine.getTempoSnapshot();
    for (int b = 0; b < 10; ++b)
        block (64);
    EXPECT_EQ (engine.getTempoSnapshot().beatCount, t.beatCount);
    EXPECT_EQ (engine.getTempoSnapshot().beatPhase, t.beatPhase);
    engine.setPower (true);
    engine.prepare (sr, 64);
    block (64);
    EXPECT_EQ (probeTempo.beatAtBlockStart, 0.0);
    EXPECT_DOUBLE_EQ (probeTempo.bpm, 120.0);
    EXPECT_EQ (probeTempo.beatsPerBar, 3.0);
}

TEST (TempoEngine, NodeRunnerAdvancesTheClockPerBlock)
{
    registerProbe();
    test::NodeRunner runner ("TestTempoProbe", "", {}, 48000.0, 333);
    runner.tempoClock.setBpm (137.0);
    runner.run (std::vector<float> (1000, 0.0f));
    // Blocks of 333, 333, 333, 1: the last starts at 999
    EXPECT_EQ (runner.lastTempo.bpm, 137.0);
    EXPECT_DOUBLE_EQ (runner.lastTempo.beatAtBlockStart, 999 * 137.0 / (60.0 * 48000.0));
    EXPECT_DOUBLE_EQ (probeTempo.beatAtBlockStart, runner.lastTempo.beatAtBlockStart);
}

// The tempo is kept between launches: written once a change settles, never by an engine that
// didn't run, and a broken file is ignored
TEST (Tempo, MemoryKeepsTheTempoBetweenLaunches)
{
    const auto file = yup::File::createTempFile (".json");
    file.deleteFile();
    {
        TempoMemory m (file);
        EXPECT_FALSE (m.load().has_value());
        m.update ({}, 0.0);
        m.update ({}, 5000.0);
        EXPECT_FALSE (file.existsAsFile());  // nothing changed

        const TempoDefaults t { 96.5, 3, 0.25, true };
        m.update (t, 6000.0);
        m.update (t, 6500.0);
        EXPECT_FALSE (file.existsAsFile());  // still settling
        m.update (t, 7100.0);
        EXPECT_TRUE (file.existsAsFile());
    }
    {
        TempoMemory m (file);
        const auto t = m.load();
        ASSERT_TRUE (t.has_value());
        EXPECT_EQ (*t, (TempoDefaults { 96.5, 3, 0.25, false }));  // Link isn't kept

        // The audio never ran: the engine still says 120, and the file stays
        m.update ({}, 0.0);
        m.update ({}, 5000.0);
        m.flush();
        EXPECT_DOUBLE_EQ (TempoMemory (file).load()->bpm, 96.5);

        // Quit just after a change
        m.update ({ 140.0, 4, 0.0, false }, 5100.0);
        m.flush();
        EXPECT_DOUBLE_EQ (TempoMemory (file).load()->bpm, 140.0);
    }
    // Applied to an engine, it's the tempo from the first block
    {
        Engine engine;
        engine.prepare (48000.0, 64);
        engine.applyTempoDefaults (*TempoMemory (file).load());
        float in[64] = {}, l[64], r[64];
        const float* ins[] = { in };
        float* outs[] = { l, r };
        engine.process (ins, 1, outs, 2, 64);
        EXPECT_DOUBLE_EQ (engine.getTempoSnapshot().bpm, 140.0);
    }
    file.replaceWithText ("not json");
    EXPECT_FALSE (TempoMemory (file).load().has_value());
    file.deleteFile();
}
