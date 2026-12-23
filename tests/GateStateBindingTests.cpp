// SPDX-License-Identifier: GPL-2.0-or-later
// The GateState binding block: whether a chosen Noise Gate is fully open or fully closed.

#include "engine/bindings/BindingEdits.h"
#include "engine/bindings/BindingModel.h"
#include "engine/core/Gate.h"
#include "engine/graph/Engine.h"
#include "engine/graph/RigModel.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>

using namespace tubarig;

namespace
{
constexpr double rate = 48000.0;
constexpr int block = 64;

/** Input -> two gates (`low` at -40 dB, `high` at -10 dB) -> Outputs, and a GateState on `node`
    whose open / closed are written to the probe's in / out trims. */
struct GateRig
{
    explicit GateRig (const std::string& node, const std::string& nodeType = "Noise Gate")
    {
        engine.prepare (rate, block);
        rig.nodes = { { "in", "Input", "", {} },
                      { "high", "Noise Gate", "", { { "threshold_db", -10.0f } } },
                      { "low", "Noise Gate", "", { { "threshold_db", -40.0f }, { "attack_ms", 20.0f }, { "hold_ms", 0.0f }, { "release_ms", 100.0f } } },
                      { "probe", "Gain", "", {} },
                      { "out", "Output", "", {} } };
        rig.cords = { { "in", "high" }, { "in", "low" }, { "high", "probe" }, { "low", "probe" }, { "probe", "out" } };

        b.blocks.push_back ({ "gs", "GateState", {} });
        b.blocks.back().settings.values = { { "node", node }, { "node_type", nodeType } };
        for (const auto& [id, param] : { std::pair { "open", "trim_in" }, { "closed", "trim_out" } })
        {
            b.blocks.push_back ({ id, "Target", {} });
            b.blocks.back().settings.values = { { "node", "probe" }, { "param", param }, { "mode", "absolute" } };
        }
        b.wires = { { "gs", "open", 0, 0 }, { "gs", "closed", 1, 0 } };
        engine.setBindings (b);
        std::this_thread::sleep_for (std::chrono::milliseconds (50));
        EXPECT_EQ (engine.setRigNow (rig), "");
        EXPECT_EQ (engine.getBindingError(), "");
    }

    /** Plays a 110 Hz tone of `amp` for `seconds`. */
    void play (float amp, double seconds)
    {
        for (int i = 0; i < static_cast<int> (std::ceil (seconds * rate / block)); ++i)
        {
            float in[block], l[block], r[block];
            for (auto& x : in)
                x = amp * static_cast<float> (std::sin (2.0 * 3.141592653589793 * 110.0 * static_cast<double> (n++) / rate));
            const float* ins[] = { in };
            float* outs[] = { l, r };
            engine.process (ins, 1, outs, 2, block);
        }
    }

    EffectNode* node (const std::string& id) const
    {
        for (const auto& e : engine.getNodes())
            if (e.id == id)
                return e.node.get();
        return nullptr;
    }
    float param (const char* id) const { return node ("probe")->getParam (node ("probe")->findParam (id)); }
    bool open() const { return param ("trim_in") > 0.5f; }
    bool closed() const { return param ("trim_out") > 0.5f; }

    Engine engine;
    RigDescription rig;
    BindingDescription b;
    std::int64_t n = 0;
};
} // namespace

TEST (GateStateBinding, Registered)
{
    const auto* info = bedits::infoForType ("GateState");
    ASSERT_NE (info, nullptr);
    EXPECT_STREQ (info->group, "Rig");
    ASSERT_EQ (info->outputs.size(), 2u);
    EXPECT_EQ (info->outputs[0].type, PortType::gate);
    EXPECT_EQ (info->outputs[1].type, PortType::gate);
}

TEST (GateStateBinding, FollowsTheGateFromClosedToOpenAndBack)
{
    GateRig r ("low");
    EXPECT_TRUE (r.engine.getUnresolvedTargets().empty());
    r.play (0.0f, 0.05);
    EXPECT_FALSE (r.open());
    EXPECT_TRUE (r.closed());

    // Halfway through its 20 ms attack: neither
    r.play (0.1f, 0.012);
    EXPECT_FALSE (r.open());
    EXPECT_FALSE (r.closed());
    r.play (0.1f, 0.03);
    EXPECT_TRUE (r.open());
    EXPECT_FALSE (r.closed());
    r.play (0.1f, 0.5);
    EXPECT_TRUE (r.open());

    // The peak hold and its decay (about 40 ms from -20 dB), then 100 ms of release: neither
    r.play (0.0f, 0.09);
    EXPECT_FALSE (r.open());
    EXPECT_FALSE (r.closed());
    r.play (0.0f, 0.1);
    EXPECT_FALSE (r.open());
    EXPECT_TRUE (r.closed());
}

TEST (GateStateBinding, ReadsTheGateYouChoose)
{
    GateRig r ("high");
    r.play (0.1f, 0.3);  // -20 dB: under this gate's threshold, over the other's
    EXPECT_FALSE (r.open());
    EXPECT_TRUE (r.closed());
    r.play (0.8f, 0.1);
    EXPECT_TRUE (r.open());
}

TEST (GateStateBinding, ABypassedGateIsOpen)
{
    GateRig r ("low");
    r.play (0.0f, 0.1);
    EXPECT_TRUE (r.closed());
    auto* gate = r.node ("low");
    gate->setParam (gate->findParam ("bypass"), 1.0f);
    r.play (0.0f, 0.1);
    EXPECT_TRUE (r.open());
    EXPECT_FALSE (r.closed());
    gate->setParam (gate->findParam ("bypass"), 0.0f);
    r.play (0.0f, 0.1);
    EXPECT_FALSE (r.open());
    EXPECT_TRUE (r.closed());
}

// v2: EngineInput's is_playing becomes a GateState on the first Noise Gate; its trigger outlet, an Edge.
TEST (GateStateBinding, OldIsPlayingBecomesIt)
{
    const auto file = [] (const char* kind, const char* root)
    {
        return yup::String (R"({ "schemaVersion": 1, "kind": ")") + kind + R"(", ")" + kind + R"(": { "type": ")" + root
             + R"(", "properties": {}, "children": [
        { "type": "Block", "properties": { "id": "p", "type": "EngineInput", "x": 10, "y": 20, "signal": "is_playing" }, "children": [] },
        { "type": "Block", "properties": { "id": "bpm", "type": "EngineInput", "signal": "tempo" }, "children": [] },
        { "type": "Block", "properties": { "id": "not", "type": "Logic", "op": "not" }, "children": [] },
        { "type": "Block", "properties": { "id": "flip", "type": "Toggle" }, "children": [] },
        { "type": "Wire", "properties": { "from": "p", "fromPort": 0, "to": "not", "toPort": 0 }, "children": [] },
        { "type": "Wire", "properties": { "from": "p", "fromPort": 1, "to": "flip", "toPort": 0 }, "children": [] } ] } })";
    };
    BindingModel bindings;
    VisualModel visuals;
    const auto a = BindingModel::fromJsonString (file ("bindings", "Bindings"), bindings);
    ASSERT_TRUE (a.wasOk()) << a.getErrorMessage().toRawUTF8();
    const auto b = VisualModel::fromJsonString (file ("visuals", "Visuals"), visuals);
    ASSERT_TRUE (b.wasOk()) << b.getErrorMessage().toRawUTF8();
    for (const BindingModel* m : { static_cast<const BindingModel*> (&bindings), static_cast<const BindingModel*> (&visuals) })
    {
        const auto d = BindingDescription::fromModel (*m);
        ASSERT_EQ (d.blocks.size(), 5u);
        EXPECT_EQ (d.blocks[0].type, "GateState");
        EXPECT_EQ (d.blocks[0].settings.str ("node_type", ""), "Noise Gate");
        EXPECT_EQ (d.blocks[0].settings.str ("signal", "gone"), "gone");
        EXPECT_EQ (d.blocks[1].type, "EngineInput");
        EXPECT_EQ (d.blocks[4].type, "Edge");
        ASSERT_EQ (d.wires.size(), 3u);
        EXPECT_EQ (d.wires[0].from, "p");
        EXPECT_EQ (d.wires[1].from, d.blocks[4].id);
        EXPECT_EQ (d.wires[1].fromPort, 0);
        EXPECT_EQ (d.wires[2].from, "p");
        EXPECT_EQ (d.wires[2].to, d.blocks[4].id);
    }
    Engine engine;
    engine.prepare (48000.0, 64);
    engine.setBindings (BindingDescription::fromModel (bindings));
    std::this_thread::sleep_for (std::chrono::milliseconds (50));
    EXPECT_EQ (engine.getBindingError(), "");
}

TEST (GateStateBinding, FallsBackByTypeElseReadsClosedAndIsUnresolved)
{
    GateRig gone ("deleted");
    EXPECT_TRUE (gone.engine.getUnresolvedTargets().empty());
    gone.play (0.8f, 0.2);
    EXPECT_TRUE (gone.open());

    for (const char* node : { "", "probe" })  // not chosen; not a gate
    {
        GateRig r (node, "");
        EXPECT_EQ (r.engine.getUnresolvedTargets(), std::vector<std::string> { "gs" });
        r.play (0.8f, 0.2);
        EXPECT_FALSE (r.open());
        EXPECT_TRUE (r.closed());
    }
}
