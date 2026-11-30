// SPDX-License-Identifier: GPL-2.0-or-later
// EQ against its analytic curve (PLAN.md §7: ±0.1 dB) and Overdrive behaviour.
#include "engine/graph/BlockRegistry.h"

#include <gtest/gtest.h>

#include <cmath>
#include <complex>
#include <random>
#include <string>
#include <vector>

using namespace tubarig;

namespace
{
constexpr double pi = 3.141592653589793;

/** Runs one node directly (no Input/Output blocks), mono. */
class NodeRunner
{
public:
    NodeRunner (const char* type, const char* variant, std::vector<std::pair<const char*, float>> params, double sr, int maxBlock)
        : maxBlockSize (maxBlock)
    {
        node = BlockRegistry::getInstance().create (type, variant);
        EXPECT_NE (node, nullptr);
        for (const auto& [id, value] : params)
        {
            const int index = node->findParam (id);
            EXPECT_GE (index, 0) << id;
            node->setParam (index, value);
        }
        node->prepareNode (sr, maxBlock);
        inBuf.allocate (1, maxBlock);
        outBuf.allocate (1, maxBlock);
    }

    std::vector<float> run (const std::vector<float>& input)
    {
        std::vector<float> out (input.size());
        ControlPorts control;
        for (std::size_t pos = 0; pos < input.size(); pos += static_cast<std::size_t> (maxBlockSize))
        {
            const int n = static_cast<int> (std::min<std::size_t> (static_cast<std::size_t> (maxBlockSize), input.size() - pos));
            std::copy_n (input.data() + pos, n, inBuf.channel (0));
            AudioPorts audio;
            audio.inputs[0] = &inBuf;
            audio.numInputs = 1;
            audio.outputs[0] = &outBuf;
            audio.numOutputs = 1;
            node->processNode (audio, control, n);
            std::copy_n (outBuf.channel (0), n, out.data() + pos);
        }
        return out;
    }

    EffectNode& get() { return *node; }

private:
    EffectNodePtr node;
    ChannelBuffer inBuf, outBuf;
    int maxBlockSize;
};

std::vector<float> sine (double freq, double sr, int length, double amp)
{
    std::vector<float> v (static_cast<std::size_t> (length));
    for (int i = 0; i < length; ++i)
        v[static_cast<std::size_t> (i)] = static_cast<float> (amp * std::sin (2.0 * pi * freq * i / sr));
    return v;
}

/** Least-squares fit of a*sin + b*cos at freq over [from, end): returns the amplitude. */
double fitAmplitude (const std::vector<float>& y, double freq, double sr, std::size_t from)
{
    double ss = 0, cc = 0, sc = 0, ys = 0, yc = 0;
    for (std::size_t i = from; i < y.size(); ++i)
    {
        const double w = 2.0 * pi * freq * static_cast<double> (i) / sr;
        const double s = std::sin (w), c = std::cos (w), v = static_cast<double> (y[i]);
        ss += s * s;
        cc += c * c;
        sc += s * c;
        ys += v * s;
        yc += v * c;
    }
    const double det = ss * cc - sc * sc;
    const double a = (ys * cc - yc * sc) / det;
    const double b = (yc * ss - ys * sc) / det;
    return std::sqrt (a * a + b * b);
}

double rms (const std::vector<float>& v, std::size_t from)
{
    double s = 0.0;
    for (std::size_t i = from; i < v.size(); ++i)
        s += static_cast<double> (v[i]) * static_cast<double> (v[i]);
    return std::sqrt (s / static_cast<double> (v.size() - from));
}

//==============================================================================
// Analytic EQ curve: the analog prototypes of the RBJ cookbook, bilinear-transformed with
// prewarping at f0, evaluated directly (independent of the biquad code under test).
using cd = std::complex<double>;

cd sAt (double f, double f0, double sr) { return { 0.0, std::tan (pi * f / sr) / std::tan (pi * f0 / sr) }; }

double bellDb (double f, double f0, double gainDb, double q, double sr)
{
    const double A = std::pow (10.0, gainDb / 40.0);
    const cd s = sAt (f, f0, sr);
    return 20.0 * std::log10 (std::abs ((s * s + s * (A / q) + 1.0) / (s * s + s / (A * q) + 1.0)));
}

double shelfDb (bool low, double f, double f0, double gainDb, double q, double sr)
{
    const double A = std::pow (10.0, gainDb / 40.0);
    const double k = std::sqrt (A) / q;
    const cd s = sAt (f, f0, sr);
    const cd h = low ? A * (s * s + k * s + A) / (A * s * s + k * s + 1.0)
                     : A * (A * s * s + k * s + 1.0) / (s * s + k * s + A);
    return 20.0 * std::log10 (std::abs (h));
}

double butterworthDb (bool high, double f, double f0, int order, double sr)
{
    const double w = std::abs (sAt (f, f0, sr).imag());
    const double r = std::pow (high ? 1.0 / w : w, 2 * order);
    return -10.0 * std::log10 (1.0 + r);
}

struct EqCase
{
    const char* name;
    std::vector<std::pair<const char*, float>> params;
};

double expectedDb (const EqCase& c, double f, double sr)
{
    auto p = [&] (const char* id, float def) {
        for (const auto& [k, v] : c.params)
            if (std::string (k) == id)
                return static_cast<double> (v);
        return static_cast<double> (def);
    };
    double db = 0.0;
    if (p ("hp_on", 0) > 0.5)
        db += butterworthDb (true, f, p ("hp_hz", 40), p ("hp_24db", 0) > 0.5 ? 4 : 2, sr);
    if (p ("lp_on", 0) > 0.5)
        db += butterworthDb (false, f, p ("lp_hz", 12000), p ("lp_24db", 0) > 0.5 ? 4 : 2, sr);
    db += shelfDb (true, f, p ("ls_hz", 100), p ("ls_gain_db", 0), p ("ls_q", 0.7071f), sr);
    db += shelfDb (false, f, p ("hs_hz", 5000), p ("hs_gain_db", 0), p ("hs_q", 0.7071f), sr);
    db += bellDb (f, p ("b1_hz", 200), p ("b1_gain_db", 0), p ("b1_q", 1), sr);
    db += bellDb (f, p ("b2_hz", 800), p ("b2_gain_db", 0), p ("b2_q", 1), sr);
    db += bellDb (f, p ("b3_hz", 2500), p ("b3_gain_db", 0), p ("b3_q", 1), sr);
    return db;
}
} // namespace

//==============================================================================
TEST (EqBlock, MatchesAnalyticCurve)
{
    const std::vector<EqCase> cases = {
        { "bells", { { "b1_hz", 200.0f }, { "b1_gain_db", 9.0f }, { "b1_q", 2.0f }, { "b2_hz", 800.0f }, { "b2_gain_db", -6.0f },
                     { "b3_hz", 2500.0f }, { "b3_gain_db", 4.0f }, { "b3_q", 4.0f } } },
        { "shelves", { { "ls_hz", 120.0f }, { "ls_gain_db", 6.0f }, { "hs_hz", 4000.0f }, { "hs_gain_db", -8.0f }, { "hs_q", 0.9f } } },
        { "hp12 lp24", { { "hp_on", 1.0f }, { "hp_hz", 80.0f }, { "lp_on", 1.0f }, { "lp_hz", 6000.0f }, { "lp_24db", 1.0f } } },
        { "everything", { { "hp_on", 1.0f }, { "hp_hz", 35.0f }, { "hp_24db", 1.0f }, { "lp_on", 1.0f }, { "lp_hz", 10000.0f },
                          { "ls_hz", 90.0f }, { "ls_gain_db", -4.0f }, { "b1_hz", 300.0f }, { "b1_gain_db", -3.0f },
                          { "b2_hz", 1200.0f }, { "b2_gain_db", 5.0f }, { "b2_q", 0.7f }, { "b3_hz", 3500.0f },
                          { "b3_gain_db", -10.0f }, { "b3_q", 8.0f }, { "hs_hz", 7000.0f }, { "hs_gain_db", 3.0f } } },
    };
    const double freqs[] = { 30, 50, 80, 120, 200, 350, 600, 1000, 1700, 2500, 3500, 5000, 8000, 12000, 16000 };

    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        for (const auto& c : cases)
        {
            NodeRunner eq ("EQ", "", c.params, sr, 64);
            for (const double f : freqs)
            {
                const double want = expectedDb (c, f, sr);
                if (want < -50.0)
                    continue;
                const int settle = static_cast<int> (sr * 0.4), measure = static_cast<int> (sr * 0.2);
                eq.get().reset();
                const auto out = eq.run (sine (f, sr, settle + measure, 0.1));
                const double got = 20.0 * std::log10 (fitAmplitude (out, f, sr, static_cast<std::size_t> (settle)) / 0.1);
                EXPECT_NEAR (got, want, 0.1) << c.name << " at " << f << " Hz, " << sr << " Hz";
            }
        }
    }
}

TEST (EqBlock, FlatByDefaultAndToggleIsSmooth)
{
    NodeRunner eq ("EQ", "", {}, 48000.0, 64);
    const auto in = sine (100.0, 48000.0, 9600, 0.5);
    const auto out = eq.run (in);
    for (std::size_t i = 0; i < in.size(); ++i)
        ASSERT_FLOAT_EQ (out[i], in[i]);

    // Switching the high-pass on mid-note: no sample-to-sample jump beyond the signal's own slope
    eq.get().setParam (eq.get().findParam ("hp_on"), 1.0f);
    eq.get().setParam (eq.get().findParam ("hp_hz"), 400.0f);
    const auto after = eq.run (sine (100.0, 48000.0, 4800, 0.5));
    float maxStep = 0.0f;
    for (std::size_t i = 1; i < after.size(); ++i)
        maxStep = std::max (maxStep, std::abs (after[i] - after[i - 1]));
    EXPECT_LT (maxStep, 0.03f);  // the sine itself moves up to 0.0065 per sample; a click would be ~0.5
}

//==============================================================================
TEST (Overdrive, MixZeroIsDryDelayedByReportedLatency)
{
    for (const char* variant : { "Simper", "Tape" })
    {
        NodeRunner od ("Overdrive", variant, { { "mix", 0.0f }, { "drive_db", 12.0f } }, 48000.0, 64);
        const int latency = od.get().latencySamples();
        EXPECT_GT (latency, 0) << variant;
        EXPECT_LT (latency, 16) << variant;

        std::mt19937 rng (1);
        std::uniform_real_distribution<float> dist (-0.5f, 0.5f);
        std::vector<float> in (2000);
        for (auto& v : in)
            v = dist (rng);
        const auto out = od.run (in);
        for (std::size_t i = 0; i + static_cast<std::size_t> (latency) < in.size(); ++i)
            ASSERT_NEAR (out[i + static_cast<std::size_t> (latency)], in[i], 1.0e-6f) << variant << " sample " << i;
    }
}

TEST (Overdrive, SimperIsLevelMatchedAndDistorts)
{
    const double sr = 48000.0;
    const auto in = sine (200.0, sr, 24000, 0.25);  // the -12 dBFS reference
    for (const float drive : { 0.0f, 12.0f, 24.0f })
    {
        NodeRunner od ("Overdrive", "Simper", { { "drive_db", drive } }, sr, 64);
        const auto out = od.run (in);
        const double outRms = rms (out, 12000), inRms = rms (in, 12000);
        EXPECT_NEAR (20.0 * std::log10 (outRms / inRms), 0.0, 1.5) << "drive " << drive;

        // Harmonics: what's left after removing the fundamental
        const double fund = fitAmplitude (out, 200.0, sr, 12000) / std::sqrt (2.0);
        const double residual = std::sqrt (std::max (0.0, outRms * outRms - fund * fund));
        EXPECT_GT (residual / fund, 0.03) << "drive " << drive;  // > -30 dB of harmonics
    }
}

TEST (Overdrive, TapeSaturatesMoreWithDrive)
{
    const double sr = 48000.0;
    const auto in = sine (110.0, sr, 24000, 0.25);
    double previous = 0.0;
    for (const float drive : { -12.0f, 0.0f, 12.0f })
    {
        NodeRunner od ("Overdrive", "Tape", { { "drive_db", drive }, { "head_bump", 0.0f } }, sr, 64);
        const auto out = od.run (in);
        const double outRms = rms (out, 12000);
        const double fund = fitAmplitude (out, 110.0, sr, 12000) / std::sqrt (2.0);
        const double thd = std::sqrt (std::max (0.0, outRms * outRms - fund * fund)) / fund;
        EXPECT_GT (thd, previous) << "drive " << drive;
        previous = thd;
    }
    EXPECT_GT (previous, 0.02);  // ~4 % THD at +12 dB into the tape
}

TEST (Overdrive, SurvivesRatesAndOddBlockSizes)
{
    std::mt19937 rng (2);
    std::uniform_real_distribution<float> dist (-1.0f, 1.0f);
    std::vector<float> loud (6000);
    for (auto& v : loud)
        v = dist (rng);

    for (const char* variant : { "Simper", "Tape" })
        for (const double sr : { 44100.0, 48000.0, 96000.0 })
            for (const int block : { 1, 7, 64, 333, 2048 })
            {
                std::vector<std::pair<const char*, float>> params = { { "drive_db", 12.0f } };
                if (std::string (variant) == "Tape")
                    params.push_back ({ "flutter_ms", 3.0f });
                NodeRunner od ("Overdrive", variant, params, sr, block);
                const auto out = od.run (loud);
                for (const float v : out)
                    ASSERT_TRUE (std::isfinite (v) && std::abs (v) < 4.0f) << variant << " " << sr << " " << block;
            }
}
