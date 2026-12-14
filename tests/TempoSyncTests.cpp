// SPDX-License-Identifier: GPL-2.0-or-later
// Tempo sync of effects (PLAN_TEMPO 8d): TempoSync (rate~ sync modes), synced LFO Classic and
// Tremolo, the Milestone-7 bar-locked ports, Barberpole comb and Reese.

#include "NodeRunner.h"
#include "engine/core/Subdivision.h"
#include "engine/dsp/TempoSync.h"

#include <gtest/gtest.h>

#include <cmath>
#include <utility>
#include <vector>

using namespace tubarig;
using test::NodeRunner;

namespace
{
constexpr double pi = 3.141592653589793;

std::vector<float> tone (double freq, int length, double sr = 48000.0, float amp = 0.3f)
{
    std::vector<float> v (static_cast<std::size_t> (length));
    for (int i = 0; i < length; ++i)
    {
        const double t = i / sr;
        v[static_cast<std::size_t> (i)] = amp * static_cast<float> (std::sin (2.0 * pi * freq * t) + 0.4 * std::sin (4.0 * pi * freq * t));
    }
    return v;
}

/** The first sample at or after a beat position (analytic, constant tempo from beat 0). */
double sampleOfBeat (double beat, double bpm, double sr) { return beat * 60.0 * sr / bpm; }

/** Renders a block at a tempo and metre, playing a steady 55 Hz note (both channels, interleaved L then R). */
std::vector<float> renderAt (const char* type, const char* variant, std::vector<std::pair<const char*, float>> params, double bpm,
                             int beatsPerBar, const std::vector<float>& input, int block = 64)
{
    NodeRunner r (type, variant, std::move (params), 48000.0, block, 2);
    r.analysis.pitchHz = 55.0f;  // a steady A1, confidently tracked
    r.analysis.confidence = 1.0f;
    r.analysis.isPlaying = true;
    r.analysis.envelope = 0.3f;
    r.tempoClock.setBpm (bpm);
    r.tempoClock.setBeatsPerBar (beatsPerBar);
    auto out = r.get().getInfo().dryWetOutputs ? r.runWet (input) : r.run (input);  // the effect (a dry/wet block's wet)
    out.insert (out.end(), r.right.begin(), r.right.end());
    return out;
}

float maxDiff (const std::vector<float>& a, const std::vector<float>& b)
{
    float m = 0.0f;
    for (std::size_t i = 0; i < std::min (a.size(), b.size()); ++i)
        m = std::max (m, std::abs (a[i] - b[i]));
    return m;
}
} // namespace

//==============================================================================
TEST (TempoSync, SyncedPhaseModes)
{
    using tempo::SyncedPhase;
    // Beat 2.3 (no bar line yet): L 1 -> 0.5
    for (const int mode : { SyncedPhase::off, SyncedPhase::lock, SyncedPhase::cycle })
    {
        SyncedPhase p;
        p.begin (0.0, 1.0, mode, 0, 0);
        p.advance (0);
        EXPECT_DOUBLE_EQ (p.position (0.0), 0.0);
        p.begin (2.3, 1.0, mode, -1, 0);
        EXPECT_NEAR (tempo::frac (p.position (2.3)), 0.3, 1e-12);

        p.begin (2.3, 0.5, mode, -1, 0);
        p.advance (0);
        const double at = tempo::frac (p.position (2.3));
        if (mode == SyncedPhase::lock)
            EXPECT_NEAR (at, 0.6, 1e-12) << "lock jumps in phase";
        else
            EXPECT_NEAR (at, 0.3, 1e-12) << "off / cycle keep the phase";
        // A whole cycle later (half a beat) the rate is the new one
        EXPECT_NEAR (p.position (2.8) - p.position (2.3), 1.0, 1e-12);

        // The next bar line (beat 4) lands at sample 10 of a block starting at beat 3.9
        p.begin (3.9, 0.5, mode, 10, 0);
        p.advance (9);
        const double before = tempo::frac (p.position (3.99));
        p.advance (10);
        const double after = tempo::frac (p.position (4.0));
        if (mode == SyncedPhase::cycle)
        {
            EXPECT_NEAR (before, tempo::frac (3.99 / 0.5 + 0.7), 1e-9);
            EXPECT_NEAR (after, 0.0, 1e-9) << "cycle: back in phase on the bar line";
        }
        else if (mode == SyncedPhase::off)
            EXPECT_NEAR (after, 0.7, 1e-9) << "off: stays out of phase";
        else
            EXPECT_NEAR (after, 0.0, 1e-9);
    }

    // A restart puts that beat at phase 0; a transport jump (generation) re-anchors at beat 0
    SyncedPhase p;
    p.begin (0.0, 1.0, SyncedPhase::off, 0, 0);
    p.restart (5.25);
    EXPECT_NEAR (p.position (6.25), 1.0, 1e-12);
    p.begin (8.0, 1.0, SyncedPhase::off, 0, 1);
    EXPECT_NEAR (p.position (8.0), 8.0, 1e-12);

    // Synced rates and the beat tracker running on while stopped
    EXPECT_NEAR (tempo::rateHz (true, 3.0, 5, TempoContext {}), 4.0, 1e-12);  // 1/8 at 120 BPM
    EXPECT_NEAR (tempo::rateHz (false, 3.0, 5, TempoContext {}), 3.0, 1e-12);
    tempo::BeatTracker b;
    TempoContext stopped;
    stopped.playing = false;
    stopped.beatAtBlockStart = 7.0;
    b.begin (stopped, 48000.0, 100);
    b.begin (stopped, 48000.0, 100);
    EXPECT_NEAR (b.beatAt (0.0), 7.0 + 100.0 / 24000.0, 1e-12);
}

//==============================================================================
TEST (TempoSync, LfoExactCyclesAt137)
{
    // Saw Up synced to 1/8 at 137 BPM: every wrap lands on the analytic 1/8 grid (plus the
    // wrap de-click's constant lag), at every rate and block size
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
        for (const int block : { 1, 7, 64, 333, 2048 })
        {
            NodeRunner r ("LFO", "Classic", { { "shape", 3.0f }, { "sync", 1.0f }, { "subdiv", 5.0f } }, sr, block, 2);
            r.tempoClock.setBpm (137.0);
            const int length = static_cast<int> (sr * 4.0);
            const auto out = r.run (std::vector<float> (static_cast<std::size_t> (length)));
            std::vector<double> crossings;
            for (int i = 1; i < length; ++i)
                if (out[static_cast<std::size_t> (i - 1)] >= 0.5f && out[static_cast<std::size_t> (i)] < 0.5f)
                {
                    const double a = static_cast<double> (out[static_cast<std::size_t> (i - 1)]), b = static_cast<double> (out[static_cast<std::size_t> (i)]);
                    crossings.push_back (i - 1 + (a - 0.5) / (a - b));
                }
            ASSERT_GE (crossings.size(), 15u) << sr << " " << block;
            // The saw drops on the first sample at or after each 1/8 (the clock's tie rule)
            const auto start = [sr] (double beat) { return std::ceil (sampleOfBeat (beat, 137.0, sr) - 1e-6); };
            const double lag = crossings[0] - start (0.5);
            EXPECT_GT (lag, 0.0);
            EXPECT_LT (lag, 0.002 * sr);  // under the 2.5 ms de-click
            for (std::size_t k = 0; k < crossings.size(); ++k)
                EXPECT_NEAR (crossings[k] - lag, start (0.5 * static_cast<double> (k + 1)), 0.05)
                    << sr << " " << block << " wrap " << k;
        }
}

TEST (TempoSync, LfoSyncModesOnLiveSubdivChange)
{
    // Saw Up synced to 1/4 at 120 BPM (24000 samples per beat); at beat 2.3 the subdiv
    // becomes 1/8. Each mode's raw phase afterwards, compared away from its wraps.
    constexpr double spb = 24000.0;
    const int change = static_cast<int> (2.3 * spb);  // 55200: a whole number of 16-sample blocks
    for (const int mode : { 0, 1, 2 })
    {
        NodeRunner r ("LFO", "Classic", { { "shape", 3.0f }, { "sync", 1.0f }, { "subdiv", 4.0f }, { "sync_mode", static_cast<float> (mode) } }, 48000.0, 16,
                      2);
        auto out = r.run (std::vector<float> (static_cast<std::size_t> (change)));
        r.set ("subdiv", 5.0f);
        const auto after = r.run (std::vector<float> (static_cast<std::size_t> (6.0 * spb)));
        out.insert (out.end(), after.begin(), after.end());

        // The expected raw phase per mode: off keeps the phase (delta 0.7 from then on), lock is
        // in phase at once, cycle keeps it until the bar line at beat 4, then in phase
        const auto expected = [mode] (int s)
        {
            const double beat = s / spb;
            if (beat < 2.3)
                return tempo::frac (beat);
            const bool inPhase = mode == 1 || (mode == 2 && beat >= 4.0);
            return tempo::frac (beat / 0.5 + (inPhase ? 0.0 : 0.7));
        };
        int checked = 0;
        for (int s = 0; s < static_cast<int> (out.size()); s += 101)
        {
            const double e = expected (s);
            // Away from wraps and the switch (the smoother needs a few ms)
            if (e < 0.08 || e > 0.95 || std::abs (s - change) < 600 || std::abs (s - 4.0 * spb) < 600)
                continue;
            EXPECT_NEAR (out[static_cast<std::size_t> (s)], e, 0.015) << "mode " << mode << " sample " << s;
            ++checked;
        }
        EXPECT_GT (checked, 1000);

        // Off and cycle never jump at the change; lock does
        const float step = std::abs (out[static_cast<std::size_t> (change + 200)] - out[static_cast<std::size_t> (change - 1)]);
        if (mode == 1)
            EXPECT_GT (step, 0.2f);
        else
            EXPECT_LT (step, 0.03f);
    }
}

TEST (TempoSync, LfoBarAndBeatRetrigger)
{
    // Free 0.3 Hz saw, retrigger Every on a 1/4 grid at 120 BPM: back to 0 on every beat (smoothed)
    NodeRunner r ("LFO", "Classic", { { "shape", 3.0f }, { "rate_hz", 0.3f }, { "retrigger", 1.0f }, { "retrig_grid", 0.0f } }, 48000.0,
                  64, 2);
    const auto out = r.run (std::vector<float> (48000 * 3));
    for (int beat = 1; beat < 6; ++beat)
    {
        const auto s = static_cast<std::size_t> (beat * 24000);
        EXPECT_LT (out[s + 480], 0.02f) << beat;           // 10 ms after the beat: near the start
        EXPECT_NEAR (out[s - 1], 0.3f * 0.5f, 0.01f) << beat;  // half a second of 0.3 Hz before it
    }

    // Every on a Bar grid, synced 1/4. (1.5 beats, 36000 samples; 2 2/3 per bar): the bar line
    // restarts the cycle, so bar 2 starts at 0 instead of two thirds through
    NodeRunner b ("LFO", "Classic", { { "shape", 3.0f }, { "sync", 1.0f }, { "subdiv", 9.0f }, { "retrigger", 1.0f }, { "retrig_grid", 2.0f } },
                  48000.0, 64, 2);
    const auto bars = b.run (std::vector<float> (48000 * 5));
    EXPECT_NEAR (bars[96000 - 1], 2.0f / 3.0f, 0.01f);
    EXPECT_LT (bars[96000 + 480], 0.03f);
    EXPECT_NEAR (bars[96000 + 18000], 0.5f, 0.01f);
}

//==============================================================================
TEST (TempoSync, TremoloPeaksOnTheGrid)
{
    // Classic, synced 1/4, depth 100 % on a constant input: full level on every beat, silent
    // half way between, at 137 BPM
    const double sr = 48000.0, bpm = 137.0;
    NodeRunner r ("Tremolo", "Classic", { { "depth", 100.0f }, { "sync", 1.0f }, { "subdiv", 4.0f } }, sr, 333, 2);
    r.tempoClock.setBpm (bpm);
    const auto out = r.run (std::vector<float> (static_cast<std::size_t> (sr * 6.0), 1.0f));
    for (int k = 1; k < 12; ++k)
    {
        const double s = sampleOfBeat (k, bpm, sr), h = sampleOfBeat (k + 0.5, bpm, sr);
        EXPECT_NEAR (out[static_cast<std::size_t> (std::round (s))], 1.0f, 1e-5f) << k;
        EXPECT_NEAR (out[static_cast<std::size_t> (std::round (h))], 0.0f, 1e-5f) << k;
    }

    // Every variant: synced, only the rate in Hz counts (1/4 at 120 BPM = 1/8 at 60 BPM, same
    // phase), and the free Rate is ignored; 1/8 at 120 BPM differs
    const auto in = tone (55.0, 48000 * 3);
    for (const char* variant : { "Classic", "Harmonic 2-band", "Harmonic 3-band" })
    {
        const auto a = renderAt ("Tremolo", variant, { { "sync", 1.0f }, { "subdiv", 4.0f } }, 120.0, 4, in);
        const auto b = renderAt ("Tremolo", variant, { { "sync", 1.0f }, { "subdiv", 5.0f }, { "rate_hz", 0.3f } }, 60.0, 4, in);
        const auto c = renderAt ("Tremolo", variant, { { "sync", 1.0f }, { "subdiv", 5.0f } }, 120.0, 4, in);
        EXPECT_LT (maxDiff (a, b), 1e-5f) << variant;
        EXPECT_GT (maxDiff (a, c), 0.05f) << variant;
    }
}

//==============================================================================
TEST (TempoSync, BarLockedPortsFollowTheTempo)
{
    // Each port's motion runs per bar of the engine tempo: a 2 s bar at 60 BPM 2/4, 120 BPM
    // 4/4 and 180 BPM 6/4 gives the same output (so the rate scales with the BPM: 3x from
    // 60 to 180 BPM in the same metre), and 60 BPM 4/4 (a 4 s bar) differs
    const auto in = tone (55.0, 48000 * 6);
    struct Port
    {
        const char* type;
        const char* variant;
        std::vector<std::pair<const char*, float>> params;
    };
    const Port ports[] = {
        { "Octaver", "Sideband growl", { { "bar_morph", 100.0f }, { "morph_div", 1.0f } } },
        { "Wavefolder", "Buchla 259", { { "wobble", 100.0f } } },
        { "Wavefolder", "Liquid", { { "bar_swell", 100.0f }, { "swell_div", 1.0f } } },
        { "Tuba Synth", "VPS orbit", { { "orbit_rate", 2.0f } } },
        { "PD Shaper", "Quadrature Chebyshev", { { "spin", 100.0f } } },
        // and the two that gained Sync, at 1 bar (bar-relative, so 2 s in all three)
        { "Phaser", "Barberpole comb", { { "sync", 1.0f }, { "subdiv", 2.0f } } },
        { "Tuba Synth", "Reese", { { "sync", 1.0f }, { "subdiv", 2.0f }, { "motion", 100.0f } } },
    };
    for (const auto& p : ports)
    {
        const auto a = renderAt (p.type, p.variant, p.params, 60.0, 2, in);
        const auto b = renderAt (p.type, p.variant, p.params, 120.0, 4, in);
        const auto c = renderAt (p.type, p.variant, p.params, 180.0, 6, in);
        const auto d = renderAt (p.type, p.variant, p.params, 60.0, 4, in);
        EXPECT_LT (maxDiff (a, b), 2e-4f) << p.variant;
        EXPECT_LT (maxDiff (b, c), 2e-4f) << p.variant;
        EXPECT_GT (maxDiff (a, d), 1e-2f) << p.variant;
    }
}

TEST (TempoSync, FreeDefaultsIgnoreTheTempo)
{
    // Sync defaults to Free: LFO, Tremolo, Barberpole comb and Reese don't change with the BPM
    const auto in = tone (55.0, 48000 * 2);
    const std::pair<const char*, const char*> blocks[] = { { "LFO", "Classic" },      { "Tremolo", "Classic" },          { "Tremolo", "Harmonic 2-band" },
                                                           { "Tremolo", "Harmonic 3-band" }, { "Phaser", "Barberpole comb" }, { "Tuba Synth", "Reese" } };
    for (const auto& [type, variant] : blocks)
        EXPECT_EQ (maxDiff (renderAt (type, variant, {}, 120.0, 4, in), renderAt (type, variant, {}, 77.0, 3, in)), 0.0f) << type << " " << variant;
}
