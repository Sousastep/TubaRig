// SPDX-License-Identifier: GPL-2.0-or-later
// 8e: tempo-synced Delay variants; the Stutter block (jb.stutter).
#include "NodeRunner.h"

#include "engine/blocks/Delay/StutterBlock.h"
#include "engine/core/Subdivision.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <iterator>
#include <memory>
#include <string_view>
#include <vector>

using namespace tubarig;
using tubarig::test::NodeRunner;

namespace
{
constexpr double pi = 3.141592653589793;
constexpr double sr = 48000.0;
constexpr int sub8 = 5, sub4 = subdivQuarter, sub2 = 3, bar1 = 2;
using Params = std::vector<std::pair<const char*, float>>;

std::size_t at (double seconds) { return static_cast<std::size_t> (seconds * sr); }

/** Where an impulse came out near `expected` (samples): the centroid of the samples around
    it (the Hermite read reproduces linear functions, so this is its exact fractional delay). */
double centroid (const std::vector<float>& v, double expected, int half = 6)
{
    double s = 0.0, w = 0.0;
    const auto c = static_cast<long> (std::lround (expected));
    for (long i = c - half; i <= c + half; ++i)
    {
        if (i < 0 || static_cast<std::size_t> (i) >= v.size())
            continue;
        s += static_cast<double> (i) * static_cast<double> (v[static_cast<std::size_t> (i)]);
        w += static_cast<double> (v[static_cast<std::size_t> (i)]);
    }
    return w != 0.0 ? s / w : -1.0e9;
}

/** The position of the largest |sample| near `expected`, refined by a parabola. */
double peakNear (const std::vector<float>& v, double expected, int half = 40)
{
    const auto c = static_cast<long> (std::lround (expected));
    long best = c;
    for (long i = c - half; i <= c + half; ++i)
        if (std::abs (v[static_cast<std::size_t> (i)]) > std::abs (v[static_cast<std::size_t> (best)]))
            best = i;
    const auto mag = [&] (long i) { return std::abs (static_cast<double> (v[static_cast<std::size_t> (i)])); };
    const double a = mag (best - 1), b = mag (best), d = mag (best + 1);
    const double den = a - 2.0 * b + d;
    return static_cast<double> (best) + (den != 0.0 ? 0.5 * (a - d) / den : 0.0);
}

float maxAbs (const std::vector<float>& v, std::size_t from, std::size_t to)
{
    float m = 0.0f;
    for (std::size_t i = from; i < std::min (to, v.size()); ++i)
        m = std::max (m, std::abs (v[i]));
    return m;
}

double rms (const std::vector<float>& v, std::size_t from, std::size_t to)
{
    double s = 0.0;
    for (std::size_t i = from; i < to; ++i)
        s += static_cast<double> (v[i]) * static_cast<double> (v[i]);
    return std::sqrt (s / static_cast<double> (to - from));
}

std::vector<float> sine (double freq, std::size_t length, double amp)
{
    std::vector<float> v (length);
    for (std::size_t i = 0; i < length; ++i)
        v[i] = static_cast<float> (amp * std::sin (2.0 * pi * freq * static_cast<double> (i) / sr));
    return v;
}

const char* const delayVariants[] = { "Digital", "BBD", "Reverse", "Freq-shift spiral", "Dub" };

const char* timeId (const char* variant) { return std::string_view (variant) == "Reverse" ? "slice_ms" : "time_ms"; }

/** Digital follows its (mono) input; the others are stereo out. */
int outs (const char* variant) { return std::string_view (variant) == "Digital" ? 1 : 2; }

/** Samples per beat at this tempo. */
double spb (double bpm) { return 60.0 * sr / bpm; }

/** A Stutter run: its `stutter` outlet (port 1: L, R) and channel 0 of its `dry` outlet (port 0). */
struct StutterOut
{
    std::vector<float> left, right, dry;
};

/** A param change at a sample. */
struct Event
{
    double beats;  // when, in beats of the runner's tempo
    const char* id;
    float value;
};

/** Runs `input` through the Stutter, applying each event at its sample (the run is split there,
    so it applies from that sample on). */
StutterOut runScript (NodeRunner& r, const std::vector<float>& input, double beat, std::vector<Event> events)
{
    std::sort (events.begin(), events.end(), [] (const Event& a, const Event& b) { return a.beats < b.beats; });
    StutterOut out;
    std::size_t from = 0;
    const auto part = [&] (std::size_t to)
    {
        to = std::min (to, input.size());
        if (to <= from)
            return;
        const std::vector<float> chunk (input.begin() + static_cast<long> (from), input.begin() + static_cast<long> (to));
        const auto l = r.runWet (chunk);
        out.left.insert (out.left.end(), l.begin(), l.end());
        out.right.insert (out.right.end(), r.right.begin(), r.right.end());
        out.dry.insert (out.dry.end(), r.dry.begin(), r.dry.end());
        from = to;
    };
    for (const auto& e : events)
    {
        part (static_cast<std::size_t> (std::llround (e.beats * beat)));
        r.set (e.id, e.value);
    }
    part (input.size());
    return out;
}

/** Params for a plain wet path (no band-pass, 0 dB, no accel dip), plus `extra`. */
Params plain (Params extra)
{
    Params p { { "bandpass", 0.0f }, { "wet_db", 0.0f }, { "accel_dip", 0.0f } };
    p.insert (p.end(), extra.begin(), extra.end());
    return p;
}

double sumNear (const std::vector<float>& v, double at, int half = 4)
{
    double s = 0.0;
    const auto c = static_cast<long> (std::lround (at));
    for (long i = c - half; i <= c + half; ++i)
        s += static_cast<double> (v[static_cast<std::size_t> (i)]);
    return s;
}

double sharpest (const std::vector<float>& v)
{
    double m = 0.0;
    for (std::size_t i = 2; i < v.size(); ++i)
        m = std::max (m, std::abs (static_cast<double> (v[i]) - 2.0 * static_cast<double> (v[i - 1]) + static_cast<double> (v[i - 2])));
    return m;
}

/** Upward zero crossings per second over [from, to). */
double crossingRate (const std::vector<float>& v, std::size_t from, std::size_t to)
{
    int count = 0;
    for (std::size_t i = from + 1; i < to; ++i)
        if (v[i - 1] < 0.0f && v[i] >= 0.0f)
            ++count;
    return static_cast<double> (count) * sr / static_cast<double> (to - from);
}
} // namespace

//==============================================================================
// Synced at 120 BPM, 1/8 (exactly 250 ms) every variant is sample for sample the free variant at 250 ms
TEST (SyncedDelay, SyncedEqualsFreeAtTheSameTime)
{
    std::vector<float> input = sine (220.0, at (1.5), 0.3);
    std::fill (input.begin() + static_cast<long> (at (0.3)), input.end(), 0.0f);
    for (const char* v : delayVariants)
    {
        NodeRunner free ("Delay", v, { { timeId (v), 250.0f } }, sr, 64, outs (v));
        NodeRunner synced ("Delay", v, { { "sync", 1.0f }, { "subdiv", static_cast<float> (sub8) } }, sr, 64, outs (v));
        const auto a = free.runWet (input), b = synced.runWet (input);
        ASSERT_EQ (a, b) << v;
        ASSERT_EQ (free.right, synced.right) << v;
        EXPECT_GT (maxAbs (a, at (0.3), at (1.5)), 0.01f) << v << ": no echo";
    }
}

// Echoes land on the subdivision at 137 BPM (not an integer number of samples) within a sample:
// Digital, Dub and Freq-shift spiral, at 1/4 and 1/8; and on 1 bar at 60 BPM (4 s, the new buffer)
TEST (SyncedDelay, EchoesOnTheSubdivision)
{
    struct Case
    {
        double bpm;
        int subdiv;
    };
    for (const char* v : { "Digital", "Dub", "Freq-shift spiral" })
        for (const auto c : { Case { 137.0, sub4 }, Case { 137.0, sub8 }, Case { 60.0, bar1 } })
        {
            Params p { { "sync", 1.0f }, { "subdiv", static_cast<float> (c.subdiv) }, { "feedback", 0.0f } };
            if (std::string_view (v) == "Dub")  // its loop filters sit on the first repeat too: open them
            {
                p.push_back ({ "tone_hz", 12000.0f });
                p.push_back ({ "lowcut_hz", 20.0f });
            }
            NodeRunner r ("Delay", v, p, sr, 64, outs (v));
            r.tempoClock.setBpm (c.bpm);
            const double delay = subdivisionSeconds (c.subdiv, c.bpm) * sr;
            std::vector<float> input (static_cast<std::size_t> (delay) + 4000);
            const std::size_t click = 1000;
            input[click] = 1.0f;
            const auto y = r.runWet (input);
            // Dub's open filters still lag a fraction of a sample: compare its peak
            const double got = std::string_view (v) == "Dub" ? peakNear (y, static_cast<double> (click) + delay)
                                                              : centroid (y, static_cast<double> (click) + delay);
            EXPECT_NEAR (got - static_cast<double> (click), delay, 1.0) << v << " at " << c.bpm << " BPM, subdiv " << c.subdiv;
        }
}

// BBD: synced at 1/8 the repeat arrives on it; 1/2 at 137 BPM (876 ms) clamps to its 600 ms brigade
TEST (SyncedDelay, BbdSyncedAndClamped)
{
    for (const auto [subdiv, expected] : { std::pair { sub8, subdivisionSeconds (sub8, 137.0) }, std::pair { sub2, 0.6 } })
    {
        NodeRunner r ("Delay", "BBD", { { "sync", 1.0f }, { "subdiv", static_cast<float> (subdiv) }, { "feedback", 0.0f }, { "clock_mod", 0.0f } },
                      sr, 64, 2);
        r.tempoClock.setBpm (137.0);
        std::vector<float> input = sine (200.0, at (1.5), 0.25);
        std::fill (input.begin() + static_cast<long> (at (0.05)), input.end(), 0.0f);
        const auto y = r.runWet (input);
        float peak = 0.0f;
        for (const float x : y)
            peak = std::max (peak, std::abs (x));
        std::size_t first = 0;
        while (std::abs (y[first]) < 0.5f * peak)
            ++first;
        EXPECT_NEAR (static_cast<double> (first) / sr, expected, 0.01) << "subdiv " << subdiv;
    }
}

// A tempo change glides the time (repitch) and settles on the new subdivision
TEST (SyncedDelay, FollowsTempoChanges)
{
    NodeRunner r ("Delay", "Digital", { { "sync", 1.0f }, { "subdiv", static_cast<float> (sub4) }, { "feedback", 0.0f },
                                        { "smooth_up_ms", 250.0f }, { "smooth_down_ms", 250.0f } },
                  sr, 64);
    r.runWet (std::vector<float> (at (1.0)));
    r.tempoClock.setBpm (100.0);
    r.runWet (std::vector<float> (at (2.0)));  // the 250 ms glide settles
    std::vector<float> input (at (1.0));
    input[500] = 1.0f;
    const auto y = r.runWet (input);
    EXPECT_NEAR (centroid (y, 500.0 + 0.6 * sr) - 500.0, 0.6 * sr, 1.0);
}

// The tail estimate follows the synced period: 1/4 at 60 BPM rings twice as long as at 120
TEST (SyncedDelay, TailEstimateUsesTheSyncedPeriod)
{
    for (const char* v : delayVariants)
    {
        const auto tailAt = [v] (double bpm)
        {
            NodeRunner r ("Delay", v, { { "sync", 1.0f }, { "subdiv", static_cast<float> (sub8) }, { "feedback", 10.0f } }, sr, 64, outs (v));
            r.tempoClock.setBpm (bpm);
            r.runWet (std::vector<float> (4800));
            return static_cast<double> (r.get().tailEstimateSeconds());
        };
        const double slow = tailAt (60.0), fast = tailAt (120.0);
        EXPECT_GT (slow, fast * 1.3) << v;
        EXPECT_LE (slow, 12.0) << v;
    }
}

// Every synced variant survives 44.1 / 48 / 96 kHz, odd blocks and the longest subdivisions
TEST (SyncedDelay, SurvivesRatesBlocksAndLongSubdivisions)
{
    for (const char* v : delayVariants)
        for (const double rate : { 44100.0, 48000.0, 96000.0 })
            for (const int block : { 1, 7, 333, 2048 })
            {
                NodeRunner r ("Delay", v, { { "sync", 1.0f }, { "subdiv", 0.0f }, { "feedback", 90.0f } }, rate, block, outs (v));
                r.tempoClock.setBpm (60.0);  // 4 bar = 16 s, clamped to 4 s (BBD 600 ms)
                std::vector<float> input (static_cast<std::size_t> (rate * 0.6));
                for (std::size_t i = 0; i < input.size(); ++i)
                    input[i] = static_cast<float> (0.3 * std::sin (static_cast<double> (i) * 0.05));
                const auto y = r.runWet (input);
                for (const float x : y)
                    ASSERT_TRUE (std::isfinite (x) && std::abs (x) < 8.0f) << v << " " << rate << " " << block;
            }
}


//==============================================================================
// Stutter (jb.stutter). Idle: the `stutter` outlet is silent and the `dry` outlet is the input,
// in both dry modes
TEST (Stutter, PortsParamsAndIdle)
{
    NodeRunner probe ("Stutter", "", {}, sr, 64, 2);
    const auto& info = probe.get().getInfo();
    ASSERT_EQ (info.outputs.size(), 4u);  // dry, stutter, mod dry, mod wet
    EXPECT_STREQ (info.outputs[0].name, "dry");      // left
    EXPECT_STREQ (info.outputs[1].name, "stutter");  // right
    EXPECT_TRUE (info.dryWetOutputs);
    EXPECT_EQ (info.outputs[0].channels, 2);
    EXPECT_EQ (info.outputs[1].channels, 2);
    EXPECT_EQ (info.tailPolicy, TailPolicy::ringOut);
    EXPECT_FALSE (info.latencyMeasurable);
    const char* ids[] = { "active", "subdiv", "reverse", "accel", "relock", "autopan", "dry_mode", "wet_db",
                          "window_ms", "bandpass", "scatter", "offset", "accel_dip", "staircase_latch", "staircase" };
    ASSERT_EQ (info.params.size(), std::size (ids));
    for (std::size_t i = 0; i < std::size (ids); ++i)
        EXPECT_STREQ (info.params[i].id, ids[i]);

    const auto input = sine (110.0, at (2.0), 0.3);
    for (const float mode : { 0.0f, 1.0f })
    {
        NodeRunner r ("Stutter", "", { { "dry_mode", mode } }, sr, 64, 2);
        const auto out = runScript (r, input, spb (120.0), {});
        EXPECT_EQ (maxAbs (out.left, 0, out.left.size()), 0.0f);
        EXPECT_EQ (maxAbs (out.right, 0, out.right.size()), 0.0f);
        for (std::size_t i = 0; i < input.size(); ++i)
            ASSERT_EQ (out.dry[i], input[i]) << "dry mode " << mode << ", sample " << i;
    }
}

// Engaged before beat 1 (137 BPM, 1/4): from beat 1 every grain plays the first beat of the half
// note, which freezes at beat 2. A click at beat 0.5 comes back half a beat into every grain, on
// the grid; a click recorded after the freeze (beat 2.5, the other sign) never does, and the
// gated `dry` drops it
TEST (Stutter, RepeatsTheFrozenHalfNoteOnTheGrid)
{
    const double bpm = 137.0, beat = spb (bpm);
    NodeRunner r ("Stutter", "", plain ({ { "subdiv", static_cast<float> (sub4) } }), sr, 64, 2);
    r.tempoClock.setBpm (bpm);
    std::vector<float> input (static_cast<std::size_t> (12.0 * beat));
    const double click = std::ceil (0.5 * beat), late = std::ceil (2.5 * beat);
    input[static_cast<std::size_t> (click)] = 1.0f;
    input[static_cast<std::size_t> (late)] = -0.5f;
    const auto out = runScript (r, input, beat, { { 0.7, "active", 1.0f } });

    EXPECT_EQ (maxAbs (out.left, 0, static_cast<std::size_t> (beat)), 0.0f);  // nothing before the first grain
    EXPECT_EQ (out.dry[static_cast<std::size_t> (click)], 1.0f);
    for (int k = 1; k <= 10; ++k)
    {
        const double expected = click + k * beat;
        EXPECT_NEAR (centroid (out.left, expected), expected, 0.25) << "grain " << k;
        EXPECT_NEAR (sumNear (out.left, expected), 1.0, 0.01) << "grain " << k;
        EXPECT_NEAR (sumNear (out.right, expected), 1.0, 0.01) << "grain " << k;
    }
    EXPECT_LT (maxAbs (out.dry, static_cast<std::size_t> (late) - 4, static_cast<std::size_t> (late) + 4), 1.0e-6f);
}

// wet_db scales the `stutter` outlet (unclipped up to +3 dB); Gated silences the `dry` outlet
// while the stutter sounds, Thru leaves it untouched
TEST (Stutter, WetLevelAndDryModes)
{
    const double beat = spb (120.0);
    const auto input = sine (220.0, static_cast<std::size_t> (6.0 * beat), 0.25);
    const auto level = [&] (float db, float mode)
    {
        NodeRunner r ("Stutter", "", plain ({ { "subdiv", static_cast<float> (sub4) }, { "wet_db", db }, { "dry_mode", mode } }), sr, 64, 2);
        return runScript (r, input, beat, { { 0.5, "active", 1.0f } });
    };
    const auto mid = [&] (const StutterOut& o) { return rms (o.left, static_cast<std::size_t> (2.2 * beat), static_cast<std::size_t> (2.8 * beat)); };
    const auto unity = level (0.0f, 0.0f), boost = level (3.0f, 0.0f), cut = level (-6.0f, 1.0f);
    EXPECT_GT (mid (unity), 0.15);
    EXPECT_NEAR (mid (boost) / mid (unity), std::pow (10.0, 3.0 / 20.0), 0.002);
    EXPECT_NEAR (mid (cut) / mid (unity), std::pow (10.0, -6.0 / 20.0), 0.002);

    EXPECT_EQ (maxAbs (unity.dry, static_cast<std::size_t> (1.05 * beat), input.size()), 0.0f);  // gated
    for (std::size_t i = 0; i < input.size(); ++i)
        ASSERT_EQ (cut.dry[i], input[i]) << "thru, sample " << i;
}

// Engage and release take effect at the next grain wrap (1/4 at 120 BPM, a DC input shows the
// grain window): engaged at beat 1.3 it starts at beat 2; released at beat 4.4 the grain
// finishes, fades over 20.8 ms after beat 5 and stops; the dry comes back there
TEST (Stutter, EngageAndReleaseAtTheGrainWrap)
{
    const double beat = spb (120.0);
    NodeRunner r ("Stutter", "", plain ({ { "subdiv", static_cast<float> (sub4) } }), sr, 64, 2);
    const std::vector<float> input (static_cast<std::size_t> (7.0 * beat), 0.5f);
    const auto out = runScript (r, input, beat, { { 1.3, "active", 1.0f }, { 4.4, "active", 0.0f } });
    const auto s = [&] (double b) { return static_cast<std::size_t> (b * beat); };
    EXPECT_EQ (maxAbs (out.left, 0, s (2.0)), 0.0f);
    EXPECT_NEAR (out.left[s (2.5)], 0.5f, 1.0e-4f);
    EXPECT_NEAR (out.dry[s (1.9)], 0.5f, 1.0e-6f);
    EXPECT_EQ (out.dry[s (2.5)], 0.0f);
    EXPECT_NEAR (out.left[s (4.9)], 0.5f, 1.0e-4f);  // still playing after the release
    EXPECT_EQ (out.dry[s (4.9)], 0.0f);
    const std::size_t stop = s (5.0) + static_cast<std::size_t> (0.0215 * sr);
    EXPECT_EQ (maxAbs (out.left, stop, out.left.size()), 0.0f);
    EXPECT_NEAR (out.dry[stop], 0.5f, 1.0e-6f);
    EXPECT_GE (static_cast<double> (r.get().tailEstimateSeconds()) * sr, static_cast<double> (stop - s (4.4)));
}

// Reverse set mid-grain applies from the next grain: the loud click (beat 0.25) then the quiet
// one (0.75), then mirrored
TEST (Stutter, ReverseIsLatchedAtTheWrap)
{
    const double beat = spb (120.0);
    NodeRunner r ("Stutter", "", plain ({ { "subdiv", static_cast<float> (sub4) } }), sr, 64, 2);
    std::vector<float> input (static_cast<std::size_t> (5.0 * beat));
    input[static_cast<std::size_t> (0.25 * beat)] = 1.0f;
    input[static_cast<std::size_t> (0.75 * beat)] = 0.5f;
    const auto out = runScript (r, input, beat, { { 0.6, "active", 1.0f }, { 2.3, "reverse", 1.0f } });
    EXPECT_NEAR (sumNear (out.left, 2.25 * beat), 1.0, 0.01);
    EXPECT_NEAR (sumNear (out.left, 2.75 * beat), 0.5, 0.01);
    EXPECT_NEAR (sumNear (out.left, 3.25 * beat, 6), 0.5, 0.01);
    EXPECT_NEAR (sumNear (out.left, 3.75 * beat, 6), 1.0, 0.01);
}

// A subdivision change waits for the grain wrap; each grain opens and closes with the
// cos(smoothstep3) window over window_ms (DC input: the wet is the window)
TEST (Stutter, SubdivAndWindowAtTheWrap)
{
    const double beat = spb (120.0);
    for (const float windowMs : { 16.0f, 8.0f })
    {
        NodeRunner r ("Stutter", "", plain ({ { "subdiv", static_cast<float> (sub4) }, { "window_ms", windowMs } }), sr, 64, 2);
        const std::vector<float> input (static_cast<std::size_t> (6.0 * beat), 0.5f);
        const auto out = runScript (r, input, beat, { { 0.5, "active", 1.0f }, { 2.3, "subdiv", static_cast<float> (sub8) } });
        const auto s = [&] (double b) { return static_cast<std::size_t> (std::lround (b * beat)); };
        EXPECT_NEAR (out.left[s (2.5)], 0.5f, 1.0e-4f) << "the 1/4 grain plays on";
        EXPECT_NEAR (out.left[s (3.0)], 0.0f, 1.0e-3f);
        EXPECT_NEAR (out.left[s (3.5)], 0.0f, 1.0e-3f) << "1/8 from beat 3";
        EXPECT_NEAR (out.left[s (3.75)], 0.5f, 1.0e-4f);
        const auto half = static_cast<std::size_t> (std::lround (0.5 * static_cast<double> (windowMs) * 0.001 * sr));
        const auto full = static_cast<std::size_t> (std::lround ((static_cast<double> (windowMs) + 0.5) * 0.001 * sr));
        const float edge = static_cast<float> (0.5 * std::cos (0.25 * pi));
        EXPECT_NEAR (out.left[s (4.0) + half], edge, 0.005f) << windowMs;
        EXPECT_NEAR (out.left[s (4.0) - half], edge, 0.005f) << windowMs;
        EXPECT_NEAR (out.left[s (4.0) + full], 0.5f, 1.0e-4f) << windowMs;
    }
}

namespace
{
/** Grain wraps in [from, to): where a DC wet (window 1 ms) dips through 0.05. */
int countGrains (const std::vector<float>& v, std::size_t from, std::size_t to)
{
    int n = 0;
    for (std::size_t i = from + 1; i < to; ++i)
        if (v[i - 1] >= 0.05f && v[i] < 0.05f)
            ++n;
    return n;
}
} // namespace

// Accel +100 %: grains shrink to the 35 ms buzz ceiling (1/4 at 120 BPM: M = 0.07), and
// accel_dip 100 % lowers the wet to 1 - 0.9 x 0.93. Accel -100 %: grains twice as long, an
// octave down
TEST (Stutter, AccelBuzzCeilingDipAndDecel)
{
    const double beat = spb (120.0);
    const std::vector<float> dc (at (4.0), 0.5f);
    for (const float dip : { 0.0f, 100.0f })
    {
        NodeRunner r ("Stutter", "", plain ({ { "subdiv", static_cast<float> (sub4) }, { "accel", 100.0f }, { "window_ms", 1.0f }, { "accel_dip", dip } }), sr, 64, 2);
        const auto out = runScript (r, dc, beat, { { 0.5, "active", 1.0f } });
        EXPECT_NEAR (countGrains (out.left, at (2.0), at (3.0)), 1000.0 / 35.0, 1.5) << "dip " << dip;
        const auto peak = static_cast<double> (maxAbs (out.left, at (2.0), at (3.0)));
        EXPECT_NEAR (peak, dip > 0.0f ? 0.5 * (1.0 - 0.9 * 0.93) : 0.5, 0.003) << "dip " << dip;
    }

    NodeRunner r ("Stutter", "", plain ({ { "subdiv", static_cast<float> (sub4) }, { "accel", -100.0f } }), sr, 64, 2);
    const auto out = runScript (r, sine (440.0, at (7.0), 0.3), beat, { { 0.5, "active", 1.0f } });
    EXPECT_NEAR (crossingRate (out.left, at (2.0), at (7.0)), 220.0, 3.0);
}

// 200 ms after accel returns to 0 % the PLL pulls the grains back onto the beat grid. Accel set
// while idle is ignored: engaging with it back at 0 % is on the grid at once
TEST (Stutter, PllRelocksAndIdleAccelIsIgnored)
{
    const double beat = spb (120.0);
    const std::vector<float> dc (at (10.0), 0.5f);
    const auto s = [&] (double b) { return static_cast<std::size_t> (std::lround (b * beat)); };
    {
        NodeRunner r ("Stutter", "", plain ({ { "subdiv", static_cast<float> (sub4) }, { "accel", 50.0f }, { "window_ms", 4.0f } }), sr, 64, 2);
        const auto out = runScript (r, dc, beat, { { 0.5, "active", 1.0f }, { 6.0, "accel", 0.0f } });
        float offGrid = 0.0f;
        for (int k = 3; k <= 6; ++k)
            offGrid = std::max (offGrid, out.left[s (k)]);
        EXPECT_GT (offGrid, 0.4f) << "grains off the grid while accelerating";
        for (int k = 14; k <= 19; ++k)
        {
            EXPECT_LT (out.left[s (k)], 0.02f) << "beat " << k;
            EXPECT_NEAR (out.left[s (k + 0.5)], 0.5f, 1.0e-3f) << "beat " << k;
        }
    }
    {
        NodeRunner r ("Stutter", "", plain ({ { "subdiv", static_cast<float> (sub4) }, { "accel", 100.0f }, { "window_ms", 4.0f } }), sr, 64, 2);
        const auto out = runScript (r, dc, beat, { { 2.5, "accel", 0.0f }, { 2.5, "active", 1.0f } });
        for (int k = 3; k <= 6; ++k)
        {
            EXPECT_LT (out.left[s (k)], 0.02f) << "beat " << k;
            EXPECT_NEAR (out.left[s (k + 0.5)], 0.5f, 1.0e-3f) << "beat " << k;
        }
    }
}

namespace
{
/** Stutter engaged at 120 BPM 1/4 on a 110 Hz sine, Accel +50 % for 0.38 s, then back to 0 %:
    the grain phase's error per 64-sample block for `seconds` after the release. */
struct StutterRelock
{
    std::vector<double> err;
    std::vector<float> wet;  // the stutter outlet (L) from the release on
    double engageErr = 0.0;
    int lockedAtBlock = -1;
};

StutterRelock stutterRelock (float relockPct, double seconds, std::unique_ptr<NodeRunner>* keep = nullptr)
{
    auto r = std::make_unique<NodeRunner> ("Stutter", "", plain ({ { "subdiv", static_cast<float> (sub4) }, { "relock", relockPct } }), sr, 64, 2);
    auto& st = dynamic_cast<StutterBlock&> (r->getNode());
    r->set ("active", 1.0f);
    std::size_t pos = 0;
    const auto tone = sine (110.0, at (0.9 + seconds) + 64, 0.3);
    const auto run = [&] (std::size_t n)
    {
        const std::vector<float> chunk (tone.begin() + static_cast<long> (pos), tone.begin() + static_cast<long> (pos + n));
        pos += n;
        return r->runWet (chunk);
    };
    run (at (0.5));
    r->set ("accel", 50.0f);
    run (at (0.38));
    r->set ("accel", 0.0f);
    StutterRelock res;
    const auto blocks = static_cast<int> (seconds * sr / 64.0);
    for (int k = 0; k < blocks; ++k)
    {
        const auto w = run (64);
        res.wet.insert (res.wet.end(), w.begin(), w.end());
        res.err.push_back (st.getPhaseError());
        if (res.lockedAtBlock < 0 && ! st.isUnlocked())
            res.lockedAtBlock = k;
    }
    res.engageErr = res.err.size() > 151 ? res.err[151] : 0.0;
    if (keep != nullptr)
        *keep = std::move (r);
    return res;
}
} // namespace

// Re-lock works as LFO JB's: 0 to 50 % glide in without crossing the grid and snap
// (click-free), 70 % overshoots then locks, 90 % and 100 % never settle; a subdivision change
// while re-locking snaps at its wrap
TEST (Stutter, RelockDampingAsLfoJb)
{
    for (const float pct : { 0.0f, 25.0f, 40.0f })
    {
        const auto res = stutterRelock (pct, 6.0);
        ASSERT_GE (res.lockedAtBlock, 0) << pct;
        EXPECT_LT (res.lockedAtBlock * 64, at (5.0)) << pct;
        const double s = res.engageErr > 0.0 ? 1.0 : -1.0;
        for (std::size_t k = 151; k < res.err.size(); ++k)
            EXPECT_GT (res.err[k] * s, -0.003) << "overshoot at block " << k << ", " << pct << " %";
    }
    const auto critical = stutterRelock (50.0f, 6.0);
    ASSERT_GT (std::abs (critical.engageErr), 0.05);
    ASSERT_GE (critical.lockedAtBlock, 0);
    EXPECT_GT (critical.lockedAtBlock * 64, 9600);  // not before the 200 ms hold
    EXPECT_LT (critical.lockedAtBlock * 64, at (3.5));
    const double sign = critical.engageErr > 0.0 ? 1.0 : -1.0;
    for (std::size_t k = 151; k < critical.err.size(); ++k)
        EXPECT_GT (critical.err[k] * sign, -0.003) << "overshoot at block " << k;
    for (std::size_t k = static_cast<std::size_t> (critical.lockedAtBlock); k < critical.err.size(); ++k)
        ASSERT_EQ (critical.err[k], 0.0) << "on the grid after the snap, block " << k;
    const auto snapAt = static_cast<std::size_t> (critical.lockedAtBlock) * 64;
    const std::vector<float> aroundSnap (critical.wet.begin() + static_cast<long> (snapAt - 2400), critical.wet.begin() + static_cast<long> (snapAt + 2400));
    EXPECT_LT (sharpest (aroundSnap), 3.0 * sharpest (sine (110.0, at (0.1), 0.3))) << "the snap clicks";

    const auto under = stutterRelock (70.0f, 8.0);
    ASSERT_GE (under.lockedAtBlock, 0);
    double overshoot = 0.0;
    for (std::size_t k = 151; k < under.err.size(); ++k)
        overshoot = std::max (overshoot, -under.err[k] * sign);
    EXPECT_GT (overshoot, 0.01);

    for (const float pct : { 90.0f, 100.0f })
    {
        const auto wild = stutterRelock (pct, 10.0);
        EXPECT_LT (wild.lockedAtBlock, 0) << pct;
        double late = 0.0;
        for (std::size_t k = wild.err.size() - 1500; k < wild.err.size(); ++k)
            late = std::max (late, std::abs (wild.err[k]));
        EXPECT_GT (late, 0.02) << pct;
    }

    // Still re-locking (90 %): a new subdivision snaps onto its grid at the next wrap
    std::unique_ptr<NodeRunner> w;
    ASSERT_LT (stutterRelock (90.0f, 1.5, &w).lockedAtBlock, 0);
    w->set ("subdiv", static_cast<float> (sub8));
    w->runWet (std::vector<float> (at (1.2)));
    const auto& st = dynamic_cast<StutterBlock&> (w->getNode());
    EXPECT_FALSE (st.isUnlocked());
    EXPECT_EQ (st.getPhaseError(), 0.0);
}

// Scatter (accel 0 %): the buffer never freezes and restarts 10.67 ms (512 samples at 48 kHz)
// after each half-note line, so a click recorded at beat 2.5 is re-sliced into the next grains
// 512 samples early; with accel (or without scatter) the buffer freezes and it never plays
TEST (Stutter, ScatterReslicesLive)
{
    const double beat = spb (120.0);
    std::vector<float> input (static_cast<std::size_t> (7.0 * beat));
    input[static_cast<std::size_t> (2.5 * beat)] = 1.0f;
    {
        NodeRunner r ("Stutter", "", plain ({ { "subdiv", static_cast<float> (sub4) }, { "scatter", 1.0f } }), sr, 64, 2);
        const auto out = runScript (r, input, beat, { { 0.5, "active", 1.0f } });
        EXPECT_NEAR (sumNear (out.left, 3.5 * beat - 512.0), 1.0, 0.01);
        EXPECT_NEAR (sumNear (out.left, 4.5 * beat - 512.0), 1.0, 0.01);
        EXPECT_LT (maxAbs (out.left, static_cast<std::size_t> (5.0 * beat), input.size()), 1.0e-6f) << "overwritten by the next half note";
    }
    for (const auto& extra : { Params { { "scatter", 1.0f }, { "accel", -50.0f } }, Params { { "scatter", 0.0f } } })
    {
        auto p = extra;
        p.push_back ({ "subdiv", static_cast<float> (sub4) });
        NodeRunner r ("Stutter", "", plain (p), sr, 64, 2);
        const auto out = runScript (r, input, beat, { { 0.5, "active", 1.0f } });
        EXPECT_LT (maxAbs (out.left, 0, input.size()), 1.0e-6f);
    }
}

// Staircase: with positive accel (latched at its peak, then back to 0 % and on the grid) each
// grain starts one step further into the half note, cycling over 8 (straight), 6 (triplet),
// 4 (dotted) or 5 (quintuplet) steps. The input is a ramp over the half note, so the wet at a
// grain's middle reads its position. Unlatched, back at 0 % the steps are gone
TEST (Stutter, StaircaseSteps)
{
    const double beat = spb (120.0), halfLen = 2.0 * beat;
    std::vector<float> ramp (at (12.0));
    for (std::size_t i = 0; i < ramp.size(); ++i)
        ramp[i] = static_cast<float> (0.25 * std::fmod (static_cast<double> (i), halfLen) / halfLen);
    struct Case
    {
        int subdiv, steps;
    };
    for (const Case c : { Case { sub8, 8 }, Case { 14, 6 }, Case { 10, 4 }, Case { 17, 5 } })
        for (const bool latch : { true, false })
        {
            NodeRunner r ("Stutter", "", plain ({ { "subdiv", static_cast<float> (c.subdiv) }, { "accel", 100.0f }, { "staircase", 100.0f }, { "staircase_latch", latch ? 1.0f : 0.0f } }), sr, 64, 2);
            const auto out = runScript (r, ramp, beat, { { 0.1, "active", 1.0f }, { 2.0, "accel", 0.0f } });
            const double len = subdivisionBeats (c.subdiv), sWhole = len / 4.0;
            const double step = sWhole / 4.0 * (0.5 - sWhole) / (0.5 - 0.03125);
            const auto posAt = [&] (int k) { return static_cast<double> (out.left[static_cast<std::size_t> (std::lround ((k + 0.5) * len * beat))]) / 0.25; };
            const int first = static_cast<int> (std::ceil (14.0 / len));  // locked by beat 14
            if (! latch)
            {
                for (int k = first; k < first + 2 * c.steps; ++k)
                    EXPECT_NEAR (posAt (k), len / 4.0, 1.0e-3) << c.subdiv << " grain " << k;
                continue;
            }
            int base = first;
            for (int k = first; k < first + c.steps; ++k)
                if (posAt (k) < posAt (base))
                    base = k;
            for (int j = 0; j < 2 * c.steps; ++j)
                EXPECT_NEAR (posAt (base + j), len / 4.0 + (j % c.steps) * step, 1.0e-3) << "subdiv " << c.subdiv << " grain " << base + j;
        }
}

// Unlatched, the staircase follows accel held up: the same accelerated grains read different
// parts of the half note with Staircase at 100 % than at 0 %
TEST (Stutter, StaircaseFollowsAccelHeldUp)
{
    const double beat = spb (120.0), halfLen = 2.0 * beat;
    std::vector<float> ramp (at (4.0));
    for (std::size_t i = 0; i < ramp.size(); ++i)
        ramp[i] = static_cast<float> (0.25 * std::fmod (static_cast<double> (i), halfLen) / halfLen);
    const auto run = [&] (float amount)
    {
        NodeRunner r ("Stutter", "", plain ({ { "subdiv", static_cast<float> (sub8) }, { "accel", 50.0f }, { "staircase", amount } }), sr, 64, 2);
        return runScript (r, ramp, beat, { { 0.1, "active", 1.0f } });
    };
    const auto flat = run (0.0f), stairs = run (100.0f);
    double diff = 0.0, mean = 0.0;
    for (std::size_t i = at (2.0); i < at (4.0); ++i)
    {
        diff = std::max (diff, static_cast<double> (stairs.left[i]) - static_cast<double> (flat.left[i]));
        mean += static_cast<double> (stairs.left[i] - flat.left[i]);
    }
    // Accel +50 %: depth 0.5; the furthest of 8 steps is 7 x 0.025 x 0.5 of the half note further in
    EXPECT_NEAR (diff / 0.25, 7.0 * 0.025 * 0.5, 0.01);
    EXPECT_GT (mean, 0.0);
}

// Autopan 100 %: grains alternate hard left and hard right, equal power all along
TEST (Stutter, AutopanIsEqualPower)
{
    const double beat = spb (120.0);
    const std::vector<float> dc (static_cast<std::size_t> (8.0 * beat), 0.5f);
    const auto run = [&] (float pan)
    {
        NodeRunner r ("Stutter", "", plain ({ { "subdiv", static_cast<float> (sub4) }, { "autopan", pan } }), sr, 64, 2);
        return runScript (r, dc, beat, { { 0.5, "active", 1.0f } });
    };
    const auto centre = run (0.0f), panned = run (100.0f);
    for (std::size_t i = 0; i < dc.size(); ++i)
    {
        const auto power = [i] (const StutterOut& o)
        {
            const auto l = static_cast<double> (o.left[i]), r = static_cast<double> (o.right[i]);
            return l * l + r * r;
        };
        const double p = power (panned), c = power (centre);
        ASSERT_NEAR (p, c, 1.0e-6) << "sample " << i;
    }
    const float full = static_cast<float> (0.5 * std::sqrt (2.0));
    for (int k = 2; k <= 6; ++k)
    {
        const auto mid = static_cast<std::size_t> ((k + 0.5) * beat), next = static_cast<std::size_t> ((k + 1.5) * beat);
        const bool leftNow = panned.left[mid] > panned.right[mid];
        EXPECT_NEAR (std::max (panned.left[mid], panned.right[mid]), full, 1.0e-4f) << k;
        EXPECT_NEAR (std::min (panned.left[mid], panned.right[mid]), 0.0f, 1.0e-4f) << k;
        EXPECT_NE (leftNow, panned.left[next] > panned.right[next]) << k;
    }
}

// Band-pass on: 20 Hz well down, 1 kHz untouched, the top rolling off the same way at every rate
// (the source's response at 96 kHz: -3 dB near 18 kHz); off: all through
TEST (Stutter, BandpassIsTheSameAtEveryRate)
{
    // One run per rate and band-pass setting: the four test tones summed, at 300 BPM (a beat =
    // 0.2 s), engaged before beat 1 with half-note grains. Each tone's level is read with a
    // single-bin DFT over beats 4.5..5.5, the middle of a grain: 0.2 s holds a whole number of
    // cycles of every tone (5 Hz bins), so they don't leak into each other.
    const std::array<double, 4> freqs { 20.0, 1000.0, 14000.0, 18000.0 };
    const double amp = 0.2;
    const auto wetDb = [&] (float bandpass, double rate)
    {
        const double beat = 60.0 / 300.0 * rate;
        NodeRunner r ("Stutter", "", plain ({ { "subdiv", static_cast<float> (sub2) }, { "bandpass", bandpass } }), rate, 64, 2);
        r.tempoClock.setBpm (300.0);
        std::vector<float> input (static_cast<std::size_t> (6.0 * beat));
        for (std::size_t i = 0; i < input.size(); ++i)
        {
            double x = 0.0;
            for (const double f : freqs)
                x += amp * std::sin (2.0 * pi * f * static_cast<double> (i) / rate);
            input[i] = static_cast<float> (x);
        }
        const auto out = runScript (r, input, beat, { { 0.5, "active", 1.0f } });
        const auto from = static_cast<std::size_t> (std::llround (4.5 * beat)), to = static_cast<std::size_t> (std::llround (5.5 * beat));
        std::array<double, 4> db {};
        for (std::size_t k = 0; k < freqs.size(); ++k)
        {
            std::complex<double> acc;
            for (std::size_t i = from; i < to; ++i)
                acc += static_cast<double> (out.left[i]) * std::polar (1.0, -2.0 * pi * freqs[k] * static_cast<double> (i) / rate);
            db[k] = 20.0 * std::log10 (2.0 * std::abs (acc) / static_cast<double> (to - from) / amp);
        }
        return db;
    };
    for (const double rate : { 44100.0, 48000.0, 96000.0 })
    {
        const auto off = wetDb (0.0f, rate);
        for (std::size_t k = 0; k < freqs.size(); ++k)
            EXPECT_NEAR (off[k], 0.0, 0.3) << freqs[k] << " Hz at " << rate;
        const auto on = wetDb (1.0f, rate);
        EXPECT_LT (on[0], -12.0) << rate;
        EXPECT_NEAR (on[1], 0.0, 0.3) << rate;
        EXPECT_NEAR (on[2], -0.5, 1.0) << rate;
        EXPECT_NEAR (on[3], -4.0, 2.0) << rate;
    }
}

// Engage, scatter on and off, a reverse + subdivision change, autopan, a band-pass toggle,
// Thru and back, and the release are click-free on a running 110 Hz sine (both outlets summed,
// as a Mixer would): per-sample second difference within 3x the dry's (a hard cut is ~1000x).
// (Reverse is only used with the buffer frozen: reversed grains over a live scatter buffer
// cross its write head once a grain, a step, as in the source.)
TEST (Stutter, ClickFree)
{
    const double beat = spb (137.0);
    NodeRunner r ("Stutter", "", { { "subdiv", static_cast<float> (sub8) } }, sr, 64, 2);
    r.tempoClock.setBpm (137.0);
    const auto input = sine (110.0, static_cast<std::size_t> (12.0 * beat), 0.3);
    const auto out = runScript (r, input, beat,
                                { { 1.1, "active", 1.0f },
                                  { 2.2, "scatter", 1.0f },  // live from beat 4
                                  { 5.0, "scatter", 0.0f },  // frozen again from beat 6
                                  { 6.1, "reverse", 1.0f },
                                  { 6.1, "subdiv", static_cast<float> (sub4 + 2) },  // 1/16
                                  { 6.6, "autopan", 60.0f },
                                  { 7.0, "bandpass", 0.0f },
                                  { 7.4, "dry_mode", 1.0f },
                                  { 7.8, "dry_mode", 0.0f },
                                  { 8.3, "active", 0.0f } });
    std::vector<float> left (input.size()), right (input.size());
    for (std::size_t i = 0; i < input.size(); ++i)
    {
        left[i] = out.left[i] + out.dry[i];
        right[i] = out.right[i] + out.dry[i];
    }
    EXPECT_LT (sharpest (left), 3.0 * sharpest (input));
    EXPECT_LT (sharpest (right), 3.0 * sharpest (input));
    EXPECT_GT (rms (out.left, static_cast<std::size_t> (2.0 * beat), static_cast<std::size_t> (6.0 * beat)), 0.05);
}

// Offset plays every slice earlier in the bar, by up to 5 % of a bar (0.2 beats in 4/4): the
// repeated material (a click recorded at beat 0.5) and the cuts (the grain window closing on
// a held level) both move that much earlier, so the attack stays at the start of each repeat
TEST (Stutter, OffsetPlaysTheSlicesEarlier)
{
    const double bpm = 137.0, beat = spb (bpm);
    for (const float off : { 0.0f, 50.0f, 100.0f })
    {
        const double shift = 0.05 * static_cast<double> (off) * 0.01 * 4.0;  // beats earlier
        NodeRunner r ("Stutter", "", plain ({ { "subdiv", static_cast<float> (sub4) }, { "offset", off } }), sr, 64, 2);
        r.tempoClock.setBpm (bpm);
        std::vector<float> input (static_cast<std::size_t> (10.0 * beat));
        const double click = std::ceil (0.5 * beat);
        input[static_cast<std::size_t> (click)] = 1.0f;
        const auto out = runScript (r, input, beat, { { 0.7, "active", 1.0f } });
        for (int k = 2; k <= 8; ++k)
        {
            const double expected = click + (k - shift) * beat;
            EXPECT_NEAR (centroid (out.left, expected), expected, 0.25) << "offset " << off << ", grain " << k;
            EXPECT_NEAR (sumNear (out.left, expected), 1.0, 0.01) << "offset " << off << ", grain " << k;
        }

        // A held level: the window is shut on each (earlier) cut and open half a beat later
        NodeRunner h ("Stutter", "", plain ({ { "subdiv", static_cast<float> (sub4) }, { "offset", off } }), sr, 64, 2);
        h.tempoClock.setBpm (bpm);
        const auto held = runScript (h, std::vector<float> (static_cast<std::size_t> (10.0 * beat), 0.25f), beat, { { 0.7, "active", 1.0f } });
        for (int k = 3; k <= 8; ++k)
        {
            const auto cut = static_cast<std::size_t> (std::lround ((k - shift) * beat));
            EXPECT_LT (maxAbs (held.left, cut - 2, cut + 2), 0.01f) << "offset " << off << ", cut " << k;
            EXPECT_NEAR (held.left[static_cast<std::size_t> ((k - shift + 0.5) * beat)], 0.25f, 0.005f) << "offset " << off << ", cut " << k;
        }
    }
}

// Bypassed, the dry outlet (port 0) is the input and the stutter outlet (port 1) is silent
TEST (Stutter, BypassedDryIsTheInputWetIsSilent)
{
    NodeRunner r ("Stutter", "", { { "bypass", 1.0f }, { "active", 1.0f } }, sr, 64, 2);
    const auto input = sine (110.0, at (2.0), 0.3);
    const auto wet = r.runWet (input);
    EXPECT_EQ (maxAbs (wet, 0, wet.size()), 0.0f);
    for (std::size_t i = 0; i < input.size(); ++i)
        ASSERT_NEAR (r.dry[i], input[i], 1.0e-6f) << i;
}
