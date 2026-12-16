// SPDX-License-Identifier: GPL-2.0-or-later
// 7f: Crossover, Mixer, Crossfade.
#include "NodeRunner.h"
#include "engine/blocks/Routing/RoutingBlocks.h"
#include "engine/graph/BlockRegistry.h"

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

std::vector<float> sine (double freq, double seconds, double amp = 0.25)
{
    std::vector<float> v (static_cast<std::size_t> (seconds * sr));
    for (std::size_t i = 0; i < v.size(); ++i)
        v[i] = static_cast<float> (amp * std::sin (2.0 * pi * freq * static_cast<double> (i) / sr));
    return v;
}

/** RMS in dB over the second half (steady state). */
double levelDb (const std::vector<float>& v)
{
    double s = 0.0;
    for (std::size_t i = v.size() / 2; i < v.size(); ++i)
        s += static_cast<double> (v[i]) * static_cast<double> (v[i]);
    return 10.0 * std::log10 (s / static_cast<double> (v.size() - v.size() / 2) + 1.0e-30);
}

std::vector<float> sum (const std::vector<float>& a, const std::vector<float>& b)
{
    std::vector<float> s (a.size());
    for (std::size_t i = 0; i < a.size(); ++i)
        s[i] = a[i] + b[i];
    return s;
}

/** Runs a block with its own signal on each input port (channel 0 of each output port back). */
std::vector<std::vector<float>> runPorts (EffectNode& node, const std::vector<std::vector<float>>& ins, const AnalysisContext& analysis = noAnalysis)
{
    const auto& info = node.getInfo();
    const std::size_t length = ins[0].size();
    std::vector<ChannelBuffer> inBufs (info.inputs.size()), outBufs (info.outputs.size());
    for (auto& b : inBufs)
        b.allocate (1, 64);
    for (std::size_t p = 0; p < outBufs.size(); ++p)
        outBufs[p].allocate (info.outputs[p].channels == PortSpec::autoChannels ? 1 : info.outputs[p].channels, 64);
    std::vector<std::vector<float>> outs (outBufs.size() * 2, std::vector<float> (length));  // [port * 2 + channel]
    ControlPorts control;
    control.analysis = &analysis;
    for (std::size_t pos = 0; pos < length; pos += 64)
    {
        const int n = static_cast<int> (std::min<std::size_t> (64, length - pos));
        AudioPorts audio;
        for (std::size_t p = 0; p < inBufs.size(); ++p)
        {
            if (p < ins.size())
                std::copy_n (ins[p].data() + pos, n, inBufs[p].channel (0));
            else
                inBufs[p].clear (n);
            audio.inputs[p] = &inBufs[p];
        }
        audio.numInputs = static_cast<int> (inBufs.size());
        for (std::size_t p = 0; p < outBufs.size(); ++p)
            audio.outputs[p] = &outBufs[p];
        audio.numOutputs = static_cast<int> (outBufs.size());
        node.processNode (audio, control, n);
        for (std::size_t p = 0; p < outBufs.size(); ++p)
            for (int ch = 0; ch < outBufs[p].getNumChannels(); ++ch)
                std::copy_n (outBufs[p].channel (ch), n, outs[p * 2 + static_cast<std::size_t> (ch)].data() + pos);
    }
    return outs;
}
} // namespace

// The bands sum to an allpass (flat), cross at -6 dB, and steeper slopes cut more
TEST (Crossover, BandsSumFlatAndSlopesCut)
{
    for (const char* variant : { "2-band", "3-band" })
        for (const float slope : { 0.0f, 1.0f, 2.0f })
        {
            const auto measure = [&] (double freq, int port) {
                NodeRunner r ("Crossover", variant, { { "slope", slope } }, sr, 64);
                const auto in = sine (freq, 0.5);
                auto low = r.run (in);
                if (port == 0)
                    return levelDb (low) - levelDb (in);
                if (port > 0)
                    return levelDb (r.extra[static_cast<std::size_t> (port - 1)]) - levelDb (in);
                for (const auto& band : r.extra)
                    low = sum (low, band);
                return levelDb (low) - levelDb (in);  // port -1: all bands summed
            };
            for (const double f : { 30.0, 80.0, 250.0, 800.0, 3000.0, 12000.0 })
                EXPECT_NEAR (measure (f, -1), 0.0, 0.02) << variant << " slope " << slope << " at " << f << " Hz";
            EXPECT_NEAR (measure (80.0, 0), -6.02, 0.1) << variant << " slope " << slope;
            EXPECT_NEAR (measure (80.0, 1), -6.02, 0.1) << variant << " slope " << slope;
            if (std::string (variant) == "3-band")
                EXPECT_NEAR (measure (800.0, 2), -6.02, 0.15) << "slope " << slope;
        }

    // Two octaves above 80 Hz the low band is down 2 x 12 / 24 / 48 dB (the analog
    // Linkwitz-Riley magnitudes 1 / (1 + 4^k), k = 2, 4, 8; bilinear-warped a hair further)
    const auto lowAt320 = [] (float slope) {
        NodeRunner r ("Crossover", "2-band", { { "slope", slope } }, sr, 64);
        const auto in = sine (320.0, 0.5);
        return levelDb (r.run (in)) - levelDb (in);
    };
    EXPECT_NEAR (lowAt320 (0.0f), -20.0 * std::log10 (17.0), 0.1);
    EXPECT_NEAR (lowAt320 (1.0f), -20.0 * std::log10 (257.0), 0.1);
    EXPECT_NEAR (lowAt320 (2.0f), -20.0 * std::log10 (65537.0), 0.2);
}

// Bypassed: the low output is the dry input and the high output goes quiet
TEST (Crossover, BypassPassesDryOnTheLowOutput)
{
    NodeRunner r ("Crossover", "2-band", { { "bypass", 1.0f } }, sr, 64);
    const auto in = sine (1000.0, 0.3);
    const auto low = r.run (in);
    for (std::size_t i = in.size() / 2; i < in.size(); ++i)
    {
        ASSERT_EQ (low[i], in[i]);
        ASSERT_EQ (r.extra[0][i], 0.0f);
    }
}

// Mixer: levels, pan laws (mono equal power with unity centre), off, stereo out
TEST (Mixer, LevelsAndPan)
{
    auto node = BlockRegistry::getInstance().create ("Mixer", "");
    node->setParam (node->findParam ("level_2"), -6.0f);
    node->setParam (node->findParam ("pan_2"), 100.0f);
    node->setParam (node->findParam ("level_3"), -60.0f);  // off
    node->prepareNode (sr, 64);
    const auto a = sine (220.0, 0.2), b = sine (330.0, 0.2), c = sine (440.0, 0.2);
    const auto out = runPorts (*node, { a, b, c });
    const float half = std::pow (10.0f, -6.0f / 20.0f);
    for (std::size_t i = 2400; i < a.size(); ++i)
    {
        ASSERT_NEAR (out[0][i], a[i], 1.0e-6f);                             // in 1 centred: unity left
        ASSERT_NEAR (out[1][i], a[i] + half * 1.41421356f * b[i], 1.0e-5f); // in 2 hard right: +3 dB there
    }
}

// Crossfade: position, envelope and mod inlet; equal power or linear
TEST (Crossfade, PositionEnvelopeAndMod)
{
    const auto a = sine (220.0, 0.2), b = sine (330.0, 0.2);
    const auto run = [&] (float position, float envAmount, float modValue, float envelope, float mode = 0.0f) {
        auto node = BlockRegistry::getInstance().create ("Crossfade", "A/B");
        node->setParam (node->findParam ("position"), position);
        node->setParam (node->findParam ("fade_mode"), mode);
        node->setParam (node->findParam ("env_amount"), envAmount);
        node->prepareNode (sr, 64);
        AnalysisContext an;
        an.envelope = envelope;
        return runPorts (*node, { a, b, std::vector<float> (a.size(), modValue) }, an)[0];
    };
    const auto expect = [&] (const std::vector<float>& out, double ga, double gb, const char* what) {
        for (std::size_t i = 4800; i < out.size(); ++i)
            ASSERT_NEAR (static_cast<double> (out[i]), ga * static_cast<double> (a[i]) + gb * static_cast<double> (b[i]), 1.0e-5) << what;
    };
    expect (run (0.0f, 0.0f, 0.0f, 0.0f), 1.0, 0.0, "A");
    expect (run (100.0f, 0.0f, 0.0f, 0.0f), 0.0, 1.0, "B");
    expect (run (50.0f, 0.0f, 0.0f, 0.0f), std::sqrt (0.5), std::sqrt (0.5), "middle");
    expect (run (0.0f, 0.0f, 1.0f, 0.0f), 0.0, 1.0, "mod 1 at depth 100 %");
    expect (run (0.0f, 100.0f, 0.0f, 1.0f), 0.0, 1.0, "0 dBFS envelope at 100 %");
    expect (run (0.0f, 100.0f, 0.0f, 0.001f), 1.0, 0.0, "-60 dBFS envelope");
    expect (run (50.0f, 0.0f, 0.0f, 0.0f, 1.0f), 0.5, 0.5, "linear middle");
    expect (run (25.0f, 0.0f, 0.0f, 0.0f, 1.0f), 0.75, 0.25, "linear quarter");
    expect (run (0.0f, 0.0f, 0.6f, 0.0f, 1.0f), 0.4, 0.6, "linear, mod 0.6");
    // JB: A straight, B on the square-root curve (SousaFX's crossfade, dry on A, wet on B)
    expect (run (0.0f, 0.0f, 0.0f, 0.0f, 2.0f), 1.0, 0.0, "JB at 0");
    expect (run (25.0f, 0.0f, 0.0f, 0.0f, 2.0f), 0.75, 0.5, "JB quarter");
    expect (run (50.0f, 0.0f, 0.0f, 0.0f, 2.0f), 0.5, std::sqrt (0.5), "JB middle");
    expect (run (75.0f, 0.0f, 0.0f, 0.0f, 2.0f), 0.25, std::sqrt (0.75), "JB three quarters");
    expect (run (0.0f, 0.0f, 0.937f, 0.0f, 2.0f), 0.063, std::sqrt (0.937), "JB, mod at the Env Window's ceiling");
    expect (run (100.0f, 0.0f, 0.0f, 0.0f, 2.0f), 0.0, 1.0, "JB at 100");
}

// A Fade mode change blends the laws on a raised cosine over 20 ms: no step, no slope corner
TEST (Crossfade, FadeModeChangesAreSmooth)
{
    const auto tone = sine (41.0, 0.2);
    auto node = BlockRegistry::getInstance().create ("Crossfade", "A/B");
    node->setParam (node->findParam ("position"), 50.0f);
    node->prepareNode (sr, 64);
    const std::size_t blocks = tone.size() / 64;
    std::vector<float> out;
    for (std::size_t k = 0; k < blocks; ++k)
    {
        // Equal power -> JB -> Linear -> JB (the last mid-blend) -> Equal power
        const std::size_t at = k * 64;
        const float mode = at < 2400 ? 0.0f : at < 4800 ? 2.0f : at < 7200 ? 1.0f : at < 7680 ? 2.0f : 0.0f;
        node->setParam (node->findParam ("fade_mode"), mode);
        const std::vector<float> slice (tone.begin() + static_cast<std::ptrdiff_t> (at), tone.begin() + static_cast<std::ptrdiff_t> (at + 64));
        const auto o = runPorts (*node, { slice, slice });
        out.insert (out.end(), o[0].begin(), o[0].end());
    }
    // The steady second difference of the loudest law (equal power: 1.414 x the tone)
    const double w = 2.0 * 3.141592653589793 * 41.0 / sr;
    const double steady = std::sqrt (2.0) * 0.25 * w * w;
    // A change during a blend restarts the curve from where the weights are: a slope corner
    // there (sample 7680), kept under the click floor (1e-4)
    for (std::size_t i = 2; i < out.size(); ++i)
    {
        const bool restart = i >= 7680 && i < 7684;
        ASSERT_LT (std::abs (static_cast<double> (out[i]) - 2.0 * static_cast<double> (out[i - 1]) + static_cast<double> (out[i - 2])),
                   restart ? 1.0e-4 : 1.5 * steady)
            << i;
    }
    // Settled at the end: equal power again
    EXPECT_NEAR (static_cast<double> (out.back()), std::sqrt (2.0) * static_cast<double> (tone[out.size() - 1]), 1.0e-5);
}
