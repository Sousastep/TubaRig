// SPDX-License-Identifier: GPL-2.0-or-later
// 7i: Octaver, Pitch Shifter, Freq Shifter.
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

AnalysisContext tubaAt (double hz)
{
    AnalysisContext a;
    a.pitchHz = static_cast<float> (hz);
    a.isPlaying = true;
    a.confidence = 1.0f;
    a.envelope = 0.25f;
    return a;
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

/** Frequency by interpolated upward zero crossings over the second half. */
double zeroCrossingHz (const std::vector<float>& v)
{
    double first = -1.0, last = -1.0;
    int count = 0;
    for (std::size_t i = v.size() / 2 + 1; i < v.size(); ++i)
        if (v[i - 1] < 0.0f && v[i] >= 0.0f)
        {
            const double t = static_cast<double> (i - 1) + static_cast<double> (-v[i - 1] / (v[i] - v[i - 1]));
            if (first < 0.0)
                first = t;
            last = t;
            ++count;
        }
    return count > 1 ? (count - 1) * sr / (last - first) : 0.0;
}

std::vector<float> run (const char* type, const char* variant, const Params& p, const std::vector<float>& in, double pitch,
                        std::vector<float>* right = nullptr, const std::vector<float>* mod = nullptr)
{
    NodeRunner r (type, variant, p, sr, 64, 2);
    r.analysis = tubaAt (pitch);
    if (mod != nullptr)
        r.mod = *mod;
    // A dry/wet block (Octaver): its wet outlet
    auto out = r.get().getInfo().dryWetOutputs ? r.runWet (in) : r.run (in);
    if (right != nullptr)
        *right = r.right;
    return out;
}
} // namespace

// Sub: -1 / -2 octaves and the 12th on the tracked pitch, at the input's level; silent when not playing
TEST (Octaver, SubTracksAndFollows)
{
    const auto in = sine (55.0, 1.0);
    const Params subOnly { { "tone_hz", 4000.0f } };
    const auto out = run ("Octaver", "Sub", subOnly, in, 55.0);
    EXPECT_NEAR (db (levelAt (out, 27.5)), db (0.25), 1.5);
    EXPECT_LT (db (levelAt (out, 55.0)), db (0.25) - 30.0);
    auto two = subOnly;
    two.push_back ({ "sub1_db", -60.0f });
    two.push_back ({ "sub2_db", 0.0f });
    EXPECT_NEAR (db (levelAt (run ("Octaver", "Sub", two, in, 55.0), 13.75)), db (0.25), 1.5);
    auto twelfth = subOnly;
    twelfth.push_back ({ "sub1_db", -60.0f });
    twelfth.push_back ({ "twelfth_db", 0.0f });
    EXPECT_NEAR (db (levelAt (run ("Octaver", "Sub", twelfth, in, 55.0), 165.0)), db (0.25), 1.5);

    NodeRunner idle ("Octaver", "Sub", subOnly, sr, 64, 2);
    idle.analysis = tubaAt (55.0);
    idle.analysis.isPlaying = false;
    const auto quiet = idle.runWet (in);
    EXPECT_LT (db (levelAt (quiet, 27.5)), -100.0);
}

// Sideband growl: at index 0 the wet is the (allpassed) horn; upper odd sidebands at f0 + n f0/2, no lower ones
TEST (Octaver, SidebandGrowlSplitsSidebands)
{
    const auto in = sine (110.0, 1.0);
    const Params none { { "index", 0.0f } };
    EXPECT_NEAR (db (levelAt (run ("Octaver", "Sideband growl", none, in, 110.0), 110.0)), db (0.25), 0.3);

    const Params growl { { "index", 3.0f } };  // upper, odd (defaults), C:M 2 -> fm 55 Hz
    const auto out = run ("Octaver", "Sideband growl", growl, in, 110.0);
    EXPECT_GT (db (levelAt (out, 165.0)), db (0.25) - 15.0);         // 110 + 55
    EXPECT_LT (db (levelAt (out, 55.0)), db (levelAt (out, 165.0)) - 30.0);  // 110 - 55: lower, cut
}

// Octave-up fuzz: full-wave puts the energy an octave up; half-wave keeps the fundamental
TEST (Octaver, FuzzFoldsUpAnOctave)
{
    const auto in = sine (55.0, 1.0);
    const auto full = run ("Octaver", "Octave-up fuzz", {}, in, 55.0);
    EXPECT_GT (db (levelAt (full, 110.0)) - db (levelAt (full, 55.0)), 20.0);
    const auto half = run ("Octaver", "Octave-up fuzz", { { "octave_pct", 0.0f } }, in, 55.0);
    EXPECT_GT (db (levelAt (half, 55.0)), db (levelAt (half, 110.0)));
}

// The PSOLA voices land on their intervals; Microshift detunes the sides apart
TEST (PitchShifter, PsolaVoicesLandOnTheirIntervals)
{
    const auto in = sine (110.0, 2.0);
    const Params fifth { { "interval", 7.0f }, { "mix", 100.0f }, { "drift_cents", 0.0f }, { "width", 0.0f } };
    EXPECT_NEAR (zeroCrossingHz (run ("Pitch Shifter", "Interval", fifth, in, 110.0)), 110.0 * std::exp2 (7.0 / 12.0), 0.5);
    const Params fourth { { "interval", 5.0f }, { "mix", 100.0f }, { "drift_cents", 0.0f }, { "width", 0.0f } };
    EXPECT_NEAR (zeroCrossingHz (run ("Pitch Shifter", "Interval", fourth, in, 110.0)), 110.0 * std::exp2 (5.0 / 12.0), 0.5);
    // Downward (two-period grains, not the source's): a harmonic tone gets the lower fundamental
    std::vector<float> horn (static_cast<std::size_t> (2.0 * sr));
    for (std::size_t i = 0; i < horn.size(); ++i)
        for (int k = 1; k <= 8; ++k)
            horn[i] += static_cast<float> (0.1 / k * std::sin (2.0 * pi * 110.0 * k * static_cast<double> (i) / sr));
    for (const double st : { -12.0, -5.0 })
    {
        const Params p { { "interval", static_cast<float> (st) }, { "mix", 100.0f }, { "drift_cents", 0.0f }, { "width", 0.0f } };
        const auto out = run ("Pitch Shifter", "Interval", p, horn, 110.0);
        const double f = 110.0 * std::exp2 (st / 12.0);
        EXPECT_GT (db (levelAt (out, f)), db (levelAt (out, 110.0)) - 12.0) << st << " st";
        EXPECT_LT (db (levelAt (horn, f)), -100.0);
    }
    std::vector<float> right;
    const Params wide { { "mix", 100.0f }, { "motion", 0.0f }, { "width", 100.0f }, { "pre_delay_ms", 0.0f } };
    const auto left = run ("Pitch Shifter", "Microshift", wide, sine (220.0, 2.0), 220.0, &right);
    EXPECT_NEAR (zeroCrossingHz (left), 220.0 * std::exp2 (12.0 / 1200.0), 0.3);
    EXPECT_NEAR (zeroCrossingHz (right), 220.0 * std::exp2 (-12.0 / 1200.0), 0.3);

    // Scale harmonizer, C major, just: a third above C is a major third (5/4), above D a minor one (6/5)
    const Params third { { "degree2", 0.0f }, { "mix", 100.0f } };
    const double c2 = 65.406, d2 = 73.416;
    EXPECT_NEAR (zeroCrossingHz (run ("Pitch Shifter", "Scale harmonizer", third, sine (c2, 2.0), c2)), c2 * 1.25, 0.3);
    EXPECT_NEAR (zeroCrossingHz (run ("Pitch Shifter", "Scale harmonizer", third, sine (d2, 2.0), d2)), d2 * 1.2, 0.3);
}

// The delay shifter moves the energy by its ratio
TEST (PitchShifter, ShifterMovesByItsRatio)
{
    const auto in = sine (220.0, 1.0);
    const auto up = run ("Pitch Shifter", "Two-tap", {}, in, 220.0);  // +12
    EXPECT_GT (db (levelAt (up, 440.0)), db (0.25) - 1.0);
    EXPECT_LT (db (levelAt (up, 220.0)), db (0.25) - 40.0);
    const auto down = run ("Pitch Shifter", "Two-tap", { { "semitones", -12.0f } }, in, 220.0);
    EXPECT_GT (db (levelAt (down, 110.0)), db (0.25) - 1.0);
    // Pitch-synchronous: no tap-rate sidebands; at 0 semitones the taps don't comb
    EXPECT_LT (db (levelAt (up, 465.0)), db (0.25) - 40.0);
    EXPECT_NEAR (db (levelAt (run ("Pitch Shifter", "Two-tap", { { "semitones", 0.0f } }, in, 220.0), 220.0)), db (0.25), 0.1);
}

// Frequency shifters move every partial by Hz; the mod inlet adds mod_depth Hz
TEST (FreqShifter, ShiftsByHz)
{
    const auto in = sine (300.0, 1.0);
    // Bode: 100 Hz on the knob tapers to 28 Hz (500 (0.25 n + 0.75 n^3), n = 0.2); no pitch scaling
    const Params up { { "shift_hz", 100.0f }, { "f0_track", 0.0f }, { "up_down", 100.0f }, { "mix", 100.0f } };
    const auto u = run ("Freq Shifter", "Bode SSB", up, in, 0.0);
    EXPECT_GT (db (levelAt (u, 328.0)) - db (levelAt (u, 272.0)), 25.0);
    EXPECT_GT (db (levelAt (u, 328.0)), db (0.25) - 1.0);
    auto downP = up;
    downP[2].second = -100.0f;
    const auto d = run ("Freq Shifter", "Bode SSB", downP, in, 0.0);
    EXPECT_GT (db (levelAt (d, 272.0)) - db (levelAt (d, 328.0)), 25.0);
    // Mod 1 x 400 Hz on top of 100: 500 Hz on the knob = a 500 Hz shift
    auto modded = up;
    modded.push_back ({ "mod_depth", 400.0f });
    const std::vector<float> one (in.size(), 1.0f);
    EXPECT_GT (db (levelAt (run ("Freq Shifter", "Bode SSB", modded, in, 0.0, nullptr, &one), 800.0)), db (0.25) - 1.0);

    // Space shift: f0 100 Hz, f0/2, up (the source moves up by twice the fraction): 300 -> 400 Hz; down: 250
    const Params space { { "interval", 2.0f }, { "feedback", 0.0f } };
    const auto s = run ("Freq Shifter", "Space shift", space, in, 100.0);
    EXPECT_GT (db (levelAt (s, 400.0)), db (0.25) - 1.0);
    auto spaceDown = space;
    spaceDown.push_back ({ "direction", 0.0f });
    EXPECT_GT (db (levelAt (run ("Freq Shifter", "Space shift", spaceDown, in, 100.0), 250.0)), db (0.25) - 1.0);
}
