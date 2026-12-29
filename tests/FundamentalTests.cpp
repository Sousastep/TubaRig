// SPDX-License-Identifier: GPL-2.0-or-later
// Fundamental: a phase-locked sine that brings the note's fundamental up to a level.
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
using Params = std::vector<std::pair<const char*, float>>;

double db (double x) { return 20.0 * std::log10 (x + 1.0e-12); }
double amp (double dB) { return std::pow (10.0, 0.05 * dB); }

/** A tuba-like low note: a weak fundamental (`f0Db`, at `phase`) under louder harmonics 2-5. */
std::vector<float> note (double hz, double f0Db, double phase, double seconds, double rate = 48000.0, double harmonicsDb = -18.0)
{
    std::vector<float> v (static_cast<std::size_t> (seconds * rate));
    for (std::size_t i = 0; i < v.size(); ++i)
    {
        const double t = 2.0 * pi * hz * static_cast<double> (i) / rate;
        double x = amp (f0Db) * std::sin (t + phase);
        for (int h = 2; h <= 5; ++h)
            x += amp (harmonicsDb - 2.0 * h) * std::sin (h * t + 1.3 * h);
        v[i] = static_cast<float> (x);
    }
    return v;
}

/** Peak amplitude (dB) of the partial at hz between two times (Hann window). */
double partialDb (const std::vector<float>& v, double hz, double from, double to, double rate = 48000.0)
{
    const auto a = static_cast<std::size_t> (from * rate), n = static_cast<std::size_t> (to * rate) - a;
    double re = 0.0, im = 0.0, sum = 0.0;
    for (std::size_t i = 0; i < n; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * pi * static_cast<double> (i) / static_cast<double> (n));
        const double ph = 2.0 * pi * hz * static_cast<double> (i) / rate;
        re += w * static_cast<double> (v.at (a + i)) * std::cos (ph);
        im += w * static_cast<double> (v.at (a + i)) * std::sin (ph);
        sum += w;
    }
    return db (2.0 * std::sqrt (re * re + im * im) / sum);
}

AnalysisContext playing (double hz, double envelopeDb = -12.0)
{
    AnalysisContext a;
    a.pitchHz = static_cast<float> (hz);
    a.confidence = 1.0f;
    a.isPlaying = true;
    a.envelope = static_cast<float> (amp (envelopeDb));
    return a;
}

std::vector<float> run (const Params& p, const std::vector<float>& in, const AnalysisContext& a, double rate = 48000.0, int block = 64)
{
    NodeRunner r ("Fundamental", "", p, rate, block);
    r.analysis = a;
    return r.run (in);
}
} // namespace

// Whatever the phase of the fundamental that is there, the two add up to Target
TEST (Fundamental, ReachesTargetAtAnyPhase)
{
    for (const double hz : { 43.65, 58.27, 116.5 })
        for (const double f0Db : { -38.0, -26.0 })
            for (int k = 0; k < 8; ++k)
            {
                const auto out = run ({ { "target_db", -20.0f } }, note (hz, f0Db, k * pi / 4.0, 1.0), playing (hz));
                EXPECT_NEAR (partialDb (out, hz, 0.4, 1.0), -20.0, 0.7) << hz << " Hz at " << f0Db << " dB, phase " << k * 45;
            }
}

TEST (Fundamental, SameAtEveryRateAndBlockSize)
{
    for (const double rate : { 44100.0, 48000.0, 96000.0 })
        for (const int block : { 1, 64, 333, 2048 })
            EXPECT_NEAR (partialDb (run ({}, note (58.27, -34.0, 1.0, 1.0, rate), playing (58.27), rate, block), 58.27, 0.4, 1.0, rate), -20.0, 0.7)
                << rate << " Hz, block " << block;
}

// The tracker can be a little off, and the note can start mid-stream: it still locks
TEST (Fundamental, HoldsWhenTheTrackerIsAFewCentsOff)
{
    for (const double cents : { -20.0, 20.0 })
    {
        const auto out = run ({}, note (58.27, -30.0, 2.0, 1.5), playing (58.27 * std::pow (2.0, cents / 1200.0)));
        for (double t = 0.4; t < 1.2; t += 0.2)
            EXPECT_NEAR (partialDb (out, 58.27, t, t + 0.25), -20.0, 1.2) << cents << " cents, " << t << " s";
    }
}

TEST (Fundamental, LeavesALoudOneAndTheHarmonicsAlone)
{
    const auto in = note (58.27, -14.0, 0.5, 1.0);
    const auto out = run ({}, in, playing (58.27));
    for (std::size_t i = 24000; i < in.size(); ++i)
        ASSERT_NEAR (out[i], in[i], 1.0e-4f) << i;

    const auto weak = note (58.27, -40.0, 0.5, 1.0);
    const auto filled = run ({}, weak, playing (58.27));
    for (int h = 2; h <= 5; ++h)
        EXPECT_NEAR (partialDb (filled, h * 58.27, 0.4, 1.0), partialDb (weak, h * 58.27, 0.4, 1.0), 0.3) << "harmonic " << h;
}

TEST (Fundamental, NoPitchPassesBitForBit)
{
    const auto in = note (58.27, -30.0, 0.0, 0.3);
    EXPECT_EQ (run ({}, in, AnalysisContext {}), in);
}

// A muted bassline (its Gain off while the player solos) must stay silent
TEST (Fundamental, SilentInputStaysSilentWhileThePlayerPlays)
{
    NodeRunner r ("Fundamental", "", { { "target_db", 0.0f }, { "max_boost_db", 40.0f } }, 48000.0, 64);
    r.analysis = playing (58.27);
    r.run (note (58.27, -20.0, 0.0, 0.5));
    const auto out = r.run (std::vector<float> (48000));
    double late = 0.0;
    for (std::size_t i = 14400; i < out.size(); ++i)  // from 300 ms after the mute
        late = std::max (late, std::abs (static_cast<double> (out[i])));
    EXPECT_LT (db (late), -80.0);
}

TEST (Fundamental, MaxBoostCaps)
{
    const auto in = note (58.27, -44.0, 0.0, 1.0);
    const double raised = partialDb (run ({ { "max_boost_db", 12.0f } }, in, playing (58.27)), 58.27, 0.4, 1.0);
    EXPECT_LT (raised, -32.0 + 0.2);  // never more; a little less, as the harmonics ripple the measured level
    EXPECT_GT (raised, -32.0 - 2.0);
    EXPECT_NEAR (partialDb (run ({ { "max_boost_db", 0.0f } }, in, playing (58.27)), 58.27, 0.4, 1.0), -44.0, 0.1);
}

TEST (Fundamental, FollowLowersSoftNotesOnly)
{
    const auto in = note (58.27, -38.0, 0.0, 1.0);
    const auto level = [&] (float follow, double playingDb)
    {
        return partialDb (run ({ { "follow", follow } }, in, playing (58.27, playingDb)), 58.27, 0.4, 1.0);
    };
    EXPECT_NEAR (level (0.0f, -28.0), -20.0, 0.7);
    EXPECT_NEAR (level (100.0f, -28.0), -30.0, 0.7);
    EXPECT_NEAR (level (50.0f, -28.0), -25.0, 0.7);
    EXPECT_NEAR (level (100.0f, -6.0), -20.0, 0.7);
}

// Quiet playing isn't buried under a full-level sine: it is never louder than the input's own peaks
TEST (Fundamental, NeverLouderThanTheInput)
{
    const auto in = note (58.27, -40.0, 0.0, 1.0, 48000.0, -36.0);
    double peak = 0.0;
    for (const float v : in)
        peak = std::max (peak, std::abs (static_cast<double> (v)));
    const auto out = run ({ { "target_db", -10.0f }, { "max_boost_db", 40.0f } }, in, playing (58.27));
    EXPECT_LT (partialDb (out, 58.27, 0.4, 1.0), db (peak + amp (-40.0)) + 0.1);
}

TEST (Fundamental, LowestNoteFadesItOut)
{
    const Params p { { "lowest_hz", 40.0f } };
    const auto level = [&] (double hz) { return partialDb (run (p, note (hz, -38.0, 0.0, 1.0), playing (hz)), hz, 0.4, 1.0); };
    EXPECT_NEAR (level (43.65), -20.0, 0.7);
    EXPECT_NEAR (level (32.7), -38.0, 0.3);   // 3.5 semitones under
    EXPECT_LT (level (36.7), -22.0);          // part way
}

// A fundamental that comes and goes, as under a filter wobble: Fast fills the dips, Slow leaves them
TEST (Fundamental, SpeedFillsOrLeavesTheDips)
{
    auto in = note (58.27, -120.0, 0.0, 4.0);  // the harmonics stay, only the fundamental dips
    for (std::size_t i = 0; i < in.size(); ++i)
    {
        const double t = 2.0 * pi * static_cast<double> (i) / 48000.0;
        in[i] += static_cast<float> (amp (-29.0 + 9.0 * std::cos (t)) * std::sin (58.27 * t));  // -20 to -38 dB, 1 Hz
    }
    const auto swing = [&] (float speed)
    {
        const auto out = run ({ { "speed_ms", speed } }, in, playing (58.27));
        return partialDb (out, 58.27, 2.9, 3.1) - partialDb (out, 58.27, 2.4, 2.6);
    };
    EXPECT_LT (swing (10.0f), 2.0);
    EXPECT_GT (swing (2000.0f), 4.0);
}

// A new note: no click (the sine glides and re-locks), and it is at Target soon after
TEST (Fundamental, NoteChangesAreSmoothAndLockQuickly)
{
    NodeRunner r ("Fundamental", "", {}, 48000.0, 64);
    r.analysis = playing (58.27);
    r.run (note (58.27, -34.0, 0.0, 1.0, 48000.0, -60.0));
    r.analysis = playing (87.31);
    const auto in = note (87.31, -34.0, 0.0, 1.0, 48000.0, -18.0);
    const auto out = r.run (in);
    double sharpest = 0.0;
    std::size_t where = 0;
    for (std::size_t i = 2; i < out.size(); ++i)
        if (const double now = std::abs (static_cast<double> ((out[i] - in[i]) - 2.0f * (out[i - 1] - in[i - 1]) + (out[i - 2] - in[i - 2])));
            now > sharpest)
        {
            sharpest = now;
            where = i;
        }
    EXPECT_LT (sharpest, 4.0 * amp (-20.0) * std::pow (2.0 * pi * 87.31 / 48000.0, 2.0) + 1.0e-5) << "sample " << where;
    EXPECT_NEAR (partialDb (out, 87.31, 0.2, 0.4), -20.0, 1.0);
}

// From silence: a weak fundamental is filled soon after the note starts, and one that is nearly
// loud enough isn't pushed over Target while the block is still measuring it
TEST (Fundamental, NoteStarts)
{
    for (const double f0Db : { -21.0, -26.0, -36.0 })
    {
        std::vector<float> in (24000);
        const auto tone = note (58.27, f0Db, 1.0, 1.0);
        in.insert (in.end(), tone.begin(), tone.end());
        const auto out = run ({}, in, playing (58.27));
        const double window = 3.0 / 58.27;  // three periods: the harmonics fall in the window's nulls
        for (double t = 0.0; t < 0.4; t += 0.01)
        {
            const double level = partialDb (out, 58.27, 0.5 + t, 0.5 + t + window);
            EXPECT_LT (level, -20.0 + 1.5) << f0Db << " dB, " << t << " s";
            if (t > 0.12)
                EXPECT_GT (level, -20.0 - 3.0) << f0Db << " dB, " << t << " s";
        }
    }
}

TEST (Fundamental, SilentWhenNotPlaying)
{
    auto a = playing (58.27);
    a.isPlaying = false;
    const auto in = note (58.27, -34.0, 0.0, 0.5);
    EXPECT_EQ (run ({}, in, a), in);
}
