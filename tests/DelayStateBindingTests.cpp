// SPDX-License-Identifier: GPL-2.0-or-later
// The DelayState binding block: whether a chosen Delay has sound in its feedback loop.

#include "engine/bindings/BindingEdits.h"
#include "engine/graph/Engine.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <string>
#include <thread>

using namespace tubarig;

namespace
{
constexpr double rate = 48000.0;
constexpr int block = 64;

/** Input -> two 500 ms delays (`a`, `b`: no feedback) -> Output, and a DelayState on `node` whose
    sounding / level are written to the probe's trims. */
struct DelayRig
{
    explicit DelayRig (const std::string& variant, const std::string& node = "a", const std::string& nodeType = "Delay", const char* threshold = nullptr)
    {
        engine.prepare (rate, block);
        std::map<std::string, float> params { { "feedback", 0.0f }, { "sync", 0.0f }, { variant == "Reverse" ? "slice_ms" : "time_ms", 500.0f } };
        if (variant == "BBD")
            params["hiss_db"] = -90.0f;
        RigDescription rig;
        rig.nodes = { { "in", "Input", "", {} }, { "probe", "Gain", "", {} }, { "out", "Output", "", {} } };
        for (const char* id : { "a", "b" })
        {
            rig.nodes.push_back ({ id, "Delay", variant, {} });
            for (const auto& [param, value] : params)
                rig.nodes.back().params.push_back ({ param, value });
            rig.cords.push_back ({ "in", id });
            rig.cords.push_back ({ id, "probe", 1, 0 });
        }
        rig.cords.push_back ({ "probe", "out" });

        BindingDescription b;
        b.blocks.push_back ({ "ds", "DelayState", {} });
        b.blocks.back().settings.values = { { "node", node }, { "node_type", nodeType } };
        if (threshold != nullptr)
            b.blocks.back().settings.values["threshold_db"] = threshold;
        for (const auto& [id, param] : { std::pair { "sounding", "trim_in" }, { "level", "trim_out" } })
        {
            b.blocks.push_back ({ id, "Target", {} });
            b.blocks.back().settings.values = { { "node", "probe" }, { "param", param }, { "mode", "absolute" } };
        }
        b.wires = { { "ds", "sounding", 0, 0 }, { "ds", "level", 1, 0 } };
        engine.setBindings (b);
        std::this_thread::sleep_for (std::chrono::milliseconds (50));
        EXPECT_EQ (engine.setRigNow (rig), "");
        EXPECT_EQ (engine.getBindingError(), "");
    }

    /** Plays a 220 Hz tone of `amp` for `seconds`. */
    void play (float amp, double seconds)
    {
        for (int i = 0; i < static_cast<int> (std::ceil (seconds * rate / block)); ++i)
        {
            float in[block], l[block], r[block];
            for (auto& x : in)
                x = amp * static_cast<float> (std::sin (2.0 * 3.141592653589793 * 220.0 * static_cast<double> (n++) / rate));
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
    void set (const char* id, const char* param, float v) { node (id)->setParam (node (id)->findParam (param), v); }
    float probe (const char* param) const { return node ("probe")->getParam (node ("probe")->findParam (param)); }
    bool sounding() const { return probe ("trim_in") > 0.5f; }
    float level() const { return probe ("trim_out"); }

    Engine engine;
    std::int64_t n = 0;
};
} // namespace

TEST (DelayStateBinding, Registered)
{
    const auto* info = bedits::infoForType ("DelayState");
    ASSERT_NE (info, nullptr);
    EXPECT_STREQ (info->group, "Rig");
    ASSERT_EQ (info->outputs.size(), 2u);
    EXPECT_EQ (info->outputs[0].type, PortType::gate);
    EXPECT_EQ (info->outputs[1].type, PortType::value);
}

// A note counts at once, through the silence before its echo, and no longer than it can be heard
TEST (DelayStateBinding, FollowsTheLoopOfEveryVariant)
{
    for (const char* variant : { "JB", "Digital", "BBD", "Reverse", "Freq-shift spiral", "Dub" })
    {
        SCOPED_TRACE (variant);
        DelayRig r (variant);
        EXPECT_TRUE (r.engine.getUnresolvedTargets().empty());
        r.play (0.0f, 0.2);
        EXPECT_FALSE (r.sounding());
        EXPECT_EQ (r.level(), 0.0f);
        r.play (0.25f, 0.05);
        EXPECT_TRUE (r.sounding());
        EXPECT_NEAR (r.level(), 0.8f, 0.05f);  // -12 dB
        r.play (0.0f, 0.4);
        EXPECT_TRUE (r.sounding());  // still before the first echo
        r.play (0.0f, 1.8);
        EXPECT_FALSE (r.sounding());
        EXPECT_EQ (r.level(), 0.0f);
    }
}

TEST (DelayStateBinding, HeardWhileTheEchoesLast)
{
    DelayRig r ("JB");
    r.set ("a", "feedback", 60.0f);
    r.play (0.25f, 0.05);
    r.play (0.0f, 1.5);
    EXPECT_TRUE (r.sounding());
    const float before = r.level();
    r.play (0.0f, 1.0);
    EXPECT_LT (r.level(), before);
    r.play (0.0f, 15.0);
    EXPECT_FALSE (r.sounding());

    // Frozen, they never die away; Kill empties the loop at once
    r.play (0.25f, 0.05);
    r.set ("a", "freeze", 1.0f);
    r.play (0.0f, 10.0);
    EXPECT_TRUE (r.sounding());
    r.set ("a", "kill", 1.0f);
    r.play (0.0f, 0.05);
    EXPECT_FALSE (r.sounding());
}

TEST (DelayStateBinding, ReadsTheDelayYouChoose)
{
    for (const char* node : { "a", "b" })
    {
        DelayRig r ("JB", node);
        r.set ("b", "delay_send", -60.0f);  // off
        r.play (0.0f, 0.2);
        r.play (0.25f, 0.1);
        EXPECT_EQ (r.sounding(), std::string (node) == "a");
    }
}

TEST (DelayStateBinding, ThresholdAndBypass)
{
    DelayRig r ("JB", "a", "Delay", "-20");
    r.play (0.05f, 0.1);  // -26 dB
    EXPECT_FALSE (r.sounding());
    EXPECT_GT (r.level(), 0.4f);
    r.play (0.25f, 0.1);
    EXPECT_TRUE (r.sounding());
    r.set ("a", "feedback", 100.0f);
    r.set ("a", "freeze", 1.0f);
    r.play (0.0f, 0.1);
    r.set ("a", "bypass", 1.0f);
    r.play (0.0f, 1.0);  // the tail rings out until it is quiet between two echoes, then the block stops
    EXPECT_FALSE (r.sounding());
}

TEST (DelayStateBinding, FallsBackByTypeElseReadsSilentAndIsUnresolved)
{
    DelayRig gone ("JB", "deleted");
    EXPECT_TRUE (gone.engine.getUnresolvedTargets().empty());
    gone.play (0.25f, 0.1);
    EXPECT_TRUE (gone.sounding());

    for (const char* node : { "", "probe" })  // not chosen; not a delay
    {
        DelayRig r ("JB", node, "");
        EXPECT_EQ (r.engine.getUnresolvedTargets(), std::vector<std::string> { "ds" });
        r.play (0.25f, 0.1);
        EXPECT_FALSE (r.sounding());
        EXPECT_EQ (r.level(), 0.0f);
    }
}
