// SPDX-License-Identifier: GPL-2.0-or-later
// 7e: Limiter (Clean, Brickwall, Modern, Clipper), Noise Gate, Transient Shaper.
#include "NodeRunner.h"
#include "engine/blocks/Dynamics/LimiterBlocks.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace tubarig;
using tubarig::test::NodeRunner;

namespace
{
constexpr double pi = 3.141592653589793;
constexpr double sr = 48000.0;
using Params = std::vector<std::pair<const char*, float>>;

double db (double x) { return 20.0 * std::log10 (x + 1.0e-12); }
double fromDb (double d) { return std::pow (10.0, d / 20.0); }

/** A sine (plus an optional second partial) whose amplitude follows `ampAt (seconds)`. */
template <typename Amp>
std::vector<float> tone (double freq, double seconds, Amp ampAt, double phase = 0.0)
{
    std::vector<float> v (static_cast<std::size_t> (seconds * sr));
    for (std::size_t i = 0; i < v.size(); ++i)
    {
        const double t = static_cast<double> (i) / sr;
        v[i] = static_cast<float> (ampAt (t) * std::sin (2.0 * pi * freq * t + phase));
    }
    return v;
}

double peakDb (const std::vector<float>& v, double from = 0.0, double to = 1.0e9)
{
    double m = 0.0;
    for (auto i = static_cast<std::size_t> (from * sr); i < static_cast<std::size_t> (std::min (to * sr, 1.0e12)) && i < v.size(); ++i)
        m = std::max (m, static_cast<double> (std::abs (v[i])));
    return db (m);
}

double rmsDb (const std::vector<float>& v, double from, double to)
{
    double s = 0.0;
    const auto a = static_cast<std::size_t> (from * sr), b = std::min (v.size(), static_cast<std::size_t> (to * sr));
    for (auto i = a; i < b; ++i)
        s += static_cast<double> (v[i]) * static_cast<double> (v[i]);
    return 10.0 * std::log10 (s / static_cast<double> (b - a) + 1.0e-24);
}

/** Tuba-ish bursts: 55 Hz + 2.3 kHz, sharp onsets, `overDb` above full scale at the peaks. */
std::vector<float> bursts (double overDb, double seconds = 1.2)
{
    const double a = fromDb (overDb);
    std::vector<float> v (static_cast<std::size_t> (seconds * sr));
    for (std::size_t i = 0; i < v.size(); ++i)
    {
        const double t = static_cast<double> (i) / sr;
        const double env = std::fmod (t, 0.3) < 0.15 ? 1.0 : 0.05;
        v[i] = static_cast<float> (a * env * (0.7 * std::sin (2.0 * pi * 55.0 * t) + 0.3 * std::sin (2.0 * pi * 2300.0 * t)));
    }
    return v;
}
} // namespace

// The ceiling holds on every sample (sharp +12 dB onsets), each lookahead and variant
TEST (Limiter, CeilingsHold)
{
    const auto in = bursts (12.0);
    for (const float la : { 0.0f, 1.0f, 2.0f })
    {
        NodeRunner r ("Limiter", "Clean", { { "lookahead", la } }, sr, 64);
        EXPECT_LE (peakDb (r.run (in)), -0.3 + 1.0e-4) << "lookahead " << la;
        EXPECT_EQ (r.get().latencySamples(), CleanLimiter::detectorDelay - 1 + (la == 0.0f ? 72 : la == 1.0f ? 144 : 288));
    }
    EXPECT_LE (peakDb (NodeRunner ("Limiter", "Brickwall", {}, sr, 64).run (in)), -0.2 + 1.0e-4);
    EXPECT_LE (peakDb (NodeRunner ("Limiter", "Modern", {}, sr, 64).run (in)), -1.0 + 1.0e-4);
    EXPECT_LE (peakDb (NodeRunner ("Limiter", "Clipper", {}, sr, 64).run (in)), -0.56 + 0.35);  // 2x: the downsampler rings a little

    // Gain reduction reaches the meter and the gr outlet
    NodeRunner r ("Limiter", "Clean", {}, sr, 64);
    r.run (in);
    EXPECT_GT (r.get().takeGainReductionDb(), 8.0f);
    EXPECT_GT (*std::max_element (r.modOut().begin(), r.modOut().end()), 8.0f / DynamicsBlock::grModRangeDb);
}

// Under the ceiling a limiter is a delay; Brickwall's Gain is makeup into a fixed ceiling
TEST (Limiter, TransparentBelowAndGainLaws)
{
    const auto quiet = tone (440.0, 0.5, [] (double) { return 0.1; });
    for (const char* v : { "Clean", "Modern" })
    {
        NodeRunner r ("Limiter", v, {}, sr, 64);
        const auto out = r.run (quiet);
        const auto lat = static_cast<std::size_t> (r.get().latencySamples());
        double worst = 0.0;
        for (std::size_t i = 4800; i < out.size(); ++i)
            worst = std::max (worst, static_cast<double> (std::abs (out[i] - quiet[i - lat])));
        EXPECT_LT (worst, 1.0e-6) << v;
    }
    // Brickwall at Gain 5 / ceiling -0.2: -20 dBFS in comes out ~5 dB up (the source's 0.977 / T)
    EXPECT_NEAR (peakDb (NodeRunner ("Limiter", "Brickwall", {}, sr, 64).run (quiet), 0.25, 0.5), -20.0 + 5.0 - 0.2, 0.1);
    // Modern's input gain
    EXPECT_NEAR (peakDb (NodeRunner ("Limiter", "Modern", { { "gain_db", 6.0f } }, sr, 64).run (quiet), 0.25, 0.5), -14.0, 0.05);

    // Clean Maximize: Threshold -12 raises the input 12 dB into a limit at 0 dBFS
    const Params maxi { { "maximize", 1.0f }, { "threshold_db", -12.0f } };
    EXPECT_NEAR (peakDb (NodeRunner ("Limiter", "Clean", maxi, sr, 64).run (quiet), 0.25, 0.5), -8.0, 0.05);
    const auto loudOut = NodeRunner ("Limiter", "Clean", maxi, sr, 64).run (tone (440.0, 0.5, [] (double) { return 0.5; }));
    EXPECT_LE (peakDb (loudOut), 1.0e-4);
    EXPECT_GT (peakDb (loudOut, 0.25, 0.5), -0.5);
}

// Release (fixed and auto), True Peak and Soft Clip
TEST (Limiter, CleanReleaseTruePeakSoftClip)
{
    // 0.3 s of +12 dB, then -12 dB: 40 ms after the drop a 10 ms release has recovered, 1 s hasn't
    const auto step = tone (220.0, 0.6, [] (double t) { return t < 0.3 ? 4.0 : 0.25; });
    const auto after = [&] (Params p) { return peakDb (NodeRunner ("Limiter", "Clean", std::move (p), sr, 64).run (step), 0.34, 0.35); };
    const double fast = after ({ { "auto_release", 0.0f }, { "release_ms", 10.0f } });
    const double slow = after ({ { "auto_release", 0.0f }, { "release_ms", 1000.0f } });
    EXPECT_NEAR (fast, db (0.25), 0.5);
    EXPECT_LT (slow, db (0.25) - 6.0);
    // Auto: a short burst releases fast (the 30 ms path), sustained limiting releases slowly
    const auto shortBurst = tone (220.0, 0.6, [] (double t) { return t > 0.28 && t < 0.3 ? 4.0 : 0.25; });
    EXPECT_NEAR (peakDb (NodeRunner ("Limiter", "Clean", {}, sr, 64).run (shortBurst), 0.44, 0.45), db (0.25), 1.0);
    EXPECT_LT (after ({}), db (0.25) - 3.0);

    // A sine at fs/4, 45 degrees: samples at 0.707 of its true peak. Standard sees -0.9 dBFS
    // samples (under the -0.3 ceiling) and passes a +2.1 dB true peak; True Peak holds it
    const auto isp = tone (12000.0, 0.5, [] (double) { return 0.9 * std::sqrt (2.0); }, pi / 4.0);
    EXPECT_NEAR (peakDb (NodeRunner ("Limiter", "Clean", {}, sr, 64).run (isp), 0.3, 0.5), db (0.9), 0.05);
    EXPECT_NEAR (peakDb (NodeRunner ("Limiter", "Clean", { { "ceiling_mode", 2.0f } }, sr, 64).run (isp), 0.3, 0.5), -0.3 - 3.01, 0.3);

    // Soft Clip: unity well under the ceiling, never over it, rounder than a hard limit
    const Params soft { { "ceiling_mode", 1.0f } };
    EXPECT_NEAR (peakDb (NodeRunner ("Limiter", "Clean", soft, sr, 64).run (tone (220.0, 0.5, [] (double) { return 0.3; })), 0.25, 0.5), db (0.3), 0.05);
    EXPECT_LE (peakDb (NodeRunner ("Limiter", "Clean", soft, sr, 64).run (bursts (12.0))), -0.3 + 1.0e-4);
}

// Clipper modes: Boost clips at the ceiling, Match puts the level back, Clip Only is what's removed
TEST (Limiter, ClipperModes)
{
    const auto half = tone (220.0, 0.5, [] (double) { return 0.5; });
    NodeRunner clean ("Limiter", "Clipper", {}, sr, 64);
    EXPECT_NEAR (peakDb (clean.run (half), 0.25, 0.5), db (0.5), 0.05);  // under the clip point: untouched
    EXPECT_LE (peakDb (NodeRunner ("Limiter", "Clipper", { { "gain_db", 12.0f } }, sr, 64).run (half), 0.25, 0.5), -0.56 + 0.05);
    EXPECT_NEAR (peakDb (NodeRunner ("Limiter", "Clipper", { { "match_db", 12.0f }, { "mode", 1.0f } }, sr, 64).run (half), 0.25, 0.5),
                 -0.56 - 12.0, 0.6);
    EXPECT_LT (peakDb (NodeRunner ("Limiter", "Clipper", { { "mode", 2.0f } }, sr, 64).run (half), 0.25, 0.5), -60.0);
    EXPECT_GT (peakDb (NodeRunner ("Limiter", "Clipper", { { "mode", 2.0f }, { "gain_db", 12.0f } }, sr, 64).run (half), 0.25, 0.5), -20.0);
}

// Range at its minimum is -inf: exact silence once shut, reached without a click; just above it, not
TEST (NoiseGate, RangeAtMinimumIsSilentAndClickFree)
{
    // A 41 Hz note that drops 50 dB to under the threshold at 0.3 s, so the closing gate has a signal to cut
    const auto in = tone (41.2, 1.0, [] (double t) { return t < 0.3 ? 0.3 : 0.001; });
    const auto from = static_cast<std::ptrdiff_t> (0.7 * sr);
    const auto worst = [&] (const std::vector<float>& v)
    {
        float m = 0.0f;
        std::for_each (v.begin() + from, v.end(), [&] (float x) { m = std::max (m, std::abs (x)); });
        return m;
    };
    const auto shut = NodeRunner ("Noise Gate", "", {}, sr, 64).run (in);
    EXPECT_EQ (worst (shut), 0.0f);
    const auto above = NodeRunner ("Noise Gate", "", { { "range_db", -79.0f } }, sr, 64).run (in);
    EXPECT_NEAR (db (static_cast<double> (worst (above))), db (0.001) - 79.0, 0.2);

    // The way down is the same line as at -79.9 dB, less a floor of 1e-4 of the input at most
    const auto almost = NodeRunner ("Noise Gate", "", { { "range_db", -79.9f } }, sr, 64).run (in);
    for (std::size_t i = 0; i < in.size(); ++i)
        ASSERT_NEAR (shut[i], almost[i], 0.3f * 3.0e-3f) << i;

    // Range turned from 0 dB to the bottom while shut glides to silence
    NodeRunner turned ("Noise Gate", "", { { "range_db", 0.0f } }, sr, 64);
    const auto quiet = tone (41.2, 0.5, [] (double) { return 0.003; });
    turned.run (quiet);
    turned.set ("range_db", -80.0f);
    const auto after = turned.run (quiet);
    EXPECT_EQ (after.back(), 0.0f);
    for (std::size_t i = 1; i < after.size(); ++i)
        ASSERT_LT (std::abs (after[i] - after[i - 1]), 1.0e-4f) << i;
}

// Gate: opens on notes, shuts on noise after hold + release, hysteresis, no chatter on low notes
TEST (NoiseGate, OpensClosesHysteresisAndLowNotes)
{
    // A -20 dBFS note for 0.3 s over -70 dBFS noise
    std::vector<float> in (static_cast<std::size_t> (1.0 * sr));
    unsigned seed = 1;
    for (std::size_t i = 0; i < in.size(); ++i)
    {
        seed = seed * 1664525u + 1013904223u;
        const double noise = (static_cast<double> (seed >> 8) / 8388608.0 - 1.0) * fromDb (-70.0);
        const double t = static_cast<double> (i) / sr;
        in[i] = static_cast<float> (noise + (t > 0.1 && t < 0.4 ? 0.1 * std::sin (2.0 * pi * 110.0 * t) : 0.0));
    }
    NodeRunner gate ("Noise Gate", "", {}, sr, 64);
    const auto out = gate.run (in);
    EXPECT_NEAR (rmsDb (out, 0.15, 0.35), rmsDb (in, 0.15, 0.35), 0.01);       // open: unity
    EXPECT_LT (rmsDb (out, 0.8, 1.0), rmsDb (in, 0.8, 1.0) - 60.0);              // shut on the noise
    EXPECT_LT (rmsDb (out, 0.0, 0.09), rmsDb (in, 0.0, 0.09) - 60.0);            // and before the note
    EXPECT_LT (gate.modOut()[static_cast<std::size_t> (0.3 * sr)], 0.001f);         // isGating: open
    EXPECT_GT (gate.modOut().back(), 0.999f);                                       // closed
    EXPECT_GT (gate.get().takeGainReductionDb(), 60.0f);

    // Hysteresis: -48 dBFS (between -45 open and -51 close) doesn't open a shut gate, but holds an open one
    const auto between = tone (110.0, 0.6, [] (double) { return fromDb (-48.0); });
    EXPECT_LT (rmsDb (NodeRunner ("Noise Gate", "", {}, sr, 64).run (between), 0.3, 0.6), -48.0 - 3.01 - 60.0);
    const auto dropped = tone (110.0, 1.0, [] (double t) { return t < 0.2 ? 0.1 : fromDb (-48.0); });
    EXPECT_NEAR (rmsDb (NodeRunner ("Noise Gate", "", {}, sr, 64).run (dropped), 0.6, 1.0), -48.0 - 3.01, 0.05);

    // A 30 Hz note at -40 dBFS with no hold: the 25 ms peak hold rides its quiet half-cycles
    NodeRunner low ("Noise Gate", "", { { "hold_ms", 0.0f } }, sr, 64);
    low.run (tone (30.0, 1.0, [] (double) { return 0.01; }));
    EXPECT_LT (*std::max_element (low.modOut().begin() + static_cast<std::ptrdiff_t> (0.1 * sr), low.modOut().end()), 0.001f);
}

// LDR: amount 1 is bypass; under 1 flattens the attack against the sustain, over 1 sharpens it
TEST (TransientShaper, LdrAmountShapesAttackAgainstSustain)
{
    // Plucked notes: a 200 Hz tone, each note decaying from 0.25 by 30 dB over 0.4 s
    const auto plucks = tone (200.0, 2.0, [] (double t) { return 0.25 * std::exp (-std::fmod (t, 0.5) * 17.3); });
    const auto contrast = [&] (float m) {
        NodeRunner r ("Transient Shaper", "LDR", { { "amount", m } }, sr, 64);
        const auto out = r.run (plucks);
        return peakDb (out, 1.5, 1.52) - rmsDb (out, 1.85, 1.95);  // the last note's attack vs its tail
    };
    const double dry = peakDb (plucks, 1.5, 1.52) - rmsDb (plucks, 1.85, 1.95);
    EXPECT_NEAR (contrast (1.0f), dry, 0.1);
    EXPECT_LT (contrast (0.35f), dry - 2.5);
    EXPECT_GT (contrast (2.0f), dry + 3.0);
}
