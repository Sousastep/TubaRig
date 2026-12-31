// SPDX-License-Identifier: GPL-2.0-or-later
// Pitch as a cord: the Pitch Tracker's outlet, the pitch and env inlets, and the lowpasses'
// Pitch track / Track offset / Glide.
#include "engine/dsp/PitchSignal.h"
#include "engine/graph/BlockRegistry.h"
#include "engine/graph/Engine.h"
#include "engine/graph/RigEdits.h"

#include <gtest/gtest.h>

#include <atomic>
#include <cmath>
#include <string>
#include <vector>

using namespace tubarig;

namespace
{
constexpr double sr = 48000.0;
constexpr double pi = 3.141592653589793;
const char* const lowpasses[] = { "JB LPF", "Dual-SVF", "OTA", "Sallen-Key" };

/** Runs a Filter directly with its four inlets; analysis and cords set by the test. */
struct FilterRig
{
    FilterRig (const char* variant, std::vector<std::pair<const char*, float>> params)
    {
        node = BlockRegistry::getInstance().create ("Filter", variant);
        for (const auto& [id, v] : params)
            set (id, v);
        node->prepareNode (sr, 64);
        for (auto* b : { &in, &mod, &env, &pitch })
        {
            b->allocate (1, 64);
            b->clear (64);
        }
        out.allocate (node->getInfo().outputs[0].channels == 2 ? 2 : 1, 64);
    }

    void set (const char* id, float v)
    {
        ASSERT_GE (node->findParam (id), 0) << id;
        node->setParam (node->findParam (id), v);
    }

    std::vector<float> run (const std::vector<float>& x)
    {
        std::vector<float> y (x.size());
        for (std::size_t pos = 0; pos + 64 <= x.size(); pos += 64)
        {
            std::copy_n (x.data() + pos, 64, in.channel (0));
            std::fill_n (env.channel (0), 64, envIn);
            std::fill_n (pitch.channel (0), 64, pitchsignal::fromHz (pitchIn));
            AudioPorts audio;
            audio.numInputs = 4;
            audio.numOutputs = 1;
            const ChannelBuffer* ins[] = { &in, &mod, &env, &pitch };
            const bool on[] = { true, false, envWired, pitchWired };
            for (int p = 0; p < 4; ++p)
            {
                audio.inputs[p] = ins[p];
                audio.connected[p] = on[p];
            }
            audio.outputs[0] = &out;
            ControlPorts control;
            control.analysis = &analysis;
            node->processNode (audio, control, 64);
            EXPECT_EQ (control.analysis, &analysis);
            std::copy_n (out.channel (0), 64, y.data() + pos);
        }
        return y;
    }

    /** Settled gain of a quiet sine, in dB. */
    double gainDb (double hz)
    {
        std::vector<float> x (24000);
        for (std::size_t i = 0; i < x.size(); ++i)
            x[i] = 0.01f * static_cast<float> (std::sin (2.0 * pi * hz * static_cast<double> (i) / sr));
        const auto y = run (x);
        double a = 0.0, b = 0.0;
        for (std::size_t i = 12000; i < 23936; ++i)
        {
            a += static_cast<double> (x[i]) * static_cast<double> (x[i]);
            b += static_cast<double> (y[i]) * static_cast<double> (y[i]);
        }
        return 10.0 * std::log10 (b / a);
    }

    EffectNodePtr node;
    ChannelBuffer in, mod, env, pitch, out;
    AnalysisContext analysis;
    bool envWired = false, pitchWired = false;
    float envIn = 0.0f, pitchIn = 0.0f;
};

/** The gain at `hz` with the cutoff knob at fc and no tracking. */
double knobGain (const char* variant, float fc, double hz)
{
    FilterRig r (variant, { { "cutoff_hz", fc } });
    return r.gainDb (hz);
}

/** Tells the test the pitch it is handed. */
std::atomic<float> heardPitch { 0.0f }, lowestHeard { 1.0e9f };
class PitchProbe final : public EffectNode
{
public:
    BlockInfo info() const override
    {
        BlockInfo b;
        b.type = "TestPitchProbe";
        b.inputs = { { "in", PortSpec::autoChannels }, PortSpec::pitchInput() };
        b.outputs = { { "out", PortSpec::autoChannels } };
        return b;
    }
    void prepare (double, int) override {}
    void process (AudioPorts& audio, ControlPorts& control, int n) noexcept override
    {
        audio.outputs[0]->clear (n);
        heardPitch = control.analysis->pitchHz;
        if (control.analysis->pitchHz > 0.0f)
            lowestHeard = std::min (lowestHeard.load(), control.analysis->pitchHz);
    }
    void reset() noexcept override {}
};

/** Seconds of a harmonic tone on each of two device channels. */
void play (Engine& engine, double seconds, double hz0, double hz1)
{
    static std::size_t t = 0;
    for (int b = 0; b < static_cast<int> (seconds * sr / 64.0); ++b)
    {
        float x0[64], x1[64], l[64], r[64];
        for (int i = 0; i < 64; ++i, ++t)
        {
            const auto tone = [] (double hz, std::size_t at)
            {
                double v = 0.0;
                for (int h = 1; h <= 8; ++h)
                    v += std::sin (2.0 * pi * h * hz * static_cast<double> (at) / sr) / h;
                return static_cast<float> (0.2 * v);
            };
            x0[i] = tone (hz0, t);
            x1[i] = tone (hz1, t);
        }
        const float* in[] = { x0, x1 };
        float* out[] = { l, r };
        engine.process (in, 2, out, 2, 64);
    }
}
} // namespace

//==============================================================================
TEST (PitchSignal, RoundTripsAndZeroIsNoNote)
{
    for (const float hz : { 27.5f, 41.2f, 58.27f, 116.5f, 440.0f, 1000.0f })
        EXPECT_NEAR (pitchsignal::toHz (pitchsignal::fromHz (hz)) / hz, 1.0f, 1.0e-4f);
    EXPECT_EQ (pitchsignal::fromHz (0.0f), 0.0f);
    EXPECT_EQ (pitchsignal::toHz (0.0f), 0.0f);
    // An octave is 1/6 everywhere
    EXPECT_NEAR (pitchsignal::fromHz (110.0f) - pitchsignal::fromHz (55.0f), 1.0f / 6.0f, 1.0e-6f);
}

TEST (PitchTracking, CutoffFollowsTheNotePlusTheOffset)
{
    for (const char* v : lowpasses)
        for (const float note : { 58.27f, 116.54f })
        {
            // Offset +2: the cutoff is 4 x the note, whatever the knob says
            FilterRig r (v, { { "cutoff_hz", 3000.0f }, { "pitch_track", 100.0f }, { "track_offset", 2.0f } });
            r.analysis.pitchHz = note;
            EXPECT_NEAR (r.gainDb (600.0), knobGain (v, 4.0f * note, 600.0), 0.1) << v << " " << note;

            // 50 %: halfway in octaves between the knob and that
            r.set ("pitch_track", 50.0f);
            EXPECT_NEAR (r.gainDb (600.0), knobGain (v, std::sqrt (3000.0f * 4.0f * note), 600.0), 0.1) << v << " " << note;
        }
}

TEST (PitchTracking, OffAndBeforeTheFirstNoteItIsTheKnob)
{
    std::vector<float> x (9600);
    for (std::size_t i = 0; i < x.size(); ++i)
        x[i] = 0.3f * static_cast<float> (std::sin (0.013 * static_cast<double> (i)));
    for (const char* v : lowpasses)
    {
        FilterRig plain (v, { { "cutoff_hz", 300.0f } });
        FilterRig off (v, { { "cutoff_hz", 300.0f }, { "track_offset", 4.0f }, { "glide_ms", 300.0f } });
        off.analysis.pitchHz = 80.0f;
        FilterRig noNote (v, { { "cutoff_hz", 300.0f }, { "pitch_track", 100.0f } });
        const auto a = plain.run (x);
        EXPECT_EQ (a, off.run (x)) << v;     // bit for bit
        EXPECT_EQ (a, noNote.run (x)) << v;
    }
}

TEST (PitchTracking, TheWiredNoteWinsAndHoldsWhenTheCordHasNone)
{
    FilterRig r ("JB LPF", { { "pitch_track", 100.0f }, { "track_offset", 2.0f } });
    r.analysis.pitchHz = 40.0f;
    r.pitchWired = true;
    r.pitchIn = 100.0f;
    EXPECT_NEAR (r.gainDb (600.0), knobGain ("JB LPF", 400.0f, 600.0), 0.1);
    r.pitchIn = 0.0f;  // no note on the cord
    EXPECT_NEAR (r.gainDb (600.0), knobGain ("JB LPF", 400.0f, 600.0), 0.1);
    r.pitchWired = false;  // back to the engine's
    EXPECT_NEAR (r.gainDb (600.0), knobGain ("JB LPF", 160.0f, 600.0), 0.1);
}

TEST (PitchTracking, GlideSetsHowFastItArrives)
{
    // An octave up: after one time constant the cutoff has covered 63 % of it
    const auto after = [] (float glideMs, double ms)
    {
        FilterRig r ("JB LPF", { { "pitch_track", 100.0f }, { "track_offset", 0.0f }, { "glide_ms", glideMs }, { "resonance", 0.0f } });
        r.analysis.pitchHz = 200.0f;
        r.run (std::vector<float> (9600));
        r.analysis.pitchHz = 400.0f;
        r.run (std::vector<float> (static_cast<std::size_t> (ms * 0.001 * sr / 64.0) * 64));
        // Freeze it there: a very long glide from now on
        r.set ("glide_ms", 500.0f);
        std::vector<float> x (1536);
        x[0] = 1.0f;  // the impulse response's DC-normalised slope gives the cutoff
        const auto h = r.run (x);
        double m0 = 0.0, m1 = 0.0;
        for (std::size_t i = 0; i < h.size(); ++i)
        {
            m0 += static_cast<double> (h[i]);
            m1 += static_cast<double> (h[i]) * static_cast<double> (i);
        }
        return 4.0 * 0.70710678 / (2.0 * pi * (m1 / m0) / sr);  // group delay at DC of two Butterworth stages
    };
    EXPECT_GT (after (5.0f, 40.0), 380.0);
    EXPECT_NEAR (std::log2 (after (200.0f, 200.0) / 200.0), 0.632, 0.06);
}

TEST (PitchTracking, NoteJumpsDontClick)
{
    // A held 60 Hz sine while the tracked note jumps two octaves, at the fastest glide: the
    // sharpest corner stays within twice that of the steady filter at its brightest
    const auto sharpest = [] (const std::vector<float>& y, std::size_t from)
    {
        double worst = 0.0;
        for (std::size_t i = from; i + 2 < y.size(); ++i)
            worst = std::max (worst, std::abs (static_cast<double> (y[i + 2]) - 2.0 * static_cast<double> (y[i + 1]) + static_cast<double> (y[i])));
        return worst;
    };
    for (const char* v : lowpasses)
    {
        std::vector<float> x (9600);
        for (std::size_t i = 0; i < x.size(); ++i)
            x[i] = 0.2f * static_cast<float> (std::sin (2.0 * pi * 60.0 * static_cast<double> (i) / sr));
        FilterRig r (v, { { "pitch_track", 100.0f }, { "glide_ms", 0.0f } });
        r.analysis.pitchHz = 200.0f;
        const double steady = sharpest (r.run (x), 4800);
        double jumps = 0.0;
        for (const float hz : { 50.0f, 200.0f, 50.0f, 200.0f })
        {
            r.analysis.pitchHz = hz;
            jumps = std::max (jumps, sharpest (r.run (x), 0));
        }
        RecordProperty (v, std::to_string (jumps / steady));
        EXPECT_LT (jumps, 2.0 * steady + 1.0e-4) << v;
    }
}

TEST (PitchTracking, TheEnvInletReplacesThePlayingLevel)
{
    for (const char* v : lowpasses)
    {
        FilterRig r (v, { { "cutoff_hz", 200.0f }, { "env_amount", 2.0f } });
        r.analysis.envelope = 1.0f;  // full level: +2 oct
        EXPECT_NEAR (r.gainDb (600.0), knobGain (v, 800.0f, 600.0), 0.1) << v;
        r.envWired = true;
        r.envIn = 0.5f;
        EXPECT_NEAR (r.gainDb (600.0), knobGain (v, 400.0f, 600.0), 0.1) << v;
        r.envWired = false;
        EXPECT_NEAR (r.gainDb (600.0), knobGain (v, 800.0f, 600.0), 0.1) << v;
    }
}

//==============================================================================
TEST (PitchCord, TheTrackerTracksWhatIsWiredIntoIt)
{
    BlockRegistry::getInstance().add ({ "TestPitchProbe", "", [] { return EffectNodePtr (std::make_shared<PitchProbe>()); } });
    Engine engine;
    engine.prepare (sr, 64);
    RigDescription rig;
    rig.nodes = { { "in", "Input", "", {} }, { "in2", "Input", "", { { "channel", 1.0f } } }, { "tracker", "Pitch Tracker", "", {} },
                  { "probe", "TestPitchProbe", "", {} }, { "out", "Output", "", {} } };
    rig.cords = { { "in", "probe", 0, 0 }, { "probe", "out", 0, 0 } };
    const auto near = [] (double hz) { EXPECT_NEAR (1200.0 * std::log2 (static_cast<double> (heardPitch.load()) / hz), 0.0, 10.0) << hz; };

    // Nothing wired: the engine's analysis of channel 0
    ASSERT_EQ (engine.setRigNow (rig), "");
    play (engine, 0.4, 58.27, 98.0);
    near (58.27);

    // The tracker, unwired, passes the same note on
    rig.cords.push_back ({ "tracker", "probe", 0, 1 });
    ASSERT_EQ (engine.setRigNow (rig), "");
    play (engine, 0.2, 58.27, 98.0);
    near (58.27);

    // Fed channel 1, it tracks that, and its box shows it
    rig.cords.push_back ({ "in2", "tracker", 0, 0 });
    lowestHeard = 1.0e9f;
    ASSERT_EQ (engine.setRigNow (rig), "");
    play (engine, 0.4, 58.27, 98.0);
    near (98.0);
    EXPECT_NEAR (engine.getAnalysis().pitchHz, 58.27f, 0.5f);
    for (const auto& n : engine.getNodes())
        if (n.id == "tracker")
        {
            AnalysisContext shown;
            unsigned onsets = 0;
            EXPECT_TRUE (n.node->readAnalysis (shown, onsets));
            EXPECT_NEAR (shown.pitchHz, 98.0f, 0.5f);
        }

    // Deleted while playing: back to the engine's at once, never a faded (lower) note
    auto without = rig;
    without.nodes.erase (without.nodes.begin() + 2);
    without.cords.resize (2);
    ASSERT_EQ (engine.setRigNow (without), "");
    play (engine, 0.2, 58.27, 98.0);
    near (58.27);

    // Added again already wired: no swoop up from nothing either
    ASSERT_EQ (engine.setRigNow (rig), "");
    play (engine, 0.4, 58.27, 98.0);
    near (98.0);
    EXPECT_GT (lowestHeard.load(), 55.0f);
}

TEST (PitchCord, EveryPitchFollowingVariantHasTheInletLast)
{
    int count = 0;
    for (const auto& e : BlockRegistry::getInstance().getEntries())
    {
        if (std::string (e.type).rfind ("Test", 0) == 0)
            continue;
        const auto inputs = e.create()->info().inputs;
        for (std::size_t p = 0; p < inputs.size(); ++p)
            if (inputs[p].pitch)
            {
                ++count;
                EXPECT_EQ (p, inputs.size() - 1) << e.type << " " << e.variant;
                EXPECT_LE (inputs.size(), static_cast<std::size_t> (AudioPorts::maxPorts));
            }
    }
    EXPECT_EQ (count, 28);  // Plugin 1, Script 1, Filter 4, Octaver 3, Fundamental 1, Pitch Shifter 4, Freq Shifter 2, Tremolo 2, Flanger 1, Phaser 2,
                            // Tuba Synth 2, Formant 1, Comb 1, Distortion 1, Wavefolder 1, Bitcrusher 1
}

TEST (PitchCord, AVariantChangeKeepsOrDropsIt)
{
    RigModel m;
    const auto tracker = edits::addBlock (m, "Pitch Tracker", {}, 0, 0);
    const auto filter = edits::addBlock (m, "Filter", "JB LPF", 0, 100);
    const auto comb = edits::addBlock (m, "Comb", "Pitch-tracked", 0, 200);
    ASSERT_TRUE (edits::connect (m, tracker, 0, filter, 3));
    ASSERT_TRUE (edits::connect (m, tracker, 0, comb, 2));
    edits::setVariant (m, filter, "OTA");
    EXPECT_EQ (edits::cords (m).size(), 2u);
    edits::setVariant (m, comb, "Scream");  // doesn't follow the pitch: no such inlet
    EXPECT_EQ (edits::cords (m).size(), 1u);
    ASSERT_TRUE (m.getUndoManager().undo());  // one step
    EXPECT_EQ (edits::cords (m).size(), 2u);
    EXPECT_EQ (m.findNode (yup::String (comb)).getProperty (ids::variant).toString(), "Pitch-tracked");
}
