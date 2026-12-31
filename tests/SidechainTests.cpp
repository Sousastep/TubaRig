// SPDX-License-Identifier: GPL-2.0-or-later
// Batch 7: the Dynamics blocks' sidechain inlet, per-cord latency compensation, and the
// unsmoothed gain-reduction meter.
#include "engine/blocks/Dynamics/Dynamics.h"
#include "engine/graph/BlockRegistry.h"
#include "engine/graph/Engine.h"
#include "engine/graph/RigEdits.h"
#include "engine/graph/RigModel.h"

#include <gtest/gtest.h>

#include <cmath>
#include <string>
#include <vector>

using namespace tubarig;

namespace
{
constexpr double sr = 48000.0;
constexpr double pi = 3.141592653589793;

struct Variant
{
    const char* type;
    const char* variant;
};

const std::vector<Variant>& keyedBlocks()
{
    static const std::vector<Variant> v {
        { "Compressor", "Clean" }, { "Compressor", "VCA" }, { "Compressor", "Vari-mu" }, { "Compressor", "Opto" },
        { "Limiter", "Clean" },    { "Limiter", "Brickwall" }, { "Limiter", "Modern" }, { "Noise Gate", "" },
        { "Transient Shaper", "LDR" },
    };
    return v;
}

RigDescription::Node node (std::string id, std::string type, std::string variant = {}, std::vector<std::pair<std::string, float>> params = {})
{
    return { std::move (id), std::move (type), std::move (variant), std::move (params) };
}

/** A tuba-ish test signal: 55 Hz + harmonics in swelling notes with silences between. */
std::vector<float> notes (int length, float amp = 0.6f)
{
    std::vector<float> v (static_cast<std::size_t> (length));
    for (int i = 0; i < length; ++i)
    {
        const double t = i / sr;
        const double phase = std::fmod (t, 0.5);
        const double env = phase < 0.35 ? std::sin (pi * phase / 0.35) : 0.0;
        const double x = std::sin (2 * pi * 55 * t) + 0.5 * std::sin (2 * pi * 110 * t) + 0.25 * std::sin (2 * pi * 330 * t);
        v[static_cast<std::size_t> (i)] = static_cast<float> (static_cast<double> (amp) * env * x / 1.75);
    }
    return v;
}

/** Renders up to two device inputs; returns output channel 0. */
std::vector<float> render (Engine& engine, const std::vector<float>& in0, const std::vector<float>* in1 = nullptr, int block = 64)
{
    std::vector<float> outL (in0.size()), outR (in0.size());
    for (std::size_t pos = 0; pos < in0.size(); pos += static_cast<std::size_t> (block))
    {
        const int n = static_cast<int> (std::min<std::size_t> (static_cast<std::size_t> (block), in0.size() - pos));
        const float* in[] = { in0.data() + pos, in1 != nullptr ? in1->data() + pos : in0.data() + pos };
        float* out[] = { outL.data() + pos, outR.data() + pos };
        engine.process (in, in1 != nullptr ? 2 : 1, out, 2, n);
    }
    return outL;
}

double rmsDb (const std::vector<float>& v, std::size_t from, std::size_t to)
{
    double s = 0.0;
    for (std::size_t i = from; i < to; ++i)
        s += static_cast<double> (v[i]) * static_cast<double> (v[i]);
    return 10.0 * std::log10 (std::max (1.0e-20, s / static_cast<double> (to - from)));
}

/** Input -> block -> Output, plus (keyed) Input -> the block's sidechain. */
RigDescription chain (const Variant& b, bool keyed, std::vector<std::pair<std::string, float>> params = {})
{
    RigDescription rig;
    rig.nodes = { node ("in", "Input", {}, { { "hpf_hz", 0.0f } }), node ("dyn", b.type, b.variant, std::move (params)), node ("out", "Output") };
    rig.cords = { { "in", "dyn", 0, 0 }, { "dyn", "out", 0, 0 } };
    if (keyed)
        rig.cords.push_back ({ "in", "dyn", 0, 1 });
    return rig;
}
} // namespace

//==============================================================================
TEST (Sidechain, EveryDynamicsBlockButTheClipperHasOne)
{
    for (const auto& e : blockCatalog())
    {
        if (e.category != "Dynamics")
            continue;
        const bool clipper = e.type == "Limiter" && e.variant == "Clipper";
        const bool has = e.inputNames.size() == 2 && e.inputNames[1] == "sidechain";
        EXPECT_EQ (has, ! clipper) << e.type << " " << e.variant;
    }
    for (const auto& b : keyedBlocks())
    {
        const auto node = BlockRegistry::getInstance().create (b.type, b.variant);
        ASSERT_NE (node, nullptr) << b.type;
        const auto& in = node->getInfo().inputs;
        ASSERT_EQ (in.size(), 2u) << b.type << " " << b.variant;
        EXPECT_FALSE (in[0].sidechain);
        EXPECT_TRUE (in[1].sidechain);
        EXPECT_EQ (in[1].kind, PortKind::audio);
    }
}

TEST (Sidechain, KeyedByItsOwnInputSoundsExactlyLikeUnwired)
{
    // The key gets the same gains, filters and oversampling the input does, so wiring the
    // input into the sidechain changes nothing (each block at a level where it works hard)
    const auto in = notes (static_cast<int> (sr * 1.2));
    for (const auto& b : keyedBlocks())
    {
        std::vector<std::pair<std::string, float>> p;
        if (std::string (b.type) == "Noise Gate")
            p = { { "threshold_db", -20.0f } };
        if (std::string (b.type) == "Limiter")
            p = { { "gain_db", 12.0f } };

        Engine plain, keyed;
        plain.prepare (sr, 64);
        keyed.prepare (sr, 64);
        ASSERT_EQ (plain.setRigNow (chain (b, false, p)), "");
        ASSERT_EQ (keyed.setRigNow (chain (b, true, p)), "");
        const auto a = render (plain, in), k = render (keyed, in);
        double worst = 0.0;
        for (std::size_t i = 0; i < a.size(); ++i)
            worst = std::max (worst, static_cast<double> (std::abs (a[i] - k[i])));
        EXPECT_LT (worst, 1.0e-6) << b.type << " " << b.variant;
        EXPECT_GT (rmsDb (a, a.size() / 2, a.size()), -40.0) << b.type << " " << b.variant << " is silent";
    }
}

TEST (Sidechain, TheDetectorHearsOnlyTheKey)
{
    // Main input loud on device channel 0, key on channel 1
    const int length = static_cast<int> (sr * 1.0);
    const auto loud = notes (length, 0.6f);
    const std::vector<float> silent (static_cast<std::size_t> (length), 0.0f);

    for (const auto& b : keyedBlocks())
    {
        const bool gate = std::string (b.type) == "Noise Gate";
        const bool ldr = std::string (b.type) == "Transient Shaper";
        RigDescription rig;
        rig.nodes = { node ("in", "Input", {}, { { "hpf_hz", 0.0f } }), node ("key", "Input", {}, { { "hpf_hz", 0.0f }, { "channel", 1.0f } }),
                      node ("dyn", b.type, b.variant, gate ? std::vector<std::pair<std::string, float>> { { "threshold_db", -30.0f } }
                                                           : std::vector<std::pair<std::string, float>> {}),
                      node ("out", "Output") };
        rig.cords = { { "in", "dyn", 0, 0 }, { "key", "dyn", 0, 1 }, { "dyn", "out", 0, 0 } };
        if (ldr)
            continue;  // no threshold: nothing to hold shut or keep from reducing

        Engine engine;
        engine.prepare (sr, 64);
        ASSERT_EQ (engine.setRigNow (rig), "");
        const auto out = render (engine, loud, &silent);

        if (gate)
        {
            // A silent key keeps the gate shut however loud the input
            EXPECT_LT (rmsDb (out, out.size() / 2, out.size()), -70.0);
        }
        else
        {
            // A silent key: no reduction (Vari-mu's model idles at about 0.3 dB)
            float gr = 0.0f;
            for (const auto& v : engine.getNodes())
                if (v.id == "dyn")
                    gr = v.node->takeGainReductionDb();
            EXPECT_LT (gr, 0.5f) << b.type << " " << b.variant;
        }
    }

    // And a loud key makes a compressor work on a quiet input
    RigDescription rig;
    rig.nodes = { node ("in", "Input", {}, { { "hpf_hz", 0.0f } }), node ("key", "Input", {}, { { "hpf_hz", 0.0f }, { "channel", 1.0f } }),
                  node ("dyn", "Compressor", "Clean", { { "threshold_db", -30.0f }, { "ratio", 8.0f } }), node ("out", "Output") };
    rig.cords = { { "in", "dyn", 0, 0 }, { "key", "dyn", 0, 1 }, { "dyn", "out", 0, 0 } };
    Engine engine;
    engine.prepare (sr, 64);
    ASSERT_EQ (engine.setRigNow (rig), "");
    const auto quiet = notes (length, 0.01f);
    const auto out = render (engine, quiet, &loud);
    EXPECT_LT (rmsDb (out, 0, out.size()) - rmsDb (quiet, 0, quiet.size()), -10.0);
}

TEST (Sidechain, UnwiringReturnsToTheInput)
{
    // A gate keyed by a silent channel is shut; once the sidechain cord goes, it follows its input
    const int length = static_cast<int> (sr * 0.5);
    const auto loud = notes (length, 0.6f);
    const std::vector<float> silent (static_cast<std::size_t> (length), 0.0f);
    RigDescription rig;
    rig.nodes = { node ("in", "Input", {}, { { "hpf_hz", 0.0f } }), node ("key", "Input", {}, { { "hpf_hz", 0.0f }, { "channel", 1.0f } }),
                  node ("gate", "Noise Gate", {}, { { "threshold_db", -30.0f } }), node ("out", "Output") };
    rig.cords = { { "in", "gate", 0, 0 }, { "key", "gate", 0, 1 }, { "gate", "out", 0, 0 } };
    Engine engine;
    engine.prepare (sr, 64);
    ASSERT_EQ (engine.setRigNow (rig), "");
    auto out = render (engine, loud, &silent);
    EXPECT_LT (rmsDb (out, out.size() / 2, out.size()), -70.0);

    rig.cords.erase (rig.cords.begin() + 1);
    ASSERT_EQ (engine.setRigNow (rig), "");
    out = render (engine, loud, &silent);
    EXPECT_NEAR (rmsDb (out, out.size() / 2, out.size()), rmsDb (loud, loud.size() / 2, loud.size()), 0.5);
}

TEST (Sidechain, DeletingItsSourceReturnsToTheInput)
{
    // The key's block is deleted, not only its cord: no other edit follows, and the block must
    // work on its input again. A Gain is crossfaded out, a Delay rings out (its tail is no key)
    const auto in = notes (static_cast<int> (sr * 1.5));
    for (const auto& b : keyedBlocks())
        for (const char* source : { "Gain", "Delay" })
        {
            const auto unwired = chain (b, false, std::string (b.type) == "Noise Gate" ? std::vector<std::pair<std::string, float>> { { "threshold_db", -20.0f } }
                                                                                       : std::vector<std::pair<std::string, float>> {});
            auto keyed = unwired;
            keyed.nodes.push_back (node ("key", source));
            keyed.cords.push_back ({ "in", "key", 0, 0 });
            keyed.cords.push_back ({ "key", "dyn", 0, 1 });

            Engine never, deleted;
            never.prepare (sr, 64);
            deleted.prepare (sr, 64);
            ASSERT_EQ (never.setRigNow (unwired), "");
            ASSERT_EQ (deleted.setRigNow (keyed), "");
            render (never, in);
            render (deleted, in);
            ASSERT_EQ (deleted.setRigNow (unwired), "");
            const auto expected = render (never, in);
            const auto out = render (deleted, in);
            EXPECT_NEAR (rmsDb (out, out.size() / 3, out.size()), rmsDb (expected, out.size() / 3, out.size()), 0.1)
                << b.type << " " << b.variant << " keyed by a " << source;
        }
}

TEST (Sidechain, AnEnvFollowerReturnsToTheTubaWhenItsSourceIsGone)
{
    // Its envelope fades the tuba out (a Crossfade to nothing), so the level tells what it hears
    const auto in = notes (static_cast<int> (sr * 1.5));
    RigDescription rig;
    rig.nodes = { node ("in", "Input", {}, { { "hpf_hz", 0.0f } }), node ("env", "Env Follower"),
                  node ("dyn", "Crossfade"), node ("out", "Output") };
    rig.cords = { { "in", "dyn", 0, 0 }, { "env", "dyn", 0, 2 }, { "dyn", "out", 0, 0 } };
    auto wired = rig;
    wired.nodes.push_back (node ("key", "Gain", {}, { { "gain_db", -60.0f } }));
    wired.cords.push_back ({ "in", "key", 0, 0 });
    wired.cords.push_back ({ "key", "env", 0, 0 });
    Engine never, deleted;
    never.prepare (sr, 64);
    deleted.prepare (sr, 64);
    ASSERT_EQ (never.setRigNow (rig), "");
    ASSERT_EQ (deleted.setRigNow (wired), "");
    const auto tuba = render (never, in);
    const auto quiet = render (deleted, in);
    ASSERT_GT (std::abs (rmsDb (tuba, tuba.size() / 3, tuba.size()) - rmsDb (quiet, quiet.size() / 3, quiet.size())), 1.0);
    ASSERT_EQ (deleted.setRigNow (rig), "");
    const auto expected = render (never, in);
    const auto out = render (deleted, in);
    EXPECT_NEAR (rmsDb (out, out.size() / 3, out.size()), rmsDb (expected, out.size() / 3, out.size()), 0.1);
}

//==============================================================================
TEST (CordCompensation, OffMeansNoDelayAndNoWait)
{
    // in -> Compressor Clean (10 ms lookahead) -> gate; in -> gate's sidechain
    const auto rigWith = [] (bool compensate, float rangeDb)
    {
        RigDescription rig;
        rig.nodes = { node ("in", "Input", {}, { { "hpf_hz", 0.0f } }),
                      node ("comp", "Compressor", "Clean", { { "lookahead", 2.0f }, { "ratio", 1.0f } }),  // a 10 ms delay, no compression
                      node ("gate", "Noise Gate", {}, { { "threshold_db", -40.0f }, { "attack_ms", 5.0f }, { "range_db", rangeDb } }), node ("out", "Output") };
        rig.cords = { { "in", "comp", 0, 0 }, { "comp", "gate", 0, 0 }, { "in", "gate", 0, 1, compensate }, { "gate", "out", 0, 0 } };
        return rig;
    };
    const int lookahead = 480;  // 10 ms at 48 kHz

    for (const bool compensate : { true, false })
    {
        Engine engine;
        engine.prepare (sr, 64);
        ASSERT_EQ (engine.setRigNow (rigWith (compensate, -80.0f)), "");
        for (const auto& c : engine.getCords())
            if (c.cord.to == "gate" && c.cord.toPort == 1)
            {
                EXPECT_EQ (c.cord.compensate, compensate);
                EXPECT_EQ (c.delay, compensate ? lookahead : 0);
            }
        for (const auto& v : engine.getNodes())
            if (v.id == "gate")
                EXPECT_EQ (v.latency, lookahead);  // the main path decides

        // A burst after silence: uncompensated, the key arrives 10 ms early, so the gate is
        // already open when the burst does; compensated, its 5 ms attack eats the start
        const int start = 4800, length = 9600;
        std::vector<float> in (static_cast<std::size_t> (length), 0.0f);
        for (int i = start; i < length; ++i)
            in[static_cast<std::size_t> (i)] = 0.5f * static_cast<float> (std::sin (2 * pi * 110 * (i - start) / sr));
        const auto out = render (engine, in);
        Engine ungated;  // the same chain with the gate doing nothing (Range 0 dB)
        ungated.prepare (sr, 64);
        ASSERT_EQ (ungated.setRigNow (rigWith (compensate, 0.0f)), "");
        const auto ref = render (ungated, in);
        const auto at = static_cast<std::size_t> (start + lookahead);
        EXPECT_LT (rmsDb (ref, at - 48, at), -100.0);  // the burst arrives at the lookahead
        const double firstMs = rmsDb (out, at, at + 48) - rmsDb (ref, at, at + 48);
        if (compensate)
            EXPECT_LT (firstMs, -20.0);
        else
            EXPECT_NEAR (firstMs, 0.0, 0.01);
    }
}

TEST (CordCompensation, OnlyUncompensatedInputsMeanNoArrivalDelay)
{
    // A block fed only by an uncompensated cord starts at 0: a parallel path that joins later is
    // aligned to that, not to the latent source
    RigDescription rig;
    rig.nodes = { node ("in", "Input", {}, { { "hpf_hz", 0.0f } }), node ("comp", "Compressor", "Clean", { { "lookahead", 2.0f } }),
                  node ("g", "Gain"), node ("out", "Output") };
    rig.cords = { { "in", "comp", 0, 0 }, { "comp", "g", 0, 0, false }, { "g", "out", 0, 0 } };
    Engine engine;
    engine.prepare (sr, 64);
    ASSERT_EQ (engine.setRigNow (rig), "");
    for (const auto& v : engine.getNodes())
        if (v.id == "g")
            EXPECT_EQ (v.latency, 0);
}

TEST (CordCompensation, SavedLoadedUndoneAndPasted)
{
    RigModel model;
    model.addNode ("in", "Input");
    model.addNode ("g", "Gain");
    model.addNode ("out", "Output");
    model.connect ("in", 0, "g", 0);
    model.connect ("g", 0, "out", 0);
    EXPECT_TRUE (edits::compensates (edits::cords (model)[0]));

    edits::setCompensation (model, 0, false);
    EXPECT_FALSE (edits::compensates (edits::cords (model)[0]));
    EXPECT_FALSE (RigDescription::fromModel (model).cords[0].compensate);
    EXPECT_TRUE (RigDescription::fromModel (model).cords[1].compensate);

    // Round trip through JSON; a cord that compensates writes nothing
    const auto json = model.toJsonString();
    EXPECT_GE (json.indexOf ("compensate"), 0);
    EXPECT_EQ (json.indexOf ("compensate"), json.lastIndexOf ("compensate"));
    RigModel loaded;
    ASSERT_TRUE (RigModel::fromJsonString (json, loaded).wasOk());
    EXPECT_FALSE (RigDescription::fromModel (loaded).cords[0].compensate);
    EXPECT_TRUE (RigDescription::fromModel (loaded).cords[1].compensate);

    // One undo step each way
    model.getUndoManager().undo();
    EXPECT_TRUE (edits::compensates (edits::cords (model)[0]));
    model.getUndoManager().redo();
    EXPECT_FALSE (edits::compensates (edits::cords (model)[0]));
    edits::setCompensation (model, 0, true);
    EXPECT_TRUE (edits::compensates (edits::cords (model)[0]));
    EXPECT_FALSE (model.getTree().getChild (3).hasProperty (ids::compensate));
    edits::setCompensation (model, 0, false);

    // Paste keeps it
    const auto clip = edits::copyBlocks (model, { "in", "g" });
    const auto pasted = edits::pasteBlocks (model, clip, 10.0f, 10.0f);
    ASSERT_EQ (pasted.size(), 2u);
    const auto all = RigDescription::fromModel (model).cords;
    ASSERT_EQ (all.size(), 3u);
    EXPECT_EQ (all[2].from, pasted[0]);
    EXPECT_FALSE (all[2].compensate);
}

//==============================================================================
TEST (GainReductionMeter, ShowsTheRawReductionAndHoldsWithoutBlocks)
{
    // A limiter hit by a sudden peak: the meter shows the whole reduction at once, while the
    // `gr` outlet (a control signal) still follows it in over 1 ms
    auto node = BlockRegistry::getInstance().create ("Limiter", "Modern");
    node->prepareNode (sr, 32);
    ChannelBuffer in, out, gr;
    in.allocate (1, 32);
    out.allocate (1, 32);
    gr.allocate (1, 32);
    for (int i = 0; i < 32; ++i)
        in.channel (0)[i] = i < 4 ? 0.0f : 1.0f;  // a step to 0 dBFS, +18 dB into a -1 dB threshold
    node->setParam (node->findParam ("gain_db"), 18.0f);
    for (int i = 0; i < 2000; ++i)  // let the gain smoother settle on silence
    {
        ChannelBuffer z;
        z.allocate (1, 32);
        AudioPorts a;
        a.inputs[0] = &z;
        a.numInputs = 1;
        a.outputs[0] = &out;
        a.outputs[1] = &gr;
        a.numOutputs = 2;
        ControlPorts c;
        node->processNode (a, c, 32);
    }
    (void) node->takeGainReductionDb();
    AudioPorts a;
    a.inputs[0] = &in;
    a.numInputs = 1;
    a.outputs[0] = &out;
    a.outputs[1] = &gr;
    a.numOutputs = 2;
    ControlPorts c;
    node->processNode (a, c, 32);
    float outletMax = 0.0f;
    for (int i = 0; i < 32; ++i)
        outletMax = std::max (outletMax, gr.channel (0)[i] * DynamicsBlock::grModRangeDb);
    const float meter = node->takeGainReductionDb();
    EXPECT_GT (meter, 15.0f);
    EXPECT_LT (outletMax, meter - 3.0f);

    // No block since: no reading (the UI holds the last one)
    EXPECT_EQ (node->takeGainReductionDb(), DynamicsBlock::noReading);
    // Not a dynamics block
    EXPECT_EQ (BlockRegistry::getInstance().create ("Gain", "")->takeGainReductionDb(), -1.0f);
}

TEST (GainReductionMeter, AGatesMeterIsHowClosedItIs)
{
    auto gate = BlockRegistry::getInstance().create ("Noise Gate", "");
    EXPECT_FLOAT_EQ (gate->gainReductionMeterRangeDb(), 80.0f);
    gate->setParam (gate->findParam ("range_db"), -20.0f);
    EXPECT_FLOAT_EQ (gate->gainReductionMeterRangeDb(), 20.0f);
    gate->setParam (gate->findParam ("range_db"), 0.0f);
    EXPECT_GT (gate->gainReductionMeterRangeDb(), 0.0f);
    EXPECT_FLOAT_EQ (BlockRegistry::getInstance().create ("Compressor", "Clean")->gainReductionMeterRangeDb(), 24.0f);
}

