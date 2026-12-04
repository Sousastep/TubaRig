// SPDX-License-Identifier: GPL-2.0-or-later
// 7g: Filter (SVF) and DJ Filter (Sweep).
#include "NodeRunner.h"
#include "engine/blocks/Filter/FilterBlocks.h"

#include <gtest/gtest.h>

#include <cmath>
#include <complex>
#include <vector>

using namespace tubarig;
using tubarig::test::NodeRunner;

namespace
{
constexpr double pi = 3.141592653589793;

std::vector<float> sine (double freq, double sr, int length, float amp = 0.25f)
{
    std::vector<float> v (static_cast<std::size_t> (length));
    for (int i = 0; i < length; ++i)
        v[static_cast<std::size_t> (i)] = amp * static_cast<float> (std::sin (2.0 * pi * freq * i / sr));
    return v;
}

double rms (const std::vector<float>& v, std::size_t from)
{
    double s = 0.0;
    for (std::size_t i = from; i < v.size(); ++i)
        s += static_cast<double> (v[i]) * static_cast<double> (v[i]);
    return std::sqrt (s / static_cast<double> (v.size() - from));
}

/** Gain in dB of a sine through the runner (the second half of 0.5 s). */
double gainDb (NodeRunner& r, double freq, double sr)
{
    const auto in = sine (freq, sr, static_cast<int> (sr / 2));
    if (! r.mod.empty())
        r.mod.resize (in.size(), r.mod.back());
    const auto out = r.run (in);
    return 20.0 * std::log10 (rms (out, out.size() / 2) / rms (in, in.size() / 2));
}

/** The TPT SVF is the bilinear transform (prewarped at the cutoff) of the analog prototype:
    s = j tan (pi f / fs) / tan (pi fc / fs). */
double analyticDb (int mode, bool steep, double f, double fc, double res, double sr)
{
    const std::complex<double> s (0.0, std::tan (pi * f / sr) / std::tan (pi * fc / sr));
    const auto stage = [&] (double r)
    {
        const auto d = s * s + 2.0 * r * s + 1.0;
        switch (mode)
        {
            case SvfFilterBlock::lowpass: return 1.0 / d;
            case SvfFilterBlock::bandpass: return 2.0 * r * s / d;
            case SvfFilterBlock::highpass: return s * s / d;
            default: return (s * s + 1.0) / d;
        }
    };
    const auto h = steep ? stage (SvfFilterBlock::damping24First) * stage (SvfFilterBlock::damping24Second (res))
                         : stage (SvfFilterBlock::damping12 (res));
    return 20.0 * std::log10 (std::abs (h));
}
} // namespace

TEST (Filter, MatchesTheAnalogPrototype)
{
    // Every mode at 12 and 24 dB/oct, resonance 0 and 70 %, 44.1/48/96 kHz, within 0.1 dB
    // (down to -60 dB; the notch's floor is skipped)
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
        for (int mode = 0; mode < SvfFilterBlock::numModes; ++mode)
            for (const bool steep : { false, true })
                for (const double res : { 0.0, 0.7 })
                    for (const double f : { 50.0, 200.0, 500.0, 800.0, 1500.0, 4000.0 })
                    {
                        NodeRunner r ("Filter", "SVF", { { "cutoff_hz", 500.0f }, { "resonance", static_cast<float> (res * 100.0) }, { "mode", static_cast<float> (mode) }, { "slope", steep ? 1.0f : 0.0f } }, sr, 64);
                        const double expected = analyticDb (mode, steep, f, 500.0, res, sr);
                        if (expected < -60.0)
                            continue;
                        EXPECT_NEAR (gainDb (r, f, sr), expected, 0.1) << sr << " Hz, mode " << mode << (steep ? " 24" : " 12") << " dB, res " << res << ", " << f << " Hz";
                    }
}

TEST (Filter, ModAndEnvelopeMoveTheCutoffInOctaves)
{
    // Butterworth lowpass: -3.01 dB at its cutoff. 500 Hz, mod 1 x +2 oct -> 2 kHz
    const double sr = 48000.0;
    NodeRunner m ("Filter", "SVF", { { "cutoff_hz", 500.0f }, { "resonance", 0.0f }, { "mod_depth", 2.0f } }, sr, 64);
    m.mod.assign (1, 1.0f);
    EXPECT_NEAR (gainDb (m, 2000.0, sr), -3.01, 0.05);

    // Mod above 1 is clamped (fan-in can sum past it); depth -1 oct -> 250 Hz
    NodeRunner down ("Filter", "SVF", { { "cutoff_hz", 500.0f }, { "resonance", 0.0f }, { "mod_depth", -1.0f } }, sr, 64);
    down.mod.assign (1, 1.7f);
    EXPECT_NEAR (gainDb (down, 250.0, sr), -3.01, 0.05);

    // Tuba envelope at 0 dBFS (1.0) x env_amount -1 oct -> 250 Hz; at -30 dBFS half of it
    NodeRunner e ("Filter", "SVF", { { "cutoff_hz", 500.0f }, { "resonance", 0.0f }, { "env_amount", -1.0f } }, sr, 64);
    e.analysis.envelope = 1.0f;
    EXPECT_NEAR (gainDb (e, 250.0, sr), -3.01, 0.05);
    NodeRunner half ("Filter", "SVF", { { "cutoff_hz", 500.0f }, { "resonance", 0.0f }, { "env_amount", -2.0f } }, sr, 64);
    half.analysis.envelope = 0.0316228f;
    EXPECT_NEAR (gainDb (half, 250.0, sr), -3.01, 0.05);
}

TEST (Filter, DriveSquashesLoudNotesOnly)
{
    const double sr = 48000.0;
    const auto highHarmonics = [sr] (const std::vector<float>& out, double f0)
    {
        // Energy at 3 f0 relative to f0 (single-bin DFT over the second half)
        const auto bin = [&] (double f)
        {
            std::complex<double> acc;
            for (std::size_t i = out.size() / 2; i < out.size(); ++i)
                acc += static_cast<double> (out[i]) * std::polar (1.0, -2.0 * pi * f * static_cast<double> (i) / sr);
            return std::abs (acc);
        };
        return bin (3.0 * f0) / bin (f0);
    };
    // Highpass at 20 Hz, so the filter itself is transparent at 100 Hz
    const std::vector<std::pair<const char*, float>> base { { "cutoff_hz", 20.0f }, { "mode", 2.0f }, { "resonance", 0.0f } };

    NodeRunner clean ("Filter", "SVF", base, sr, 64);
    const auto loudIn = sine (100.0, sr, 24000, 0.8f);
    EXPECT_LT (highHarmonics (clean.run (loudIn), 100.0), 1.0e-4);

    auto drivenParams = base;
    drivenParams.push_back ({ "drive_db", 24.0f });
    NodeRunner driven ("Filter", "SVF", drivenParams, sr, 64);
    const auto loud = driven.run (loudIn);
    EXPECT_GT (highHarmonics (loud, 100.0), 0.1);
    EXPECT_LT (rms (loud, 12000), rms (loudIn, 12000) * 0.5);  // squashed

    NodeRunner quiet ("Filter", "SVF", drivenParams, sr, 64);
    const auto quietIn = sine (100.0, sr, 24000, 0.0005f);  // -66 dBFS: under the knee
    EXPECT_NEAR (20.0 * std::log10 (rms (quiet.run (quietIn), 12000) / rms (quietIn, 12000)), 0.0, 0.2);
}

TEST (DjFilter, CentreIsDryEdgesFilter)
{
    const double sr = 48000.0;
    EXPECT_DOUBLE_EQ (DjFilterBlock::lowpassHz (1.0), 78.125);
    EXPECT_DOUBLE_EQ (DjFilterBlock::highpassHz (-1.0), 5120.0);

    // The dead zone is the input exactly
    for (const float s : { 0.0f, 4.0f, -4.0f })
    {
        NodeRunner r ("DJ Filter", "Sweep", { { "sweep", s } }, sr, 64);
        const auto in = sine (40.0, sr, 4800);
        const auto out = r.run (in);
        for (std::size_t i = 0; i < in.size(); ++i)
            ASSERT_EQ (out[i], in[i]) << "sweep " << s;
    }

    // Right: lowpass falls to ~80 Hz; left: highpass rises to ~5 kHz
    NodeRunner lp ("DJ Filter", "Sweep", { { "sweep", 100.0f }, { "resonance", 0.0f } }, sr, 64);
    EXPECT_LT (gainDb (lp, 1000.0, sr), -40.0);
    NodeRunner hp ("DJ Filter", "Sweep", { { "sweep", -100.0f }, { "resonance", 0.0f } }, sr, 64);
    EXPECT_LT (gainDb (hp, 300.0, sr), -45.0);
    NodeRunner mid ("DJ Filter", "Sweep", { { "sweep", 50.0f }, { "resonance", 0.0f } }, sr, 64);
    EXPECT_NEAR (gainDb (mid, 1250.0, sr), -3.0, 0.3);  // 20 kHz x 2^-4 = 1250 Hz (HP at 10 Hz)

    // The mod inlet adds mod_depth x mod to the sweep: 0 + 100 % x 0.5 = sweep 50
    NodeRunner modded ("DJ Filter", "Sweep", { { "resonance", 0.0f }, { "mod_depth", 100.0f } }, sr, 64);
    modded.mod.assign (1, 0.5f);
    EXPECT_NEAR (gainDb (modded, 1250.0, sr), -3.0, 0.3);
}
