// SPDX-License-Identifier: GPL-2.0-or-later
// 7o: Tuba Synth (Reese, VPS orbit) and PD Shaper (Quadrature Chebyshev).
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

AnalysisContext tubaAt (double hz, float confidence = 1.0f)
{
    AnalysisContext a;
    a.pitchHz = static_cast<float> (hz);
    a.isPlaying = true;
    a.confidence = confidence;
    a.envelope = 0.25f;
    return a;
}

/** Level (dB) of each frequency in the last second of `seconds` of a 110 Hz note. */
std::vector<double> spectrum (const char* type, const char* variant, Params p, std::vector<double> freqs, float confidence = 1.0f)
{
    NodeRunner n (type, variant, p, sr, 64, 2);
    n.analysis = tubaAt (110.0, confidence);
    const auto y = n.run (sine (110.0, 2.0, 0.25));
    std::vector<double> out;
    for (const double f : freqs)
        out.push_back (db (levelAt (y, f, at (1.0), at (2.0))));
    return out;
}
} // namespace

// Reese: unison is one saw at the tracked pitch; Detune snaps to a 5-limit comma (70 cents =
// 25/24, its square on the third voice); silence in is silence out (the gate)
TEST (TubaSynth, ReeseCommaVoicesAndGate)
{
    const double r = 25.0 / 24.0;
    const auto uni = spectrum ("Tuba Synth", "Reese", { { "detune", 0.0f }, { "motion", 0.0f } }, { 110.0, 220.0, 110.0 * r });
    EXPECT_GT (uni[1], uni[0] - 9.0);   // a saw's 2nd harmonic is 6 dB down
    EXPECT_LT (uni[2], uni[0] - 30.0);  // nothing at the comma
    const auto wide = spectrum ("Tuba Synth", "Reese", { { "detune", 70.0f }, { "motion", 0.0f } }, { 110.0 * r, 110.0 * r * r, 112.0 });
    EXPECT_GT (wide[0], wide[2] + 15.0);
    EXPECT_GT (wide[1], wide[2] + 15.0);

    NodeRunner quiet ("Tuba Synth", "Reese", {}, sr, 64, 2);
    quiet.analysis = tubaAt (110.0);
    const auto y = quiet.run (std::vector<float> (at (0.5), 0.0f));
    EXPECT_LT (*std::max_element (y.begin(), y.end()), 1.0e-6f);
}

// VPS orbit: p = (0.5, 0.5) with no orbit is the plain fundamental; v = 3.12 grows a formant
// near (2v - 1) f0; low confidence falls back to the fundamental
TEST (TubaSynth, VpsFormantAndConfidence)
{
    const Params plain { { "inflect_x", 0.5f }, { "inflect_y", 0.5f }, { "orbit", 0.0f } };
    const auto p = spectrum ("Tuba Synth", "VPS orbit", plain, { 110.0, 220.0, 330.0 });
    EXPECT_LT (p[1], p[0] - 40.0);
    EXPECT_LT (p[2], p[0] - 40.0);

    const Params formant { { "inflect_x", 0.5f }, { "inflect_y", 3.0f }, { "orbit", 0.0f } };
    const auto f = spectrum ("Tuba Synth", "VPS orbit", formant, { 110.0, 550.0 });
    EXPECT_GT (f[1], f[0] - 6.0);  // the formant at (2 x 3 - 1) f0 = 5 f0

    const auto unsure = spectrum ("Tuba Synth", "VPS orbit", formant, { 110.0, 550.0 }, 0.0f);
    EXPECT_LT (unsure[1], unsure[0] - 40.0);
}

// Quadrature Chebyshev: Even and Odd set harmonics 2/4/6 and 3/5 apart; Angle moves the
// harmonics' phases but not their levels
TEST (PdShaper, QuadratureChebyshevHarmonics)
{
    const std::vector<double> h { 110.0, 220.0, 330.0, 440.0, 550.0 };
    const auto both = spectrum ("PD Shaper", "Quadrature Chebyshev", { { "spin", 0.0f } }, h);
    EXPECT_GT (both[1], both[0] - 30.0);
    EXPECT_GT (both[2], both[0] - 30.0);

    const auto oddOnly = spectrum ("PD Shaper", "Quadrature Chebyshev", { { "spin", 0.0f }, { "even", 0.0f } }, h);
    EXPECT_LT (oddOnly[1], oddOnly[2] - 25.0);
    EXPECT_LT (oddOnly[3], oddOnly[2] - 25.0);
    const auto evenOnly = spectrum ("PD Shaper", "Quadrature Chebyshev", { { "spin", 0.0f }, { "odd", 0.0f } }, h);
    EXPECT_LT (evenOnly[2], evenOnly[1] - 25.0);

    const auto turned = spectrum ("PD Shaper", "Quadrature Chebyshev", { { "spin", 0.0f }, { "angle_deg", -90.0f } }, h);
    for (std::size_t k = 0; k < h.size(); ++k)
        EXPECT_NEAR (turned[k], both[k], 1.5) << h[k];
}

// The phase mod inlet at 1 x Mod depth 0.5 (pi) turns the angle by 90 degrees, exactly as
// the Angle param does
TEST (PdShaper, PhaseInletRotatesTheAngle)
{
    NodeRunner byParam ("PD Shaper", "Quadrature Chebyshev", { { "spin", 0.0f }, { "angle_deg", 135.0f } }, sr, 64, 2);
    NodeRunner byMod ("PD Shaper", "Quadrature Chebyshev", { { "spin", 0.0f }, { "angle_deg", 45.0f }, { "mod_depth", 0.5f } }, sr, 64, 2);
    const auto in = sine (110.0, 1.0, 0.25);
    byMod.mod.assign (in.size(), 1.0f);
    const auto a = byParam.run (in), b = byMod.run (in);
    for (std::size_t i = at (0.5); i < a.size(); ++i)
        ASSERT_NEAR (a[i], b[i], 1.0e-4f) << i;
}
