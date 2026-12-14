// SPDX-License-Identifier: GPL-2.0-or-later
// Block conformance (PLAN_EFFECTS.md §2, gate 1): every registered block + variant, generically.
// A new variant only has to be registered to be checked here; its own behaviour (what makes
// it that effect) gets a unit test of its own.
#include "engine/graph/BlockRegistry.h"
#include "engine/graph/RigEdits.h"
#include "engine/graph/descriptions/Descriptions.h"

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

/** Built-in blocks with ports that can be driven here: inputs and outputs, a modulator (no
    inputs, a mod outlet) or a source (no inputs, an audio outlet: the Metronome). Input/Output
    need the device; the engine tests cover them.
    Test-only blocks that other tests register are skipped. */
std::vector<Variant> conformanceVariants()
{
    std::vector<Variant> v;
    for (const auto& e : BlockRegistry::getInstance().getEntries())
    {
        if (std::string (e.type).rfind ("Test", 0) == 0)
            continue;
        const auto info = e.create()->info();
        if (! info.outputs.empty() && std::string (e.type) != "Input")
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

/** One node run directly, with a buffer per port. Audio inlets all get the input, mod
    inlets the mod signal (0 = unconnected); the result is output port 0 plus any further
    audio outputs. */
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
        ins.resize (info.inputs.size());
        outs.resize (info.outputs.size());
        for (std::size_t p = 0; p < ins.size(); ++p)
        {
            const auto& spec = info.inputs[p];
            ins[p].allocate (spec.channels == PortSpec::autoChannels ? inChannels : spec.channels, maxBlock);
        }
        const int follow = ins.empty() ? 1 : ins[0].getNumChannels();
        for (std::size_t p = 0; p < outs.size(); ++p)
            outs[p].allocate (info.outputs[p].channels == PortSpec::autoChannels ? follow : info.outputs[p].channels, maxBlock);
    }

    void set (const std::string& id, float value) { node->setParam (node->findParam (id.c_str()), value); }
    bool has (const std::string& id) const { return node->findParam (id.c_str()) >= 0; }
    EffectNode& get() { return *node; }
    int outChannels() const { return outs[0].getNumChannels(); }

    /** Audio in on port 0 and audio out on port 0: the path dry, mix and latency refer to. */
    bool audioPath() const
    {
        const auto& info = node->getInfo();
        return ! info.inputs.empty() && info.inputs[0].kind == PortKind::audio && info.outputs[0].kind == PortKind::audio;
    }
    bool modOut() const { return node->getInfo().outputs[0].kind == PortKind::mod; }
    bool hasModIn() const
    {
        const auto& in = node->getInfo().inputs;
        return std::any_of (in.begin(), in.end(), [] (const PortSpec& p) { return p.kind == PortKind::mod; });
    }

    /** Feeds `input` (its channel count is mixed to the port's: copied or channel 0 reused). */
    Channels run (const Channels& input, const std::vector<float>* mod = nullptr)
    {
        const std::size_t length = input[0].size();
        Channels result (static_cast<std::size_t> (outChannels()), std::vector<float> (length));
        const auto& info = node->getInfo();
        ControlPorts control;
        for (std::size_t pos = 0; pos < length; pos += static_cast<std::size_t> (maxBlockSize))
        {
            const int n = static_cast<int> (std::min<std::size_t> (static_cast<std::size_t> (maxBlockSize), length - pos));
            AudioPorts audio;
            for (std::size_t p = 0; p < ins.size(); ++p)
            {
                auto& b = ins[p];
                for (int ch = 0; ch < b.getNumChannels(); ++ch)
                {
                    if (info.inputs[p].kind == PortKind::mod)
                    {
                        if (mod != nullptr)
                            std::copy_n (mod->data() + pos, n, b.channel (ch));
                        else
                            std::fill_n (b.channel (ch), n, 0.0f);
                    }
                    else
                    {
                        std::copy_n (input[std::min<std::size_t> (static_cast<std::size_t> (ch), input.size() - 1)].data() + pos, n, b.channel (ch));
                    }
                }
                audio.inputs[p] = &b;
            }
            audio.numInputs = static_cast<int> (ins.size());
            for (std::size_t p = 0; p < outs.size(); ++p)
                audio.outputs[p] = &outs[p];
            audio.numOutputs = static_cast<int> (outs.size());
            node->processNode (audio, control, n);
            for (int ch = 0; ch < outChannels(); ++ch)
                std::copy_n (outs[0].channel (ch), n, result[static_cast<std::size_t> (ch)].data() + pos);
            // Further audio outputs add in: a crossover's bands sum to an allpass of its input
            for (std::size_t p = 1; p < outs.size(); ++p)
                if (info.outputs[p].kind == PortKind::audio)
                    for (int ch = 0; ch < std::min (outChannels(), outs[p].getNumChannels()); ++ch)
                        for (int i = 0; i < n; ++i)
                            result[static_cast<std::size_t> (ch)][pos + static_cast<std::size_t> (i)] += outs[p].channel (ch)[i];
        }
        return result;
    }

private:
    EffectNodePtr node;
    std::vector<ChannelBuffer> ins, outs;
    int maxBlockSize;
};

/** Output in range: audio bounded, modulation within 0..1 (and, with `maxStep`, smooth). */
void expectInRange (Runner& r, const Channels& out, float audioLimit, const std::string& what, float maxStep = 0.0f)
{
    for (const auto& ch : out)
        for (std::size_t i = 0; i < ch.size(); ++i)
        {
            const float v = ch[i];
            ASSERT_TRUE (std::isfinite (v)) << what << ", sample " << i;
            if (r.modOut())
            {
                ASSERT_TRUE (v >= 0.0f && v <= 1.0f) << what << ": mod out " << v << ", sample " << i;
                if (maxStep > 0.0f && i > 0)
                    ASSERT_LE (std::abs (v - ch[i - 1]), maxStep) << what << ": mod step, sample " << i;
            }
            else
            {
                ASSERT_LT (std::abs (v), audioLimit) << what << ", sample " << i;
            }
        }
}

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

TEST (Catalog, TextIsAscii)
{
    // The UI turns these into yup::String as plain ASCII, so a UTF-8 character such as a
    // degree sign shows up as two (e.g. "180 °" read as "180Â°"); keep every shown text ASCII
    const auto ascii = [] (const std::string& t)
    {
        return std::all_of (t.begin(), t.end(), [] (char c) { return static_cast<unsigned char> (c) < 128; });
    };
    for (const auto& e : blockCatalog())
    {
        const auto name = e.type + " " + e.variant;
        for (const auto& t : { e.type, e.variant, e.category, e.description, e.sources })
            EXPECT_TRUE (ascii (t)) << name << ": " << t;
        for (const auto& p : e.params)
            for (const char* t : { p.id, p.name, p.unit, p.description, p.choices })
                EXPECT_TRUE (t == nullptr || ascii (t)) << name << ": parameter " << p.id << ": " << t;
        for (const auto& f : e.files)
            for (const char* t : { f.id, f.name, f.description })
                EXPECT_TRUE (t == nullptr || ascii (t)) << name << ": file slot " << f.id;
    }
}

TEST (Catalog, EveryBlockIsDescribed)
{
    // The inspector's hover help: every block, variant, parameter and file slot has a
    // description, every block names its sources, and each fits the inspector's panel
    // (~33 characters a line)
    for (const auto& e : blockCatalog())
    {
        if (e.type.rfind ("Test", 0) == 0)
            continue;
        const auto name = e.type + " " + e.variant;
        EXPECT_FALSE (e.description.empty()) << name << ": no description";
        EXPECT_FALSE (e.sources.empty()) << name << ": no sources";
        EXPECT_LE (e.description.size() + e.sources.size(), 420u) << name << ": description + sources too long for the panel";
        for (const auto& p : e.params)
        {
            EXPECT_NE (*p.description, 0) << name << ": parameter " << p.id << " has no description";
            EXPECT_LE (std::string (p.description).size(), 240u) << name << ": parameter " << p.id << "'s description is too long";
        }
        for (const auto& f : e.files)
            EXPECT_NE (*f.description, 0) << name << ": file slot " << f.id << " has no description";
    }

    // Every description entry names a registered block (and variant), and every parameter it
    // describes exists there (in some variant, for a type's shared entry), so none goes stale
    for (const auto& d : descriptions::all())
    {
        const std::string type = d.type, variant = d.variant;
        if (type == "*")
            continue;
        std::vector<const CatalogEntry*> matches;
        for (const auto& e : blockCatalog())
            if (e.type == type && (variant.empty() || e.variant == variant))
                matches.push_back (&e);
        ASSERT_FALSE (matches.empty()) << "descriptions name an unknown block: " << type << " " << variant;
        for (const auto& p : d.params)
        {
            const std::string id = p.id;
            const bool known = std::any_of (matches.begin(), matches.end(), [&] (const CatalogEntry* e)
            {
                if (id.rfind ("file:", 0) == 0)
                    return std::any_of (e->files.begin(), e->files.end(), [&] (const FileSlot& f) { return id.substr (5) == f.id; });
                return std::any_of (e->params.begin(), e->params.end(), [&] (const ParamSpec& s) { return id == s.id; });
            });
            EXPECT_TRUE (known) << type << " " << variant << ": describes an unknown parameter " << id;
        }
    }
}

TEST_P (Conformance, SurvivesRatesAndBlockSizes)
{
    // Modulation outlets stay in 0..1 and move by at most 0.05 a sample at default settings
    const auto loud = noise (1, 12000, 1.0f, 1);
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
        for (const int block : { 1, 7, 64, 333, 2048 })
        {
            Runner r (GetParam(), sr, block, 1);
            expectInRange (r, r.run (loud), 8.0f, std::to_string (static_cast<int> (sr)) + " Hz, block " + std::to_string (block), 0.05f);
        }

    // Stereo in, where the input follows its source
    Runner stereo (GetParam(), 48000.0, 64, 2);
    expectInRange (stereo, stereo.run (noise (2, 12000, 1.0f, 2)), 8.0f, "stereo in", 0.05f);
}

TEST_P (Conformance, SurvivesParameterExtremes)
{
    // Every block parameter at its minimum, then all jump to their maximum mid-run (trims
    // and bypass are EffectNode's own, tested elsewhere); mod inlets at 0, then at 1
    Runner r (GetParam(), 48000.0, 333, 1);
    const auto& specs = r.get().getParamSpecs();
    const int numBlock = r.get().getNumParams() - EffectNode::numCommonParams;
    const std::vector<float> full (24000, 1.0f);
    for (const bool high : { false, true })
    {
        for (int i = 0; i < numBlock; ++i)
            r.get().setParam (i, high ? specs[static_cast<std::size_t> (i)].max : specs[static_cast<std::size_t> (i)].min);
        for (const auto* mod : { static_cast<const std::vector<float>*> (nullptr), &full })
            expectInRange (r, r.run (noise (1, 24000, 1.0f, high ? 4u : 3u), mod), r.hasModIn() ? 2048.0f : 64.0f,
                           std::string (high ? "max" : "min") + (mod != nullptr ? ", mod 1" : ""));
    }
}

TEST_P (Conformance, ModInletSweepIsClickFree)
{
    // A mod inlet swept smoothly 0 -> 1 -> 0 (every 0.5 s) never makes a sharper output than
    // the mod held anywhere along the way: per-sample second difference within +6 dB of the
    // largest of the mod held at 0, 0.1, ... 1, on a 110 Hz sine. With the mod-depth params at their max, then their min.
    Runner probe (GetParam(), 48000.0, 64, 1);
    if (! probe.hasModIn())
        GTEST_SKIP() << "no mod inlet";

    const double sr = 48000.0;
    const std::size_t length = 48000;
    Channels sine (1, std::vector<float> (length));
    std::vector<float> sweep (length);
    for (std::size_t i = 0; i < length; ++i)
    {
        const double t = static_cast<double> (i) / sr;
        sine[0][i] = static_cast<float> (0.25 * std::sin (2.0 * 3.14159265358979 * 110.0 * t));
        sweep[i] = static_cast<float> (0.5 - 0.5 * std::cos (2.0 * 3.14159265358979 * t / 0.5));
    }
    const auto sharpest = [] (const Channels& out)
    {
        double m = 0.0;
        for (const auto& ch : out)
            for (std::size_t i = 2400; i < ch.size(); ++i)
                m = std::max (m, std::abs (static_cast<double> (ch[i]) - 2.0 * static_cast<double> (ch[i - 1]) + static_cast<double> (ch[i - 2])));
        return m;
    };

    const auto& specs = probe.get().getParamSpecs();
    for (const bool high : { true, false })
    {
        std::vector<std::pair<std::string, float>> params;
        for (const auto& spec : specs)
            if (std::string (spec.role) == "mod_depth")
                params.push_back ({ spec.id, high ? spec.max : spec.min });
        const auto runWith = [&] (const std::vector<float>& mod)
        {
            Runner r (GetParam(), sr, 64, 1, params);
            return r.run (sine, &mod);
        };
        const auto swept = runWith (sweep);
        for (const auto& ch : swept)
            for (const float v : ch)
                ASSERT_TRUE (std::isfinite (v));
        // Held at 0, 0.1, ... 1: a resonant filter is loudest with its cutoff on the sine,
        // somewhere in the middle of the sweep
        double reference = 0.0;
        for (int k = 0; k <= 10; ++k)
            reference = std::max (reference, sharpest (runWith (std::vector<float> (length, 0.1f * static_cast<float> (k)))));
        EXPECT_LE (sharpest (swept), 2.0 * reference + 1.0e-6) << (high ? "mod depth max" : "mod depth min");
    }
}

TEST_P (Conformance, MixZeroAndBypassAreLatencyAlignedDry)
{
    // A modulator bypassed fades to 0 (an unconnected mod inlet's value), and so does a source
    // (no input: no dry). A block without bypass (Metronome) is switched off by its own toggle.
    if (Runner probe (GetParam(), 48000.0, 64, 1); probe.modOut() || probe.get().getInfo().inputs.empty())
    {
        const auto info = probe.get().getInfo();
        if (info.hasBypass)
            probe.set ("bypass", 1.0f);
        else
            probe.set (info.bypassParam, 0.0f);
        probe.get().prepareNode (48000.0, 64);
        for (const auto& ch : probe.run (noise (1, 4800, 0.5f, 5)))
            for (const float v : ch)
                ASSERT_EQ (v, 0.0f) << "bypassed modulator or source";
        return;
    }
    if (! Runner (GetParam(), 48000.0, 64, 1).audioPath())
        GTEST_SKIP() << "no audio path";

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
    if (! probe.audioPath())
        GTEST_SKIP() << "no audio path";
    if (! probe.get().getInfo().latencyMeasurable)
        GTEST_SKIP() << "the wet path isn't a filtered copy of the input";

    // A filter's group delay isn't latency: its cutoff goes to the top and its resonance to
    // 0 (the default lowpass at 800 Hz delays tuba-band noise by ~12 samples, all of it phase)
    std::vector<std::pair<std::string, float>> params;
    if (probe.has ("mix"))
        params.push_back ({ "mix", 100.0f });
    bool filter = false;
    for (const auto& spec : probe.get().getParamSpecs())
    {
        if (std::string (spec.role) == "cutoff")
        {
            params.push_back ({ spec.id, spec.max });
            filter = true;
        }
        if (std::string (spec.role) == "resonance")  // a resonant peak adds phase too
            params.push_back ({ spec.id, spec.min });
        if (std::string (spec.role) == "feedback")  // a comb with no feedback is its dry path
            params.push_back ({ spec.id, std::clamp (0.0f, spec.min, spec.max) });
    }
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
        for (int lag = 0; lag <= std::max (64, latency + 8); ++lag)  // lookahead limiters reach ~300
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
        // Even at 20 kHz a 4-pole lowpass lags ~1 sample at 48 kHz (~2 at 96): allow that late
        const int lateBy = filter ? static_cast<int> (std::lround (sr / 48000.0)) : 0;
        EXPECT_GE (best, latency - 1) << sr << " Hz: reported " << latency << " samples, measured " << best;
        EXPECT_LE (best, latency + 1 + lateBy) << sr << " Hz: reported " << latency << " samples, measured " << best;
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
    const auto silence = static_cast<int> (sr * static_cast<double> (std::min (tail * 1.5f, 12.0f) + 0.2f));
    const auto out = r.run (Channels (1, std::vector<float> (static_cast<std::size_t> (silence))));
    const auto last = out[0].size();
    for (const auto& ch : out)
        EXPECT_LT (rms (ch, last - 4800, last), 1.0e-4) << "tail estimate " << tail << " s";
}

INSTANTIATE_TEST_SUITE_P (Blocks, Conformance, testing::ValuesIn (conformanceVariants()),
                          [] (const testing::TestParamInfo<Variant>& info)
                          {
                              auto name = info.param.type + (info.param.variant.empty() ? "" : "_" + info.param.variant);
                              std::replace_if (name.begin(), name.end(), [] (char c) { return ! std::isalnum (static_cast<unsigned char> (c)); }, '_');
                              return name;
                          });

