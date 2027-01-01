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

namespace
{
/** A note whose fundamental starts at `phase`, with harmonics 2-5 at 1/h of it. */
std::vector<float> horn (double hz, double phase, double seconds, double rate = sr)
{
    std::vector<float> v (static_cast<std::size_t> (seconds * rate));
    for (std::size_t i = 0; i < v.size(); ++i)
    {
        const double t = 2.0 * pi * hz * static_cast<double> (i) / rate;
        double x = std::sin (t + phase);
        for (int h = 2; h <= 5; ++h)
            x += std::sin (h * t + 1.3 * h) / h;
        v[i] = static_cast<float> (0.15 * x);
    }
    return v;
}

/** Phase in degrees of the partial at hz, as a sine's, between two times (Hann window). */
double phaseAt (const std::vector<float>& v, double hz, double from, double to, double rate = sr)
{
    const auto a = static_cast<std::size_t> (from * rate), n = static_cast<std::size_t> (to * rate) - a;
    double re = 0.0, im = 0.0;
    for (std::size_t i = 0; i < n; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * pi * static_cast<double> (i) / static_cast<double> (n));
        const double ph = 2.0 * pi * hz * static_cast<double> (i) / rate;
        re += w * static_cast<double> (v.at (a + i)) * std::cos (ph);
        im += w * static_cast<double> (v.at (a + i)) * std::sin (ph);
    }
    return std::atan2 (re, im) * 180.0 / pi;
}

double wrapDegrees (double d) { return d - 360.0 * std::floor (d / 360.0 + 0.5); }

const Params allThree { { "tone_hz", 4000.0f }, { "sub2_db", 0.0f }, { "twelfth_db", 0.0f } };

/** How far each voice is from the dry's fundamental, in degrees of whichever is the faster: -1 octave
    (it fits two ways, so compared doubled), -2 octaves (four ways), the 12th. */
void expectLocked (const std::vector<float>& dry, const std::vector<float>& wet, double hz, double from, double to, double rate, double within)
{
    const double f0 = phaseAt (dry, hz, from, to, rate);
    EXPECT_NEAR (wrapDegrees (2.0 * phaseAt (wet, 0.5 * hz, from, to, rate) - f0), 0.0, within) << "-1 octave";
    EXPECT_NEAR (wrapDegrees (4.0 * phaseAt (wet, 0.25 * hz, from, to, rate) - f0), 0.0, within) << "-2 octaves";
    EXPECT_NEAR (wrapDegrees (phaseAt (wet, 3.0 * hz, from, to, rate) - 3.0 * f0), 0.0, within) << "12th";
}
} // namespace

// Sub: wherever the note's phase starts, every voice crosses zero with the dry's fundamental
TEST (Octaver, SubLocksToTheNotesPhase)
{
    for (const double hz : { 43.65, 58.27, 116.5 })
        for (int k = 0; k < 8; ++k)
        {
            SCOPED_TRACE (testing::Message() << hz << " Hz, phase " << k * 45);
            NodeRunner r ("Octaver", "Sub", allThree, sr, 64, 2);
            r.analysis = tubaAt (hz);
            const auto wet = r.runWet (horn (hz, k * pi / 4.0, 1.0));
            expectLocked (r.dry, wet, hz, 0.5, 1.0, sr, 8.0);
        }
}

TEST (Octaver, SubLocksAtEveryRateAndBlockSize)
{
    for (const double rate : { 44100.0, 48000.0, 96000.0 })
        for (const int block : { 1, 64, 333, 2048 })
        {
            SCOPED_TRACE (testing::Message() << rate << " Hz, block " << block);
            const auto in = horn (58.27, 2.0, 1.0, rate);
            NodeRunner r ("Octaver", "Sub", allThree, rate, block, 2);
            r.analysis = tubaAt (58.27);
            const auto wet = r.runWet (in);
            expectLocked (r.dry, wet, 58.27, 0.5, 1.0, rate, 8.0);
            r.analysis.isPlaying = false;
            const auto quiet = r.runWet (in);
            for (std::size_t i = quiet.size() / 2; i < quiet.size(); ++i)
                ASSERT_LT (std::abs (quiet[i]), 1.0e-6f) << i;
        }
}

// A slur to a new note, at any Glide and wherever the new note's phase is: no click, no dip, no
// swoop past either note, and locked again after
TEST (Octaver, SubSlursSmoothlyAndLocksAgain)
{
    for (const float glide : { 0.0f, 15.0f, 200.0f })
        for (const auto& [from, to] : { std::pair { 58.27, 87.31 }, std::pair { 87.31, 58.27 } })
            for (int k = 0; k < 8; ++k)
            {
                SCOPED_TRACE (testing::Message() << "glide " << glide << ", " << from << " to " << to << " Hz, phase " << k * 45);
                NodeRunner r ("Octaver", "Sub", { { "tone_hz", 4000.0f }, { "glide_ms", glide } }, sr, 64, 2);
                r.analysis = tubaAt (from);
                auto wet = r.runWet (horn (from, 0.0, 1.0));
                r.analysis = tubaAt (to);
                const auto after = r.runWet (horn (to, k * pi / 4.0, 2.0));
                const auto dry = r.dry;
                wet.insert (wet.end(), after.begin(), after.end());

                double peak = 0.0, sharpest = 0.0, lastUp = 0.0, lowest = 1.0e9, highest = 0.0;
                for (std::size_t i = 24000; i < wet.size(); ++i)
                {
                    ASSERT_TRUE (std::isfinite (wet[i])) << i;
                    const double x0 = static_cast<double> (wet[i - 2]), x1 = static_cast<double> (wet[i - 1]), x2 = static_cast<double> (wet[i]);
                    peak = std::max (peak, std::abs (x2));
                    sharpest = std::max (sharpest, std::abs (x2 - 2.0 * x1 + x0));
                    if (x1 < 0.0 && x2 >= 0.0)
                    {
                        const double t = static_cast<double> (i) - x2 / (x2 - x1);
                        if (lastUp > 0.0)
                        {
                            lowest = std::min (lowest, sr / (t - lastUp));
                            highest = std::max (highest, sr / (t - lastUp));
                        }
                        lastUp = t;
                    }
                }
                const double top = 0.5 * std::max (from, to);
                // The level follower's own corners and a Glide of 0 reach 5.5e-5; a jump in phase, 1e-3
                EXPECT_LT (sharpest, 1.0e-4);
                EXPECT_LT (peak, 0.5);
                EXPECT_GT (lowest, 0.5 * std::min (from, to) * 0.93);
                EXPECT_LT (highest, top * 1.07);
                const double f0 = phaseAt (dry, to, 1.5, 2.0);
                EXPECT_NEAR (wrapDegrees (2.0 * phaseAt (after, 0.5 * to, 1.5, 2.0) - f0), 0.0, 8.0);
                if (glide < 100.0f)  // and soon, at an everyday Glide
                    EXPECT_NEAR (wrapDegrees (2.0 * phaseAt (after, 0.5 * to, 0.25, 0.5) - phaseAt (dry, to, 0.25, 0.5)), 0.0, 12.0);
            }
}

// The pitch lost in mid-note (playing on): the synth holds its note, without a jump
TEST (Octaver, SubHoldsItsNoteWithoutAPitch)
{
    NodeRunner r ("Octaver", "Sub", { { "tone_hz", 4000.0f } }, sr, 64, 2);
    const auto in = sine (55.0, 1.0);  // whole cycles: it carries on across runs
    r.analysis = tubaAt (55.0);
    auto wet = r.runWet (in);
    r.analysis.pitchHz = 0.0f;
    r.analysis.confidence = 0.0f;
    const auto held = r.runWet (in);
    r.analysis = tubaAt (55.0);
    const auto back = r.runWet (in);
    EXPECT_NEAR (zeroCrossingHz (held), 27.5, 0.05);
    wet.insert (wet.end(), held.begin(), held.end());
    wet.insert (wet.end(), back.begin(), back.end());
    double sharpest = 0.0;
    for (std::size_t i = 24000; i < wet.size(); ++i)
        sharpest = std::max (sharpest, std::abs (static_cast<double> (wet[i] - 2.0f * wet[i - 1] + wet[i - 2])));
    EXPECT_LT (sharpest, 2.0 * 0.25 * std::pow (2.0 * pi * 27.5 / sr, 2.0) + 1.0e-5);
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
