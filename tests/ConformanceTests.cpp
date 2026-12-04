// SPDX-License-Identifier: GPL-2.0-or-later
// Block conformance (PLAN_EFFECTS.md §2, gate 1): every registered block + variant, generically.
// A new variant only has to be registered to be checked here; its own behaviour (what makes
// it that effect) gets a unit test of its own.
#include "engine/graph/BlockRegistry.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <ostream>
#include <random>
#include <string>
#include <vector>

using namespace tubarig;

namespace
{
using Channels = std::vector<std::vector<float>>;

struct Variant
{
    std::string type, variant;
};

void PrintTo (const Variant& v, std::ostream* os) { *os << v.type << (v.variant.empty() ? "" : " ") << v.variant; }

/** Built-in blocks with audio in and out (Input/Output need the device; the engine tests
    cover them). Test-only blocks that other tests register are skipped. */
std::vector<Variant> conformanceVariants()
{
    std::vector<Variant> v;
    for (const auto& e : BlockRegistry::getInstance().getEntries())
    {
        if (std::string (e.type).rfind ("Test", 0) == 0)
            continue;
        const auto info = e.create()->info();
        if (! info.inputs.empty() && ! info.outputs.empty())
            v.push_back ({ e.type, e.variant });
    }
    return v;
}

Channels noise (int channels, int length, float amp, unsigned seed)
{
    std::mt19937 rng (seed);
    std::uniform_real_distribution<float> dist (-amp, amp);
    Channels c (static_cast<std::size_t> (channels), std::vector<float> (static_cast<std::size_t> (length)));
    for (auto& ch : c)
        for (auto& x : ch)
            x = dist (rng);
    return c;
}

/** One node run directly, input port 0 -> output port 0. */
class Runner
{
public:
    Runner (const Variant& v, double sr, int maxBlock, int inChannels, const std::vector<std::pair<std::string, float>>& params = {})
        : maxBlockSize (maxBlock)
    {
        node = BlockRegistry::getInstance().create (v.type, v.variant);
        for (const auto& [id, value] : params)
            set (id, value);
        node->prepareNode (sr, maxBlock);
        const auto& info = node->getInfo();
        const int portIn = info.inputs[0].channels;
        const int portOut = info.outputs[0].channels;
        in.allocate (portIn == PortSpec::autoChannels ? inChannels : portIn, maxBlock);
        out.allocate (portOut == PortSpec::autoChannels ? in.getNumChannels() : portOut, maxBlock);
    }

    void set (const std::string& id, float value) { node->setParam (node->findParam (id.c_str()), value); }
    bool has (const std::string& id) const { return node->findParam (id.c_str()) >= 0; }
    EffectNode& get() { return *node; }
    int outChannels() const { return out.getNumChannels(); }
    int inChannels() const { return in.getNumChannels(); }

    /** Feeds `input` (its channel count is mixed to the port's: copied or channel 0 reused). */
    Channels run (const Channels& input)
    {
        const std::size_t length = input[0].size();
        Channels result (static_cast<std::size_t> (out.getNumChannels()), std::vector<float> (length));
        ControlPorts control;
        for (std::size_t pos = 0; pos < length; pos += static_cast<std::size_t> (maxBlockSize))
        {
            const int n = static_cast<int> (std::min<std::size_t> (static_cast<std::size_t> (maxBlockSize), length - pos));
            for (int ch = 0; ch < in.getNumChannels(); ++ch)
                std::copy_n (input[std::min<std::size_t> (static_cast<std::size_t> (ch), input.size() - 1)].data() + pos, n, in.channel (ch));
            AudioPorts audio;
            audio.inputs[0] = &in;
            audio.numInputs = 1;
            audio.outputs[0] = &out;
            audio.numOutputs = 1;
            node->processNode (audio, control, n);
            for (int ch = 0; ch < out.getNumChannels(); ++ch)
                std::copy_n (out.channel (ch), n, result[static_cast<std::size_t> (ch)].data() + pos);
        }
        return result;
    }

private:
    EffectNodePtr node;
    ChannelBuffer in, out;
    int maxBlockSize;
};

/** The dry signal a block's output channel should equal when it passes dry. */
const std::vector<float>& dryFor (const Channels& input, int outChannel)
{
    return input[std::min<std::size_t> (static_cast<std::size_t> (outChannel), input.size() - 1)];
}

double rms (const std::vector<float>& v, std::size_t from, std::size_t to)
{
    double s = 0.0;
    for (std::size_t i = from; i < to; ++i)
        s += static_cast<double> (v[i]) * static_cast<double> (v[i]);
    return std::sqrt (s / static_cast<double> (std::max<std::size_t> (1, to - from)));
}

class Conformance : public testing::TestWithParam<Variant>
{
};
} // namespace

//==============================================================================
TEST (Catalog, CategoriesAndVariantOrder)
{
    // Every block names a palette category; a type's variants are listed together with a
    // non-experimental default first (palette drops and empty variants pick the first)
    std::string previous;
    std::map<std::string, bool> seen;
    for (const auto& e : BlockRegistry::getInstance().getEntries())
    {
        const std::string type = e.type;
        if (type.rfind ("Test", 0) == 0)
            continue;
        EXPECT_NE (std::find_if (std::begin (blockCategories), std::end (blockCategories),
                                 [&] (const char* c) { return std::string (c) == e.category; }),
                   std::end (blockCategories))
            << type << ": unknown category " << e.category;
        if (type != previous)
        {
            EXPECT_FALSE (seen[type]) << type << ": variants not listed together";
            EXPECT_FALSE (e.experimental) << type << ": the default variant is experimental";
            seen[type] = true;
        }
        previous = type;
    }
}

TEST_P (Conformance, SurvivesRatesAndBlockSizes)
{
    const auto loud = noise (1, 12000, 1.0f, 1);
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
        for (const int block : { 1, 7, 64, 333, 2048 })
        {
            Runner r (GetParam(), sr, block, 1);
            for (const auto& ch : r.run (loud))
                for (const float v : ch)
                    ASSERT_TRUE (std::isfinite (v) && std::abs (v) < 8.0f) << sr << " Hz, block " << block;
        }

    // Stereo in, where the input follows its source
    Runner stereo (GetParam(), 48000.0, 64, 2);
    for (const auto& ch : stereo.run (noise (2, 12000, 1.0f, 2)))
        for (const float v : ch)
            ASSERT_TRUE (std::isfinite (v) && std::abs (v) < 8.0f) << "stereo in";
}

TEST_P (Conformance, SurvivesParameterExtremes)
{
    // Every block parameter at its minimum, then all jump to their maximum mid-run (trims
    // and bypass are EffectNode's own, tested elsewhere)
    Runner r (GetParam(), 48000.0, 333, 1);
    const auto& specs = r.get().getParamSpecs();
    const int numBlock = r.get().getNumParams() - EffectNode::numCommonParams;
    for (const bool high : { false, true })
    {
        for (int i = 0; i < numBlock; ++i)
            r.get().setParam (i, high ? specs[static_cast<std::size_t> (i)].max : specs[static_cast<std::size_t> (i)].min);
        for (const auto& ch : r.run (noise (1, 24000, 1.0f, high ? 4u : 3u)))
            for (const float v : ch)
                ASSERT_TRUE (std::isfinite (v) && std::abs (v) < 64.0f) << (high ? "max" : "min");
    }
}

TEST_P (Conformance, MixZeroAndBypassAreLatencyAlignedDry)
{
    for (const int inChannels : { 1, 2 })
        for (const bool viaBypass : { false, true })
        {
            Runner r (GetParam(), 48000.0, 64, inChannels);
            if (viaBypass)
                r.set ("bypass", 1.0f);
            else if (r.has ("mix"))
                r.set ("mix", 0.0f);
            else
                continue;
            // Re-prepare so the setting starts settled
            r.get().prepareNode (48000.0, 64);
            const auto input = noise (inChannels, 9600, 0.5f, 5);
            const auto output = r.run (input);
            const auto latency = static_cast<std::size_t> (r.get().latencySamples());
            for (int ch = 0; ch < r.outChannels(); ++ch)
            {
                const auto& dry = dryFor (input, ch);
                for (std::size_t i = 4800; i < dry.size(); ++i)
                    ASSERT_NEAR (output[static_cast<std::size_t> (ch)][i], dry[i - latency], 1.0e-6f)
                        << (viaBypass ? "bypass" : "mix 0") << ", " << inChannels << " in, channel " << ch << ", sample " << i;
            }
        }
}

TEST_P (Conformance, ReportedLatencyMatchesTheWetPath)
{
    // Time effects (ring-out) delay their wet signal on purpose; their dry path is checked above
    Runner probe (GetParam(), 48000.0, 64, 1);
    if (probe.get().getInfo().tailPolicy == TailPolicy::ringOut)
        GTEST_SKIP() << "ring-out block";

    std::vector<std::pair<std::string, float>> params;
    if (probe.has ("mix"))
        params.push_back ({ "mix", 100.0f });
    for (const double sr : { 48000.0, 96000.0 })
    {
        Runner r (GetParam(), sr, 64, 1, params);
        // Tuba-band noise (rule 6: content mostly below 2 kHz, transients to ~8 kHz)
        auto input = noise (1, 24000, 0.2f, 6);
        double z = 0.0;
        const double k = 1.0 - std::exp (-2.0 * 3.14159265358979 * 4000.0 / sr);
        for (auto& x : input[0])
            x = static_cast<float> (z += (static_cast<double> (x) - z) * k);
        const auto output = r.run (input);
        const int latency = r.get().latencySamples();

        // The lag of the peak cross-correlation between input and wet output
        int best = -1;
        double bestValue = 0.0;
        for (int lag = 0; lag <= 64; ++lag)
        {
            double s = 0.0;
            for (std::size_t i = 4800; i < input[0].size(); ++i)
                s += static_cast<double> (output[0][i]) * static_cast<double> (input[0][i - static_cast<std::size_t> (lag)]);
            if (std::abs (s) > bestValue)
            {
                bestValue = std::abs (s);
                best = lag;
            }
        }
        EXPECT_NEAR (best, latency, 1) << sr << " Hz: reported " << latency << " samples, measured " << best;
    }
}

TEST_P (Conformance, RingOutTailsRetire)
{
    Runner r (GetParam(), 48000.0, 64, 1);
    if (r.get().getInfo().tailPolicy != TailPolicy::ringOut)
        GTEST_SKIP() << "not a ring-out block";

    const double sr = 48000.0;
    r.run (noise (1, 24000, 0.3f, 7));
    const float tail = r.get().tailEstimateSeconds();
    ASSERT_GT (tail, 0.0f);
    ASSERT_LE (tail, 12.0f);

    // After 1.5 x the estimate (capped at 12 s, as the swap engine does) the tail is below -80 dBFS
    const auto silence = static_cast<int> (sr * (std::min (tail * 1.5f, 12.0f) + 0.2f));
    const auto out = r.run (Channels (1, std::vector<float> (static_cast<std::size_t> (silence))));
    const auto last = out[0].size();
    for (const auto& ch : out)
        EXPECT_LT (rms (ch, last - 4800, last), 1.0e-4) << "tail estimate " << tail << " s";
}

INSTANTIATE_TEST_SUITE_P (Blocks, Conformance, testing::ValuesIn (conformanceVariants()),
                          [] (const testing::TestParamInfo<Variant>& info)
                          { return info.param.type + (info.param.variant.empty() ? "" : "_" + info.param.variant); });
