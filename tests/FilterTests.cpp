// SPDX-License-Identifier: GPL-2.0-or-later
// 7g: Filter (SVF) and DJ Filter (Sweep, JB).
#include "NodeRunner.h"
#include "engine/blocks/Filter/FilterBlocks.h"
#include "engine/blocks/Filter/JbDjFilter.h"
#include "engine/blocks/Filter/JbLpfFilter.h"
#include "engine/blocks/Filter/PortedFilters.h"
#include "engine/graph/Engine.h"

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
                        NodeRunner r ("Multimode Filter", "", { { "cutoff_hz", 500.0f }, { "resonance", static_cast<float> (res * 100.0) }, { "mode", static_cast<float> (mode) }, { "slope", steep ? 1.0f : 0.0f } }, sr, 64);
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
    NodeRunner m ("Multimode Filter", "", { { "cutoff_hz", 500.0f }, { "resonance", 0.0f }, { "mod_depth", 2.0f } }, sr, 64);
    m.mod.assign (1, 1.0f);
    EXPECT_NEAR (gainDb (m, 2000.0, sr), -3.01, 0.05);

    // Mod above 1 is clamped (fan-in can sum past it); depth -1 oct -> 250 Hz
    NodeRunner down ("Multimode Filter", "", { { "cutoff_hz", 500.0f }, { "resonance", 0.0f }, { "mod_depth", -1.0f } }, sr, 64);
    down.mod.assign (1, 1.7f);
    EXPECT_NEAR (gainDb (down, 250.0, sr), -3.01, 0.05);

    // Tuba envelope at 0 dBFS (1.0) x env_amount -1 oct -> 250 Hz; at -30 dBFS half of it
    NodeRunner e ("Multimode Filter", "", { { "cutoff_hz", 500.0f }, { "resonance", 0.0f }, { "env_amount", -1.0f } }, sr, 64);
    e.analysis.envelope = 1.0f;
    EXPECT_NEAR (gainDb (e, 250.0, sr), -3.01, 0.05);
    NodeRunner half ("Multimode Filter", "", { { "cutoff_hz", 500.0f }, { "resonance", 0.0f }, { "env_amount", -2.0f } }, sr, 64);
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

    NodeRunner clean ("Multimode Filter", "", base, sr, 64);
    const auto loudIn = sine (100.0, sr, 24000, 0.8f);
    EXPECT_LT (highHarmonics (clean.run (loudIn), 100.0), 1.0e-4);

    auto drivenParams = base;
    drivenParams.push_back ({ "drive_db", 24.0f });
    NodeRunner driven ("Multimode Filter", "", drivenParams, sr, 64);
    const auto loud = driven.run (loudIn);
    EXPECT_GT (highHarmonics (loud, 100.0), 0.1);
    EXPECT_LT (rms (loud, 12000), rms (loudIn, 12000) * 0.5);  // squashed

    NodeRunner quiet ("Multimode Filter", "", drivenParams, sr, 64);
    const auto quietIn = sine (100.0, sr, 24000, 0.0005f);  // -66 dBFS: under the knee
    EXPECT_NEAR (20.0 * std::log10 (rms (quiet.run (quietIn), 12000) / rms (quietIn, 12000)), 0.0, 0.2);
}

TEST (DjFilter, CentreIsDryEdgesFilter)
{
    const double sr = 48000.0;
    EXPECT_DOUBLE_EQ (DjFilterBlock::lowpassHz (-1.0), 78.125);
    EXPECT_DOUBLE_EQ (DjFilterBlock::highpassHz (1.0), 5120.0);

    // The dead zone is the input exactly
    for (const float s : { 0.0f, 4.0f, -4.0f })
    {
        NodeRunner r ("DJ Filter", "Sweep", { { "sweep", s } }, sr, 64);
        const auto in = sine (40.0, sr, 4800);
        const auto out = r.run (in);
        for (std::size_t i = 0; i < in.size(); ++i)
            ASSERT_EQ (out[i], in[i]) << "sweep " << s;
    }

    // Left: lowpass falls to ~80 Hz; right: highpass rises to ~5 kHz (Pioneer DJM)
    NodeRunner lp ("DJ Filter", "Sweep", { { "sweep", -100.0f }, { "resonance", 0.0f } }, sr, 64);
    EXPECT_LT (gainDb (lp, 1000.0, sr), -40.0);
    NodeRunner hp ("DJ Filter", "Sweep", { { "sweep", 100.0f }, { "resonance", 0.0f } }, sr, 64);
    EXPECT_LT (gainDb (hp, 300.0, sr), -45.0);
    NodeRunner mid ("DJ Filter", "Sweep", { { "sweep", -50.0f }, { "resonance", 0.0f } }, sr, 64);
    EXPECT_NEAR (gainDb (mid, 1250.0, sr), -3.0, 0.3);  // 20 kHz x 2^-4 = 1250 Hz (HP at 10 Hz)

    // The mod inlet adds mod_depth x mod to the sweep: 0 - 100 % x 0.5 = sweep -50
    NodeRunner modded ("DJ Filter", "Sweep", { { "resonance", 0.0f }, { "mod_depth", -100.0f } }, sr, 64);
    modded.mod.assign (1, 0.5f);
    EXPECT_NEAR (gainDb (modded, 1250.0, sr), -3.0, 0.3);
}

//==============================================================================
// DJ Filter JB (jb.filtersweepstereo.rnbopat, 2026-12-10)
namespace
{
using Jb = JbDjFilterBlock;

double maxD2 (const std::vector<float>& v, std::size_t from = 0)
{
    double m = 0.0;
    for (std::size_t i = from + 2; i < v.size(); ++i)
        m = std::max (m, std::abs (static_cast<double> (v[i]) - 2.0 * static_cast<double> (v[i - 1]) + static_cast<double> (v[i - 2])));
    return m;
}
} // namespace

TEST (JbDjFilter, CutoffCurvesAndResonanceMatchThePatch)
{
    EXPECT_NEAR (Jb::lowpassHz (-1.0), 20.0, 0.01);
    EXPECT_NEAR (Jb::lowpassHz (-0.5), 283.75, 0.05);
    EXPECT_NEAR (Jb::lowpassHz (-0.2), 1602.46, 0.05);
    EXPECT_NEAR (Jb::lowpassHz (0.0), 5219.49, 0.05);
    EXPECT_NEAR (Jb::highpassHz (0.0), 20.0, 0.01);
    EXPECT_NEAR (Jb::highpassHz (0.2), 54.15, 0.01);
    EXPECT_NEAR (Jb::highpassHz (0.5), 283.75, 0.05);
    EXPECT_NEAR (Jb::highpassHz (1.0), 5219.49, 0.05);

    // RNBO svf~: q = clip (((1 - res) 1.2)^2, 0.001, 0.99), Q = 1 / q
    EXPECT_DOUBLE_EQ (Jb::patchQ (0.0), 1.0 / 0.99);  // res 0.10 clips
    EXPECT_NEAR (Jb::patchQ (-1.0), 1.0 / (0.66 * 1.2 * 0.66 * 1.2), 1.0e-12);
    EXPECT_NEAR (Jb::patchQ (1.0), 1.0 / 0.36, 1.0e-12);
    // 0 % Butterworth, 50 % the patch, 100 % its square (capped at 7.07), full suck Butterworth
    for (const double sw : { -1.0, -0.6, -0.1, 0.1, 0.5, 1.0 })
    {
        EXPECT_DOUBLE_EQ (Jb::effectiveQ (sw, 0.0, 0.0), Jb::butterworthQ);
        EXPECT_NEAR (Jb::effectiveQ (sw, 0.5, 0.0), Jb::patchQ (sw), 1.0e-12);
        EXPECT_NEAR (Jb::effectiveQ (sw, 1.0, 0.0), std::min (Jb::patchQ (sw) * Jb::patchQ (sw) / Jb::butterworthQ, Jb::maxQ), 1.0e-12);
        EXPECT_DOUBLE_EQ (Jb::effectiveQ (sw, 1.0, 1.0), Jb::butterworthQ);
    }
    EXPECT_DOUBLE_EQ (Jb::effectiveQ (1.0, 1.0, 0.0), Jb::maxQ);
    EXPECT_EQ (Jb::wetGain (0.02), 0.0);
    EXPECT_EQ (Jb::wetGain (-0.2), 1.0);
    EXPECT_NEAR (Jb::wetGain (0.11), 0.5, 1.0e-12);
}

TEST (JbDjFilter, CentreIsBitExactDryAndBranchesFilter)
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        for (const float sw : { 0.0f, 1.5f, -1.5f, 2.0f })
        {
            NodeRunner r ("DJ Filter", "JB", { { "sweep", sw }, { "resonance", 100.0f } }, sr, 64);
            const auto in = sine (40.0, sr, 4800);
            const auto out = r.run (in);
            for (std::size_t i = 0; i < in.size(); ++i)
                ASSERT_EQ (out[i], in[i]) << sr << " sweep " << sw;
        }
        NodeRunner lp ("DJ Filter", "JB", { { "sweep", -100.0f }, { "resonance", 0.0f } }, sr, 64);
        EXPECT_LT (gainDb (lp, 1000.0, sr), -60.0) << sr;
        NodeRunner hp ("DJ Filter", "JB", { { "sweep", 100.0f }, { "resonance", 0.0f } }, sr, 64);
        EXPECT_LT (gainDb (hp, 300.0, sr), -45.0) << sr;
        NodeRunner lpMid ("DJ Filter", "JB", { { "sweep", -50.0f }, { "resonance", 0.0f } }, sr, 64);
        EXPECT_NEAR (gainDb (lpMid, Jb::lowpassHz (-0.5), sr), -3.01, 0.15) << sr;
        NodeRunner hpMid ("DJ Filter", "JB", { { "sweep", 50.0f }, { "resonance", 0.0f } }, sr, 64);
        EXPECT_NEAR (gainDb (hpMid, Jb::highpassHz (0.5), sr), -3.01, 0.15) << sr;

        // Default resonance (50 %) is the patch: full high-pass peaks at Q 2.78 (+8.87 dB) at
        // its cutoff, full low-pass at 1.59 (+4.05 dB) with Bass suck off (20 Hz < 100 Hz)
        NodeRunner hpPatch ("DJ Filter", "JB", { { "sweep", 100.0f } }, sr, 64);
        EXPECT_NEAR (gainDb (hpPatch, Jb::highpassHz (1.0), sr), 20.0 * std::log10 (1.0 / 0.36), 0.15) << sr;
        NodeRunner lpPatch ("DJ Filter", "JB", { { "sweep", -60.0f }, { "bass_suck", 0.0f } }, sr, 64);
        EXPECT_NEAR (gainDb (lpPatch, Jb::lowpassHz (-0.6), sr), 20.0 * std::log10 (Jb::patchQ (-0.6)), 0.15) << sr;
    }
}

TEST (JbDjFilter, CrossfadeHasNoPassbandBoost)
{
    const double sr = 48000.0;
    for (const float sw : { -5.0f, -11.0f, -15.0f })
    {
        NodeRunner lp ("DJ Filter", "JB", { { "sweep", sw }, { "resonance", 0.0f } }, sr, 64);
        EXPECT_NEAR (gainDb (lp, 100.0, sr), 0.0, 0.15) << sw;
    }
    for (const float sw : { 5.0f, 11.0f, 15.0f })
    {
        NodeRunner hp ("DJ Filter", "JB", { { "sweep", sw }, { "resonance", 0.0f } }, sr, 64);
        EXPECT_NEAR (gainDb (hp, 1000.0, sr), 0.0, 0.15) << sw;
    }
}

TEST (JbDjFilter, BassSuckTamesLowCutoffLowpassResonance)
{
    const double sr = 48000.0;
    const double fcLow = Jb::lowpassHz (-0.7);  // 93 Hz: full suck
    NodeRunner full ("DJ Filter", "JB", { { "sweep", -70.0f }, { "resonance", 100.0f }, { "bass_suck", 0.0f } }, sr, 64);
    EXPECT_GT (gainDb (full, fcLow, sr), 3.0);
    EXPECT_NEAR (gainDb (full, fcLow, sr), 20.0 * std::log10 (Jb::effectiveQ (-0.7, 1.0, 0.0)), 0.15);
    NodeRunner sucked ("DJ Filter", "JB", { { "sweep", -70.0f }, { "resonance", 100.0f }, { "bass_suck", 100.0f } }, sr, 64);
    EXPECT_NEAR (gainDb (sucked, fcLow, sr), -3.01, 0.2);

    const double fcHigh = Jb::lowpassHz (-0.3);  // 894 Hz: above 400, no suck
    NodeRunner a ("DJ Filter", "JB", { { "sweep", -30.0f }, { "resonance", 100.0f }, { "bass_suck", 0.0f } }, sr, 64);
    NodeRunner b ("DJ Filter", "JB", { { "sweep", -30.0f }, { "resonance", 100.0f }, { "bass_suck", 100.0f } }, sr, 64);
    EXPECT_NEAR (gainDb (a, fcHigh, sr), gainDb (b, fcHigh, sr), 1.0e-6);

    // The high-pass has no suck
    NodeRunner h0 ("DJ Filter", "JB", { { "sweep", 80.0f }, { "bass_suck", 0.0f } }, sr, 64);
    NodeRunner h1 ("DJ Filter", "JB", { { "sweep", 80.0f }, { "bass_suck", 100.0f } }, sr, 64);
    EXPECT_NEAR (gainDb (h0, 2000.0, sr), gainDb (h1, 2000.0, sr), 1.0e-6);
}

TEST (JbDjFilter, ModInletAndStereo)
{
    const double sr = 48000.0;
    const auto in = sine (220.0, sr, 24000);
    for (const float depth : { 50.0f, -50.0f })
    {
        NodeRunner modded ("DJ Filter", "JB", { { "mod_depth", depth } }, sr, 64);
        modded.mod.assign (in.size(), 1.0f);
        NodeRunner knob ("DJ Filter", "JB", { { "sweep", depth } }, sr, 64);
        const auto a = modded.run (in), b = knob.run (in);
        for (std::size_t i = 0; i < in.size(); ++i)
            ASSERT_NEAR (a[i], b[i], 1.0e-6f) << depth << " " << i;
    }

    // Each channel of a stereo run equals a mono run of that channel alone
    const int n = 9600;
    const auto left = sine (110.0, sr, n), other = sine (523.0, sr, n, 0.4f);
    auto runOne = [&] (const std::vector<float>& l, const std::vector<float>* rIn, std::vector<float>& lOut, std::vector<float>& rOut)
    {
        auto node = BlockRegistry::getInstance().create ("DJ Filter", "JB");
        node->setParam (node->findParam ("sweep"), -40.0f);
        node->prepareNode (sr, n);
        const int ch = rIn != nullptr ? 2 : 1;
        ChannelBuffer inBuf, outBuf;
        inBuf.allocate (ch, n);
        outBuf.allocate (ch, n);
        std::copy (l.begin(), l.end(), inBuf.channel (0));
        if (rIn != nullptr)
            std::copy (rIn->begin(), rIn->end(), inBuf.channel (1));
        AudioPorts audio;
        audio.inputs[0] = &inBuf;
        audio.numInputs = 1;
        audio.outputs[0] = &outBuf;
        audio.numOutputs = 1;
        ControlPorts control;
        node->processNode (audio, control, n);
        lOut.assign (outBuf.channel (0), outBuf.channel (0) + n);
        rOut.assign (outBuf.channel (ch - 1), outBuf.channel (ch - 1) + n);
    };
    std::vector<float> sl, sr2, ml, mr, ol, orr;
    runOne (left, &other, sl, sr2);
    runOne (left, nullptr, ml, mr);
    runOne (other, nullptr, ol, orr);
    for (int i = 0; i < n; ++i)
    {
        const auto k = static_cast<std::size_t> (i);
        ASSERT_EQ (sl[k], ml[k]) << i;
        ASSERT_EQ (sr2[k], ol[k]) << i;
    }
}

TEST (JbDjFilter, CrossingTheCentreIsClickFree)
{
    // The knob turned from -100 % to +100 % over 2 s (block-rate steps through its 20 ms
    // glide) on a 200 Hz tone: the branches wake and reset under a zero wet gain, so the
    // output is never sharper than the tone itself. Also via the mod inlet at audio rate.
    const double sr = 48000.0;
    const int len = static_cast<int> (2.0 * sr), block = 64;
    const auto in = sine (200.0, sr, len);
    for (const float res : { 0.0f, 50.0f })
    {
        NodeRunner r ("DJ Filter", "JB", { { "sweep", -100.0f }, { "resonance", res } }, sr, block);
        std::vector<float> out;
        for (int pos = 0; pos < len; pos += block)
        {
            r.set ("sweep", -100.0f + 200.0f * static_cast<float> (pos) / static_cast<float> (len));
            const std::vector<float> chunk (in.begin() + pos, in.begin() + pos + block);
            const auto o = r.run (chunk);
            out.insert (out.end(), o.begin(), o.end());
        }
        EXPECT_LT (maxD2 (out), 1.5 * maxD2 (in)) << "res " << res;

        // Mod inlet: sweep 0, mod depth -100 %, the mod rising 0 -> 1 then back
        NodeRunner m ("DJ Filter", "JB", { { "mod_depth", -100.0f }, { "resonance", res } }, sr, block);
        m.mod.resize (in.size());
        for (std::size_t i = 0; i < in.size(); ++i)
            m.mod[i] = 1.0f - std::abs (2.0f * static_cast<float> (i) / static_cast<float> (len) - 1.0f);
        EXPECT_LT (maxD2 (m.run (in)), 1.5 * maxD2 (in)) << "res " << res;
    }
}

//==============================================================================
// 7g2: the ported variants. Small signals (-66 dBFS) keep their saturators linear, so each
// must match its linearised analog loop (bilinear at the 2x rate) within 0.2 dB.
namespace
{
/** s at the oversampled rate (TPT integrators, prewarped at the cutoff). */
std::complex<double> sAt (double f, double fc, double sr)
{
    const double os = sr * PortedFilterBlock::oversampling;
    return { 0.0, std::tan (pi * f / os) / std::tan (pi * fc / os) };
}

/** Res comp's gain for a linear loop h (analog, cutoff at w = 1): a dense log scan for the
    peak (capped like the block), a straight dB blend between unity passband and 0 dB peak. */
template <typename Response>
double resCompGain (Response h, double passbandLossDb, double comp)
{
    double peak = 0.0;
    for (int i = 0; i <= 200000; ++i)
        peak = std::max (peak, std::abs (h (std::complex<double> (0.0, std::pow (10.0, -3.0 + 4.5 * i / 200000.0)))));
    const double peakDb = std::min (20.0 * std::log10 (peak), PortedFilterBlock::peakCapDb);
    return std::pow (10.0, 0.05 * ((1.0 - comp) * passbandLossDb - comp * peakDb));
}

double portedGainDb (const char* variant, std::vector<std::pair<const char*, float>> params, double f, double sr)
{
    params.push_back ({ "width", 0.0f });
    NodeRunner r ("Filter", variant, params, sr, 64, 2);
    const auto in = sine (f, sr, static_cast<int> (sr / 2), 0.0005f);
    const auto out = r.run (in);
    return 20.0 * std::log10 (rms (out, out.size() / 2) / rms (in, in.size() / 2));
}
} // namespace

TEST (Filter, DualSvfMatchesItsLinearLoop)
{
    const double sr = 48000.0, fc = 600.0;
    for (const double res : { 0.0, 0.6 })
        for (const double r : { 0.5, 1.064 })
            for (const double comp : { 0.0, 0.25, 1.0 })
            {
                const double k = 4.0 * r * r * res;
                const auto loop = [&] (std::complex<double> s)
                {
                    const auto g = 1.0 / (s * s + 2.0 * r * s + 1.0);
                    return g * g / (1.0 + k * g * g);
                };
                const double makeup = resCompGain (loop, 20.0 * std::log10 (1.0 + k), comp);
                for (const double f : { 100.0, 300.0, 600.0, 1200.0, 2400.0 })
                {
                    const double expected = 20.0 * std::log10 (std::abs (loop (sAt (f, fc, sr))) * makeup);
                    if (expected < -60.0)
                        continue;
                    EXPECT_NEAR (portedGainDb ("Dual-SVF", { { "cutoff_hz", static_cast<float> (fc) }, { "resonance", static_cast<float> (res * 100.0) }, { "damping", static_cast<float> (r) }, { "drive_db", 0.0f }, { "res_comp", static_cast<float> (comp * 100.0) } }, f, sr), expected, 0.2)
                        << "res " << res << ", r " << r << ", comp " << comp << ", " << f << " Hz";
                }
            }
}

TEST (Filter, OtaPoleMixingMatchesItsLinearLoop)
{
    // Shape 0 / 33.3 / 66.7 / 100 % = LP4, LP2, BP2, HP2
    const double sr = 48000.0, fc = 600.0;
    for (const double res : { 0.0, 0.6 })
        for (const double shape : { 0.0, 1.0 / 3.0, 2.0 / 3.0, 1.0 })
            for (const double f : { 100.0, 300.0, 600.0, 1200.0, 2400.0 })
            {
                const auto g = 1.0 / (1.0 + sAt (f, fc, sr));
                const double k = 4.0 * res;
                double c0 = 0, c1 = 0, c2 = 0, c4 = 0;
                const double m = shape * 3.0;
                if (m < 1.0 - 1e-9) { c2 = m; c4 = 1.0 - m; }
                else if (m < 2.0 - 1e-9) { c1 = 2.0 * (m - 1.0); c2 = 1.0 - 3.0 * (m - 1.0); }
                else { c0 = m - 2.0; c1 = 2.0 - 4.0 * (m - 2.0); c2 = -2.0 + 3.0 * (m - 2.0); }
                const auto u = 1.0 / (1.0 + k * g * g * g * g);
                const auto lp4 = [k] (std::complex<double> s)
                {
                    const auto p = 1.0 / std::pow (s + 1.0, 4);
                    return p / (1.0 + k * p);
                };
                const double makeup = std::pow (resCompGain (lp4, 20.0 * std::log10 (1.0 + k), 0.25), std::clamp (1.0 - 0.5 * m, 0.0, 1.0));
                const double expected = 20.0 * std::log10 (std::abs ((c0 + c1 * g + c2 * g * g + c4 * g * g * g * g) * u) * makeup);
                if (expected < -60.0)
                    continue;
                EXPECT_NEAR (portedGainDb ("OTA", { { "cutoff_hz", static_cast<float> (fc) }, { "resonance", static_cast<float> (res * 100.0) }, { "shape", static_cast<float> (shape * 100.0) }, { "drive_db", 0.0f } }, f, sr), expected, 0.2)
                    << "res " << res << ", shape " << shape << ", " << f << " Hz";
            }
}

TEST (Filter, SallenKeyMatchesItsLinearLoopAndDiodesBoundIt)
{
    const double sr = 48000.0, fc = 600.0;
    for (const double res : { 0.0, 0.7 })
        for (const double f : { 100.0, 300.0, 600.0, 1200.0, 2400.0 })
        {
            const auto g = 1.0 / (1.0 + sAt (f, fc, sr));
            const double a = 2.05 * res;  // diode feedback slope at small signals: a (0.25 + 0.75)
            const double makeup = resCompGain ([a] (std::complex<double> s) { return 1.0 / (s * s + (2.0 - a) * s + 1.0); }, 0.0, 0.25);
            const double expected = 20.0 * std::log10 (std::abs (g * g / (1.0 - a * g + a * g * g)) * makeup);
            EXPECT_NEAR (portedGainDb ("Sallen-Key", { { "cutoff_hz", static_cast<float> (fc) }, { "resonance", static_cast<float> (res * 100.0) } }, f, sr), expected, 0.2)
                << "res " << res << ", " << f << " Hz";
        }

    // Full resonance and drive on a loud note: the diodes keep the scream bounded
    NodeRunner loud ("Filter", "Sallen-Key", { { "cutoff_hz", 300.0f }, { "resonance", 100.0f }, { "drive_db", 24.0f } }, sr, 64, 2);
    float peak = 0.0f;
    for (const float v : loud.run (sine (110.0, sr, 48000, 0.9f)))
        peak = std::max (peak, std::abs (v));
    EXPECT_LT (peak, 2.0f);
    EXPECT_GT (peak, 0.05f);
}

TEST (Filter, PortedWidthCancelsInMono)
{
    // Width adds a side signal only: (L + R) / 2 at 100 % equals the plain filter (width 0)
    const double sr = 48000.0;
    for (const char* variant : { "Dual-SVF", "OTA", "Sallen-Key" })
    {
        const auto in = sine (220.0, sr, 24000, 0.3f);
        NodeRunner plain ("Filter", variant, { { "width", 0.0f } }, sr, 64, 2);
        const auto ref = plain.run (in);
        NodeRunner wide ("Filter", variant, { { "width", 100.0f } }, sr, 64, 2);
        const auto l = wide.run (in);
        double side = 0.0;
        for (std::size_t i = 0; i < in.size(); ++i)
        {
            ASSERT_NEAR (0.5f * (l[i] + wide.right[i]), ref[i], 1.0e-5f) << variant << ", sample " << i;
            side = std::max (side, static_cast<double> (std::abs (l[i] - wide.right[i])));
        }
        EXPECT_GT (side, 0.01) << variant << ": width makes L and R differ";
    }
}

TEST (Filter, VariantSwapMonoToStereoIsSmooth)
{
    // Multimode Filter (mono out here) -> Filter Dual-SVF (stereo out) under a kept Delay: the
    // delay's input widens from mono to stereo mid-run; no step, nothing blows up
    const auto rigWith = [] (const char* type, const char* variant)
    {
        RigDescription rig;
        rig.nodes = { { "in", "Input", "", { { "hpf_hz", 0.0f } } }, { "filter", type, variant, { { "cutoff_hz", 2000.0f }, { "resonance", 0.0f }, { "drive_db", 0.0f } } },
                      { "delay", "Delay", "Digital", { { "mix", 30.0f } } }, { "out", "Output", "", {} } };
        rig.cords = { { "in", "filter", 0, 0 }, { "filter", "delay", 0, 0 }, { "delay", "out", 0, 0 } };
        return rig;
    };
    Engine engine;
    engine.prepare (48000.0, 64);
    const auto in = sine (110.0, 48000.0, 48000, 0.3f);
    std::vector<float> outL (in.size()), outR (in.size());
    const auto render = [&]
    {
        for (std::size_t pos = 0; pos < in.size(); pos += 64)
        {
            const float* ins[] = { in.data() + pos };
            float* outs[] = { outL.data() + pos, outR.data() + pos };
            engine.process (ins, 1, outs, 2, 64);
        }
    };
    ASSERT_EQ (engine.setRigNow (rigWith ("Multimode Filter", "")), "");
    render();
    ASSERT_EQ (engine.setRigNow (rigWith ("Filter", "Dual-SVF")), "");
    render();
    float worst = 0.0f, level = 0.0f;
    for (std::size_t i = 1; i < in.size(); ++i)
    {
        ASSERT_TRUE (std::isfinite (outL[i]) && std::isfinite (outR[i]));
        worst = std::max ({ worst, std::abs (outL[i] - outL[i - 1]), std::abs (outR[i] - outR[i - 1]) });
        level = std::max (level, std::abs (outL[i]));
    }
    EXPECT_LT (worst, 0.03f);  // the sine itself moves ~0.004 a sample; a step would be ~0.3
    EXPECT_GT (level, 0.2f);
}

//==============================================================================
// JB LPF (jb.lpf.gendsp): two Cytomic SVF stages, each scaled by min (1, 1/Q)^comp, at the
// base rate. Linear, so it must match the bilinear-mapped prototype
// H(s) = (rc / (s^2 + s/Q + 1))^2.
namespace
{
double jbAnalyticDb (double f, double fc, double q, double comp, double sr)
{
    const std::complex<double> s (0.0, std::tan (pi * f / sr) / std::tan (pi * fc / sr));
    const double rc = std::pow (std::min (1.0, 1.0 / q), comp);
    const auto stage = rc / (s * s + s / q + 1.0);
    return 20.0 * std::log10 (std::abs (stage * stage));
}

double jbGainDb (std::vector<std::pair<const char*, float>> params, double f, double sr)
{
    NodeRunner r ("Filter", "JB LPF", params, sr, 64);
    return gainDb (r, f, sr);
}
} // namespace

TEST (Filter, JbLpfResonanceCurveAndTaper)
{
    EXPECT_NEAR (JbLpfFilter::resonanceToQ (0.0), JbLpfFilter::qMin, 1.0e-12);
    EXPECT_NEAR (JbLpfFilter::resonanceToQ (1.0), 6.0, 1.0e-9);
    EXPECT_NEAR (JbLpfFilter::resonanceToQ (0.5), JbLpfFilter::qMin * std::pow (6.0 / JbLpfFilter::qMin, std::pow (0.5, 2.2)), 1.0e-12);
    for (int i = 1; i <= 100; ++i)
        EXPECT_GT (JbLpfFilter::resonanceToQ (i * 0.01), JbLpfFilter::resonanceToQ ((i - 1) * 0.01));
    // The source's raw-knob taper (kept for reference)
    EXPECT_NEAR (JbLpfFilter::mf101sCutoffHz (0.0), 6.0, 1.0e-9);
    EXPECT_NEAR (JbLpfFilter::mf101sCutoffHz (0.5), std::pow (1.93, -5.0) * 9694.0 + 6.0, 1.0e-9);  // 368.007 Hz
    EXPECT_NEAR (JbLpfFilter::mf101sCutoffHz (1.0), 9700.0, 1.0e-9);
}

TEST (Filter, JbLpfMatchesAnalyticResponse)
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
        for (const double fc : { 500.0, 2000.0 })
            for (const double res : { 0.0, 0.25, 0.75, 1.0 })
                for (const double comp : { 0.0, 0.5, 1.0 })
                    for (const double f : { 100.0, 300.0, 500.0, 1000.0, 2000.0, 4000.0 })
                    {
                        const double q = JbLpfFilter::resonanceToQ (res);
                        const double expected = jbAnalyticDb (f, fc, q, comp, sr);
                        if (expected < -60.0)
                            continue;
                        EXPECT_NEAR (jbGainDb ({ { "cutoff_hz", static_cast<float> (fc) }, { "resonance", static_cast<float> (res * 100.0) }, { "res_comp", static_cast<float> (comp * 100.0) } }, f, sr), expected, 0.2)
                            << sr << " Hz, fc " << fc << ", res " << res << ", comp " << comp << ", " << f << " Hz";
                    }
}

TEST (Filter, JbLpfResCompHoldsThePeakOrTheLows)
{
    // Q 6 at resonance 100 %: full comp holds the peak at fc at 0 dB and drops the lows by
    // 40 log10 (Q); no comp keeps the lows at unity and the peak rises by 40 log10 (Q)
    const double sr = 48000.0, fc = 1000.0, q = 6.0;
    const std::vector<std::pair<const char*, float>> base { { "cutoff_hz", 1000.0f }, { "resonance", 100.0f } };
    auto with = [&] (float comp)
    {
        auto p = base;
        p.push_back ({ "res_comp", comp });
        return p;
    };
    EXPECT_NEAR (jbGainDb (with (100.0f), fc, sr), 0.0, 0.25);
    EXPECT_NEAR (jbGainDb (with (100.0f), 100.0, sr), jbAnalyticDb (100.0, fc, q, 1.0, sr), 0.2);
    EXPECT_LT (jbGainDb (with (100.0f), 100.0, sr), -30.0);
    EXPECT_NEAR (jbGainDb (with (0.0f), 100.0, sr), jbAnalyticDb (100.0, fc, q, 0.0, sr), 0.2);
    EXPECT_GT (jbGainDb (with (0.0f), 100.0, sr), -0.5);
    EXPECT_NEAR (jbGainDb (with (0.0f), fc, sr), 40.0 * std::log10 (q), 0.25);
    // Half comp is half way in dB
    EXPECT_NEAR (jbGainDb (with (50.0f), fc, sr), 20.0 * std::log10 (q), 0.25);
}

TEST (Filter, JbLpfBassSuckRollsResonanceOffOnLowCutoffs)
{
    const double sr = 48000.0, q = 6.0, q0 = JbLpfFilter::qMin;
    const auto at = [&] (float cutoff, float suck, double f)
    {
        return jbGainDb ({ { "cutoff_hz", cutoff }, { "resonance", 100.0f }, { "bass_suck", suck } }, f, sr);
    };
    // Full suck at 100 Hz: Butterworth stages, -6.02 dB at the cutoff, flat below
    EXPECT_NEAR (at (100.0f, 100.0f, 100.0), -6.02, 0.2);
    EXPECT_NEAR (at (100.0f, 100.0f, 24.0), 0.0, 0.2);
    // Midway (250 Hz): smootheststep (0.5) = 0.5 of the excess Q removed
    const double qMid = q - (q - q0) * 0.5;
    EXPECT_NEAR (at (250.0f, 100.0f, 250.0), jbAnalyticDb (250.0, 250.0, qMid, 1.0, sr), 0.2);
    EXPECT_NEAR (at (250.0f, 100.0f, 100.0), jbAnalyticDb (100.0, 250.0, qMid, 1.0, sr), 0.2);
    // 400 Hz and up: full resonance (peak held at 0 dB)
    EXPECT_NEAR (at (400.0f, 100.0f, 400.0), 0.0, 0.25);
    EXPECT_NEAR (at (400.0f, 100.0f, 100.0), jbAnalyticDb (100.0, 400.0, q, 1.0, sr), 0.2);
    // No suck: full resonance even at 100 Hz; half suck: half the excess Q
    EXPECT_NEAR (at (100.0f, 0.0f, 24.0), jbAnalyticDb (24.0, 100.0, q, 1.0, sr), 0.2);
    EXPECT_NEAR (at (100.0f, 0.0f, 100.0), 0.0, 0.25);
    EXPECT_NEAR (at (100.0f, 50.0f, 24.0), jbAnalyticDb (24.0, 100.0, q - (q - q0) * 0.5, 1.0, sr), 0.2);
    EXPECT_NEAR (JbLpfFilter::effectiveQ (250.0, q, 1.0), qMid, 1.0e-12);
    EXPECT_NEAR (JbLpfFilter::effectiveQ (90.0, q, 1.0), q0, 1.0e-12);
    EXPECT_NEAR (JbLpfFilter::effectiveQ (500.0, q, 1.0), q, 1.0e-12);
}

TEST (Filter, JbLpfModAndEnvelopeMoveTheCutoff)
{
    // Resonance 0: -6.02 dB at the cutoff. 500 Hz, mod 1 x +2 oct -> 2 kHz
    const double sr = 48000.0;
    NodeRunner m ("Filter", "JB LPF", { { "cutoff_hz", 500.0f }, { "resonance", 0.0f }, { "mod_depth", 2.0f } }, sr, 64);
    m.mod.assign (1, 1.0f);
    EXPECT_NEAR (gainDb (m, 2000.0, sr), -6.02, 0.2);
    // Tuba envelope at 0 dBFS x env_amount -1 oct -> 250 Hz
    NodeRunner e ("Filter", "JB LPF", { { "cutoff_hz", 500.0f }, { "resonance", 0.0f }, { "env_amount", -1.0f } }, sr, 64);
    e.analysis.envelope = 1.0f;
    EXPECT_NEAR (gainDb (e, 250.0, sr), -6.02, 0.2);
    // Stereo in -> stereo out, each channel filtered alike
    NodeRunner st ("Filter", "JB LPF", { { "cutoff_hz", 500.0f } }, sr, 64, 2);
    const auto in = sine (500.0, sr, 24000);
    const auto l = st.run (in);
    for (std::size_t i = 0; i < l.size(); ++i)
        ASSERT_NEAR (l[i], st.right[i], 1.0e-6f);
}

TEST (Filter, PortedResCompAndBassSuck)
{
    // Small signals (linear loops). Res comp 0 %: the passband (fc / 16) back at unity;
    // 100 %: the highest point of the response at 0 dB
    const double sr = 48000.0, fc = 1600.0;
    for (const char* variant : { "Dual-SVF", "OTA", "Sallen-Key" })
    {
        const std::vector<std::pair<const char*, float>> base { { "cutoff_hz", static_cast<float> (fc) }, { "resonance", 70.0f }, { "drive_db", 0.0f } };
        auto with = [&] (const char* id, float v, std::vector<std::pair<const char*, float>> p)
        {
            p.push_back ({ id, v });
            return p;
        };
        EXPECT_NEAR (portedGainDb (variant, with ("res_comp", 0.0f, base), fc / 16.0, sr), 0.0, 0.3) << variant;
        double highest = -100.0;
        for (double f = fc * 0.5; f < fc * 1.5; f *= 1.01)
            highest = std::max (highest, portedGainDb (variant, with ("res_comp", 100.0f, base), f, sr));
        EXPECT_NEAR (highest, 0.0, 0.3) << variant;
        EXPECT_LT (portedGainDb (variant, with ("res_comp", 100.0f, base), fc / 16.0, sr), -3.0) << variant;

        // Bass suck: at a 100 Hz cutoff, full suck = resonance 0 (whatever the resonance);
        // at 400 Hz it does nothing; 0 % (the default) changes nothing anywhere
        const std::vector<std::pair<const char*, float>> low { { "cutoff_hz", 100.0f }, { "resonance", 70.0f }, { "drive_db", 0.0f } };
        const std::vector<std::pair<const char*, float>> flat { { "cutoff_hz", 100.0f }, { "resonance", 0.0f }, { "drive_db", 0.0f } };
        EXPECT_NEAR (portedGainDb (variant, with ("bass_suck", 100.0f, low), 100.0, sr), portedGainDb (variant, flat, 100.0, sr), 0.05) << variant;
        EXPECT_GT (std::abs (portedGainDb (variant, low, 100.0, sr) - portedGainDb (variant, flat, 100.0, sr)), 1.0) << variant;
        const std::vector<std::pair<const char*, float>> mid { { "cutoff_hz", 400.0f }, { "resonance", 70.0f }, { "drive_db", 0.0f } };
        EXPECT_NEAR (portedGainDb (variant, with ("bass_suck", 100.0f, mid), 400.0, sr), portedGainDb (variant, mid, 400.0, sr), 0.05) << variant;
    }
}


TEST (Filter, CompSourceCrossfadesPreAndPostSuck)
{
    // Resonance up, Bass suck and Res comp 100 %, cutoff 100 Hz (all of the suck): Post-suck
    // compensates the rolled-off resonance (nothing: the lows at unity), Pre-suck the user's
    const double sr = 48000.0;
    const auto jb = [&] (float source)
    {
        return jbGainDb ({ { "cutoff_hz", 100.0f }, { "resonance", 100.0f }, { "comp_source", source } }, 24.0, sr);
    };
    const double butter = jbAnalyticDb (24.0, 100.0, JbLpfFilter::qMin, 0.0, sr);
    EXPECT_NEAR (jb (0.0f), butter, 0.2);
    EXPECT_NEAR (jb (100.0f), butter - 40.0 * std::log10 (6.0), 0.2);
    // A crossfade in dB between them
    EXPECT_NEAR (jb (50.0f), butter - 20.0 * std::log10 (6.0), 0.2);
    EXPECT_NEAR (jb (25.0f), butter - 10.0 * std::log10 (6.0), 0.2);
    // From 400 Hz up there's nothing to suck: both the same
    EXPECT_NEAR (jbGainDb ({ { "cutoff_hz", 500.0f }, { "resonance", 100.0f }, { "comp_source", 100.0f } }, 100.0, sr),
                 jbGainDb ({ { "cutoff_hz", 500.0f }, { "resonance", 100.0f }, { "comp_source", 0.0f } }, 100.0, sr), 0.01);

    for (const char* variant : { "Dual-SVF", "OTA", "Sallen-Key" })
    {
        const auto at = [&] (std::vector<std::pair<const char*, float>> p) { return portedGainDb (variant, p, 24.0, sr); };
        const double flat = at ({ { "cutoff_hz", 100.0f }, { "resonance", 0.0f }, { "drive_db", 0.0f } });
        const std::vector<std::pair<const char*, float>> base { { "cutoff_hz", 100.0f }, { "resonance", 70.0f }, { "drive_db", 0.0f }, { "bass_suck", 100.0f }, { "res_comp", 100.0f } };
        auto with = [&] (float source)
        {
            auto p = base;
            p.push_back ({ "comp_source", source });
            return p;
        };
        // The resonance-70 % loop's full Res comp (its peak to 0 dB)
        double peakComp = 0.0;
        if (std::string (variant) == "Dual-SVF")
            peakComp = resCompGain ([] (std::complex<double> s) { const auto g = 1.0 / (s * s + 1.4 * s + 1.0); return g * g / (1.0 + 4.0 * 0.49 * 0.7 * g * g); }, 0.0, 1.0);
        else if (std::string (variant) == "OTA")
            peakComp = resCompGain ([] (std::complex<double> s) { const auto p = 1.0 / std::pow (s + 1.0, 4); return p / (1.0 + 2.8 * p); }, 0.0, 1.0);
        else
            peakComp = resCompGain ([] (std::complex<double> s) { return 1.0 / (s * s + (2.0 - 2.05 * 0.7) * s + 1.0); }, 0.0, 1.0);
        EXPECT_NEAR (at (with (0.0f)), flat, 0.1) << variant;
        EXPECT_NEAR (at (with (100.0f)), flat + 20.0 * std::log10 (peakComp), 0.3) << variant;
        EXPECT_NEAR (at (with (50.0f)), flat + 10.0 * std::log10 (peakComp), 0.3) << variant;
    }
}

TEST (Filter, CompSourceChangeIsSmooth)
{
    // Jumping Comp source 0 -> 100 % moves the level by ~31 dB here: it must glide, not step
    const double sr = 48000.0;
    for (const char* variant : { "JB LPF", "Dual-SVF" })
    {
        std::vector<std::pair<const char*, float>> params { { "cutoff_hz", 100.0f }, { "resonance", 100.0f }, { "bass_suck", 100.0f }, { "res_comp", 100.0f } };
        if (std::string (variant) != "JB LPF")
            params.push_back ({ "drive_db", 0.0f });
        NodeRunner r ("Filter", variant, params, sr, 64, 2);
        const auto in = sine (40.0, sr, 24000);
        const auto a = r.run (in);
        r.set ("comp_source", 100.0f);
        const auto b = r.run (in);
        const auto maxStep = [] (const std::vector<float>& v, std::size_t from)
        {
            float m = 0.0f;
            for (std::size_t i = from + 2; i < v.size(); ++i)
                m = std::max (m, std::abs (v[i] - 2.0f * v[i - 1] + v[i - 2]));
            return m;
        };
        EXPECT_LT (maxStep (b, 0), 2.0f * maxStep (a, 12000)) << variant;
    }
}


//==============================================================================
// Phase Rotator: phaserotate_gendsp.txt, a Cytomic SVF allpass.
namespace
{
/** Steady-state complex response at f: Hann-windowed single-bin DFT of the output over the
    input's, over the last second of 1.5 s. */
std::complex<double> rotatorResponse (double fc, double q, double f, double sr)
{
    NodeRunner r ("Phase Rotator", "", { { "freq_hz", static_cast<float> (fc) }, { "q", static_cast<float> (q) } }, sr, 64);
    const int len = static_cast<int> (sr * 1.5), from = static_cast<int> (sr * 0.5);
    const auto in = sine (f, sr, len);
    const auto out = r.run (in);
    std::complex<double> a, b;
    for (int i = from; i < len; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * pi * (i - from) / (len - from));
        const auto e = std::polar (w, -2.0 * pi * f * i / sr);
        a += static_cast<double> (out[static_cast<std::size_t> (i)]) * e;
        b += static_cast<double> (in[static_cast<std::size_t> (i)]) * e;
    }
    return a / b;
}

/** The bilinear-mapped prototype (s^2 - s/Q + 1) / (s^2 + s/Q + 1). */
std::complex<double> rotatorAnalytic (double fc, double q, double f, double sr)
{
    const std::complex<double> s (0.0, std::tan (pi * f / sr) / std::tan (pi * fc / sr));
    return (s * s - s / q + 1.0) / (s * s + s / q + 1.0);
}
} // namespace

TEST (Filter, PhaseRotatorUnityMagnitude)
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
        for (const double fc : { 80.0, 220.0, 1500.0 })
            for (const double q : { 0.5, 1.0, 3.7, 20.5 })
                for (const double f : { 40.0, 110.0, 220.0, 500.0, 1500.0, 5000.0 })
                    EXPECT_NEAR (20.0 * std::log10 (std::abs (rotatorResponse (fc, q, f, sr))), 0.0, 0.05)
                        << sr << " Hz, fc " << fc << ", Q " << q << ", " << f << " Hz";
}

TEST (Filter, PhaseRotatorMatchesAnalyticPhase)
{
    const double sr = 48000.0;
    for (const double q : { 0.5, 3.7 })
        for (const double f : { 55.0, 110.0, 220.0, 440.0, 880.0 })
        {
            const double measured = std::arg (rotatorResponse (220.0, q, f, sr) / rotatorAnalytic (220.0, q, f, sr));
            EXPECT_NEAR (measured * 180.0 / pi, 0.0, 0.5) << "Q " << q << ", " << f << " Hz";
        }
    // Exact polarity inversion at Freq
    EXPECT_NEAR (std::abs (std::arg (rotatorResponse (220.0, 3.7, 220.0, sr))) * 180.0 / pi, 180.0, 0.5);
}

TEST (Filter, PhaseRotatorMatchesGendspReference)
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
        for (const auto& [fcF, in3] : { std::pair { 220.0f, 0.16f }, std::pair { 1000.0f, 0.5f } })
        {
            const float qF = in3 * 20.0f + 0.5f;
            NodeRunner r ("Phase Rotator", "", { { "freq_hz", fcF }, { "q", qF } }, sr, 333);
            const int len = static_cast<int> (sr / 4);
            std::vector<float> in (static_cast<std::size_t> (len), 0.0f);
            in[0] = 1.0f;
            for (int i = len / 8; i < len; ++i)  // a 220 Hz sawtooth after the impulse
                in[static_cast<std::size_t> (i)] = 0.5f * static_cast<float> (2.0 * std::fmod (220.0 * i / sr, 1.0) - 1.0);
            const auto out = r.run (in);

            // phaserotate_gendsp.txt, word for word
            const double cf = static_cast<double> (fcF), q = static_cast<double> (qF);
            double y0 = 0.0, y1 = 0.0, worst = 0.0;
            for (int i = 0; i < len; ++i)
            {
                const double xin = static_cast<double> (in[static_cast<std::size_t> (i)]);
                const double g = std::tan (cf * pi / sr);
                const double rr = 1.0 / q;
                const double a1 = 1.0 / (1.0 + g * (g + rr));
                const double a2 = g * a1;
                const double a3 = g * a2;
                const double v3 = xin - y1;
                const double v1 = a1 * y0 + a2 * v3;
                const double v2 = y1 + a2 * y0 + a3 * v3;
                y0 = 2.0 * v1 - y0;
                y1 = 2.0 * v2 - y1;
                const double lp = v2, bp = v1, hp = xin - rr * v1 - v2;
                worst = std::max (worst, std::abs (lp + hp - rr * bp - static_cast<double> (out[static_cast<std::size_t> (i)])));
            }
            EXPECT_LT (worst, 1.0e-5) << sr << " Hz, fc " << cf;
        }
}

TEST (Filter, PhaseRotatorStereoChannelsAreIndependent)
{
    const double sr = 48000.0;
    const int n = 4800;
    auto make = [&]
    {
        auto node = BlockRegistry::getInstance().create ("Phase Rotator", "");
        node->prepareNode (sr, n);
        return node;
    };
    const auto left = sine (110.0, sr, n), other = sine (523.0, sr, n, 0.4f);

    // Each channel of a stereo run equals a mono run of that channel alone
    auto runOne = [&] (const std::vector<float>& l, const std::vector<float>* rIn, std::vector<float>& lOut, std::vector<float>& rOut)
    {
        auto node = make();
        const int ch = rIn != nullptr ? 2 : 1;
        ChannelBuffer inBuf, outBuf;
        inBuf.allocate (ch, n);
        outBuf.allocate (ch, n);
        std::copy (l.begin(), l.end(), inBuf.channel (0));
        if (rIn != nullptr)
            std::copy (rIn->begin(), rIn->end(), inBuf.channel (1));
        AudioPorts audio;
        audio.inputs[0] = &inBuf;
        audio.numInputs = 1;
        audio.outputs[0] = &outBuf;
        audio.numOutputs = 1;
        ControlPorts control;
        node->processNode (audio, control, n);
        lOut.assign (outBuf.channel (0), outBuf.channel (0) + n);
        rOut.assign (outBuf.channel (ch - 1), outBuf.channel (ch - 1) + n);
    };
    std::vector<float> sl, sr2, ml, mr, ol, orr, il, ir;
    runOne (left, &other, sl, sr2);
    runOne (left, nullptr, ml, mr);
    runOne (other, nullptr, ol, orr);
    runOne (left, &left, il, ir);
    for (int i = 0; i < n; ++i)
    {
        const auto k = static_cast<std::size_t> (i);
        ASSERT_EQ (sl[k], ml[k]) << i;
        ASSERT_EQ (sr2[k], ol[k]) << i;
        ASSERT_NEAR (il[k], ir[k], 1.0e-6f) << i;
    }
}

TEST (Filter, PhaseRotatorFreqAndQChangesAreSmooth)
{
    // A jump of Freq 80 Hz -> 2 kHz and Q 0.5 -> 20.5 on a 110 Hz tone glides (20 ms log
    // smoothing). The tone's phase turns a full cycle during the glide, which bends its pitch
    // up for a moment (~2.3x the steady second difference); a step would be thousands of times.
    const double sr = 48000.0;
    NodeRunner r ("Phase Rotator", "", { { "freq_hz", 80.0f }, { "q", 0.5f } }, sr, 64);
    const auto in = sine (110.0, sr, static_cast<int> (sr));
    const auto steady = r.run (in);
    r.set ("freq_hz", 2000.0f);
    r.set ("q", 20.5f);
    const auto moved = r.run (in);
    auto maxD2 = [] (const std::vector<float>& v, std::size_t from)
    {
        double m = 0.0;
        for (std::size_t i = from + 2; i < v.size(); ++i)
            m = std::max (m, std::abs (static_cast<double> (v[i]) - 2.0 * static_cast<double> (v[i - 1]) + static_cast<double> (v[i - 2])));
        return m;
    };
    EXPECT_LT (maxD2 (moved, 0), 4.0 * maxD2 (steady, steady.size() / 2));
}
