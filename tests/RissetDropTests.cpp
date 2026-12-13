// SPDX-License-Identifier: GPL-2.0-or-later
// RissetDrop (Performance): the port of the human's RissetDrop plugin. Its dry/wet outlets, the
// drop's phases, landing on the grid, the voice ladder, pitch lock, live capture, bypass, reset,
// the tail estimate, rates and block sizes, and the editor's two-cord insert.
#include "NodeRunner.h"

#include "engine/blocks/Performance/RissetDropBlock.h"
#include "engine/graph/RigDescription.h"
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
constexpr double pi = 3.141592653589793;
using Params = std::vector<std::pair<const char*, float>>;

std::vector<float> sine (double freq, double seconds, double sr, double amp = 0.25)
{
    std::vector<float> v (static_cast<std::size_t> (seconds * sr));
    for (std::size_t i = 0; i < v.size(); ++i)
        v[i] = static_cast<float> (amp * std::sin (2.0 * pi * freq * static_cast<double> (i) / sr));
    return v;
}

/** Short decaying clicks on every 8th note (120 BPM), plus a quiet tone, like a riff. */
std::vector<float> riff (double seconds, double sr)
{
    std::vector<float> v (static_cast<std::size_t> (seconds * sr));
    const auto period = static_cast<std::size_t> (0.25 * sr);
    for (std::size_t i = 0; i < v.size(); ++i)
    {
        const double t = static_cast<double> (i % period) / sr;
        v[i] = static_cast<float> (0.4 * std::exp (-t * 40.0) * std::sin (2.0 * pi * 110.0 * t)
                                   + 0.05 * std::sin (2.0 * pi * 220.0 * static_cast<double> (i) / sr));
    }
    return v;
}

float maxAbs (const std::vector<float>& v, std::size_t from = 0, std::size_t to = ~std::size_t {})
{
    float m = 0.0f;
    for (std::size_t i = from; i < std::min (to, v.size()); ++i)
        m = std::max (m, std::abs (v[i]));
    return m;
}

double rms (const std::vector<float>& v, std::size_t from, std::size_t to)
{
    double s = 0.0;
    to = std::min (to, v.size());
    for (std::size_t i = from; i < to; ++i)
        s += static_cast<double> (v[i]) * static_cast<double> (v[i]);
    return std::sqrt (s / static_cast<double> (std::max<std::size_t> (1, to - from)));
}

/** Magnitude of one frequency over [from, to) (a single-bin DFT). */
double bin (const std::vector<float>& v, double freq, double sr, std::size_t from, std::size_t to)
{
    double re = 0.0, im = 0.0;
    for (std::size_t i = from; i < to; ++i)
    {
        const double w = 2.0 * pi * freq * static_cast<double> (i) / sr;
        re += static_cast<double> (v[i]) * std::cos (w);
        im += static_cast<double> (v[i]) * std::sin (w);
    }
    return std::hypot (re, im) / static_cast<double> (to - from);
}

std::vector<float> slice (const std::vector<float>& v, std::size_t from, std::size_t length)
{
    return { v.begin() + static_cast<std::ptrdiff_t> (from), v.begin() + static_cast<std::ptrdiff_t> (from + length) };
}

RissetDropBlock& block (NodeRunner& r) { return static_cast<RissetDropBlock&> (r.get()); }

/** Runs `input` in pieces of `seconds` (the last may be shorter), collecting the wet and dry. */
struct Take
{
    std::vector<float> wet, wetRight, dry;
    void add (NodeRunner& r, const std::vector<float>& in)
    {
        const auto w = r.runWet (in);
        wet.insert (wet.end(), w.begin(), w.end());
        wetRight.insert (wetRight.end(), r.right.begin(), r.right.end());
        dry.insert (dry.end(), r.dry.begin(), r.dry.end());
    }
};
} // namespace

TEST (RissetDrop, CatalogPortsAndParams)
{
    const auto* e = findCatalogEntry ("RissetDrop", {});
    ASSERT_NE (e, nullptr);
    EXPECT_EQ (e->category, std::string ("Performance"));
    EXPECT_TRUE (e->dryWet);

    // Next to the Looper in the registry (so in the palette)
    const auto& entries = BlockRegistry::getInstance().getEntries();
    std::size_t looper = entries.size(), risset = entries.size();
    for (std::size_t i = 0; i < entries.size(); ++i)
    {
        if (std::string (entries[i].type) == "Looper")
            looper = i;
        if (std::string (entries[i].type) == "RissetDrop")
            risset = i;
    }
    ASSERT_LT (looper, entries.size());
    EXPECT_EQ (risset, looper + 1);

    NodeRunner r ("RissetDrop", "", {}, 48000.0, 64, 2);
    const auto& info = r.get().getInfo();
    EXPECT_EQ (info.tailPolicy, TailPolicy::ringOut);
    ASSERT_EQ (info.outputs.size(), 2u);
    EXPECT_EQ (std::string (info.outputs[0].name), "dry");
    EXPECT_EQ (std::string (info.outputs[1].name), "wet");
    EXPECT_EQ (info.outputs[1].channels, 2);

    const auto def = [&] (const char* id) { return r.get().getParamSpecs()[static_cast<std::size_t> (r.get().findParam (id))].def; };
    EXPECT_EQ (def ("drop"), 0.0f);
    EXPECT_EQ (def ("rate"), 0.1f);
    EXPECT_EQ (def ("ramp_beats"), 4.0f);
    EXPECT_EQ (def ("loop"), 5.0f);  // 2 bars
    EXPECT_EQ (def ("voices"), 4.0f);
    EXPECT_EQ (def ("focus"), 16.0f);
    EXPECT_EQ (def ("return_mode"), 0.0f);  // On grid
    EXPECT_EQ (def ("mode"), 0.0f);         // Varispeed
    EXPECT_EQ (def ("capture"), 1.0f);      // Live
    EXPECT_EQ (def ("dry_mode"), 1.0f);     // Gated
    EXPECT_LT (r.get().findParam ("mix"), 0);

    // Loop lengths: beats, then bars of the metre
    EXPECT_EQ (RissetDropBlock::loopBeatsFor (0, 4.0), 0.25);
    EXPECT_EQ (RissetDropBlock::loopBeatsFor (3, 4.0), 2.0);
    EXPECT_EQ (RissetDropBlock::loopBeatsFor (4, 3.0), 3.0);
    EXPECT_EQ (RissetDropBlock::loopBeatsFor (6, 7.0), 28.0);
    EXPECT_EQ (RissetDropBlock::loopBeatsFor (99, 4.0), 16.0);
}

// Every rate and block size: finite and bounded; the dry outlet is the input exactly; the wet is
// exactly 0 before the drop, sounds during it, and is exactly 0 again once it has landed
TEST (RissetDrop, DryIsUnityAndWetDropsAndLandsAtAnyRateAndBlockSize)
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
        for (const int blockSize : { 1, 7, 333, 2048 })
        {
            SCOPED_TRACE (std::to_string (sr) + " Hz, block " + std::to_string (blockSize));
            NodeRunner r ("RissetDrop", "", { { "ramp_beats", 1.0f }, { "loop", 3.0f }, { "rate", 2.0f }, { "dry_mode", 0.0f } }, sr, blockSize, 2);
            const auto in = riff (9.0, sr);
            const auto at = [&] (double s) { return static_cast<std::size_t> (s * sr); };
            Take take;
            take.add (r, slice (in, 0, at (1.5)));
            EXPECT_EQ (block (r).getPhase(), risset::Phase::idle);
            r.set ("drop", 1.0f);
            take.add (r, slice (in, at (1.5), at (2.0)));
            EXPECT_EQ (block (r).getPhase(), risset::Phase::engaged);
            r.set ("drop", 0.0f);
            take.add (r, slice (in, at (3.5), in.size() - at (3.5)));

            for (std::size_t i = 0; i < take.wet.size(); ++i)
            {
                ASSERT_TRUE (std::isfinite (take.wet[i]) && std::isfinite (take.wetRight[i])) << i;
                ASSERT_LT (std::abs (take.wet[i]), 2.0f) << i;
            }
            // Dry: the input, sample for sample (the input over the three runs)
            std::vector<float> fed = slice (in, 0, at (1.5));
            const auto mid = slice (in, at (1.5), at (2.0));
            fed.insert (fed.end(), mid.begin(), mid.end());
            const auto rest = slice (in, at (3.5), in.size() - at (3.5));
            fed.insert (fed.end(), rest.begin(), rest.end());
            ASSERT_EQ (take.dry.size(), fed.size());
            for (std::size_t i = 0; i < fed.size(); ++i)
                ASSERT_EQ (take.dry[i], fed[i]) << i;

            EXPECT_EQ (maxAbs (take.wet, 0, at (1.5)), 0.0f);
            EXPECT_EQ (maxAbs (take.wetRight, 0, at (1.5)), 0.0f);
            EXPECT_GT (rms (take.wet, at (1.7), at (3.5)), 0.01);
            // Landed (whether the planner found an on-grid return depends on the bar phase at the
            // drop: see the Gated test for one that does), and the wet is exactly 0 again
            EXPECT_EQ (block (r).getPhase(), risset::Phase::idle);
            EXPECT_EQ (maxAbs (take.wet, take.wet.size() - at (0.2)), 0.0f);
            EXPECT_EQ (maxAbs (take.wetRight, take.wetRight.size() - at (0.2)), 0.0f);
        }
}

// On a tone whose period divides the loop, the voice at 1x is the input: at the engage the wet
// replaces the dry seamlessly (Dry mode Gated: dry + wet = the input), and the landing on the
// grid puts it back in phase with the input
TEST (RissetDrop, GatedEngageAndLandingAreSeamlessOnTheGrid)
{
    const double sr = 48000.0;
    NodeRunner r ("RissetDrop", "", { { "dry_mode", 1.0f }, { "loop", 2.0f }, { "ramp_beats", 2.0f }, { "rate", 1.0f } }, sr, 64, 2);
    const auto in = sine (100.0, 12.0, sr);  // 480-sample period; 1 beat = 24000 samples
    const auto at = [&] (double s) { return static_cast<std::size_t> (s * sr); };

    Take take;
    take.add (r, slice (in, 0, at (2.0)));
    r.set ("drop", 1.0f);
    take.add (r, slice (in, at (2.0), at (3.0)));
    // Engaging: the wet fades in over 15 ms between two equal signals
    for (std::size_t i = at (2.0); i < at (2.05); ++i)
        ASSERT_NEAR (take.dry[i] + take.wet[i], in[i], 2.0e-3f) << i;
    EXPECT_LT (maxAbs (take.dry, at (2.02), at (3.0)), 1.0e-6f);  // gated: only the wet now

    r.set ("drop", 0.0f);
    take.add (r, slice (in, at (5.0), at (7.0)));
    const auto& engine = block (r).getEngine();
    ASSERT_EQ (block (r).getPhase(), risset::Phase::idle);
    EXPECT_TRUE (engine.isReleaseAligned());
    EXPECT_LT (std::abs (engine.getCentreVoiceGridError()), 1.0e-3);

    // After landing: dry is the input exactly, wet exactly 0
    const std::size_t end = take.wet.size();
    for (std::size_t i = end - at (0.5); i < end; ++i)
    {
        ASSERT_EQ (take.wet[i], 0.0f) << i;
        ASSERT_EQ (take.dry[i], in[i]) << i;  // the runs fed the input contiguously
    }
}

// The ladder: with Rate 0 the voices sit an octave of speed apart (0.25x .. 4x around 1x). In
// Varispeed a 200 Hz tone comes out at 100 and 400 Hz too; in Pitch lock only the tempo changes
TEST (RissetDrop, VoicesAreAnOctaveApartAndPitchLockKeepsThePitch)
{
    const double sr = 48000.0;
    const auto at = [&] (double s) { return static_cast<std::size_t> (s * sr); };
    const auto run = [&] (float mode)
    {
        NodeRunner r ("RissetDrop", "", { { "rate", 0.0f }, { "focus", 0.0f }, { "ramp_beats", 0.25f }, { "voices", 5.0f }, { "mode", mode } }, sr, 64, 2);
        r.runWet (sine (200.0, 2.5, sr));
        r.set ("drop", 1.0f);
        const auto wet = r.runWet (sine (200.0, 2.0, sr));
        EXPECT_EQ (block (r).getEngine().getNumVoices(), 5);
        EXPECT_EQ (block (r).getEngine().getPhiVelocity(), 0.0);
        const double f0 = bin (wet, 200.0, sr, at (0.5), at (2.0));
        return std::pair { bin (wet, 400.0, sr, at (0.5), at (2.0)) / f0, bin (wet, 100.0, sr, at (0.5), at (2.0)) / f0 };
    };
    const auto [vari400, vari100] = run (0.0f);
    const auto [lock400, lock100] = run (1.0f);
    EXPECT_GT (vari400, 0.1) << "varispeed: the 2x voice";
    EXPECT_GT (vari100, 0.1) << "varispeed: the 0.5x voice";
    EXPECT_LT (lock400, 0.1 * vari400) << "pitch lock: no 2x pitch";
    EXPECT_LT (lock100, 0.1 * vari100) << "pitch lock: no 0.5x pitch";
}

// Rate sets the acceleration in octaves per bar at the engine tempo, and its sign
TEST (RissetDrop, RateFollowsTheTempoAndItsSign)
{
    const double sr = 48000.0;
    for (const double bpm : { 90.0, 140.0 })
        for (const float rate : { 1.5f, -2.0f })
        {
            NodeRunner r ("RissetDrop", "", { { "rate", rate }, { "ramp_beats", 0.25f } }, sr, 64, 2);
            r.tempoClock.setBpm (bpm);
            r.runWet (riff (2.0, sr));
            r.set ("drop", 1.0f);
            r.runWet (riff (1.0, sr));
            ASSERT_EQ (block (r).getPhase(), risset::Phase::engaged);
            const double barSeconds = 4.0 * 60.0 / bpm;
            const double octavesPerSecond = block (r).getEngine().getPhiVelocity() * sr;
            EXPECT_NEAR (octavesPerSecond, static_cast<double> (rate) / barSeconds, 1.0e-6) << bpm << " BPM, rate " << rate;
        }
}

// Return Free takes Ramp (unless the speed cap stretches it); On grid lands in phase
TEST (RissetDrop, ReturnFreeTakesTheRamp)
{
    const double sr = 48000.0;
    NodeRunner r ("RissetDrop", "", { { "rate", 0.5f }, { "ramp_beats", 4.0f }, { "return_mode", 1.0f } }, sr, 64, 2);
    r.runWet (riff (2.0, sr));
    r.set ("drop", 1.0f);
    r.runWet (riff (3.0, sr));
    r.set ("drop", 0.0f);
    r.runWet (riff (0.01, sr));
    EXPECT_EQ (block (r).getPhase(), risset::Phase::releasing);
    EXPECT_FALSE (block (r).getEngine().isReleaseAligned());
    EXPECT_NEAR (block (r).getEngine().getPlannedReleaseSamples(), 2.0 * sr, 1.0);  // 4 beats at 120 BPM
}

// Live capture swaps in the newest complete loop once per loop; Freeze never does
TEST (RissetDrop, LiveCaptureRefreshesTheLoop)
{
    const double sr = 48000.0;
    for (const float capture : { 0.0f, 1.0f })
    {
        NodeRunner r ("RissetDrop", "", { { "loop", 2.0f }, { "capture", capture } }, sr, 64, 2);
        r.runWet (riff (1.0, sr));
        r.set ("drop", 1.0f);
        const auto wet = r.runWet (riff (3.2, sr));  // 0.5 s loops
        for (const float v : wet)
            ASSERT_TRUE (std::isfinite (v));
        if (capture > 0.5f)
            EXPECT_GE (block (r).getEngine().getRefreshCount(), 4);
        else
            EXPECT_EQ (block (r).getEngine().getRefreshCount(), 0);
    }
}

// Mono in: the wet is stereo, L = R; a stereo input keeps its sides
TEST (RissetDrop, MonoInputGivesIdenticalWetSides)
{
    const double sr = 48000.0;
    NodeRunner r ("RissetDrop", "", { { "ramp_beats", 1.0f }, { "loop", 4.0f } }, sr, 333, 2);
    r.runWet (riff (2.0, sr));
    r.set ("drop", 1.0f);
    const auto wet = r.runWet (riff (2.0, sr));
    EXPECT_GT (rms (wet, 0, wet.size()), 0.01);
    for (std::size_t i = 0; i < wet.size(); ++i)
        ASSERT_EQ (wet[i], r.right[i]) << i;
}

// Bypass releases the drop: the dry outlet stays the input, the wet lands and goes silent, then
// the ring-out bypass stops the block (exact silence)
TEST (RissetDrop, BypassReleasesThenFallsSilent)
{
    const double sr = 48000.0;
    NodeRunner r ("RissetDrop", "", { { "ramp_beats", 1.0f }, { "loop", 4.0f }, { "rate", 1.0f }, { "capture", 0.0f }, { "dry_mode", 0.0f } }, sr, 64, 2);
    r.runWet (riff (2.0, sr));
    r.set ("drop", 1.0f);
    r.runWet (riff (2.0, sr));
    ASSERT_EQ (block (r).getPhase(), risset::Phase::engaged);

    r.set ("bypass", 1.0f);
    const auto in = riff (8.0, sr);
    const auto wet = r.runWet (in);
    for (std::size_t i = 0; i < in.size(); ++i)
        ASSERT_NEAR (r.dry[i], in[i], 1.0e-6f) << i;
    EXPECT_GT (rms (wet, 0, static_cast<std::size_t> (0.2 * sr)), 0.005);  // still returning
    EXPECT_EQ (block (r).getPhase(), risset::Phase::idle);
    EXPECT_EQ (maxAbs (wet, wet.size() - static_cast<std::size_t> (0.5 * sr)), 0.0f);

    // Drop while bypassed: nothing
    r.set ("drop", 0.0f);
    r.set ("drop", 1.0f);
    EXPECT_EQ (maxAbs (r.runWet (riff (1.0, sr))), 0.0f);
}

// reset(): back to idle, wet silent, and the audio before it is forgotten (a drop right after
// it loops silence, not the old tone), without zeroing the history on the audio thread
TEST (RissetDrop, ResetForgetsTheHistory)
{
    const double sr = 48000.0;
    NodeRunner r ("RissetDrop", "", { { "ramp_beats", 0.25f }, { "loop", 4.0f } }, sr, 64, 2);
    r.runWet (sine (150.0, 3.0, sr));
    r.set ("drop", 1.0f);
    EXPECT_GT (rms (r.runWet (sine (150.0, 0.5, sr)), 0, static_cast<std::size_t> (0.5 * sr)), 0.01);

    r.get().reset();
    EXPECT_EQ (block (r).getPhase(), risset::Phase::idle);
    EXPECT_NEAR (r.get().tailEstimateSeconds(), 0.05f, 1.0e-6f);
    r.set ("drop", 0.0f);
    r.runWet (std::vector<float> (static_cast<std::size_t> (0.3 * sr), 0.0f));  // shorter than the 2 s loop
    r.set ("drop", 1.0f);
    const auto wet = r.runWet (std::vector<float> (static_cast<std::size_t> (0.5 * sr), 0.0f));
    EXPECT_LT (maxAbs (wet), 1.0e-6f);
}

// Tail estimate: short while idle; while dropping it covers the return, and after a release the
// wet is silent within it
TEST (RissetDrop, TailEstimateCoversTheReturn)
{
    const double sr = 48000.0;
    NodeRunner r ("RissetDrop", "", { { "ramp_beats", 2.0f }, { "loop", 3.0f } }, sr, 64, 2);
    r.runWet (riff (2.0, sr));
    EXPECT_NEAR (r.get().tailEstimateSeconds(), 0.05f, 1.0e-6f);
    r.set ("drop", 1.0f);
    r.runWet (riff (2.0, sr));
    const float engaged = r.get().tailEstimateSeconds();
    EXPECT_GT (engaged, 1.0f);
    EXPECT_LE (engaged, 12.0f);

    r.set ("drop", 0.0f);
    r.runWet (riff (0.01, sr));
    const float releasing = r.get().tailEstimateSeconds();
    EXPECT_GT (releasing, 0.03f);
    EXPECT_LE (releasing, engaged);
    const auto wet = r.runWet (riff (static_cast<double> (releasing) + 0.05, sr));
    EXPECT_EQ (block (r).getPhase(), risset::Phase::idle);
    EXPECT_EQ (maxAbs (wet, wet.size() - 64), 0.0f);
}

// Dropping RissetDrop on a cord wires both its outlets onward, as for the other dry/wet blocks
TEST (RissetDrop, InsertOnCordWiresBothOutlets)
{
    RigModel m;
    edits::addBlock (m, "Input", {}, 0, 0);
    edits::addBlock (m, "Output", {}, 0, 200);
    ASSERT_TRUE (edits::connect (m, "input", 0, "output", 0));
    const auto id = edits::addBlock (m, "RissetDrop", {}, 0, 100);
    EXPECT_EQ (id, "rissetdrop");
    ASSERT_TRUE (edits::insertOnCord (m, id, 0));
    const auto cords = RigDescription::fromModel (m).cords;
    const auto has = [&] (const std::string& from, int fromPort, const std::string& to)
    { return std::any_of (cords.begin(), cords.end(), [&] (const auto& c) { return c.from == from && c.fromPort == fromPort && c.to == to; }); };
    EXPECT_TRUE (has ("input", 0, id));
    EXPECT_TRUE (has (id, 0, "output"));
    EXPECT_TRUE (has (id, 1, "output"));
    EXPECT_EQ (cords.size(), 3u);
    EXPECT_TRUE (edits::canExtract (m, id));
}

