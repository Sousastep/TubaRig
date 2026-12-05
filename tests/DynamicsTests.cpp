// SPDX-License-Identifier: GPL-2.0-or-later
// 7d: Compressor (Clean, VCA).
#include "NodeRunner.h"
#include "engine/blocks/Dynamics/CompressorBlocks.h"

#include <gtest/gtest.h>

#include <cmath>
#include <complex>
#include <string>
#include <vector>

using namespace tubarig;
using tubarig::test::NodeRunner;

namespace
{
constexpr double pi = 3.141592653589793;
constexpr double sr = 48000.0;

/** A sine whose amplitude follows `ampAt (seconds)`. */
template <typename Amp>
std::vector<float> tone (double freq, double seconds, Amp ampAt)
{
    std::vector<float> v (static_cast<std::size_t> (seconds * sr));
    for (std::size_t i = 0; i < v.size(); ++i)
    {
        const double t = static_cast<double> (i) / sr;
        v[i] = static_cast<float> (ampAt (t) * std::sin (2.0 * pi * freq * t));
    }
    return v;
}

double peakDb (const std::vector<float>& v, double from, double to)
{
    double m = 0.0;
    for (auto i = static_cast<std::size_t> (from * sr); i < static_cast<std::size_t> (to * sr) && i < v.size(); ++i)
        m = std::max (m, static_cast<double> (std::abs (v[i])));
    return 20.0 * std::log10 (m + 1.0e-12);
}

/** Gain (out / in) in dB over one window around t, by RMS (both signals aligned). */
double gainDbAt (const std::vector<float>& in, const std::vector<float>& out, double t, double window = 0.002)
{
    double a = 0.0, b = 0.0;
    for (auto i = static_cast<std::size_t> ((t - 0.5 * window) * sr); i < static_cast<std::size_t> ((t + 0.5 * window) * sr); ++i)
    {
        a += static_cast<double> (in[i]) * static_cast<double> (in[i]);
        b += static_cast<double> (out[i]) * static_cast<double> (out[i]);
    }
    return 10.0 * std::log10 (b / a);
}

using Params = std::vector<std::pair<const char*, float>>;
std::vector<float> run (const char* variant, Params p, const std::vector<float>& in)
{
    NodeRunner r ("Compressor", variant, std::move (p), sr, 64);
    return r.run (in);
}
} // namespace

TEST (Compressor, CleanStaticCurve)
{
    // A steady 1 kHz sine, slow release so the peak detector holds: the output peak follows
    // the static curve at the input's peak level
    const auto steady = [] (double db) { return tone (1000.0, 0.6, [db] (double) { return std::pow (10.0, db / 20.0); }); };
    const Params slow { { "attack_ms", 0.01f }, { "release_ms", 3000.0f }, { "threshold_db", -20.0f }, { "knee_db", 0.0f } };
    struct Case
    {
        float ratio, knee, inDb, outDb;
    };
    for (const auto& c : { Case { 4.0f, 0.0f, -10.0f, -17.5f }, Case { 4.0f, 0.0f, -30.0f, -30.0f }, Case { 100.0f, 0.0f, -6.0f, -20.0f },
                           Case { 4.0f, 10.0f, -20.0f, -20.9375f }, Case { 2.0f, 10.0f, -10.0f, -15.0f } })
    {
        auto p = slow;
        p.push_back ({ "ratio", c.ratio });
        p.push_back ({ "knee_db", c.knee });
        const auto out = run ("Clean", p, steady (static_cast<double> (c.inDb)));
        EXPECT_NEAR (peakDb (out, 0.3, 0.6), static_cast<double> (c.outDb), 0.15) << "ratio " << c.ratio << ", knee " << c.knee << ", in " << c.inDb;
    }

    // Expand (upward, 1:2): 10 dB over the threshold comes out 20 dB over
    auto p = slow;
    p.push_back ({ "detect", 2.0f });
    p.push_back ({ "ratio", 2.0f });
    EXPECT_NEAR (peakDb (run ("Clean", p, steady (-10.0)), 0.3, 0.6), 0.0, 0.15);

    // RMS reads a sine 3 dB under its peak: -7 dBFS peak = -10 dB RMS -> 2.5 dB of reduction
    auto r = slow;
    r.push_back ({ "detect", 1.0f });
    r.push_back ({ "ratio", 4.0f });
    r.push_back ({ "threshold_db", -20.0f });
    EXPECT_NEAR (peakDb (run ("Clean", r, steady (-7.0)), 0.3, 0.6), -7.0 - 0.75 * (-7.0 - 3.0103 + 20.0), 0.2);

    // Auto makeup: half the reduction a 0 dBFS signal would get (-20, 4:1: +7.5 dB)
    auto m = slow;
    m.push_back ({ "auto_makeup", 1.0f });
    m.push_back ({ "ratio", 4.0f });
    EXPECT_NEAR (peakDb (run ("Clean", m, steady (-30.0)), 0.3, 0.6), -30.0 + 7.5, 0.15);
}

TEST (Compressor, CleanTimingLookaheadAndEnvelopes)
{
    // A 4 kHz tone steps from -40 to -4 dBFS at 0.2 s (threshold -24, inf:1 -> 20 dB of
    // reduction): after one attack time the reduction is 63 % there, in dB
    const auto step = tone (4000.0, 1.0, [] (double t) { return t < 0.2 ? 0.01 : 0.631; });
    const Params base { { "threshold_db", -24.0f }, { "ratio", 100.0f }, { "knee_db", 0.0f }, { "attack_ms", 10.0f }, { "release_ms", 200.0f } };
    const auto out = run ("Clean", base, step);
    EXPECT_NEAR (gainDbAt (step, out, 0.21), -20.0 * 0.632, 1.5);
    EXPECT_NEAR (gainDbAt (step, out, 0.5), -20.0, 0.3);

    // Lookahead 10 ms: the output is the input 480 samples later, already turned down when
    // the step arrives; without it the step overshoots for the attack
    auto la = base;
    la.push_back ({ "lookahead", 2.0f });
    la.push_back ({ "attack_ms", 1.0f });
    NodeRunner ahead ("Compressor", "Clean", la, sr, 64);
    EXPECT_EQ (ahead.get().latencySamples(), 480);
    const auto early = ahead.run (step);
    EXPECT_LT (peakDb (early, 0.19, 0.3), -20.0);  // -4 - 20 = -24, plus a little
    auto noLa = la;
    noLa.back() = { "attack_ms", 1.0f };
    noLa[5] = { "lookahead", 0.0f };
    EXPECT_GT (peakDb (run ("Clean", noLa, step), 0.19, 0.3), -12.0);

    // Release: a burst then quiet (-40 dBFS, under the threshold). Log releases deep
    // reduction faster than Lin; auto release lets a short burst go faster than a long one
    const auto burst = [] (double len) { return tone (4000.0, len + 1.0, [len] (double t) { return t > 0.1 && t < 0.1 + len ? 0.631 : 0.01; }); };
    const auto grAfter = [&] (Params p, double len, double after)
    {
        const auto in = burst (len);
        const auto o = run ("Clean", p, in);
        return -gainDbAt (in, o, 0.1 + len + after);
    };
    auto lin = base;
    lin.push_back ({ "release_ms", 300.0f });
    auto log = lin;
    log.push_back ({ "envelope", 1.0f });
    EXPECT_LT (grAfter (log, 0.3, 0.15), grAfter (lin, 0.3, 0.15) - 3.0);
    auto autoRel = base;
    autoRel.push_back ({ "auto_release", 1.0f });
    EXPECT_LT (grAfter (autoRel, 0.02, 0.3), 1.0);  // a short spike: gone
    EXPECT_GT (grAfter (autoRel, 1.5, 0.3), 3.0);   // sustained: held
}

TEST (Compressor, VcaStaticCurveReleaseAndHarmonics)
{
    // Static curve: steady 1 kHz, no harmonics, manual release: reduction per the source's
    // ratio-dependent knee, plus its automatic makeup (-0.48 T (1 - 1/R))
    const Params slow { { "attack_ms", 0.1f }, { "release_ms", 1500.0f }, { "auto_release", 0.0f }, { "harmonics", 0.0f }, { "sc_hpf_hz", 20.0f } };
    for (const float ratio : { 2.0f, 4.0f, 10.0f })
        for (const double inDb : { -30.0, -18.0, -6.0 })
        {
            auto p = slow;
            p.push_back ({ "ratio", ratio });
            p.push_back ({ "threshold_db", -18.0f });
            const auto out = run ("VCA", p, tone (1000.0, 0.6, [inDb] (double) { return std::pow (10.0, inDb / 20.0); }));
            const double expected = inDb + VcaCompressor::staticGainDb (inDb, -18.0, static_cast<double> (ratio)) - 0.48 * -18.0 * (1.0 - 1.0 / static_cast<double> (ratio));
            EXPECT_NEAR (peakDb (out, 0.3, 0.6), expected, 0.25) << "ratio " << ratio << ", in " << inDb;
        }

    // Two-pole auto release holds after sustained compression longer than after a spike
    const auto grAfter = [] (double len, double after)
    {
        const auto in = tone (1000.0, len + 1.0, [len] (double t) { return t > 0.1 && t < 0.1 + len ? 0.7 : 0.01; });
        const auto o = run ("VCA", { { "auto_release", 100.0f }, { "harmonics", 0.0f }, { "threshold_db", -30.0f }, { "ratio", 10.0f } }, in);
        // Remove the automatic makeup (-0.48 x -30 x 0.9 = +12.96 dB) and the 4-sample latency
        const auto at = static_cast<std::size_t> ((0.1 + len + after) * sr);
        double a = 0.0, b = 0.0;
        for (std::size_t i = at; i < at + 96; ++i)
        {
            a += static_cast<double> (in[i - 4]) * static_cast<double> (in[i - 4]);
            b += static_cast<double> (o[i]) * static_cast<double> (o[i]);
        }
        return -(10.0 * std::log10 (b / a) - 12.96);
    };
    EXPECT_GT (grAfter (1.5, 0.25), grAfter (0.03, 0.25) + 3.0);

    // VCA harmonics: odd (3rd), well above what the gain's ripple alone makes at 0 %
    const auto third = [] (float amount)
    {
        const auto in = tone (200.0, 0.6, [] (double) { return 0.9; });
        const auto o = run ("VCA", { { "harmonics", amount }, { "threshold_db", -12.0f }, { "ratio", 4.0f } }, in);
        const auto bin = [&] (double f)
        {
            std::complex<double> acc;
            for (std::size_t i = o.size() / 2; i < o.size(); ++i)
                acc += static_cast<double> (o[i]) * std::polar (1.0, -2.0 * pi * f * static_cast<double> (i) / sr);
            return std::abs (acc);
        };
        return bin (600.0) / bin (200.0);
    };
    EXPECT_GT (third (100.0f), 2.0 * third (0.0f) + 1.0e-3);
}

TEST (Compressor, SidechainHighPassSparesTheLowNotes)
{
    // A 35 Hz tuba-low tone at -6 dBFS: with the sidechain high-pass at 20 Hz it compresses,
    // at 350 Hz it barely does (Clean's high-pass is 12 dB/oct, VCA's 6)
    for (const char* variant : { "Clean", "VCA" })
    {
        const auto in = tone (35.0, 1.0, [] (double) { return 0.5; });
        const auto with = [&] (float hz)
        {
            Params p { { "sc_hpf_hz", hz }, { "threshold_db", -24.0f }, { "ratio", 4.0f } };
            if (std::string (variant) == "VCA")
                p.push_back ({ "harmonics", 0.0f });
            return run (variant, p, in);
        };
        EXPECT_GT (peakDb (with (350.0f), 0.5, 1.0) - peakDb (with (20.0f), 0.5, 1.0), 6.0) << variant;
    }
}

namespace
{
/** Steady output level (dB peak, last half) of a 1 kHz sine at inDb through a variant. */
double levelOut (const char* variant, Params p, double inDb, double seconds = 1.5)
{
    const auto out = run (variant, std::move (p), tone (1000.0, seconds, [inDb] (double) { return std::pow (10.0, inDb / 20.0); }));
    return peakDb (out, seconds * 0.6, seconds);
}

/** Gain reduction the block reports (its meter), max over a run. */
float reportedGr (const char* variant, Params p, const std::vector<float>& in)
{
    NodeRunner r ("Compressor", variant, std::move (p), sr, 64);
    r.run (in);
    return r.get().takeGainReductionDb();
}
} // namespace

TEST (Compressor, VariMuLimitsAndItsControlsBite)
{
    // A feedback limiter: 12 dB more input comes out only a few dB louder
    const Params base { { "harmonics", 0.0f }, { "time_constant", 2.0f } };
    const double rise = levelOut ("Vari-mu", base, -6.0) - levelOut ("Vari-mu", base, -18.0);
    EXPECT_LT (rise, 6.0);
    EXPECT_GT (rise, 0.5);

    // DC threshold toward hard limiting flattens it further; AC threshold makes it bite sooner
    auto hard = base;
    hard.push_back ({ "dc_knee", 100.0f });
    hard.push_back ({ "ac_threshold", 100.0f });
    EXPECT_LT (levelOut ("Vari-mu", hard, -6.0) - levelOut ("Vari-mu", hard, -18.0), rise);
    auto gentle = base;
    gentle.push_back ({ "ac_threshold", 0.0f });
    EXPECT_LT (reportedGr ("Vari-mu", gentle, tone (1000.0, 1.0, [] (double) { return 0.25; })),
               reportedGr ("Vari-mu", base, tone (1000.0, 1.0, [] (double) { return 0.25; })));

    // Time constant 1 (0.1 s) recovers faster than 4 (1.8 s) after a loud burst
    const auto burst = tone (1000.0, 2.0, [] (double t) { return t < 0.5 ? 0.7 : 0.05; });
    const auto grAt = [&] (float position, double t)
    {
        const auto o = run ("Vari-mu", { { "harmonics", 0.0f }, { "time_constant", position } }, burst);
        return peakDb (o, t, t + 0.05);
    };
    EXPECT_GT (grAt (1.0f, 1.0), grAt (4.0f, 1.0) + 3.0);  // louder = released
}

TEST (Compressor, OptoPeakReductionModeAndCell)
{
    const auto loud = tone (1000.0, 2.0, [] (double) { return 0.5; });
    // More Peak Reduction, more reduction; Limit grabs harder than Compress
    EXPECT_GT (reportedGr ("Opto", { { "peak_reduction", 80.0f } }, loud), reportedGr ("Opto", { { "peak_reduction", 30.0f } }, loud) + 3.0f);
    EXPECT_GT (reportedGr ("Opto", { { "peak_reduction", 60.0f }, { "mode", 1.0f } }, loud), reportedGr ("Opto", { { "peak_reduction", 60.0f } }, loud));

    // Fast cell grabs a new note sooner than Classic
    const auto note = tone (1000.0, 0.6, [] (double t) { return t < 0.1 ? 0.0 : 0.5; });
    const auto earlyLevel = [&] (float cell)
    {
        const auto o = run ("Opto", { { "peak_reduction", 70.0f }, { "opto_cell", cell } }, note);
        return peakDb (o, 0.13, 0.16);
    };
    EXPECT_LT (earlyLevel (1.0f), earlyLevel (0.0f) - 1.0);

    // Gain's taper ((24^G - 1) / 23)^1.35 x 24: 40 % = +1.9 dB (0 % is silence, as in the
    // source); Peak Reduction 0 % barely touches the level
    EXPECT_NEAR (levelOut ("Opto", { { "peak_reduction", 0.0f } }, -20.0), -20.0 + 1.88, 1.0);
}
