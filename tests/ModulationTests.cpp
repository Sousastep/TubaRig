// SPDX-License-Identifier: GPL-2.0-or-later
// 7c: modulation cords (engine, compiler, edits) and the Modulators (LFO, Env Follower).
#include "engine/blocks/Modulators/ModulatorBlocks.h"
#include "engine/graph/BlockRegistry.h"
#include "engine/graph/Engine.h"
#include "engine/graph/RigEdits.h"

#include <gtest/gtest.h>

#include <cmath>
#include <vector>

using namespace tubarig;

namespace
{
constexpr double pi = 3.141592653589793;

/** Runs a modulator (no audio in, or a sidechain) block by block with an analysis context
    per block; returns its mod outlet. */
struct ModRunner
{
    EffectNodePtr node;
    ChannelBuffer side, out;
    int block;

    ModRunner (const char* type, std::vector<std::pair<const char*, float>> params, double sr = 48000.0, int blockSize = 64)
        : block (blockSize)
    {
        node = BlockRegistry::getInstance().create (type, "");
        for (const auto& [id, v] : params)
            node->setParam (node->findParam (id), v);
        node->prepareNode (sr, block);
        side.allocate (1, block);
        out.allocate (1, block);
    }

    /** `analysisAt (blockIndex)` gives each block's context; `sideIn` the sidechain (or empty). */
    template <typename Analysis>
    std::vector<float> run (int length, Analysis analysisAt, const std::vector<float>& sideIn = {})
    {
        std::vector<float> result (static_cast<std::size_t> (length));
        for (int pos = 0, k = 0; pos < length; pos += block, ++k)
        {
            const int n = std::min (block, length - pos);
            for (int i = 0; i < n; ++i)
                side.channel (0)[i] = sideIn.empty() ? 0.0f : sideIn[static_cast<std::size_t> (pos + i)];
            const AnalysisContext a = analysisAt (k);
            ControlPorts control;
            control.analysis = &a;
            AudioPorts audio;
            audio.numInputs = static_cast<int> (node->getInfo().inputs.size());
            if (audio.numInputs > 0)
                audio.inputs[0] = &side;
            audio.connected[0] = ! sideIn.empty();
            audio.outputs[0] = &out;
            audio.numOutputs = 1;
            node->processNode (audio, control, n);
            std::copy_n (out.channel (0), n, result.data() + pos);
        }
        return result;
    }
    std::vector<float> run (int length) { return run (length, [] (int) { return AnalysisContext {}; }); }
};

float minOf (const std::vector<float>& v, std::size_t from) { return *std::min_element (v.begin() + static_cast<long> (from), v.end()); }
float maxOf (const std::vector<float>& v, std::size_t from) { return *std::max_element (v.begin() + static_cast<long> (from), v.end()); }

RigDescription::Node node (std::string id, std::string type, std::vector<std::pair<std::string, float>> params = {})
{
    return { std::move (id), std::move (type), "", std::move (params) };
}

/** Input -> Gain (mod depth -60 dB) -> Output, plus the given modulators into Gain's mod inlet. */
RigDescription vcaRig (const std::vector<RigDescription::Node>& modulators)
{
    RigDescription rig;
    rig.nodes = { node ("in", "Input", { { "hpf_hz", 0.0f } }), node ("gain", "Gain", { { "mod_db", -60.0f } }), node ("out", "Output") };
    rig.cords = { { "in", "gain", 0, 0 }, { "gain", "out", 0, 0 } };
    for (const auto& m : modulators)
    {
        rig.nodes.push_back (m);
        rig.cords.push_back ({ m.id, "gain", 0, 1 });
    }
    return rig;
}

std::vector<float> render (Engine& engine, const std::vector<float>& input, int block = 64)
{
    std::vector<float> outL (input.size()), outR (input.size());
    for (std::size_t pos = 0; pos < input.size(); pos += static_cast<std::size_t> (block))
    {
        const int n = static_cast<int> (std::min<std::size_t> (static_cast<std::size_t> (block), input.size() - pos));
        const float* in[] = { input.data() + pos };
        float* out[] = { outL.data() + pos, outR.data() + pos };
        engine.process (in, 1, out, 2, n);
    }
    return outL;
}

std::vector<float> sine (double freq, int length, float amp = 0.5f)
{
    std::vector<float> v (static_cast<std::size_t> (length));
    for (int i = 0; i < length; ++i)
        v[static_cast<std::size_t> (i)] = amp * static_cast<float> (std::sin (2.0 * pi * freq * i / 48000.0));
    return v;
}

float peak (const std::vector<float>& v, std::size_t from, std::size_t to)
{
    float m = 0.0f;
    for (std::size_t i = from; i < to; ++i)
        m = std::max (m, std::abs (v[i]));
    return m;
}
} // namespace

//==============================================================================
TEST (Modulators, LfoShapesAndSkew)
{
    using L = LfoBlock;
    EXPECT_NEAR (L::wave (L::sine, 0.0f, 0.5f, 0), 0.0f, 1e-6f);
    EXPECT_NEAR (L::wave (L::sine, 0.5f, 0.5f, 0), 1.0f, 1e-6f);
    EXPECT_NEAR (L::wave (L::triangle, 0.25f, 0.5f, 0), 0.5f, 1e-6f);
    EXPECT_NEAR (L::wave (L::sawDown, 0.25f, 0.5f, 0), 0.75f, 1e-6f);
    EXPECT_NEAR (L::wave (L::sawUp, 0.25f, 0.5f, 0), 0.25f, 1e-6f);
    EXPECT_EQ (L::wave (L::sampleHold, 0.7f, 0.5f, 0.3f), 0.3f);
    // Skew 25 %: the triangle peaks a quarter of the way in, the square is a 25 % pulse
    EXPECT_NEAR (L::wave (L::triangle, 0.25f, 0.25f, 0), 1.0f, 1e-6f);
    EXPECT_EQ (L::wave (L::square, 0.2f, 0.25f, 0), 1.0f);
    EXPECT_EQ (L::wave (L::square, 0.3f, 0.25f, 0), 0.0f);
}

TEST (Modulators, LfoRateSquareAndHold)
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        // 3 Hz sine: rising crossings of 0.5 every sr / 3 samples, spanning 0..1
        ModRunner r ("LFO", { { "rate_hz", 3.0f } }, sr);
        const auto out = r.run (static_cast<int> (sr * 2));
        std::vector<int> ups;
        for (std::size_t i = 1; i < out.size(); ++i)
            if (out[i - 1] < 0.5f && out[i] >= 0.5f)
                ups.push_back (static_cast<int> (i));
        ASSERT_GE (ups.size(), 5u);
        const double period = static_cast<double> (ups.back() - ups.front()) / static_cast<double> (ups.size() - 1);
        EXPECT_NEAR (period, sr / 3.0, sr / 3.0 * 0.002) << sr;
        EXPECT_LT (minOf (out, 1000), 0.001f);
        EXPECT_GT (maxOf (out, 1000), 0.999f);
    }

    // Square: the raw 0..1 wave, high for the first half of the cycle
    ModRunner sq ("LFO", { { "shape", 4.0f }, { "rate_hz", 2.0f } });
    const auto out = sq.run (48000);
    EXPECT_EQ (minOf (out, 1000), 0.0f);
    EXPECT_EQ (maxOf (out, 1000), 1.0f);
    EXPECT_EQ (out[6000], 1.0f);
    EXPECT_EQ (out[18000], 0.0f);

    // S&H: a new value each cycle, held in between (after the 2.5 ms de-click)
    ModRunner sh ("LFO", { { "shape", 5.0f }, { "rate_hz", 4.0f } });
    const auto held = sh.run (48000);
    int changes = 0;
    for (std::size_t c = 1; c < 4; ++c)
    {
        const std::size_t mid = c * 12000 + 6000;
        EXPECT_NEAR (held[mid], held[mid + 3000], 1e-5f);
        changes += std::abs (held[mid] - held[mid - 12000]) > 1e-3f ? 1 : 0;
    }
    EXPECT_GE (changes, 2);
}

TEST (Modulators, LfoRetrigger)
{
    // Saw Up at 1 Hz: an onset in block 150 (sample 9600 + 10) restarts the cycle there
    ModRunner r ("LFO", { { "shape", 3.0f }, { "rate_hz", 1.0f }, { "retrigger", 3.0f } });
    const auto out = r.run (16000, [] (int k) { AnalysisContext a; a.onset = k == 150 ? 10 : -1; return a; });
    EXPECT_NEAR (out[9600], 0.2f, 0.01f);
    EXPECT_LT (out[9610 + 480], 0.02f);  // 10 ms later: back near the start
    EXPECT_NEAR (out[9610 + 4800], 0.1f, 0.01f);

    // Play start: restarts when isPlaying turns on, not while it stays on
    ModRunner p ("LFO", { { "shape", 3.0f }, { "rate_hz", 1.0f }, { "retrigger", 4.0f } });
    const auto played = p.run (24000, [] (int k) { AnalysisContext a; a.isPlaying = k >= 200; return a; });
    EXPECT_LT (played[12800 + 480], 0.02f);
    EXPECT_NEAR (played[12800 + 9600], 0.2f, 0.01f);
}

TEST (Modulators, LfoClassicSmooth)
{
    // Default Smooth 25 %: a sine goes out unsmoothed (no lag)
    ModRunner r ("LFO", { { "rate_hz", 3.0f } });
    const auto sine3 = r.run (48000);
    for (std::size_t i = 0; i < sine3.size(); i += 37)
        EXPECT_NEAR (sine3[i], 0.5 - 0.5 * std::cos (2.0 * pi * 3.0 * static_cast<double> (i) / 48000.0), 2e-4) << i;

    // Square edges: de-clicked over 2.5 ms at 25 %, raw at 0 %, slewed (~40 ms) at 100 %
    const auto maxStep = [] (const std::vector<float>& v, std::size_t from, std::size_t to)
    {
        float m = 0.0f;
        for (std::size_t i = from + 1; i < to; ++i)
            m = std::max (m, std::abs (v[i] - v[i - 1]));
        return m;
    };
    const auto square = [] (float smooth) { return ModRunner ("LFO", { { "shape", 4.0f }, { "rate_hz", 2.0f }, { "smooth", smooth } }).run (48000); };
    const auto def = square (25.0f), raw = square (0.0f), slow = square (100.0f);
    EXPECT_LT (maxStep (def, 11000, 13000), 0.025f);   // the edge at 12000
    EXPECT_EQ (def[12000 + 121], 0.0f);                // raw again after 2.5 ms
    EXPECT_GT (maxStep (raw, 11000, 13000), 0.99f);
    EXPECT_GT (slow[12000 + 1920], 0.3f);              // 40 ms after the edge: still on its way down
    EXPECT_LT (slow[12000 + 1920], 0.5f);
}

TEST (Modulators, EnvelopeFollowerTubaAndSidechain)
{
    // Tuba envelope 0.5: linear 0.5; curve 100 % = dB over 60 dB: (-6.02 + 60) / 60; inverted
    const auto steady = [] (int) { AnalysisContext a; a.envelope = 0.5f; return a; };
    EXPECT_NEAR (ModRunner ("Env Follower", {}).run (24000, steady).back(), 0.5f, 1e-3f);
    EXPECT_NEAR (ModRunner ("Env Follower", { { "curve", 100.0f } }).run (24000, steady).back(), 0.8997f, 1e-3f);
    EXPECT_NEAR (ModRunner ("Env Follower", { { "invert", 1.0f } }).run (24000, steady).back(), 0.5f, 1e-3f);
    EXPECT_NEAR (ModRunner ("Env Follower", { { "gain_db", 6.0206f } }).run (24000, steady).back(), 1.0f, 1e-3f);

    // Attack: 10 ms to 63 % of a step
    ModRunner step ("Env Follower", {});
    const auto rise = step.run (4800, [] (int) { AnalysisContext a; a.envelope = 1.0f; return a; });
    EXPECT_NEAR (rise[480], 0.632f, 0.03f);

    // Sidechain: a 200 Hz sine at 0.5 peak reads ~0.5 (ripple below the peak), the tuba ignored: wired is enough
    ModRunner sc ("Env Follower", {});
    const auto out = sc.run (24000, [] (int) { AnalysisContext a; a.envelope = 0.0f; return a; }, sine (200.0, 24000));
    EXPECT_GT (minOf (out, 12000), 0.4f);
    EXPECT_LE (maxOf (out, 12000), 0.501f);
    EXPECT_NEAR (sc.run (24000, steady).back(), 0.5f, 1e-3f);  // unplugged: the tuba again
}

TEST (Modulation, CordsRouteSumAndFade)
{
    Engine engine;
    engine.prepare (48000.0, 64);
    const auto input = sine (100.0, 48000 * 3 / 2);

    // Unconnected mod inlet reads 0: the gain is unity
    ASSERT_EQ (engine.setRigNow (vcaRig ({})), "");
    auto out = render (engine, input);
    EXPECT_NEAR (peak (out, 24000, out.size()), 0.5f, 0.01f);

    // Two LFOs, each a slow square (high for its first 10 s) trimmed to 0.5, sum to 1: -60 dB
    const auto floorLfo = [] (std::string id)
    { return node (std::move (id), "LFO", { { "shape", 4.0f }, { "rate_hz", 0.05f }, { "trim_out", -6.0206f } }); };
    ASSERT_EQ (engine.setRigNow (vcaRig ({ floorLfo ("lfo"), floorLfo ("lfo2") })), "");
    out = render (engine, input);
    EXPECT_NEAR (peak (out, 24000, out.size()), 0.0005f, 0.0001f);

    // Removing them fades the mod out (no step), back to unity
    ASSERT_EQ (engine.setRigNow (vcaRig ({})), "");
    out = render (engine, input);
    float worst = 0.0f;
    for (std::size_t i = 1; i < out.size(); ++i)
        worst = std::max (worst, std::abs (out[i] - out[i - 1]));
    EXPECT_LT (worst, 0.02f);  // a hard step would be ~0.5; the sine alone moves 0.0065
    EXPECT_NEAR (peak (out, 24000, out.size()), 0.5f, 0.01f);
}

TEST (Modulation, KindsNeverMix)
{
    // The compiler refuses audio <-> mod cords
    Engine engine;
    engine.prepare (48000.0, 64);
    auto bad = vcaRig ({});
    bad.cords.push_back ({ "in", "gain", 0, 1 });
    EXPECT_NE (engine.setRigNow (bad).find ("audio and modulation"), std::string::npos);
    auto bad2 = vcaRig ({ node ("lfo", "LFO") });
    bad2.cords.push_back ({ "lfo", "out", 0, 0 });
    EXPECT_NE (engine.setRigNow (bad2).find ("audio and modulation"), std::string::npos);

    // The editor's checks agree
    RigModel m;
    m.addNode ("in", "Input");
    m.addNode ("gain", "Gain");
    m.addNode ("out", "Output");
    m.addNode ("lfo", "LFO", "Classic");
    m.addNode ("env", "Env Follower", "");
    m.addNode ("g2", "Gain");
    EXPECT_TRUE (edits::connect (m, "in", 0, "gain", 0));
    EXPECT_TRUE (edits::connect (m, "gain", 0, "out", 0));
    EXPECT_FALSE (edits::canWire (m, "in", 0, "gain", 1));
    EXPECT_FALSE (edits::canWire (m, "lfo", 0, "gain", 0));
    EXPECT_FALSE (edits::canWire (m, "lfo", 0, "out", 0));
    EXPECT_TRUE (edits::canWire (m, "in", 0, "env", 0));  // sidechain
    EXPECT_TRUE (edits::connect (m, "lfo", 0, "gain", 1));
    EXPECT_TRUE (edits::connect (m, "env", 0, "gain", 1));  // fan-in

    // Inserting: an audio block on a mod cord, or a modulator on an audio cord, is refused
    const auto cordIndex = [&] (const std::string& from, int toPort)
    {
        const auto all = edits::cords (m);
        for (std::size_t i = 0; i < all.size(); ++i)
            if (all[i].getProperty (ids::from).toString().toStdString() == from && static_cast<int> (all[i].getProperty (ids::toPort)) == toPort)
                return static_cast<int> (i);
        return -1;
    };
    EXPECT_FALSE (edits::canInsertOnCord (m, "g2", cordIndex ("lfo", 1)));
    EXPECT_FALSE (edits::canInsertTypeOnCord (m, "Gain", cordIndex ("lfo", 1)));
    EXPECT_FALSE (edits::canInsertTypeOnCord (m, "Env Follower", cordIndex ("in", 0)));
    EXPECT_FALSE (edits::canInsertTypeOnCord (m, "LFO", cordIndex ("in", 0)));
    EXPECT_TRUE (edits::canInsertTypeOnCord (m, "Gain", cordIndex ("in", 0)));

    // Deleting Gain closes the audio gap only: in -> out, no lfo/env -> out
    edits::deleteBlocks (m, { "gain" });
    const auto left = edits::cords (m);
    ASSERT_EQ (left.size(), 1u);
    EXPECT_EQ (left[0].getProperty (ids::from).toString(), "in");
    EXPECT_EQ (left[0].getProperty (ids::to).toString(), "out");
}
