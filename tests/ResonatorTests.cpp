// SPDX-License-Identifier: GPL-2.0-or-later
// 7h: Formant (Cascade, Parallel, Peaking, Wah) and Comb (Scream, Pitch-tracked, Allpass,
// Lowpass loop).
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

std::vector<float> sine (double freq, double seconds, double amp = 0.01)
{
    std::vector<float> v (static_cast<std::size_t> (seconds * sr));
    for (std::size_t i = 0; i < v.size(); ++i)
        v[i] = static_cast<float> (amp * std::sin (2.0 * pi * freq * static_cast<double> (i) / sr));
    return v;
}

double rmsDb (const std::vector<float>& v, std::size_t from)
{
    double s = 0.0;
    for (std::size_t i = from; i < v.size(); ++i)
        s += static_cast<double> (v[i]) * static_cast<double> (v[i]);
    return 10.0 * std::log10 (s / static_cast<double> (v.size() - from) + 1.0e-30);
}

/** Steady-state gain (left output / input) at `freq`, in dB. */
double gainDb (const char* type, const char* variant, const Params& p, double freq, AnalysisContext an = {})
{
    NodeRunner r (type, variant, p, sr, 64, 2);
    r.analysis = an;
    const auto in = sine (freq, 0.6);
    const auto out = r.run (in);
    return rmsDb (out, out.size() / 2) - rmsDb (in, in.size() / 2);
}

/** The frequency (1 Hz steps around `around`) with the most gain. */
double peakHz (const char* type, const char* variant, const Params& p, double around, int span, AnalysisContext an = {})
{
    double best = 0.0, bestGain = -1.0e9;
    for (int k = -span; k <= span; ++k)
    {
        const double f = around + k;
        if (const double g = gainDb (type, variant, p, f, an); g > bestGain)
        {
            bestGain = g;
            best = f;
        }
    }
    return best;
}
} // namespace

// The vowel moves the formants: I's F2 (2290 Hz) stands out at vowel 100 %, U's (870 Hz) at 0 %
TEST (Formant, VowelMovesTheFormants)
{
    for (const char* v : { "Cascade", "Parallel", "Peaking" })
    {
        const Params i { { "vowel", 100.0f }, { "width", 0.0f }, { "resonance", 70.0f } };
        const Params u { { "vowel", 0.0f }, { "width", 0.0f }, { "resonance", 70.0f } };
        EXPECT_GT (gainDb ("Formant", v, i, 2290.0) - gainDb ("Formant", v, i, 1600.0), 6.0) << v;
        EXPECT_GT (gainDb ("Formant", v, u, 870.0) - gainDb ("Formant", v, u, 1600.0), 6.0) << v;
    }
    // Cascade passes the lows at its makeup (0.7 (Q / 2)^-0.4, Q = 2 x 15^0.5)
    const double q = 2.0 * std::sqrt (15.0);
    EXPECT_NEAR (gainDb ("Formant", "Cascade", { { "width", 0.0f } }, 40.0), 20.0 * std::log10 (0.7 * std::pow (q / 2.0, -0.4)), 0.15);
    // Peaking at resonance 0 is a flat passthrough; at 100 % F1 of O (570 Hz) is up ~15 - 3 dB
    NodeRunner flat ("Formant", "Peaking", { { "resonance", 0.0f } }, sr, 64, 2);
    const auto in = sine (440.0, 0.3, 0.25);
    const auto out = flat.run (in);
    for (std::size_t k = 4800; k < in.size(); ++k)
        ASSERT_NEAR (out[k], in[k], 1.0e-5f);
    EXPECT_NEAR (gainDb ("Formant", "Peaking", { { "resonance", 100.0f }, { "width", 0.0f } }, 570.0), 12.0, 1.5);
}

// The mod inlet adds to the vowel (depth 50 % from O reaches I); width cancels in mono
TEST (Formant, ModInletAndWidth)
{
    const auto in = sine (700.0, 0.4, 0.1);
    NodeRunner modded ("Formant", "Cascade", { { "vowel", 50.0f } }, sr, 64, 2);
    modded.mod.assign (in.size(), 1.0f);
    NodeRunner plain ("Formant", "Cascade", { { "vowel", 100.0f } }, sr, 64, 2);
    const auto a = modded.run (in), b = plain.run (in);
    for (std::size_t k = 9600; k < in.size(); ++k)
        ASSERT_NEAR (a[k], b[k], 1.0e-5f);

    NodeRunner wide ("Formant", "Parallel", { { "width", 100.0f } }, sr, 64, 2);
    NodeRunner narrow ("Formant", "Parallel", { { "width", 0.0f } }, sr, 64, 2);
    const auto w = wide.run (in);
    const auto n = narrow.run (in);
    for (std::size_t k = 0; k < in.size(); ++k)
        ASSERT_NEAR (0.5f * (w[k] + wide.right[k]), n[k], 1.0e-5f);
    EXPECT_GT (std::abs (w[in.size() - 100] - wide.right[in.size() - 100]), 1.0e-4f);  // and is stereo
}

// Wah: heel favours the lows, toe the highs
TEST (Formant, WahPedalSweeps)
{
    const Params still { { "env_sens", 0.0f }, { "pitch_track", 0.0f }, { "drive_db", 0.0f }, { "core_sat", 0.0f }, { "mix", 100.0f } };
    auto heel = still, toe = still;
    heel.push_back ({ "pedal", 0.0f });
    toe.push_back ({ "pedal", 100.0f });
    EXPECT_GT (gainDb ("Formant", "Wah", heel, 330.0) - gainDb ("Formant", "Wah", heel, 2200.0), 10.0);
    EXPECT_GT (gainDb ("Formant", "Wah", toe, 2200.0) - gainDb ("Formant", "Wah", toe, 330.0), 6.0);
}

// The tuned combs resonate on their tune: harmonics for Lowpass loop and Scream (+), odd ones for Scream (-)
TEST (Comb, TunedLoopsResonateOnPitch)
{
    const Params lp { { "tune_hz", 200.0f }, { "feedback", 90.0f }, { "damping", 0.0f }, { "width", 0.0f } };
    EXPECT_NEAR (peakHz ("Comb", "Lowpass loop", lp, 200.0, 6), 200.0, 1.0);
    EXPECT_NEAR (peakHz ("Comb", "Lowpass loop", lp, 400.0, 6), 400.0, 1.0);
    EXPECT_GT (gainDb ("Comb", "Lowpass loop", lp, 200.0) - gainDb ("Comb", "Lowpass loop", lp, 300.0), 15.0);

    const Params scream { { "tune_hz", 200.0f }, { "feedback", 80.0f }, { "drive_db", 0.0f }, { "width", 0.0f } };
    EXPECT_NEAR (peakHz ("Comb", "Scream", scream, 200.0, 6), 200.0, 1.0);
    auto odd = scream;
    odd.push_back ({ "polarity", -100.0f });
    EXPECT_GT (gainDb ("Comb", "Scream", odd, 600.0) - gainDb ("Comb", "Scream", odd, 400.0), 15.0);

    // Above unity loop gain Scream sings on by itself, bounded by its tanh
    NodeRunner sing ("Comb", "Scream", { { "feedback", 100.0f }, { "width", 0.0f } }, sr, 64, 2);
    auto burst = sine (600.0, 1.5, 0.3);
    std::fill (burst.begin() + 2400, burst.end(), 0.0f);
    const auto out = sing.run (burst);
    EXPECT_GT (rmsDb (out, out.size() - 4800), -30.0);
    EXPECT_LT (*std::max_element (out.begin(), out.end()), 1.0f);
}

// Allpass: no feedback = dry; Pitch-tracked locks to ratio x the tuba's pitch
TEST (Comb, AllpassDryAndPitchTrackedLocks)
{
    NodeRunner dry ("Comb", "Allpass", { { "feedback", 0.0f } }, sr, 64, 2);
    const auto in = sine (300.0, 0.2, 0.2);
    const auto out = dry.run (in);
    for (std::size_t k = 0; k < in.size(); ++k)
        ASSERT_NEAR (out[k], in[k], 1.0e-6f);
    NodeRunner wet ("Comb", "Allpass", { { "feedback", 90.0f } }, sr, 64, 2);
    EXPECT_GT (std::abs (rmsDb (wet.run (sine (600.0, 0.4)), 9600) - rmsDb (sine (600.0, 0.4), 9600)), 1.0);

    AnalysisContext tuba;
    tuba.pitchHz = 55.0f;
    tuba.isPlaying = true;
    const Params locked { { "ratio", 2.0f }, { "detune", 0.0f }, { "feedback", 90.0f }, { "damping", 0.0f } };
    EXPECT_NEAR (peakHz ("Comb", "Pitch-tracked", locked, 110.0, 5, tuba), 110.0, 1.0);
    tuba.pitchHz = 41.2f;  // E1
    EXPECT_NEAR (peakHz ("Comb", "Pitch-tracked", locked, 82.4, 5, tuba), 82.4, 1.0);
}
