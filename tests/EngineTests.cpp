// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine/blocks/Gain/GainBlock.h"
#include "engine/graph/BlockRegistry.h"
#include "engine/graph/Engine.h"
#include "engine/graph/RigEdits.h"
#include "engine/graph/RigModel.h"

#include <gtest/gtest.h>

#include <atomic>
#include <cmath>
#include <thread>
#include <vector>

using namespace tubarig;

namespace
{
/** Test-only block: delays its input by a fixed latency and reports it. */
class TestDelayBlock final : public EffectNode
{
public:
    static constexpr int delaySamples = 10;

    BlockInfo info() const override
    {
        BlockInfo b;
        b.type = "TestDelay";
        b.inputs = { { "in", 1 } };
        b.outputs = { { "out", 1 } };
        return b;
    }
    void prepare (double, int) override { ring.assign (delaySamples, 0.0f); pos = 0; }
    void reset() noexcept override { std::fill (ring.begin(), ring.end(), 0.0f); }
    int latencySamples() const override { return delaySamples; }
    void process (AudioPorts& a, ControlPorts&, int n) noexcept override
    {
        for (int i = 0; i < n; ++i)
        {
            const float x = a.inputs[0]->channel (0)[i];
            a.outputs[0]->channel (0)[i] = ring[static_cast<std::size_t> (pos)];
            ring[static_cast<std::size_t> (pos)] = x;
            pos = (pos + 1) % delaySamples;
        }
    }

private:
    std::vector<float> ring;
    int pos = 0;
};

void registerTestBlocks()
{
    static const bool once = []
    {
        BlockRegistry::getInstance().add ({ "TestDelay", "", [] { return EffectNodePtr (std::make_shared<TestDelayBlock>()); } });
        return true;
    }();
    (void) once;
}

RigDescription::Node node (std::string id, std::string type, std::vector<std::pair<std::string, float>> params = {})
{
    return { std::move (id), std::move (type), "", std::move (params) };
}

RigDescription gainChain (float gainDb)
{
    RigDescription rig;
    rig.nodes = { node ("in", "Input", { { "hpf_hz", 0.0f } }), node ("gain", "Gain", { { "gain_db", gainDb } }), node ("out", "Output") };
    rig.cords = { { "in", "gain", 0, 0 }, { "gain", "out", 0, 0 } };
    return rig;
}

/** Renders a mono input through the engine; returns output channel 0. */
std::vector<float> render (Engine& engine, const std::vector<float>& input, int block)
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

std::vector<float> sine (double freq, double sr, int length, float amp = 0.5f)
{
    std::vector<float> v (static_cast<std::size_t> (length));
    for (int i = 0; i < length; ++i)
        v[static_cast<std::size_t> (i)] = amp * static_cast<float> (std::sin (2.0 * 3.141592653589793 * freq * i / sr));
    return v;
}

float rms (const std::vector<float>& v, std::size_t from)
{
    double s = 0.0;
    for (std::size_t i = from; i < v.size(); ++i)
        s += static_cast<double> (v[i]) * static_cast<double> (v[i]);
    return static_cast<float> (std::sqrt (s / static_cast<double> (v.size() - from)));
}
} // namespace

//==============================================================================
TEST (RigModel, JsonRoundTripAndValidation)
{
    RigModel model;
    model.addNode ("in", "Input");
    model.addNode ("g", "Gain");
    model.addNode ("out", "Output");
    model.connect ("in", 0, "g", 0);
    model.connect ("g", 0, "out", 0);
    model.setParam ("g", "gain_db", -3.5f);
    ASSERT_TRUE (model.validate().wasOk()) << model.validate().getErrorMessage();

    RigModel loaded;
    ASSERT_TRUE (RigModel::fromJsonString (model.toJsonString(), loaded).wasOk());
    EXPECT_TRUE (loaded.getTree().isEquivalentTo (model.getTree()));
    EXPECT_EQ (loaded.toJsonString(), model.toJsonString());

    const auto d = RigDescription::fromModel (loaded);
    ASSERT_EQ (d.nodes.size(), 3u);
    ASSERT_EQ (d.nodes[1].params.size(), 1u);
    EXPECT_FLOAT_EQ (d.nodes[1].params[0].second, -3.5f);
}

TEST (RigModel, RejectsBadDocuments)
{
    RigModel m;
    EXPECT_TRUE (RigModel::fromJsonString ("not json", m).failed());
    EXPECT_TRUE (RigModel::fromJsonString (R"({"rig":{"type":"Rig","properties":{},"children":[]}})", m).failed());  // no schemaVersion
    EXPECT_TRUE (RigModel::fromJsonString (R"({"schemaVersion":99,"rig":{"type":"Rig","properties":{},"children":[]}})", m).failed());

    RigModel dup;
    dup.addNode ("a", "Gain");
    dup.addNode ("a", "Gain");
    EXPECT_TRUE (dup.validate().failed());

    RigModel dangling;
    dangling.addNode ("a", "Gain");
    dangling.connect ("a", 0, "nowhere", 0);
    EXPECT_TRUE (dangling.validate().failed());
}

TEST (RigModel, FixtureRigLoads)
{
    RigModel m;
    const auto r = RigModel::loadFromFile (yup::File (TUBARIG_FIXTURES_DIR).getChildFile ("rigs/gain_chain.tubarig.json"), m);
    EXPECT_TRUE (r.wasOk()) << r.getErrorMessage();
}

//==============================================================================
TEST (Engine, GainChainAppliesGain)
{
    Engine engine;
    engine.prepare (48000.0, 64);
    ASSERT_EQ (engine.setRigNow (gainChain (-6.0f)), "");

    const auto in = sine (1000.0, 48000.0, 9600);
    const auto out = render (engine, in, 64);
    EXPECT_NEAR (rms (out, 4800) / rms (in, 4800), dbToGain (-6.0f), 0.005f);
}

TEST (Engine, CompileErrors)
{
    Engine engine;
    engine.prepare (48000.0, 64);

    auto cycle = gainChain (0.0f);
    cycle.nodes.push_back (node ("g2", "Gain"));
    cycle.cords.push_back ({ "gain", "g2", 0, 0 });
    cycle.cords.push_back ({ "g2", "gain", 0, 0 });
    EXPECT_NE (engine.setRigNow (cycle).find ("cycle"), std::string::npos);

    auto unknown = gainChain (0.0f);
    unknown.nodes.push_back (node ("x", "NoSuchBlock"));
    EXPECT_EQ (engine.setRigNow (unknown), "");
    EXPECT_NE (engine.getLastWarnings().find ("NoSuchBlock"), std::string::npos);
}

TEST (Engine, ReusesNodesAcrossRecompiles)
{
    Engine engine;
    engine.prepare (48000.0, 64);
    engine.setRigNow (gainChain (0.0f));
    const auto before = engine.getNodes();

    engine.setRigNow (gainChain (-12.0f));
    const auto after = engine.getNodes();
    ASSERT_EQ (before.size(), after.size());
    EXPECT_EQ (before[1].node, after[1].node);  // same Gain instance, new value
    // A reused node's new values land with the plan, on the audio thread (PLAN_CAPTURE 12b)
    EXPECT_FLOAT_EQ (after[1].node->getParam (GainBlock::gainDb), 0.0f);
    std::vector<float> in (64, 0.0f), l (64), r (64);
    const float* ins[] = { in.data() };
    float* outs[] = { l.data(), r.data() };
    engine.process (ins, 1, outs, 2, 64);
    EXPECT_FLOAT_EQ (after[1].node->getParam (GainBlock::gainDb), -12.0f);

    engine.prepare (96000.0, 128);  // new rate: fresh nodes
    EXPECT_NE (engine.getNodes()[1].node, after[1].node);
}

TEST (Engine, LatencyCompensationAlignsParallelPaths)
{
    registerTestBlocks();
    Engine engine;
    engine.prepare (48000.0, 32);

    RigDescription rig;
    rig.nodes = { node ("in", "Input", { { "hpf_hz", 0.0f } }), node ("slow", "TestDelay"), node ("fast", "Gain"), node ("out", "Output") };
    rig.cords = { { "in", "slow", 0, 0 }, { "in", "fast", 0, 0 }, { "slow", "out", 0, 0 }, { "fast", "out", 0, 0 } };
    ASSERT_EQ (engine.setRigNow (rig), "");

    std::vector<float> impulse (256, 0.0f);
    impulse[0] = 1.0f;
    const auto out = render (engine, impulse, 32);

    // Both paths arrive together at sample 10, summed; nothing at sample 0
    EXPECT_NEAR (out[0], 0.0f, 1.0e-4f);
    EXPECT_NEAR (out[TestDelayBlock::delaySamples], 2.0f, 0.01f);
}

TEST (Engine, SurvivesRatesAndOddBlockSizes)
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        for (const int maxBlock : { 1, 7, 64, 333, 2048 })
        {
            Engine engine;
            engine.prepare (sr, maxBlock);
            ASSERT_EQ (engine.setRigNow (gainChain (3.0f)), "");

            // Device blocks larger and smaller than maxBlock
            const auto in = sine (110.0, sr, 5000);
            const auto out = render (engine, in, maxBlock * 3 + 1);
            for (const float v : out)
                ASSERT_TRUE (std::isfinite (v));
            EXPECT_GT (rms (out, 2500), 0.1f) << "sr " << sr << " block " << maxBlock;
        }
    }
}

TEST (Engine, PublishesWhileAudioRuns)
{
    Engine engine;
    engine.prepare (48000.0, 64);
    engine.setRigNow (gainChain (0.0f));

    std::atomic<bool> stop { false };
    std::atomic<int> blocks { 0 };
    std::thread audio ([&]
    {
        std::vector<float> in (64, 0.25f), l (64), r (64);
        const float* ins[] = { in.data() };
        float* outs[] = { l.data(), r.data() };
        while (! stop.load())
        {
            engine.process (ins, 1, outs, 2, 64);
            blocks.fetch_add (1);
        }
    });

    while (blocks.load() < 10)
        std::this_thread::yield();

    for (int i = 0; i < 300; ++i)
    {
        auto rig = gainChain (static_cast<float> (-(i % 24)));
        if (i % 3 == 0)
            rig.nodes[1].id = "gain" + std::to_string (i);  // new node: exercises create + retire
        if (i % 3 == 0)
            rig.cords = { { "in", rig.nodes[1].id, 0, 0 }, { rig.nodes[1].id, "out", 0, 0 } };
        ASSERT_EQ (engine.setRigNow (rig), "");
        engine.collectGarbage();
    }

    const int target = blocks.load() + 50;
    while (blocks.load() < target)
        std::this_thread::yield();
    stop.store (true);
    audio.join();

    engine.collectGarbage();
    SUCCEED() << blocks.load() << " audio blocks";
}

TEST (Meters, PeakRmsAndClipLatch)
{
    MeterSlot m;
    std::vector<float> d (100, 0.5f);
    d[10] = -1.2f;
    const float* ch[] = { d.data() };
    m.add (ch, 1, 100);
    const auto r = m.take();
    EXPECT_FLOAT_EQ (r.peak, 1.2f);
    EXPECT_NEAR (r.rms, std::sqrt ((99 * 0.25 + 1.44) / 100.0), 1e-5);
    EXPECT_TRUE (r.clipped);
    EXPECT_FLOAT_EQ (m.take().peak, 0.0f);
    EXPECT_TRUE (m.take().clipped);  // latched
    m.clearClip();
    EXPECT_FALSE (m.take().clipped);
}

//==============================================================================
TEST (Swap, VariantSwapTakesTheRigsParamsAndGhostsRetire)
{
    Engine engine;
    engine.prepare (48000.0, 64);
    const auto chain = [] (const char* driveVariant, std::vector<std::pair<std::string, float>> driveParams, bool withReverb) {
        RigDescription rig;
        rig.nodes = { node ("in", "Input"), { "drive", "Overdrive", driveVariant, std::move (driveParams) } };
        if (withReverb)
            rig.nodes.push_back ({ "verb", "Reverb", "Plate", { { "decay_s", 1.0f } } });
        rig.nodes.push_back (node ("out", "Output"));
        for (std::size_t i = 0; i + 1 < rig.nodes.size(); ++i)
            rig.cords.push_back ({ rig.nodes[i].id, rig.nodes[i + 1].id, 0, 0 });
        return rig;
    };
    ASSERT_EQ (engine.setRigNow (chain ("Simper", { { "drive_db", 9.0f }, { "mix", 70.0f }, { "trim_out", -4.0f } }, true)), "");
    render (engine, std::vector<float> (4800, 0.1f), 64);

    // Simper -> Tape, Reverb deleted: a value unnamed in the rig is the new variant's default,
    // whatever ran before (edits::setVariant names the ones it carries over)
    ASSERT_EQ (engine.setRigNow (chain ("Tape", { { "drive_db", 9.0f }, { "trim_out", -4.0f } }, false)), "");
    const auto drive = engine.getNodes()[1].node;
    EXPECT_STREQ (drive->getInfo().variant, "Tape");
    EXPECT_FLOAT_EQ (drive->getParam (drive->findParam ("drive_db")), 9.0f);
    EXPECT_FLOAT_EQ (drive->getParam (drive->findParam ("mix")), drive->getParamSpecs()[static_cast<std::size_t> (drive->findParam ("mix"))].def);
    EXPECT_FLOAT_EQ (drive->getParam (drive->findParam ("trim_out")), -4.0f);
    EXPECT_EQ (engine.getNumGhosts(), 2);  // Simper crossfading out, Plate ringing out

    render (engine, std::vector<float> (2400, 0.0f), 64);  // 50 ms: the crossfade is over
    EXPECT_EQ (engine.getNumGhosts(), 1);
    render (engine, std::vector<float> (48000 * 2, 0.0f), 64);  // the 1 s tail falls below -80 dBFS
    EXPECT_EQ (engine.getNumGhosts(), 0);
}

// Velvet's Decay (2 s), Damping and Predelay went to Cloud at the swap but not into the rig, so the
// next recompile, whatever it was for, jumped them to Cloud's defaults (12 s ...): a click and a
// pitch dip in the tail (the take of 2026-12-28, 3:17.5)
TEST (Swap, ARecompileAfterAVariantSwapChangesNothing)
{
    const auto run = [] (bool recompile)
    {
        RigModel model;
        const auto verb = edits::addBlock (model, "Reverb", "Velvet", 0, 0);
        edits::addBlock (model, "Input", {}, 0, 0);
        edits::addBlock (model, "Output", {}, 0, 0);
        edits::connect (model, "input", 0, verb, 0);
        edits::connect (model, verb, 0, "output", 0);

        Engine engine;
        engine.prepare (48000.0, 64);
        EXPECT_EQ (engine.setRigNow (RigDescription::fromModel (model)), "");
        const auto tone = sine (110.0, 48000.0, 48000, 0.3f);
        render (engine, tone, 64);

        edits::setVariant (model, verb, "Cloud");
        EXPECT_EQ (engine.setRigNow (RigDescription::fromModel (model)), "");
        render (engine, tone, 64);
        for (const auto& n : engine.getNodes())
            if (n.id == verb)
            {
                EXPECT_FLOAT_EQ (n.node->getParam (n.node->findParam ("decay_s")), 2.0f);
                EXPECT_FLOAT_EQ (n.node->getParam (n.node->findParam ("predelay_ms")), 10.0f);
            }

        if (recompile)
            EXPECT_EQ (engine.setRigNow (RigDescription::fromModel (model)), "");
        return render (engine, tone, 64);
    };
    EXPECT_EQ (run (true), run (false));
}

namespace
{
RigDescription series (std::vector<RigDescription::Node> fx)
{
    RigDescription rig;
    rig.nodes.push_back (node ("in", "Input"));
    for (auto& f : fx)
        rig.nodes.push_back (std::move (f));
    rig.nodes.push_back (node ("out", "Output"));
    for (std::size_t i = 0; i + 1 < rig.nodes.size(); ++i)
        rig.cords.push_back ({ rig.nodes[i].id, rig.nodes[i + 1].id, 0, 0 });
    return rig;
}
} // namespace

TEST (Swap, ReorderRebuildsTheLoopAndFades)
{
    Engine engine;
    engine.prepare (48000.0, 64);
    const RigDescription::Node delay { "delay", "Delay", "Digital", {} }, verb { "verb", "Reverb", "Plate", {} }, gain = node ("gain", "Gain");
    ASSERT_EQ (engine.setRigNow (series ({ gain, delay, verb })), "");
    const auto before = engine.getNodes();

    ASSERT_EQ (engine.setRigNow (series ({ gain, verb, delay })), "");  // delay <-> reverb
    EXPECT_EQ (engine.getLastWarnings(), "");                          // faded, not a hard switch
    const auto after = engine.getNodes();
    EXPECT_EQ (after[1].node, before[1].node);  // gain kept
    EXPECT_NE (after[2].node, before[3].node);  // reverb rebuilt
    EXPECT_NE (after[3].node, before[2].node);  // delay rebuilt
    EXPECT_EQ (engine.getNumGhosts(), 2);       // the old pair rings out on the old wiring
}

TEST (Swap, CpuGuardQueuesSwapsUntilTailsRetire)
{
    Engine engine;
    engine.prepare (48000.0, 64);
    const auto rig = [] (const char* variant) { return series ({ { "verb", "Reverb", variant, { { "decay_s", 1.0f } } } }); };
    ASSERT_EQ (engine.setRigNow (rig ("Plate")), "");

    std::atomic<bool> running { true }, paused { false };
    std::thread audio ([&] {
        std::vector<float> silence (64, 0.0f), l (64), r (64);
        const float* in[] = { silence.data() };
        float* out[] = { l.data(), r.data() };
        while (running)
            if (paused)
                std::this_thread::yield();
            else
                engine.process (in, 1, out, 2, 64);  // faster than real time: tails retire quickly
    });
    while (engine.getNodes()[1].node->getCostNsPerSample() == 0.0f)
        std::this_thread::yield();

    engine.setCpuBudget (1.0e-6f);
    paused = true;  // hold the tail until the guard has queued the next swap
    ASSERT_EQ (engine.setRigNow (rig ("Freeverb")), "");  // Plate now rings out as a ghost
    EXPECT_NE (engine.getLastWarnings().find ("budget"), std::string::npos);

    engine.setRig (rig ("Plate"));  // over budget while the tail rings: queued
    for (int i = 0; i < 2000 && engine.getCpuGuardWaits() == 0; ++i)
        std::this_thread::sleep_for (std::chrono::milliseconds (1));
    EXPECT_STREQ (engine.getNodes()[1].node->getInfo().variant, "Freeverb");  // not yet
    paused = false;
    for (int i = 0; i < 5000 && std::string (engine.getNodes()[1].node->getInfo().variant) != "Plate"; ++i)
        std::this_thread::sleep_for (std::chrono::milliseconds (1));
    running = false;
    audio.join();

    EXPECT_EQ (engine.getCpuGuardWaits(), 1);
    EXPECT_STREQ (engine.getNodes()[1].node->getInfo().variant, "Plate");  // published once the tail retired
}

TEST (Swap, BypassByRigReloadBypasses)
{
    Engine engine;
    engine.prepare (48000.0, 64);
    const auto rig = [] (float bypass) {
        return series ({ { "drive", "Overdrive", "Simper", { { "drive_db", 18.0f }, { "bypass", bypass } } } });
    };
    std::vector<float> tone (48000);
    for (std::size_t i = 0; i < tone.size(); ++i)
        tone[i] = 0.3f * std::sin (2.0f * 3.14159265f * 110.0f * static_cast<float> (i) / 48000.0f);

    ASSERT_EQ (engine.setRigNow (rig (0.0f)), "");
    render (engine, tone, 64);
    ASSERT_EQ (engine.setRigNow (rig (1.0f)), "");
    const auto out = render (engine, tone, 64);

    // After the 30 ms crossfade the output is the dry chain (Input -> Output), delayed by the drive's latency
    Engine dry;
    dry.prepare (48000.0, 64);
    ASSERT_EQ (dry.setRigNow (series ({})), "");
    render (dry, tone, 64);
    const auto ref = render (dry, tone, 64);
    const int latency = engine.getNodes()[1].node->latencySamples();
    for (std::size_t i = 4800; i < out.size(); ++i)
        ASSERT_NEAR (out[i], ref[i - static_cast<std::size_t> (latency)], 1.0e-4f) << i;
}
