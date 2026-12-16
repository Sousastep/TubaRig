// SPDX-License-Identifier: GPL-2.0-or-later
// The Edge binding block (rise / fall triggers from an on/off signal), and the circuit it was
// made for: a control that may switch an effect on only while the tuba isn't playing.

#include "engine/bindings/BindingEdits.h"
#include "engine/bindings/BindingProgram.h"
#include "engine/graph/Engine.h"

#include <gtest/gtest.h>

#include <cmath>

using namespace tubarig;

namespace
{
using Settings = std::map<std::string, std::string>;
using B = GamepadButton;

/** Bindings ticked in blocks of 64 samples at 48 kHz, as the Engine does. */
struct Harness
{
    static constexpr double rate = 48000.0;
    static constexpr int block = 64;

    void add (const std::string& id, const std::string& type, Settings settings = {})
    {
        d.blocks.push_back ({ id, type, {} });
        d.blocks.back().settings.values = std::move (settings);
    }

    void wire (const std::string& from, int fromPort, const std::string& to, int toPort) { d.wires.push_back ({ from, to, fromPort, toPort }); }

    void compile()
    {
        auto r = BindingCompiler::compile (d, state, plan);
        ASSERT_EQ (r.error, "");
        program = std::move (r.program);
    }

    void tick()
    {
        BindingEnvironment env;
        env.time = static_cast<double> (samples) / rate;
        env.samples = block;
        program->tick (pad, static_cast<float> (block / rate), nullptr, env);
        samples += block;
    }

    /** Ticks for `ms` milliseconds; returns how many ticks `id`'s `port` was on. */
    int run (double ms, const std::string& id = {}, int port = 0)
    {
        const int n = static_cast<int> (std::ceil (ms * 0.001 * rate / block - 1e-9));
        int on = 0;
        for (int i = 0; i < n; ++i)
        {
            tick();
            if (! id.empty() && program->getOutput (id, port).on())
                ++on;
        }
        return on;
    }

    bool on (const std::string& id, int port = 0) const { return program->getOutput (id, port).on(); }

    void hold (B b, bool down)
    {
        if (down)
            pad.buttons |= 1u << static_cast<unsigned> (b);
        else
            pad.buttons &= ~(1u << static_cast<unsigned> (b));
    }

    std::int64_t samples = 0;
    BindingDescription d;
    BindingCompiler::State state;
    RenderPlan plan;
    std::unique_ptr<BindingProgram> program;
    ControllerState pad;
};
} // namespace

TEST (EdgeBinding, RegisteredInLogic)
{
    const auto* info = bedits::infoForType ("Edge");
    ASSERT_NE (info, nullptr);
    EXPECT_STREQ (info->group, "Logic");
    ASSERT_EQ (info->inputs.size(), 1u);
    EXPECT_EQ (info->inputs[0].type, PortType::gate);
    ASSERT_EQ (info->outputs.size(), 2u);
    EXPECT_STREQ (info->outputs[0].name, "rise");
    EXPECT_STREQ (info->outputs[1].name, "fall");
    EXPECT_EQ (info->outputs[0].type, PortType::trigger);
    EXPECT_EQ (info->outputs[1].type, PortType::trigger);
}

TEST (EdgeBinding, RiseAndFallFireOneTickEach)
{
    Harness h;
    h.add ("a", "Button");
    h.add ("edge", "Edge");
    h.wire ("a", 0, "edge", 0);
    h.compile();

    // Held from the start: the first tick only looks.
    h.hold (B::south, true);
    h.tick();
    EXPECT_FALSE (h.on ("edge", 0));
    EXPECT_EQ (h.run (100, "edge", 0), 0);

    h.hold (B::south, false);
    h.tick();
    EXPECT_TRUE (h.on ("edge", 1));
    EXPECT_FALSE (h.on ("edge", 0));
    h.tick();
    EXPECT_FALSE (h.on ("edge", 1));

    h.hold (B::south, true);
    h.tick();
    EXPECT_TRUE (h.on ("edge", 0));
    EXPECT_FALSE (h.on ("edge", 1));
    EXPECT_EQ (h.run (100, "edge", 0), 0);

    // A Value input counts as on above 0.5, like any Gate inlet.
    Harness v;
    v.add ("rt", "AnalogTrigger", { { "side", "right" } });
    v.add ("edge", "Edge");
    v.wire ("rt", 0, "edge", 0);
    v.compile();
    v.tick();
    int rises = 0, falls = 0;
    for (float x : { 0.2f, 0.4f, 0.6f, 0.9f, 0.7f, 0.3f, 0.1f, 0.8f })
    {
        v.pad.axes[static_cast<std::size_t> (GamepadAxis::rightTrigger)] = x;
        v.tick();
        rises += v.on ("edge", 0) ? 1 : 0;
        falls += v.on ("edge", 1) ? 1 : 0;
    }
    EXPECT_EQ (rises, 2);
    EXPECT_EQ (falls, 1);
}

/** The stutter2 circuit: `fx` (a stand-in for the effect's Active) may switch on only while
    `play` (a stand-in for EngineInput is_playing) is off. Already on when playing starts, it
    stays on while held and stops on release; released and pressed again while playing, it stays
    off; still held when playing stops, it comes on. */
TEST (EdgeBinding, ActivateOnlyWhileNotPlaying)
{
    Harness h;
    h.add ("stick", "Button", { { "button", "a" } });
    h.add ("play", "Button", { { "button", "b" } });
    h.add ("notplay", "Logic", { { "op", "not" } });
    h.add ("edge", "Edge");
    h.add ("open", "Logic", { { "op", "or" } });
    h.add ("vg", "ValueGate", { { "when_closed", "hold" } });
    h.add ("fx", "Logic", { { "op", "and" } });
    h.wire ("play", 0, "notplay", 0);
    h.wire ("stick", 0, "edge", 0);
    h.wire ("notplay", 0, "open", 0);
    h.wire ("edge", 1, "open", 1);  // a release re-reads the stick even while playing
    h.wire ("stick", 0, "vg", 0);
    h.wire ("open", 0, "vg", 1);
    h.wire ("stick", 0, "fx", 0);
    h.wire ("vg", 0, "fx", 1);
    h.compile();

    h.run (10);
    EXPECT_FALSE (h.on ("fx"));

    // Not playing: the stick works.
    h.hold (B::south, true);
    h.tick();
    EXPECT_TRUE (h.on ("fx"));
    h.hold (B::south, false);
    h.tick();
    EXPECT_FALSE (h.on ("fx"));

    // Playing: a press does nothing.
    h.hold (B::east, true);
    h.run (10);
    h.hold (B::south, true);
    EXPECT_EQ (h.run (100, "fx"), 0);

    // Still held when playing stops: it comes on.
    h.hold (B::east, false);
    h.tick();
    EXPECT_TRUE (h.on ("fx"));

    // On when playing starts: stays on while held.
    h.hold (B::east, true);
    EXPECT_EQ (h.run (100, "fx"), 75);

    // Released while playing: off, and a new press in the same phrase stays off (the gap).
    h.hold (B::south, false);
    h.tick();
    EXPECT_FALSE (h.on ("fx"));
    h.run (10);
    h.hold (B::south, true);
    EXPECT_EQ (h.run (100, "fx"), 0);
    h.hold (B::south, false);
    h.run (10);
    h.hold (B::south, true);
    EXPECT_EQ (h.run (100, "fx"), 0);

    // Released, then playing stops, then pressed: on again.
    h.hold (B::south, false);
    h.run (10);
    h.hold (B::east, false);
    h.run (10);
    EXPECT_FALSE (h.on ("fx"));
    h.hold (B::south, true);
    h.tick();
    EXPECT_TRUE (h.on ("fx"));
}
