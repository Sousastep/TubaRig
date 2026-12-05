// SPDX-License-Identifier: GPL-2.0-or-later
// 7l: Overdrive variants (Triode, Transformer, Tube Screamer, Console, Tape 2), the Overdrive
// `drive` mod inlet, and Distortion (Rectifier sag, RAT, High-gain amp, Push-pull, Heterodyne
// inverter).
#include "NodeRunner.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <tuple>
#include <vector>

using namespace tubarig;
using tubarig::test::NodeRunner;

namespace
{
constexpr double pi = 3.141592653589793;
constexpr double sr = 48000.0;
using Params = std::vector<std::pair<const char*, float>>;

std::vector<float> sine (double freq, double seconds, double amp)
{
    std::vector<float> v (static_cast<std::size_t> (seconds * sr));
    for (std::size_t i = 0; i < v.size(); ++i)
        v[i] = static_cast<float> (amp * std::sin (2.0 * pi * freq * static_cast<double> (i) / sr));
    return v;
}

/** Amplitude of the component at `freq` over [from, to) (Goertzel, Hann-windowed). */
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

double levelAt (const std::vector<float>& v, double freq) { return levelAt (v, freq, v.size() / 2, v.size()); }

double db (double x) { return 20.0 * std::log10 (x + 1.0e-12); }

double rmsDb (const std::vector<float>& v, std::size_t from, std::size_t to)
{
    double s = 0.0;
    for (std::size_t i = from; i < to; ++i)
        s += static_cast<double> (v[i]) * static_cast<double> (v[i]);
    return 10.0 * std::log10 (s / static_cast<double> (to - from) + 1.0e-30);
}

/** Harmonics 2..6 against the fundamental, dB. */
double thdDb (const std::vector<float>& v, double f)
{
    double h = 0.0;
    for (int k = 2; k <= 6; ++k)
        h += std::pow (levelAt (v, f * k), 2.0);
    return db (std::sqrt (h)) - db (levelAt (v, f));
}

std::size_t at (double seconds) { return static_cast<std::size_t> (seconds * sr); }

int channelsOf (const char* type) { return std::string (type) == "Overdrive" ? 1 : 2; }

AnalysisContext tubaAt (double hz)
{
    AnalysisContext a;
    a.pitchHz = static_cast<float> (hz);
    a.isPlaying = true;
    a.confidence = 1.0f;
    a.envelope = 0.1f;
    return a;
}
} // namespace

// Every Overdrive and Distortion: the `drive` mod inlet at 1 x mod_db +24 dB distorts more
// than at 0; a patched inlet at 0 is exactly the unpatched block
TEST (Drive, ModInletAddsDrive)
{
    const std::vector<std::pair<const char*, const char*>> blocks {
        { "Overdrive", "Simper" }, { "Overdrive", "Tape" }, { "Overdrive", "Triode" },
        { "Overdrive", "Transformer" }, { "Overdrive", "Tube Screamer" }, { "Overdrive", "Console" },
        { "Overdrive", "Tape 2" }, { "Distortion", "Rectifier sag" }, { "Distortion", "RAT" },
        { "Distortion", "High-gain amp" }, { "Distortion", "Push-pull" }, { "Distortion", "Heterodyne inverter" },
    };
    for (const auto& [type, variant] : blocks)
    {
        SCOPED_TRACE (std::string (type) + " " + variant);
        // Low drive so there is room for more; the Console at a fast attack shapes the wave
        Params p { { "mod_db", 24.0f }, { "drive_db", 0.0f } };
        if (std::string (variant) == "Console")
            p.push_back ({ "comp", 10.0f });
        const auto in = sine (110.0, 1.0, 0.03);
        NodeRunner bare (type, variant, p, sr, 64, channelsOf (type));
        bare.analysis = tubaAt (110.0);
        const auto ref = bare.run (in);
        NodeRunner zero (type, variant, p, sr, 64, channelsOf (type));
        zero.analysis = tubaAt (110.0);
        zero.mod.assign (in.size(), 0.0f);
        const auto z = zero.run (in);
        EXPECT_TRUE (std::equal (ref.begin(), ref.end(), z.begin()));
        NodeRunner one (type, variant, p, sr, 64, channelsOf (type));
        one.analysis = tubaAt (110.0);
        one.mod.assign (in.size(), 1.0f);
        EXPECT_GT (thdDb (one.run (in), 110.0), thdDb (z, 110.0) + 3.0);
    }
}

// Triode: a hard note drives the grid positive and charges the coupling cap, so the next
// quiet notes are choked, recovering over Blocking; at 5 ms there is no choke
TEST (Overdrive, TriodeBlocksAfterAHardNote)
{
    auto in = sine (110.0, 1.6, 0.6);
    for (std::size_t i = at (0.3); i < in.size(); ++i)
        in[i] *= 0.05f;
    const auto dip = [&] (float blockingMs)
    {
        NodeRunner r ("Overdrive", "Triode", { { "blocking_ms", blockingMs }, { "stages", 2.0f }, { "drive_db", 12.0f } }, sr, 64);
        const auto y = r.run (in);
        return rmsDb (y, at (1.3), at (1.6)) - rmsDb (y, at (0.32), at (0.4));
    };
    EXPECT_GT (dip (100.0f), 6.0);
    EXPECT_LT (dip (5.0f), 2.0);
}

// Transformer: the flux is the integral of the voltage, so a low note saturates first
TEST (Overdrive, TransformerLowNotesSaturateFirst)
{
    const auto thdOf = [] (double f)
    {
        NodeRunner r ("Overdrive", "Transformer", {}, sr, 64);
        return thdDb (r.run (sine (f, 1.0, 0.08)), f);
    };
    EXPECT_GT (thdOf (55.0), thdOf (110.0) + 3.0);
    // Below saturation the wet is unity (well above the primary's high-pass)
    NodeRunner r ("Overdrive", "Transformer", {}, sr, 64);
    EXPECT_NEAR (db (levelAt (r.run (sine (1000.0, 0.5, 0.001)), 1000.0)), db (0.001), 0.5);
}

// Tube Screamer: only the high-passed gain branch is clipped, so lows stay cleaner than
// highs; at 0 dB of drive (Tone open) it is the input
TEST (Overdrive, TubeScreamerClipsTheGainBranch)
{
    const auto thdOf = [] (double f)
    {
        NodeRunner r ("Overdrive", "Tube Screamer", { { "drive_db", 40.0f }, { "tone_hz", 20000.0f } }, sr, 64);
        return thdDb (r.run (sine (f, 1.0, 0.02)), f);
    };
    EXPECT_GT (thdOf (1000.0), thdOf (50.0) + 10.0);
    NodeRunner clean ("Overdrive", "Tube Screamer", { { "drive_db", 0.0f }, { "tone_hz", 20000.0f } }, sr, 64);
    EXPECT_NEAR (db (levelAt (clean.run (sine (200.0, 0.5, 0.3)), 200.0)), db (0.3), 0.1);
}

// Console: the level follower rides the gain curve: quiet passes, loud is pulled down
TEST (Overdrive, ConsoleCompressesLoudSignals)
{
    const Params p { { "comp", 10.0f }, { "attack_ms", 10.0f }, { "release_ms", 1000.0f } };
    const auto gainAt = [&] (double amp)
    {
        NodeRunner r ("Overdrive", "Console", p, sr, 64);
        return db (levelAt (r.run (sine (110.0, 1.0, amp)), 110.0)) - db (amp);
    };
    EXPECT_NEAR (gainAt (0.03), 0.0, 0.5);
    EXPECT_LT (gainAt (1.0), -2.0);
}

// Tape 2: the machine's rolloff high-pass takes out the sub-lows
TEST (Overdrive, Tape2RollsOffTheLows)
{
    const auto gainAt = [] (double f)
    {
        NodeRunner r ("Overdrive", "Tape 2", {}, sr, 64);
        return db (levelAt (r.run (sine (f, 2.0, 0.01)), f)) - db (0.01);
    };
    EXPECT_LT (gainAt (12.0), gainAt (300.0) - 6.0);
    EXPECT_NEAR (gainAt (300.0), 0.0, 1.0);
}

// Rectifier sag: a sustained loud note drains the rail, so it gets quieter after the attack;
// with no sag it holds
TEST (Distortion, RectifierSags)
{
    const auto drop = [] (float sag)
    {
        NodeRunner r ("Distortion", "Rectifier sag", { { "sag", sag } }, sr, 64, 2);
        const auto y = r.run (sine (110.0, 1.5, 0.3));
        return rmsDb (y, at (0.05), at (0.1)) - rmsDb (y, at (1.0), at (1.5));
    };
    EXPECT_GT (drop (100.0f), 1.5);
    EXPECT_LT (std::abs (drop (0.0f)), 0.3);
}

// RAT: the diodes set the level (0.6 V = -6 dBFS), so it hardly moves with the drive
TEST (Distortion, RatLevelHoldsAcrossDrive)
{
    const auto run = [] (float d)
    {
        NodeRunner r ("Distortion", "RAT", { { "drive_db", d } }, sr, 64, 2);
        return r.run (sine (220.0, 1.0, 0.1));
    };
    const auto a = run (30.0f), b = run (60.0f);
    EXPECT_NEAR (rmsDb (a, at (0.5), at (1.0)), rmsDb (b, at (0.5), at (1.0)), 2.0);
    for (const auto& y : { a, b })
        EXPECT_LT (*std::max_element (y.begin(), y.end()), 0.55f);
}

// High-gain amp: biased stages make even harmonics (about -40 dB here); the treble control moves the top
TEST (Distortion, HighGainIsAsymmetricAndToned)
{
    NodeRunner r ("Distortion", "High-gain amp", {}, sr, 64, 2);
    const auto y = r.run (sine (110.0, 1.0, 0.05));
    EXPECT_GT (db (levelAt (y, 220.0)), db (levelAt (y, 110.0)) - 50.0);  // a symmetric clip: < -100
    const auto top = [] (float treble)
    {
        NodeRunner t ("Distortion", "High-gain amp", { { "treble_db", treble } }, sr, 64, 2);
        return db (levelAt (t.run (sine (5000.0, 0.5, 0.0002)), 5000.0));
    };
    EXPECT_GT (top (12.0f), top (-12.0f) + 15.0);
}

// Push-pull: below class B the hand-over leaves a dead band (small signals gated); matched
// tubes give no even harmonics, mismatched ones do
TEST (Distortion, PushPullCrossoverAndMismatch)
{
    const auto levelWith = [] (float bias)
    {
        NodeRunner r ("Distortion", "Push-pull", { { "bias", bias }, { "neg_fb", 0.0f } }, sr, 64, 2);
        return db (levelAt (r.run (sine (220.0, 0.5, 0.005)), 220.0));
    };
    EXPECT_GT (levelWith (50.0f), levelWith (0.0f) + 20.0);
    const auto h2 = [] (float mismatch)
    {
        NodeRunner r ("Distortion", "Push-pull", { { "mismatch", mismatch }, { "bias", 50.0f } }, sr, 64, 2);
        const auto y = r.run (sine (220.0, 1.0, 0.1));
        return db (levelAt (y, 440.0)) - db (levelAt (y, 220.0));
    };
    EXPECT_LT (h2 (0.0f), -60.0);
    EXPECT_GT (h2 (40.0f), -40.0);
}

// Heterodyne inverter: each harmonic is re-modulated at a new frequency: Shift +12 moves
// the fundamental an octave up, Invert 100 % moves it to the 4th harmonic
TEST (Distortion, HeterodyneMovesTheModes)
{
    const auto run = [] (const Params& p)
    {
        NodeRunner r ("Distortion", "Heterodyne inverter", p, sr, 64, 2);
        r.analysis = tubaAt (110.0);
        return r.run (sine (110.0, 1.0, 0.1));
    };
    const auto up = run ({ { "drive_db", 0.0f }, { "mix", 100.0f }, { "shift_st", 12.0f } });
    EXPECT_GT (db (levelAt (up, 220.0)), db (levelAt (up, 110.0)) + 20.0);
    const auto inv = run ({ { "drive_db", 0.0f }, { "mix", 100.0f }, { "invert", 100.0f } });
    EXPECT_GT (db (levelAt (inv, 440.0)), db (levelAt (inv, 110.0)) + 20.0);
}

// 7l2 ------------------------------------------------------------------------------------

// Every Wavefolder and the Bitcrusher: the mod inlet at 1 (default depth) brightens/crushes
// more than at 0; patched at 0 is exactly unpatched
TEST (Drive, FoldAndCrushInlets)
{
    const std::vector<std::tuple<const char*, const char*, double>> blocks {
        { "Wavefolder", "Buchla 259", 220.0 }, { "Wavefolder", "Chebyshev", 220.0 },
        { "Wavefolder", "Liquid", 440.0 }, { "Bitcrusher", "Pitch-hold crush", 220.0 },
    };
    for (const auto& [type, variant, f] : blocks)
    {
        SCOPED_TRACE (variant);
        const Params p { { "mix", 100.0f } };
        const auto in = sine (f, 1.0, 0.05);
        NodeRunner bare (type, variant, p, sr, 64, 2);
        const auto ref = bare.run (in);
        NodeRunner zero (type, variant, p, sr, 64, 2);
        zero.mod.assign (in.size(), 0.0f);
        const auto z = zero.run (in);
        EXPECT_TRUE (std::equal (ref.begin(), ref.end(), z.begin()));
        NodeRunner one (type, variant, p, sr, 64, 2);
        one.mod.assign (in.size(), 1.0f);
        EXPECT_GT (thdDb (one.run (in), f), thdDb (z, f) + 3.0);
    }
}

// Buchla 259: the cells are odd-symmetric, so no even harmonics until Symmetry offsets them
TEST (Wavefolder, BuchlaSymmetry)
{
    const auto h2 = [] (float symmetry)
    {
        NodeRunner r ("Wavefolder", "Buchla 259", { { "symmetry_v", symmetry }, { "wobble", 0.0f }, { "env_amount", 0.0f } }, sr, 64, 2);
        const auto y = r.run (sine (220.0, 1.0, 0.5));
        return db (levelAt (y, 440.0)) - db (levelAt (y, 220.0));
    };
    EXPECT_LT (h2 (0.0f), -60.0);
    EXPECT_GT (h2 (1.0f), -30.0);
}

// Chebyshev: the Lockhart folder is odd, so Asymmetry is what makes its even harmonics (the
// Chebyshev side has T2 and T4 of its own)
TEST (Wavefolder, ChebyshevAsymmetry)
{
    const auto h2 = [] (float asym)
    {
        NodeRunner r ("Wavefolder", "Chebyshev", { { "asymmetry", asym }, { "sub_keep", 0.0f }, { "fold_cheby", 0.0f } }, sr, 64, 2);
        const auto y = r.run (sine (220.0, 1.0, 0.1));
        return db (levelAt (y, 440.0)) - db (levelAt (y, 220.0));
    };
    EXPECT_LT (h2 (0.0f), -60.0);
    EXPECT_GT (h2 (30.0f), -30.0);
}

// Liquid: the band under the crossover passes untouched, the band above folds, so a low
// note keeps far more of itself than a high one
TEST (Wavefolder, LiquidKeepsTheLows)
{
    const auto thdOf = [] (double f)
    {
        NodeRunner r ("Wavefolder", "Liquid", { { "drive_db", 30.0f }, { "bar_swell", 0.0f } }, sr, 64, 2);
        return thdDb (r.run (sine (f, 1.0, 0.1)), f);
    };
    EXPECT_GT (thdOf (880.0), -20.0);
    EXPECT_LT (thdOf (30.0), thdOf (880.0) - 10.0);
}

// Pitch-hold crush: locked to 16 x the pitch, every alias is a harmonic of the note; a free
// clock puts them between; silence stays exactly silent
TEST (Bitcrusher, PitchLockPutsAliasesOnHarmonics)
{
    const auto in = sine (110.0, 1.0, 0.25);
    NodeRunner locked ("Bitcrusher", "Pitch-hold crush", { { "bits", 16.0f } }, sr, 64, 2);
    locked.analysis = tubaAt (110.0);
    const auto a = locked.run (in);
    EXPECT_GT (db (levelAt (a, 1650.0)), db (levelAt (a, 110.0)) - 40.0);  // 1760 - 110, harmonic 15
    EXPECT_LT (db (levelAt (a, 1590.0)), db (levelAt (a, 110.0)) - 60.0);
    NodeRunner free ("Bitcrusher", "Pitch-hold crush", { { "bits", 16.0f }, { "pitch_lock", 0.0f }, { "hold_hz", 1700.0f } }, sr, 64, 2);
    const auto b = free.run (in);
    EXPECT_GT (db (levelAt (b, 1590.0)), db (levelAt (b, 110.0)) - 40.0);  // 1700 - 110
    NodeRunner quiet ("Bitcrusher", "Pitch-hold crush", { { "bits", 2.0f } }, sr, 64, 2);
    const auto s = quiet.run (std::vector<float> (4800, 0.0f));
    EXPECT_TRUE (std::all_of (s.begin(), s.end(), [] (float v) { return v == 0.0f; }));
}

// Cab: loud low notes push the cone into its nonlinear range (compressed), highs stay
// linear; a sealed box's air spring raises the resonance and its Q
TEST (Cab, ExcursionCompressesLowsOnly)
{
    const auto gainAt = [] (double f, double amp, float closed)
    {
        NodeRunner r ("Cab", "Speaker excursion", { { "closed", closed } }, sr, 64, 2);
        return db (levelAt (r.run (sine (f, 1.0, amp)), f)) - db (amp);
    };
    EXPECT_LT (gainAt (80.0, 0.3, 70.0f), gainAt (80.0, 0.001, 70.0f) - 3.0);
    EXPECT_NEAR (gainAt (1000.0, 0.3, 70.0f), gainAt (1000.0, 0.001, 70.0f), 1.0);
    EXPECT_GT (gainAt (140.0, 0.001, 100.0f), gainAt (140.0, 0.001, 0.0f) + 6.0);
}
