// SPDX-License-Identifier: GPL-2.0-or-later
// Mod Crossfade: a straight, glided blend of two modulation signals.
#include "engine/blocks/Modulators/ModCrossfadeBlock.h"
#include "engine/graph/RigEdits.h"
#include "engine/graph/BlockRegistry.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace tubarig;

namespace
{
constexpr double pi = 3.141592653589793;

/** Runs a Mod Crossfade. Inlets given are wired; `position` is set at the start and, when
    `switchAt` >= 0, changed to `positionAfter` at that sample (on a block boundary or not). */
struct XfadeRun
{
    const std::vector<float>* a = nullptr;
    const std::vector<float>* b = nullptr;
    const std::vector<float>* pos = nullptr;
    float position = 0.0f, positionAfter = 0.0f, glideMs = 50.0f;
    long switchAt = -1;
    std::size_t length = 0;
    double sr = 48000.0;
    int block = 64;
};

struct XfadeResult
{
    std::vector<float> out;
    std::vector<double> position;  // the glided position after each sample's block
};

XfadeResult runXfade (const XfadeRun& r)
{
    auto node = BlockRegistry::getInstance().create ("Mod Crossfade", "");
    EXPECT_NE (node, nullptr);
    auto* block = dynamic_cast<ModCrossfadeBlock*> (node.get());
    node->setParam (node->findParam ("position"), r.position);
    node->setParam (node->findParam ("glide_ms"), r.glideMs);
    node->prepareNode (r.sr, r.block);
    ChannelBuffer ins[3], outBuf;
    for (auto& b : ins)
        b.allocate (1, r.block);
    outBuf.allocate (1, r.block);
    AnalysisContext an;
    ControlPorts control;
    control.analysis = &an;
    const std::vector<float>* sources[3] = { r.a, r.b, r.pos };
    XfadeResult res;
    res.out.resize (r.length);
    std::size_t pos = 0;
    while (pos < r.length)
    {
        auto n = std::min<std::size_t> (static_cast<std::size_t> (r.block), r.length - pos);
        if (r.switchAt >= 0 && pos < static_cast<std::size_t> (r.switchAt))
            n = std::min (n, static_cast<std::size_t> (r.switchAt) - pos);
        if (r.switchAt >= 0 && pos == static_cast<std::size_t> (r.switchAt))
            node->setParam (node->findParam ("position"), r.positionAfter);
        AudioPorts audio;
        for (int p = 0; p < 3; ++p)
        {
            ins[p].clear (static_cast<int> (n));
            if (sources[p] != nullptr)
                std::copy_n (sources[p]->data() + pos, n, ins[p].channel (0));
            audio.inputs[p] = &ins[p];
            audio.connected[p] = sources[p] != nullptr;
        }
        audio.numInputs = 3;
        audio.outputs[0] = &outBuf;
        audio.numOutputs = 1;
        node->processNode (audio, control, static_cast<int> (n));
        std::copy_n (outBuf.channel (0), n, res.out.data() + pos);
        res.position.insert (res.position.end(), n, block != nullptr ? block->getPosition() : 0.0);
        pos += n;
    }
    return res;
}

std::vector<float> constant (std::size_t n, float v) { return std::vector<float> (n, v); }

std::vector<float> sine (std::size_t n, double hz, double sr)
{
    std::vector<float> s (n);
    for (std::size_t i = 0; i < n; ++i)
        s[i] = static_cast<float> (0.5 + 0.5 * std::sin (2.0 * pi * hz * static_cast<double> (i) / sr));
    return s;
}
} // namespace

TEST (ModCrossfade, RegisteredAfterEnvWindow)
{
    const auto& catalog = blockCatalog();
    auto at = [&] (const std::string& type)
    {
        for (std::size_t i = 0; i < catalog.size(); ++i)
            if (catalog[i].type == type)
                return static_cast<long> (i);
        return -1L;
    };
    ASSERT_GE (at ("Mod Crossfade"), 0);
    EXPECT_EQ (at ("Mod Crossfade"), at ("Env Window") + 1);

    auto node = BlockRegistry::getInstance().create ("Mod Crossfade", "");
    ASSERT_NE (node, nullptr);
    const auto info = node->info();
    ASSERT_EQ (info.inputs.size(), 4u);
    ASSERT_EQ (info.outputs.size(), 1u);
    for (const auto& p : info.inputs)
        EXPECT_EQ (p.kind, PortKind::mod);
    EXPECT_EQ (info.outputs[0].kind, PortKind::mod);
    EXPECT_EQ (std::string (info.inputs[0].name), "a");
    EXPECT_EQ (std::string (info.inputs[1].name), "b");
    EXPECT_EQ (std::string (info.inputs[2].name), "pos");
    EXPECT_FLOAT_EQ (node->getParam (node->findParam ("position")), 0.0f);
    EXPECT_FLOAT_EQ (node->getParam (node->findParam ("glide_ms")), 50.0f);
}

// 0 % is a alone and 100 % is b alone, exactly; between, a straight blend; unwired is 0.
TEST (ModCrossfade, EndsAreExactAndTheMiddleIsStraight)
{
    const std::size_t n = 4800;
    const auto a = sine (n, 3.0, 48000.0);
    const auto b = sine (n, 7.0, 48000.0);
    for (const float p : { 0.0f, 25.0f, 50.0f, 100.0f })
    {
        XfadeRun r;
        r.a = &a;
        r.b = &b;
        r.position = p;
        r.length = n;
        const auto res = runXfade (r);
        const double t = static_cast<double> (p) * 0.01;
        for (std::size_t i = 0; i < n; ++i)
        {
            const double expect = static_cast<double> (a[i]) * (1.0 - t) + static_cast<double> (b[i]) * t;
            if (p == 0.0f)
                ASSERT_EQ (res.out[i], a[i]) << i;
            else if (p == 100.0f)
                ASSERT_EQ (res.out[i], b[i]) << i;
            else
                ASSERT_NEAR (res.out[i], expect, 1.0e-6) << p << " " << i;
        }
    }
    XfadeRun onlyA;
    const auto half = constant (n, 0.5f);
    onlyA.a = &half;
    onlyA.position = 100.0f;
    onlyA.length = n;
    EXPECT_EQ (runXfade (onlyA).out.back(), 0.0f) << "b unwired reads 0";
}

// A switch arrives within 1 % in Glide at every rate, never overshoots, lands exactly, and
// is the same at every block size (and mid-block).
TEST (ModCrossfade, GlideTimesHoldAtEveryRate)
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
        for (const float glide : { 5.0f, 50.0f, 500.0f })
        {
            const auto glideSamples = static_cast<long> (std::lround (static_cast<double> (glide) * 0.001 * sr));
            const auto n = static_cast<std::size_t> (glideSamples * 6 + 4000);
            const auto zero = constant (n, 0.0f), one = constant (n, 1.0f);
            std::vector<float> reference;
            for (const int block : { 1, 7, 64, 333, 2048 })
            {
                XfadeRun r;
                r.a = &zero;
                r.b = &one;
                r.position = 0.0f;
                r.positionAfter = 100.0f;
                r.switchAt = 1000 + block / 2;
                r.glideMs = glide;
                r.length = n;
                r.sr = sr;
                r.block = block;
                const auto out = runXfade (r).out;
                const auto start = static_cast<std::size_t> (r.switchAt);
                for (std::size_t i = 1; i < n; ++i)
                {
                    ASSERT_GE (out[i], out[i - 1]) << "monotonic, " << sr << " " << glide << " " << block << " " << i;
                    ASSERT_LE (out[i], 1.0f);
                }
                EXPECT_EQ (out[start - 1], 0.0f);
                // Within 1 % one sample after Glide, not before (the settle time, give or take a sample)
                EXPECT_GE (out[start + static_cast<std::size_t> (glideSamples)], 0.99f) << sr << " " << glide;
                EXPECT_LT (out[start + static_cast<std::size_t> (glideSamples) - 2], 0.99f) << sr << " " << glide;
                EXPECT_EQ (out[start + static_cast<std::size_t> (glideSamples) * 5], 1.0f) << "lands exactly";
                // Shifted to the switch, every block size gives the same curve
                std::vector<float> curve (out.begin() + static_cast<long> (start) - 10,
                                          out.begin() + static_cast<long> (start) + glideSamples * 5);
                if (reference.empty())
                    reference = curve;
                else
                    for (std::size_t i = 0; i < curve.size(); ++i)
                        ASSERT_NEAR (curve[i], reference[i], 1.0e-6) << sr << " " << glide << " " << block << " " << i;
            }
        }
}

// A switch has no step in level or slope: the shortest glide at the highest rate stays well
// within the modulation limit, and its second difference is gentle.
TEST (ModCrossfade, SwitchIsSmooth)
{
    const double sr = 96000.0;
    const std::size_t n = 20000;
    const auto zero = constant (n, 0.0f), one = constant (n, 1.0f);
    XfadeRun r;
    r.a = &zero;
    r.b = &one;
    r.positionAfter = 100.0f;
    r.switchAt = 5000;
    r.glideMs = 5.0f;
    r.length = n;
    r.sr = sr;
    const auto out = runXfade (r).out;
    double maxStep = 0.0, maxSecond = 0.0;
    for (std::size_t i = 2; i < n; ++i)
    {
        maxStep = std::max (maxStep, std::abs (static_cast<double> (out[i] - out[i - 1])));
        maxSecond = std::max (maxSecond, std::abs (static_cast<double> (out[i] - 2.0f * out[i - 1] + out[i - 2])));
    }
    EXPECT_LT (maxStep, 0.01) << "a 5 ms glide at 96 kHz";
    // A critically damped step: the second difference peaks at its start, k^2 (k = 1 - e^-1/tau)
    const double tau = 0.005 * sr / 6.638352067993813;
    const double k = 1.0 - std::exp (-1.0 / tau);
    EXPECT_LT (maxSecond, k * k * 1.01);
}

// The pos inlet adds to Position (clamped 0..1); a glided switch while it moves.
TEST (ModCrossfade, PosInletAddsToPosition)
{
    const std::size_t n = 48000;
    const auto zero = constant (n, 0.0f), one = constant (n, 1.0f);
    const auto quarter = constant (n, 0.25f), most = constant (n, 0.8f);
    auto settled = [&] (float position, const std::vector<float>& pos)
    {
        XfadeRun r;
        r.a = &zero;
        r.b = &one;
        r.pos = &pos;
        r.position = position;
        r.length = n;
        return runXfade (r).out.back();
    };
    EXPECT_NEAR (settled (0.0f, quarter), 0.25f, 1.0e-6);
    EXPECT_NEAR (settled (50.0f, quarter), 0.75f, 1.0e-6);
    EXPECT_EQ (settled (50.0f, most), 1.0f) << "clamped";
}

// Bypassed, the output fades to 0 (as the other modulators).
TEST (ModCrossfade, BypassFadesToZero)
{
    auto node = BlockRegistry::getInstance().create ("Mod Crossfade", "");
    ASSERT_NE (node, nullptr);
    node->setParam (node->findParam ("position"), 100.0f);
    node->prepareNode (48000.0, 64);
    ChannelBuffer a, b, p, out;
    a.allocate (1, 64);
    b.allocate (1, 64);
    p.allocate (1, 64);
    out.allocate (1, 64);
    AnalysisContext an;
    ControlPorts control;
    control.analysis = &an;
    float last = 1.0f;
    for (int k = 0; k < 200; ++k)
    {
        if (k == 20)
            node->setParam (node->findParam ("bypass"), 1.0f);
        std::fill_n (b.channel (0), 64, 0.7f);
        a.clear (64);
        p.clear (64);
        AudioPorts audio;
        audio.inputs[0] = &a;
        audio.inputs[1] = &b;
        audio.inputs[2] = &p;
        audio.connected[0] = audio.connected[1] = true;
        audio.numInputs = 3;
        audio.outputs[0] = &out;
        audio.numOutputs = 1;
        node->processNode (audio, control, 64);
        last = out.channel (0)[63];
        if (k == 19)
            EXPECT_FLOAT_EQ (last, 0.7f);
    }
    EXPECT_EQ (last, 0.0f);
}
