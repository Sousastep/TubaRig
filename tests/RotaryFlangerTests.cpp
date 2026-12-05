// SPDX-License-Identifier: GPL-2.0-or-later
// 7k: Flanger (Through-zero, SSB, Barberpole), Phaser (Allpass, Harmonic-tracked, Barberpole
// comb) and Rotary (Leslie, Univibe, Scanner).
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

std::vector<float> sine (double freq, double seconds, double amp = 0.25)
{
    std::vector<float> v (static_cast<std::size_t> (seconds * sr));
    for (std::size_t i = 0; i < v.size(); ++i)
        v[i] = static_cast<float> (amp * std::sin (2.0 * pi * freq * static_cast<double> (i) / sr));
    return v;
}

/** Amplitude of the component at `freq` over the second half (Goertzel, Hann-windowed). */
double levelAt (const std::vector<float>& v, double freq)
{
    const std::size_t from = v.size() / 2, n = v.size() - from;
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

/** RMS per 10 ms frame. */
std::vector<double> envelope (const std::vector<float>& v)
{
    std::vector<double> e;
    for (std::size_t i = 0; i + 480 <= v.size(); i += 480)
        e.push_back (rmsDb (v, i, i + 480));
    return e;
}
} // namespace

namespace
{
AnalysisContext tubaAt (double hz)
{
    AnalysisContext a;
    a.pitchHz = static_cast<float> (hz);
    a.isPlaying = true;
    a.confidence = 1.0f;
    a.envelope = 0.25f;
    return a;
}

double swingDb (const std::vector<double>& e, std::size_t from)
{
    return *std::max_element (e.begin() + static_cast<std::ptrdiff_t> (from), e.end())
           - *std::min_element (e.begin() + static_cast<std::ptrdiff_t> (from), e.end());
}

double gainAt (const char* type, const char* variant, const Params& p, double f, double pitch = 0.0)
{
    NodeRunner r (type, variant, p, sr, 64, 2);
    if (pitch > 0.0)
        r.analysis = tubaAt (pitch);
    return db (levelAt (r.run (sine (f, 0.6)), f)) - db (0.25);
}
} // namespace

// Through-zero: the two taps meet at the sweep's ends (the full tone) and cancel mid-sweep
TEST (Flanger, ThroughZeroSweepsThroughTheNull)
{
    NodeRunner r ("Flanger", "Through-zero", { { "feedback", 0.0f }, { "rate_hz", 0.5f }, { "sweep_ms", 2.0f } }, sr, 64, 2);
    const auto e = envelope (r.run (sine (1000.0, 2.0)));
    EXPECT_GT (*std::max_element (e.begin() + 5, e.end()), db (0.25 / std::sqrt (2.0)) - 0.5);
    EXPECT_LT (*std::min_element (e.begin() + 5, e.end()), db (0.25) - 30.0);
}

// SSB: the delayed copy is shifted one way only, so the notches march (up: f + shift, no f − shift)
TEST (Flanger, SsbShiftsOneSideband)
{
    const auto in = sine (440.0, 2.0);
    NodeRunner up ("Flanger", "SSB", { { "feedback", 0.0f } }, sr, 64, 2);
    const auto u = up.run (in);
    EXPECT_NEAR (db (levelAt (u, 446.0)), db (0.125), 1.0);
    EXPECT_LT (db (levelAt (u, 434.0)), db (levelAt (u, 446.0)) - 25.0);
    NodeRunner down ("Flanger", "SSB", { { "feedback", 0.0f }, { "direction", 0.0f } }, sr, 64, 2);
    const auto d = down.run (in);
    EXPECT_LT (db (levelAt (d, 446.0)), db (levelAt (d, 434.0)) - 25.0);
}

// Barberpole: the SSB engine moves the comb by the (signed) rate: up for positive, down for negative
TEST (Flanger, BarberpoleRateIsSigned)
{
    const auto in = sine (440.0, 2.0);
    NodeRunner up ("Flanger", "Barberpole", { { "feedback", 0.0f }, { "mode", 100.0f }, { "rate_hz", 3.0f } }, sr, 64, 2);
    const auto u = up.run (in);
    EXPECT_GT (db (levelAt (u, 443.0)), db (levelAt (u, 437.0)) + 25.0);
    NodeRunner down ("Flanger", "Barberpole", { { "feedback", 0.0f }, { "mode", 100.0f }, { "rate_hz", -3.0f } }, sr, 64, 2);
    const auto d = down.run (in);
    EXPECT_GT (db (levelAt (d, 437.0)), db (levelAt (d, 443.0)) + 25.0);
}

// Allpass: as many notches as asked for, the chain in phase (unity) at the centre
TEST (Phaser, AllpassNotchCount)
{
    for (const float n : { 2.0f, 4.0f })
    {
        const Params p { { "notches", n }, { "depth_oct", 0.0f }, { "feedback", 0.0f } };
        int count = 0;
        double prev2 = 0.0, prev1 = 0.0;
        for (int k = 0; k <= 160; ++k)
        {
            const double g = gainAt ("Phaser", "Allpass", p, 30.0 * std::pow (2.0, k * 9.0 / 160.0));
            if (k >= 2 && prev1 < prev2 && prev1 < g && prev1 < -12.0)
                ++count;
            prev2 = prev1;
            prev1 = g;
        }
        EXPECT_EQ (count, static_cast<int> (n)) << n << " notches";
        EXPECT_NEAR (gainAt ("Phaser", "Allpass", p, 520.0), 0.0, 0.2);
    }
}

// Harmonic-tracked: notches on partials 2, 3, 4 of the played note; f0 and partial 5 pass
TEST (Phaser, HarmonicNotchesFollowThePitch)
{
    const Params p { { "depth_oct", 0.0f } };
    for (const double f0 : { 55.0, 110.0 })
    {
        for (const int h : { 2, 3, 4 })
            EXPECT_LT (gainAt ("Phaser", "Harmonic-tracked", p, h * f0, f0), -20.0) << f0 << " Hz x" << h;
        EXPECT_GT (gainAt ("Phaser", "Harmonic-tracked", p, f0, f0), -3.0) << f0;
        EXPECT_GT (gainAt ("Phaser", "Harmonic-tracked", p, 6.0 * f0, f0), -3.0) << f0;
    }
}

// Barberpole comb: with no shift the loop is a comb whose peaks fall on the note
TEST (Phaser, BarberpoleCombRingsOnTheNote)
{
    const Params p { { "rate_hz", 0.0f }, { "comb_ratio", 3.0f }, { "feedback", 90.0f }, { "warp", 0.0f } };
    // Peaks every f0 / 3: 110 Hz is one, 110 + f0 / 6 sits between two
    EXPECT_GT (gainAt ("Phaser", "Barberpole comb", p, 110.0, 110.0) - gainAt ("Phaser", "Barberpole comb", p, 110.0 + 110.0 / 6.0, 110.0), 10.0);
    EXPECT_GT (gainAt ("Phaser", "Barberpole comb", p, 82.4, 82.4) - gainAt ("Phaser", "Barberpole comb", p, 82.4 + 82.4 / 6.0, 82.4), 10.0);
}

// Leslie: the horn's Doppler sidebands sit at ± the rotor speed (6.2 Hz fast, 0.85 Hz slow)
TEST (Rotary, LeslieSpeedSetsTheSidebands)
{
    const auto in = sine (2000.0, 6.0);
    NodeRunner fast ("Rotary", "Leslie", { { "speed", 100.0f }, { "am_depth", 0.0f }, { "growl_db", 0.0f } }, sr, 64, 2);
    const auto f = fast.run (in);
    NodeRunner slow ("Rotary", "Leslie", { { "speed", 0.0f }, { "am_depth", 0.0f }, { "growl_db", 0.0f } }, sr, 64, 2);
    const auto s = slow.run (in);
    EXPECT_GT (db (levelAt (f, 2006.2)), db (levelAt (f, 2000.0)) - 30.0);
    EXPECT_GT (db (levelAt (f, 2006.2)), db (levelAt (s, 2006.2)) + 15.0);
}

// Univibe: Chorus throbs (moving notches against the dry); Vibrato with the ideal stages is allpass
TEST (Rotary, UnivibeChorusThrobsVibratoDoesnt)
{
    const Params clean { { "throb", 0.0f }, { "grit", 0.0f }, { "rate_hz", 3.0f } };
    NodeRunner chorus ("Rotary", "Univibe", clean, sr, 64, 2);
    EXPECT_GT (swingDb (envelope (chorus.run (sine (1000.0, 2.0, 0.05))), 20), 6.0);
    auto v = clean;
    v.push_back ({ "vibrato", 100.0f });
    NodeRunner vibrato ("Rotary", "Univibe", v, sr, 64, 2);
    EXPECT_LT (swingDb (envelope (vibrato.run (sine (1000.0, 2.0, 0.05))), 20), 1.5);
}

// Scanner: Vibrato wobbles the pitch at the scanner rate (sidebands); Chorus also throbs
TEST (Rotary, ScannerVibratoAndChorus)
{
    const auto in = sine (1000.0, 3.0);
    NodeRunner vib ("Rotary", "Scanner", { { "vibrato", 100.0f } }, sr, 64, 2);
    const auto v = vib.run (in);
    EXPECT_GT (db (levelAt (v, 1006.87)), db (levelAt (v, 1000.0)) - 40.0);
    NodeRunner chorus ("Rotary", "Scanner", {}, sr, 64, 2);
    EXPECT_GT (swingDb (envelope (chorus.run (in)), 20), 3.0);
}
