// SPDX-License-Identifier: GPL-2.0-or-later
// 7m: Delay variants (BBD, Reverse, Freq-shift spiral, Dub) and Granular (Grain cloud).
#include "NodeRunner.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace tubarig;
using tubarig::test::NodeRunner;

namespace
{
constexpr double pi = 3.141592653589793;
constexpr double sr = 48000.0;
using Params = std::vector<std::pair<const char*, float>>;

std::size_t at (double seconds) { return static_cast<std::size_t> (seconds * sr); }

std::vector<float> sine (double freq, double seconds, double amp)
{
    std::vector<float> v (at (seconds));
    for (std::size_t i = 0; i < v.size(); ++i)
        v[i] = static_cast<float> (amp * std::sin (2.0 * pi * freq * static_cast<double> (i) / sr));
    return v;
}

/** A tone burst of `len` seconds (Hann-shaped edges), then silence up to `total`. */
std::vector<float> burst (std::vector<double> freqs, double len, double total, double amp = 0.25)
{
    std::vector<float> v (at (total));
    const std::size_t n = at (len);
    for (std::size_t i = 0; i < n; ++i)
    {
        const double t = static_cast<double> (i) / sr;
        const double edge = std::min (1.0, std::min (t, len - t) / 0.005);
        double s = 0.0;
        for (const double f : freqs)
            s += std::sin (2.0 * pi * f * t);
        v[i] = static_cast<float> (amp * edge * s);
    }
    return v;
}

double levelAt (const std::vector<float>& v, double freq, std::size_t from, std::size_t to)
{
    const std::size_t n = to - from;
    double re = 0.0, im = 0.0, wsum = 0.0;
    for (std::size_t i = 0; i < n; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * pi * static_cast<double> (i) / static_cast<double> (n));
        const double ph = 2.0 * pi * freq * static_cast<double> (i) / sr;
        re += w * static_cast<double> (v[from + i]) * std::cos (ph);
        im += w * static_cast<double> (v[from + i]) * std::sin (ph);
        wsum += w;
    }
    return 2.0 * std::sqrt (re * re + im * im) / wsum;
}

double db (double x) { return 20.0 * std::log10 (x + 1.0e-12); }

double rmsDb (const std::vector<float>& v, std::size_t from, std::size_t to)
{
    double s = 0.0;
    for (std::size_t i = from; i < to; ++i)
        s += static_cast<double> (v[i]) * static_cast<double> (v[i]);
    return 10.0 * std::log10 (s / static_cast<double> (to - from) + 1.0e-30);
}

/** Where the output first reaches half its peak magnitude (seconds). */
double firstArrival (const std::vector<float>& v, std::size_t from)
{
    float peak = 0.0f;
    for (std::size_t i = from; i < v.size(); ++i)
        peak = std::max (peak, std::abs (v[i]));
    for (std::size_t i = from; i < v.size(); ++i)
        if (std::abs (v[i]) >= 0.5f * peak)
            return static_cast<double> (i) / sr;
    return -1.0;
}
} // namespace

// BBD: the clock (and its tracking lowpasses) is 2048 / time, so a long echo is darker; the
// repeat arrives at the echo time
TEST (Delay, BbdDarkerWhenLonger)
{
    const auto levelWith = [] (float timeMs)
    {
        NodeRunner r ("Delay", "BBD", { { "time_ms", timeMs }, { "feedback", 0.0f }, { "mix", 100.0f }, { "clock_mod", 0.0f } }, sr, 64, 2);
        return db (levelAt (r.run (sine (3000.0, 2.0, 0.1)), 3000.0, at (1.0), at (2.0)));
    };
    EXPECT_LT (levelWith (600.0f), levelWith (100.0f) - 12.0);

    NodeRunner r ("Delay", "BBD", { { "feedback", 0.0f }, { "mix", 100.0f }, { "clock_mod", 0.0f } }, sr, 64, 2);
    EXPECT_NEAR (firstArrival (r.run (burst ({ 200.0 }, 0.05, 1.0)), 0), 0.3, 0.01);
}

// BBD at 110 % feedback self-oscillates, held by the input node's clipping
TEST (Delay, BbdSelfOscillationIsBounded)
{
    NodeRunner r ("Delay", "BBD", { { "feedback", 110.0f }, { "mix", 100.0f } }, sr, 64, 2);
    const auto y = r.run (burst ({ 200.0 }, 0.1, 6.0));
    EXPECT_LT (*std::max_element (y.begin(), y.end()), 2.0f);
    EXPECT_GT (rmsDb (y, at (5.5), at (6.0)), -40.0);
}

// Reverse: a struck (decaying) note comes back swelling in: its rise is longer than its fall
TEST (Delay, ReverseSwellsIn)
{
    std::vector<float> in (at (2.0));
    for (std::size_t i = 0; i < at (0.4); ++i)
    {
        const double t = static_cast<double> (i) / sr;
        in[i] = static_cast<float> (0.25 * std::min (1.0, t / 0.002) * std::exp (-t / 0.06) * std::sin (2.0 * pi * 440.0 * t));
    }
    NodeRunner r ("Delay", "Reverse", { { "feedback", 0.0f }, { "mix", 100.0f }, { "swell", 0.0f } }, sr, 64, 2);
    const auto y = r.run (in);
    std::vector<double> e;
    for (std::size_t i = 0; i + 240 <= y.size(); i += 240)
        e.push_back (rmsDb (y, i, i + 240));
    const auto peak = static_cast<std::size_t> (std::max_element (e.begin(), e.end()) - e.begin());
    std::size_t start = peak, end = peak;
    while (start > 0 && e[start - 1] > e[peak] - 20.0)
        --start;
    while (end + 1 < e.size() && e[end + 1] > e[peak] - 20.0)
        ++end;
    EXPECT_GT (peak - start, 2 * (end - peak));
}

// Freq-shift spiral: the first repeat is unshifted, each later one Shift Hz further
TEST (Delay, SpiralShiftsEachRepeat)
{
    NodeRunner r ("Delay", "Freq-shift spiral", { { "shift_hz", 50.0f }, { "pingpong", 0.0f }, { "mix", 100.0f }, { "feedback", 70.0f } }, sr, 64, 2);
    const auto y = r.run (burst ({ 440.0 }, 0.2, 1.2));
    const auto first = [&] (double f) { return db (levelAt (y, f, at (0.425), at (0.525))); };
    const auto second = [&] (double f) { return db (levelAt (y, f, at (0.80), at (0.90))); };
    EXPECT_GT (first (440.0), first (490.0) + 10.0);
    EXPECT_GT (second (490.0), second (440.0) + 10.0);
}

// Dub: repeats at the time, each one darker than the last (the tone lowpass in the loop)
TEST (Delay, DubRepeatsDarken)
{
    NodeRunner r ("Delay", "Dub", { { "pingpong", 0.0f }, { "smear", 0.0f }, { "mix", 100.0f }, { "feedback", 90.0f } }, sr, 64, 2);
    const auto y = r.run (burst ({ 300.0, 3000.0 }, 0.2, 1.4));
    EXPECT_NEAR (firstArrival (y, 0), 0.5, 0.01);
    const auto tilt = [&] (double from) { return db (levelAt (y, 3000.0, at (from), at (from + 0.15))) - db (levelAt (y, 300.0, at (from), at (from + 0.15))); };
    EXPECT_LT (tilt (1.025), tilt (0.525) - 3.0);
}

// Grain cloud: Pitch transposes every grain; a long cloud at maximum feedback stays bounded
TEST (Granular, GrainCloudPitchAndStability)
{
    NodeRunner up ("Granular", "Grain cloud", { { "pitch_st", 12.0f }, { "detune_cents", 0.0f }, { "reverse", 0.0f }, { "feedback", 0.0f }, { "mix", 100.0f } }, sr, 64, 2);
    const auto y = up.run (sine (440.0, 2.0, 0.25));
    EXPECT_GT (db (levelAt (y, 880.0, at (1.0), at (2.0))), db (levelAt (y, 440.0, at (1.0), at (2.0))) + 20.0);

    NodeRunner loud ("Granular", "Grain cloud", { { "feedback", 95.0f }, { "time_ms", 10.0f }, { "detune_cents", 0.0f }, { "mix", 100.0f } }, sr, 64, 2);
    const auto z = loud.run (sine (220.0, 6.0, 0.25));
    EXPECT_LT (*std::max_element (z.begin(), z.end()), 2.0f);
}
