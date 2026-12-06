// SPDX-License-Identifier: GPL-2.0-or-later
// 8e: tempo-synced Delay variants and the Stutter block.
#include "NodeRunner.h"

#include "engine/core/Subdivision.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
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

/** Run `before` with the Stutter idle, engage it (active on), then run `after`; the whole output. */
struct StutterRun
{
    std::vector<float> left, right;
};

StutterRun stutter (NodeRunner& r, const std::vector<float>& input, std::size_t engageAt, std::size_t releaseAt = 0)
{
    StutterRun out;
    const auto part = [&] (std::size_t from, std::size_t to)
    {
        const std::vector<float> chunk (input.begin() + static_cast<long> (from), input.begin() + static_cast<long> (to));
        const auto l = r.run (chunk);
        out.left.insert (out.left.end(), l.begin(), l.end());
        out.right.insert (out.right.end(), r.right.begin(), r.right.end());
    };
    part (0, engageAt);
    r.set ("active", 1.0f);
    if (releaseAt > engageAt)
    {
        part (engageAt, releaseAt);
        r.set ("active", 0.0f);
        part (releaseAt, input.size());
    }
    else
        part (engageAt, input.size());
    return out;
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
        NodeRunner free ("Delay", v, { { timeId (v), 250.0f }, { "mix", 100.0f } }, sr, 64, outs (v));
        NodeRunner synced ("Delay", v, { { "sync", 1.0f }, { "subdiv", static_cast<float> (sub8) }, { "mix", 100.0f } }, sr, 64, outs (v));
        const auto a = free.run (input), b = synced.run (input);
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
            Params p { { "sync", 1.0f }, { "subdiv", static_cast<float> (c.subdiv) }, { "feedback", 0.0f }, { "mix", 100.0f } };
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
            const auto y = r.run (input);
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
        NodeRunner r ("Delay", "BBD", { { "sync", 1.0f }, { "subdiv", static_cast<float> (subdiv) }, { "feedback", 0.0f }, { "mix", 100.0f }, { "clock_mod", 0.0f } },
                      sr, 64, 2);
        r.tempoClock.setBpm (137.0);
        std::vector<float> input = sine (200.0, at (1.5), 0.25);
        std::fill (input.begin() + static_cast<long> (at (0.05)), input.end(), 0.0f);
        const auto y = r.run (input);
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
    NodeRunner r ("Delay", "Digital", { { "sync", 1.0f }, { "subdiv", static_cast<float> (sub4) }, { "feedback", 0.0f }, { "mix", 100.0f } }, sr, 64);
    r.run (std::vector<float> (at (1.0)));
    r.tempoClock.setBpm (100.0);
    r.run (std::vector<float> (at (2.0)));  // the ~80 ms glide settles
    std::vector<float> input (at (1.0));
    input[500] = 1.0f;
    const auto y = r.run (input);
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
            r.run (std::vector<float> (4800));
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
                NodeRunner r ("Delay", v, { { "sync", 1.0f }, { "subdiv", 0.0f }, { "feedback", 90.0f }, { "mix", 50.0f } }, rate, block, outs (v));
                r.tempoClock.setBpm (60.0);  // 4 bar = 16 s, clamped to 4 s (BBD 600 ms)
                std::vector<float> input (static_cast<std::size_t> (rate * 0.6));
                for (std::size_t i = 0; i < input.size(); ++i)
                    input[i] = static_cast<float> (0.3 * std::sin (static_cast<double> (i) * 0.05));
                const auto y = r.run (input);
                for (const float x : y)
                    ASSERT_TRUE (std::isfinite (x) && std::abs (x) < 8.0f) << v << " " << rate << " " << block;
            }
}

//==============================================================================
// Stutter: the slice before the capture repeats exactly on the grid (137 BPM, 1/4, quantized
// to the beat): an impulse in the slice comes back one beat later each repeat, to < 0.05 sample
TEST (Stutter, RepeatsOnTheGrid)
{
    const double bpm = 137.0, beat = spb (bpm);
    NodeRunner r ("Stutter", "", { { "subdiv", static_cast<float> (sub4) }, { "quantize", 2.0f } }, sr, 64, 2);
    r.tempoClock.setBpm (bpm);
    std::vector<float> input (static_cast<std::size_t> (9.0 * beat));
    const auto click = static_cast<std::size_t> (std::ceil (1.5 * beat));
    input[click] = 1.0f;
    const auto out = stutter (r, input, static_cast<std::size_t> (1.3 * beat));  // captures at beat 2
    EXPECT_EQ (out.left[click], 1.0f);  // the dry, before the capture
    for (int k = 1; k <= 6; ++k)
    {
        const double expected = static_cast<double> (click) + k * beat;
        EXPECT_NEAR (centroid (out.left, expected), expected, 0.05) << "repeat " << k;
        EXPECT_GT (maxAbs (out.left, static_cast<std::size_t> (expected) - 3, static_cast<std::size_t> (expected) + 4), 0.5f) << "repeat " << k;
    }
    // Nothing else between the repeats (the dry is out while held)
    EXPECT_LT (maxAbs (out.left, static_cast<std::size_t> (2.0 * beat + 300.0), static_cast<std::size_t> (static_cast<double> (click) + beat - 10.0)), 1.0e-6f);
}

// Immediate: the slice ending at the engage point repeats from there on
TEST (Stutter, ImmediateCapturesTheLastSlice)
{
    const double beat = spb (120.0);  // 24000
    NodeRunner r ("Stutter", "", { { "subdiv", static_cast<float> (sub4) }, { "quantize", 0.0f } }, sr, 64, 2);
    std::vector<float> input (static_cast<std::size_t> (5.0 * beat));
    input[30000] = 1.0f;
    const std::size_t engage = 40000;  // a block boundary: the slice is 16000 .. 40000
    const auto out = stutter (r, input, engage);
    for (int k = 1; k <= 3; ++k)
        EXPECT_NEAR (centroid (out.left, 30000.0 + k * beat), 30000.0 + k * beat, 0.05) << "repeat " << k;
}

// Reverse plays the slice backwards: the loud first click comes last
TEST (Stutter, ReverseFlipsTheSlice)
{
    const double beat = spb (120.0);
    for (const bool reverse : { false, true })
    {
        NodeRunner r ("Stutter", "", { { "subdiv", static_cast<float> (sub4) }, { "quantize", 2.0f }, { "reverse", reverse ? 1.0f : 0.0f } }, sr, 64, 2);
        std::vector<float> input (static_cast<std::size_t> (4.0 * beat));
        input[static_cast<std::size_t> (1.25 * beat)] = 1.0f;  // slice [1, 2) beats
        input[static_cast<std::size_t> (1.75 * beat)] = 0.5f;
        const auto out = stutter (r, input, static_cast<std::size_t> (1.2 * beat));
        const auto near = [&] (double beats) { return maxAbs (out.left, static_cast<std::size_t> (beats * beat) - 10, static_cast<std::size_t> (beats * beat) + 10); };
        if (reverse)
        {
            EXPECT_NEAR (near (2.25), 0.5f, 0.1f);
            EXPECT_NEAR (near (2.75), 1.0f, 0.1f);
        }
        else
        {
            EXPECT_NEAR (near (2.25), 1.0f, 0.1f);
            EXPECT_NEAR (near (2.75), 0.5f, 0.1f);
        }
    }
}

// Gate 50 %: each repeat falls silent after half of it
TEST (Stutter, GateSilencesTheRestOfTheSlice)
{
    const double beat = spb (120.0);
    NodeRunner r ("Stutter", "", { { "subdiv", static_cast<float> (sub4) }, { "quantize", 2.0f }, { "gate", 50.0f } }, sr, 64, 2);
    const auto out = stutter (r, sine (110.0, static_cast<std::size_t> (6.0 * beat), 0.3), static_cast<std::size_t> (1.2 * beat));
    for (int k = 2; k <= 4; ++k)
    {
        const double start = k * beat;
        EXPECT_GT (rms (out.left, static_cast<std::size_t> (start + 0.05 * beat), static_cast<std::size_t> (start + 0.45 * beat)), 0.1) << k;
        EXPECT_LT (maxAbs (out.left, static_cast<std::size_t> (start + 0.5 * beat + 0.006 * sr), static_cast<std::size_t> (start + beat - 0.0002 * sr)), 1.0e-6f) << k;
    }
}

// Decay 50 %: each repeat 6 dB under the one before. Accel 2x: the next repeat plays twice as fast
TEST (Stutter, DecayAndAccel)
{
    const double beat = spb (120.0);
    {
        NodeRunner r ("Stutter", "", { { "subdiv", static_cast<float> (sub4) }, { "quantize", 2.0f }, { "decay", 50.0f } }, sr, 64, 2);
        std::vector<float> input (static_cast<std::size_t> (6.0 * beat));
        input[static_cast<std::size_t> (1.5 * beat)] = 1.0f;
        const auto out = stutter (r, input, static_cast<std::size_t> (1.2 * beat));
        for (int k = 0; k < 3; ++k)
        {
            const auto c = static_cast<std::size_t> ((2.5 + k) * beat);
            double sum = 0.0;
            for (std::size_t i = c - 4; i <= c + 4; ++i)
                sum += static_cast<double> (out.left[i]);
            EXPECT_NEAR (sum, std::pow (0.5, k), 1.0e-4) << "repeat " << k;
        }
    }
    {
        NodeRunner r ("Stutter", "", { { "subdiv", static_cast<float> (sub4) }, { "quantize", 2.0f }, { "accel", 2.0f } }, sr, 64, 2);
        std::vector<float> input (static_cast<std::size_t> (6.0 * beat));
        input[static_cast<std::size_t> (1.5 * beat)] = 1.0f;
        const auto out = stutter (r, input, static_cast<std::size_t> (1.2 * beat));
        // Repeat 0 at rate 1: the click half way; repeat 1 at 2x: a quarter in; repeat 2 at 4x: an eighth
        for (const double b : { 2.5, 3.25, 4.125 })
            EXPECT_GT (maxAbs (out.left, static_cast<std::size_t> (b * beat) - 6, static_cast<std::size_t> (b * beat) + 6), 0.5f) << b;
        EXPECT_LT (maxAbs (out.left, static_cast<std::size_t> (3.5 * beat) - 100, static_cast<std::size_t> (3.5 * beat) + 100), 1.0e-6f);
    }
}

// Autopan 100 %: repeats alternate hard left and hard right
TEST (Stutter, AutopanAlternates)
{
    const double beat = spb (120.0);
    NodeRunner r ("Stutter", "", { { "subdiv", static_cast<float> (sub4) }, { "quantize", 2.0f }, { "autopan", 100.0f } }, sr, 64, 2);
    const auto out = stutter (r, sine (110.0, static_cast<std::size_t> (5.0 * beat), 0.3), static_cast<std::size_t> (1.2 * beat));
    const auto from = [&] (double b) { return static_cast<std::size_t> (b * beat); };
    EXPECT_GT (rms (out.left, from (2.1), from (2.9)), 0.1);
    EXPECT_LT (maxAbs (out.right, from (2.1), from (2.9)), 1.0e-6f);
    EXPECT_LT (maxAbs (out.left, from (3.1), from (3.9)), 1.0e-6f);
    EXPECT_GT (rms (out.right, from (3.1), from (3.9)), 0.1);
}

// Release: the playing repeat finishes on its grid line, then only the dry is left (here
// silence): the tail rings out and retires within the estimate
TEST (Stutter, ReleaseRingsOutAndRetires)
{
    const double beat = spb (120.0);
    NodeRunner r ("Stutter", "", { { "subdiv", static_cast<float> (sub4) }, { "quantize", 2.0f } }, sr, 64, 2);
    auto input = sine (110.0, static_cast<std::size_t> (6.0 * beat), 0.3);
    std::fill (input.begin() + static_cast<long> (2.0 * beat), input.end(), 0.0f);  // silent after the capture
    const auto release = static_cast<std::size_t> (3.4 * beat);
    const auto out = stutter (r, input, static_cast<std::size_t> (1.2 * beat), release);
    EXPECT_GT (rms (out.left, release, static_cast<std::size_t> (3.95 * beat)), 0.1);  // the repeat plays on
    EXPECT_LT (maxAbs (out.left, static_cast<std::size_t> (4.0 * beat + 0.006 * sr), out.left.size()), 1.0e-6f);  // and stops at beat 4
    const double tail = static_cast<double> (r.get().tailEstimateSeconds());
    EXPECT_GE (tail * sr, 4.0 * beat - static_cast<double> (release));
    EXPECT_LE (tail, 12.0);
}

// Engage, the repeat crossfades, a reverse/subdiv change at a grid line and the release are all
// click-free on a running 110 Hz sine (unrelated to the slice length): per-sample second
// difference within 6x the dry's (a hard cut would be ~1000x)
TEST (Stutter, ClickFree)
{
    const double beat = spb (137.0);
    NodeRunner r ("Stutter", "", { { "subdiv", static_cast<float> (sub8) }, { "quantize", 1.0f } }, sr, 64, 2);
    r.tempoClock.setBpm (137.0);
    const auto input = sine (110.0, static_cast<std::size_t> (10.0 * beat), 0.3);
    std::vector<float> out;
    const auto run = [&] (std::size_t from, std::size_t to)
    {
        const auto y = r.run (std::vector<float> (input.begin() + static_cast<long> (from), input.begin() + static_cast<long> (to)));
        out.insert (out.end(), y.begin(), y.end());
    };
    run (0, static_cast<std::size_t> (1.1 * beat));
    r.set ("active", 1.0f);
    run (static_cast<std::size_t> (1.1 * beat), static_cast<std::size_t> (4.1 * beat));
    r.set ("reverse", 1.0f);
    r.set ("subdiv", static_cast<float> (sub4 + 2));  // 1/16
    run (static_cast<std::size_t> (4.1 * beat), static_cast<std::size_t> (6.7 * beat));
    r.set ("active", 0.0f);
    run (static_cast<std::size_t> (6.7 * beat), input.size());

    const auto sharpest = [] (const std::vector<float>& v)
    {
        double m = 0.0;
        for (std::size_t i = 2; i < v.size(); ++i)
            m = std::max (m, std::abs (static_cast<double> (v[i]) - 2.0 * static_cast<double> (v[i - 1]) + static_cast<double> (v[i - 2])));
        return m;
    };
    EXPECT_LT (sharpest (out), 6.0 * sharpest (input));
    EXPECT_GT (rms (out, static_cast<std::size_t> (2.0 * beat), static_cast<std::size_t> (6.0 * beat)), 0.1);
}
