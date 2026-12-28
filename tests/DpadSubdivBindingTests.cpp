// SPDX-License-Identifier: GPL-2.0-or-later
// D-pad -> subdivision binding blocks (ports of jb.diagonally and jb.dpad_subdiv): DPad's
// anti-ghosting, Layer, ValueGate and SubdivMap, ticked directly and through Engine::process
// (RTSan in the rtsan build).

#include "engine/bindings/BindingEdits.h"
#include "engine/bindings/BindingModel.h"
#include "engine/bindings/BindingProgram.h"
#include "engine/core/Subdivision.h"
#include "engine/graph/Engine.h"
#include "engine/graph/RigEdits.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <thread>

using namespace tubarig;

namespace
{
using Settings = std::map<std::string, std::string>;
using B = GamepadButton;

/** Bindings ticked in blocks of 64 samples at 48 kHz (1.33 ms), as the Engine does. */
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

    /** Ticks for `ms` milliseconds (rounded up to whole ticks). */
    void run (double ms)
    {
        const int n = static_cast<int> (std::ceil (ms * 0.001 * rate / block - 1e-9));
        for (int i = 0; i < n; ++i)
            tick();
    }

    Signal out (const std::string& id, int port) const { return program->getOutput (id, port); }
    float x (const std::string& id, int port) const { return out (id, port).x; }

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

int subdiv (const char* name)
{
    for (int i = 0; i < numSubdivisions; ++i)
        if (std::string (subdivisions[i].name) == name)
            return i;
    return -1;
}

/** DPad outputs: direction, up, down, left, right, pressed, press, release. */
enum DPadOut { dir = 0, up = 1, down = 2, left = 3, right = 4, pressed = 5, press = 6, release = 7 };
} // namespace

//==============================================================================
TEST (DpadSubdiv, RegisteredWithDefaultsAndRefusals)
{
    for (const char* type : { "DPad", "Layer", "ValueGate", "SubdivMap" })
    {
        const auto* info = bedits::infoForType (type);
        ASSERT_NE (info, nullptr) << type;
        EXPECT_STRNE (info->description, "") << type;
        EXPECT_STREQ (info->group, std::string (type) == "SubdivMap" ? "Tempo" : std::string (type) == "DPad" ? "Gamepad" : "Logic") << type;
        BlockConfig c;
        EXPECT_EQ (BindingRegistry::create (type)->configure ({}, c), "") << type;
    }
    BindingModel b;
    b.addBlock ("dpad", "DPad");
    b.addBlock ("gate", "ValueGate");
    b.addBlock ("map", "SubdivMap");
    EXPECT_EQ (bedits::summary (b.findBlock ("dpad")), "latch");
    EXPECT_EQ (bedits::summary (b.findBlock ("gate")), "ignore");
    EXPECT_EQ (bedits::summary (b.findBlock ("map")), "1/8");

    // SubdivMap's defaults are the primary layout of jb.dpad_subdiv
    BlockConfig c;
    ASSERT_EQ (BindingRegistry::create ("SubdivMap")->configure ({}, c), "");
    const char* layout[] = { "1/8", "1/4", "1/4.", "1/8T", "1/16T", "1/16", "1/32", "1/8", "1/8." };
    for (int i = 0; i < 9; ++i)
        EXPECT_EQ (static_cast<int> (c.num[static_cast<std::size_t> (i)]), subdiv (layout[i])) << i;

    BindingSettings s;
    s.values = { { "up", "none" }, { "left", "1 bar" } };
    ASSERT_EQ (BindingRegistry::create ("SubdivMap")->configure (s, c), "");
    EXPECT_EQ (c.num[1], -1.0f);
    EXPECT_EQ (static_cast<int> (c.num[7]), subdiv ("1 bar"));
    s.values = { { "up", "1/7" } };
    EXPECT_NE (BindingRegistry::create ("SubdivMap")->configure (s, c), "");
    s.values = { { "initial", "none" } };  // initial must be a length
    EXPECT_NE (BindingRegistry::create ("SubdivMap")->configure (s, c), "");
    s.values = { { "diagonal_mode", "nope" } };
    EXPECT_NE (BindingRegistry::create ("DPad")->configure (s, c), "");
    s.values = { { "when_closed", "nope" } };
    EXPECT_NE (BindingRegistry::create ("ValueGate")->configure (s, c), "");
    s.values = { { "on_switch", "nope" } };
    EXPECT_NE (BindingRegistry::create ("Layer")->configure (s, c), "");
}

//==============================================================================
TEST (DpadSubdiv, DPadOffIsTheRawPad)
{
    Harness h;
    h.add ("dpad", "DPad", { { "diagonal_mode", "off" } });
    h.compile();

    h.hold (B::dpadUp, true);
    h.tick();
    EXPECT_EQ (h.x ("dpad", dir), 1.0f);
    EXPECT_EQ (h.x ("dpad", up), 1.0f);
    EXPECT_EQ (h.x ("dpad", press), 1.0f);
    EXPECT_EQ (h.x ("dpad", pressed), 1.0f);
    h.tick();
    EXPECT_EQ (h.x ("dpad", press), 0.0f);

    h.hold (B::dpadRight, true);  // a diagonal keeps both raw gates (legacy)
    h.tick();
    EXPECT_EQ (h.x ("dpad", dir), 2.0f);
    EXPECT_EQ (h.x ("dpad", up), 1.0f);
    EXPECT_EQ (h.x ("dpad", right), 1.0f);
    EXPECT_EQ (h.x ("dpad", press), 1.0f);

    h.hold (B::dpadRight, false);  // back to up: a new direction, so press fires again
    h.tick();
    EXPECT_EQ (h.x ("dpad", dir), 1.0f);
    EXPECT_EQ (h.x ("dpad", press), 1.0f);

    h.hold (B::dpadUp, false);
    h.tick();
    EXPECT_EQ (h.x ("dpad", dir), 0.0f);
    EXPECT_EQ (h.x ("dpad", pressed), 0.0f);
    EXPECT_EQ (h.x ("dpad", release), 1.0f);
    EXPECT_EQ (h.x ("dpad", press), 0.0f);
    h.tick();
    EXPECT_EQ (h.x ("dpad", release), 0.0f);
}

TEST (DpadSubdiv, DPadLatchLocksCardinalsOutAfterADiagonal)
{
    Harness h;
    h.add ("dpad", "DPad");  // latch, 0 ms
    h.compile();

    // A solo cardinal commits on the tick it arrives (no added latency at 0 ms)
    h.hold (B::dpadUp, true);
    h.tick();
    EXPECT_EQ (h.x ("dpad", dir), 1.0f);
    EXPECT_EQ (h.x ("dpad", up), 1.0f);
    EXPECT_EQ (h.x ("dpad", press), 1.0f);

    // The diagonal commits at once; its cardinal gates are off
    h.hold (B::dpadRight, true);
    h.tick();
    EXPECT_EQ (h.x ("dpad", dir), 2.0f);
    EXPECT_EQ (h.x ("dpad", press), 1.0f);
    EXPECT_EQ (h.x ("dpad", up), 0.0f);
    EXPECT_EQ (h.x ("dpad", right), 0.0f);

    // Rolling off one switch: the other cardinal stays locked out until the full release
    h.hold (B::dpadRight, false);
    for (int i = 0; i < 200; ++i)  // 267 ms
    {
        h.tick();
        ASSERT_EQ (h.x ("dpad", dir), 0.0f);
        ASSERT_EQ (h.x ("dpad", up), 0.0f);
        ASSERT_EQ (h.x ("dpad", press), 0.0f);
        ASSERT_EQ (h.x ("dpad", pressed), 1.0f);
        ASSERT_EQ (h.x ("dpad", release), 0.0f);
    }
    h.hold (B::dpadUp, false);
    h.tick();
    EXPECT_EQ (h.x ("dpad", release), 1.0f);
    EXPECT_EQ (h.x ("dpad", pressed), 0.0f);

    // After the release cardinals work again
    h.hold (B::dpadLeft, true);
    h.tick();
    EXPECT_EQ (h.x ("dpad", dir), 7.0f);
    EXPECT_EQ (h.x ("dpad", left), 1.0f);
    EXPECT_EQ (h.x ("dpad", press), 1.0f);

    // Opposite buttons cancel to 0 while held, then the remaining one commits
    h.hold (B::dpadRight, true);
    h.tick();
    EXPECT_EQ (h.x ("dpad", dir), 0.0f);
    EXPECT_EQ (h.x ("dpad", pressed), 1.0f);
    h.hold (B::dpadLeft, false);
    h.tick();
    EXPECT_EQ (h.x ("dpad", dir), 3.0f);
    EXPECT_EQ (h.x ("dpad", press), 1.0f);
}

TEST (DpadSubdiv, DPadCardinalDelayCatchesTheSecondSwitch)
{
    Harness h;
    h.add ("dpad", "DPad", { { "cardinal_delay_ms", "10" } });
    h.compile();

    // Up, then right 5 ms later: up never commits, the diagonal does
    h.hold (B::dpadUp, true);
    h.run (5.0);
    EXPECT_EQ (h.x ("dpad", dir), 0.0f);
    h.hold (B::dpadRight, true);
    h.tick();
    EXPECT_EQ (h.x ("dpad", dir), 2.0f);
    EXPECT_EQ (h.x ("dpad", press), 1.0f);
    h.hold (B::dpadUp, false);
    h.hold (B::dpadRight, false);
    h.tick();

    // A solo cardinal commits once it has been held for 10 ms, firing press once
    h.hold (B::dpadDown, true);
    int presses = 0, firstTick = -1;
    for (int i = 0; i < 30; ++i)
    {
        h.tick();
        presses += h.out ("dpad", press).on() ? 1 : 0;
        if (firstTick < 0 && h.x ("dpad", dir) == 5.0f)
            firstTick = i;
    }
    EXPECT_EQ (presses, 1);
    EXPECT_EQ (firstTick, 7);  // the 8th tick: 8 x 1.33 ms >= 10 ms
    EXPECT_EQ (h.x ("dpad", down), 1.0f);
}

TEST (DpadSubdiv, DPadDelayModeReopensAfterTheReleaseDelay)
{
    Harness h;
    h.add ("dpad", "DPad", { { "diagonal_mode", "delay" }, { "release_delay_ms", "59" }, { "cardinal_delay_ms", "10" } });
    h.compile();

    h.hold (B::dpadUp, true);
    h.hold (B::dpadRight, true);
    h.tick();
    EXPECT_EQ (h.x ("dpad", dir), 2.0f);

    h.hold (B::dpadRight, false);
    int firstTick = -1;
    for (int i = 0; i < 100; ++i)
    {
        h.tick();
        if (h.x ("dpad", dir) == 1.0f)
        {
            firstTick = i;
            EXPECT_EQ (h.x ("dpad", press), 1.0f);
            break;
        }
        ASSERT_EQ (h.x ("dpad", dir), 0.0f);
    }
    // 59 ms = 44.25 ticks; it commits on the 45th without waiting the extra 10 ms cardinal delay
    EXPECT_EQ (firstTick, 44);
}

TEST (DpadSubdiv, DPadLockOutSurvivesRecompile)
{
    Harness h;
    h.add ("dpad", "DPad");
    h.compile();
    h.hold (B::dpadUp, true);
    h.hold (B::dpadRight, true);
    h.tick();
    h.hold (B::dpadRight, false);
    h.tick();
    EXPECT_EQ (h.x ("dpad", dir), 0.0f);

    h.add ("other", "Button");  // a recompile with the same DPad id and type
    h.compile();
    h.run (20.0);
    EXPECT_EQ (h.x ("dpad", dir), 0.0f);  // still locked out
    EXPECT_EQ (h.x ("dpad", press), 0.0f);
}

//==============================================================================
TEST (DpadSubdiv, LayerRoutesByModifiers)
{
    for (const bool holdMode : { false, true })
    {
        Harness h;
        h.add ("dpad", "DPad");
        h.add ("lb", "Button", { { "button", "lb" } });
        h.add ("rb", "Button", { { "button", "rb" } });
        h.add ("layer", "Layer", { { "on_switch", holdMode ? "hold" : "zero" } });
        h.wire ("dpad", 0, "layer", 0);
        h.wire ("lb", 0, "layer", 1);
        h.wire ("rb", 0, "layer", 2);
        h.compile();

        const auto expect = [&] (float none, float a, float b, float ab)
        {
            EXPECT_EQ (h.x ("layer", 0), none);
            EXPECT_EQ (h.x ("layer", 1), a);
            EXPECT_EQ (h.x ("layer", 2), b);
            EXPECT_EQ (h.x ("layer", 3), ab);
        };

        h.hold (B::dpadDown, true);
        h.tick();
        expect (5, 0, 0, 0);
        h.hold (B::leftShoulder, true);  // the held direction moves to bank a at once
        h.tick();
        expect (holdMode ? 5 : 0, 5, 0, 0);
        h.hold (B::rightShoulder, true);
        h.tick();
        expect (holdMode ? 5 : 0, holdMode ? 5 : 0, 0, 5);
        h.hold (B::leftShoulder, false);
        h.tick();
        expect (holdMode ? 5 : 0, holdMode ? 5 : 0, 5, holdMode ? 5 : 0);
        h.hold (B::dpadDown, false);
        h.tick();
        expect (holdMode ? 5 : 0, holdMode ? 5 : 0, 0, holdMode ? 5 : 0);
    }

    // Unwired mod_b: a two-way shift
    Harness h;
    h.add ("dpad", "DPad");
    h.add ("lb", "Button", { { "button", "lb" } });
    h.add ("layer", "Layer");
    h.wire ("dpad", 0, "layer", 0);
    h.wire ("lb", 0, "layer", 1);
    h.compile();
    h.hold (B::dpadLeft, true);
    h.tick();
    EXPECT_EQ (h.x ("layer", 0), 7.0f);
    EXPECT_EQ (h.x ("layer", 1), 0.0f);
    h.hold (B::leftShoulder, true);
    h.tick();
    EXPECT_EQ (h.x ("layer", 0), 0.0f);
    EXPECT_EQ (h.x ("layer", 1), 7.0f);
    EXPECT_EQ (h.x ("layer", 2), 0.0f);
    EXPECT_EQ (h.x ("layer", 3), 0.0f);
}

//==============================================================================
namespace
{
/** Button A through a Layer: Start = mod_a, Select (back) = mod_b, on_switch press. */
struct ButtonLayer : Harness
{
    explicit ButtonLayer (const char* change)
    {
        add ("btn", "Button", { { "button", "a" } });
        add ("start", "Button", { { "button", "start" } });
        add ("select", "Button", { { "button", "back" } });
        add ("layer", "Layer", { { "on_switch", "press" }, { "none_change", change }, { "a_change", change }, { "b_change", change }, { "ab_change", change } });
        add ("either", "Logic", { { "op", "or" } });
        wire ("btn", 0, "layer", 0);  // Gate -> Index
        wire ("start", 0, "layer", 1);
        wire ("select", 0, "layer", 2);
        wire ("layer", 0, "either", 0);  // Index -> Gate
        wire ("layer", 1, "either", 1);
        compile();
    }

    /** Sets the three buttons, ticks, and returns the banks on, as none + 2 a + 4 b + 8 ab. */
    int with (bool button, bool startHeld, bool selectHeld)
    {
        hold (B::south, button);
        hold (B::start, startHeld);
        hold (B::back, selectHeld);
        tick();
        int banks = 0;
        for (int i = 0; i < 4; ++i)
            banks += x ("layer", i) > 0.5f ? 1 << i : 0;
        EXPECT_EQ (x ("either", 0) > 0.5f, (banks & 3) != 0);
        return banks;
    }
};
} // namespace

TEST (DpadSubdiv, LayerPressGoesToTheBankItBeganIn)
{
    for (const char* change : { "keep", "latch", "off" })
        for (int bank = 0; bank < 4; ++bank)
        {
            ButtonLayer h (change);
            const bool s = (bank & 1) != 0, b = (bank & 2) != 0;
            EXPECT_EQ (h.with (false, s, b), 0);
            EXPECT_EQ (h.with (true, s, b), 1 << bank) << change;
            EXPECT_EQ (h.with (true, s, b), 1 << bank) << change;
            EXPECT_EQ (h.with (false, s, b), 0) << change;  // no layer change: momentary in every mode
        }
}

TEST (DpadSubdiv, LayerChangeKeepLatchOff)
{
    // Every start bank and every other bank it can change to; the new bank never sees the press
    for (int from = 0; from < 4; ++from)
        for (int to = 0; to < 4; ++to)
        {
            if (to == from)
                continue;
            const bool fs = (from & 1) != 0, fb = (from & 2) != 0, ts = (to & 1) != 0, tb = (to & 2) != 0;
            const int on = 1 << from;

            ButtonLayer keep ("keep");
            EXPECT_EQ (keep.with (true, fs, fb), on);
            EXPECT_EQ (keep.with (true, ts, tb), on);
            EXPECT_EQ (keep.with (false, ts, tb), 0);

            ButtonLayer off ("off");
            EXPECT_EQ (off.with (true, fs, fb), on);
            EXPECT_EQ (off.with (true, ts, tb), 0);
            EXPECT_EQ (off.with (true, fs, fb), 0);  // back in its layer: still off until the next press
            EXPECT_EQ (off.with (false, fs, fb), 0);
            EXPECT_EQ (off.with (true, fs, fb), on);

            ButtonLayer latch ("latch");
            EXPECT_EQ (latch.with (true, fs, fb), on);
            EXPECT_EQ (latch.with (true, ts, tb), on);
            EXPECT_EQ (latch.with (false, ts, tb), on);
            EXPECT_EQ (latch.with (false, false, false), on);
            EXPECT_EQ (latch.with (false, ts, tb), on);
            EXPECT_EQ (latch.with (true, ts, tb), on | 1 << to);  // another bank's press leaves it on
            EXPECT_EQ (latch.with (false, ts, tb), on);
            latch.compile();  // a recompile keeps it
            EXPECT_EQ (latch.with (false, fs, fb), on);
            EXPECT_EQ (latch.with (true, fs, fb), on);
            EXPECT_EQ (latch.with (false, fs, fb), 0);  // pressed and released in its own layer
        }

    ButtonLayer back ("latch");  // the layer is back by the release: not a latch
    EXPECT_EQ (back.with (true, true, false), 2);
    EXPECT_EQ (back.with (true, false, false), 2);
    EXPECT_EQ (back.with (true, true, false), 2);
    EXPECT_EQ (back.with (false, true, false), 0);

    ButtonLayer changed ("latch");  // choosing another mode lets a latched bank go
    EXPECT_EQ (changed.with (true, true, false), 2);
    EXPECT_EQ (changed.with (false, false, false), 2);
    for (auto& block : changed.d.blocks)
        if (block.id == "layer")
            block.settings.values["a_change"] = "keep";
    changed.compile();
    EXPECT_EQ (changed.with (false, false, false), 0);
}

//==============================================================================
TEST (DpadSubdiv, ValueGateModes)
{
    // The input is an AnalogTrigger (RT), the gate a Button (a)
    const auto make = [] (Harness& h, const char* mode, bool wireOpen, Settings extra = {})
    {
        extra["when_closed"] = mode;
        extra.emplace ("default_value", "0.25");
        h.add ("rt", "AnalogTrigger", { { "side", "right" } });
        h.add ("a", "Button");
        h.add ("gate", "ValueGate", extra);
        h.wire ("rt", 0, "gate", 0);
        if (wireOpen)
            h.wire ("a", 0, "gate", 1);
        h.compile();
    };
    const auto setRt = [] (Harness& h, float v) { h.pad.axes[static_cast<std::size_t> (GamepadAxis::rightTrigger)] = v; };

    {  // unwired open passes
        Harness h;
        make (h, "ignore", false);
        setRt (h, 0.7f);
        h.tick();
        EXPECT_FLOAT_EQ (h.x ("gate", 0), 0.7f);
        setRt (h, 0.3f);
        h.tick();
        EXPECT_FLOAT_EQ (h.x ("gate", 0), 0.3f);
    }
    {  // ignore: a change while closed never lands; the next change while open does
        Harness h;
        make (h, "ignore", true);
        h.hold (B::south, true);
        setRt (h, 0.4f);
        h.tick();
        EXPECT_FLOAT_EQ (h.x ("gate", 0), 0.4f);
        h.hold (B::south, false);
        setRt (h, 0.9f);
        h.run (10.0);
        EXPECT_FLOAT_EQ (h.x ("gate", 0), 0.4f);
        h.hold (B::south, true);
        h.run (10.0);
        EXPECT_FLOAT_EQ (h.x ("gate", 0), 0.4f);  // reopened: still the old value
        setRt (h, 0.6f);
        h.tick();
        EXPECT_FLOAT_EQ (h.x ("gate", 0), 0.6f);
    }
    {  // hold: freezes while closed, jumps to the input on reopen
        Harness h;
        make (h, "hold", true);
        h.hold (B::south, true);
        setRt (h, 0.4f);
        h.tick();
        h.hold (B::south, false);
        setRt (h, 0.9f);
        h.run (10.0);
        EXPECT_FLOAT_EQ (h.x ("gate", 0), 0.4f);
        h.hold (B::south, true);
        h.tick();
        EXPECT_FLOAT_EQ (h.x ("gate", 0), 0.9f);
    }
    {  // default: jumps to default_value
        Harness h;
        make (h, "default", true);
        h.hold (B::south, true);
        setRt (h, 0.8f);
        h.tick();
        h.hold (B::south, false);
        h.tick();
        EXPECT_FLOAT_EQ (h.x ("gate", 0), 0.25f);
    }
    {  // ramp: linear from the held value to default over ramp_ms; reopening cancels it
        Harness h;
        make (h, "ramp", true, { { "ramp_ms", "16" } });  // 12 ticks of 1.33 ms
        h.hold (B::south, true);
        setRt (h, 1.0f);
        h.tick();
        h.hold (B::south, false);
        for (int i = 1; i <= 12; ++i)
        {
            h.tick();
            EXPECT_NEAR (h.x ("gate", 0), 1.0f - 0.75f * static_cast<float> (i) / 12.0f, 1e-5f) << i;
        }
        h.tick();
        EXPECT_FLOAT_EQ (h.x ("gate", 0), 0.25f);

        h.hold (B::south, true);  // reopen, then close and reopen mid-ramp
        h.tick();
        EXPECT_FLOAT_EQ (h.x ("gate", 0), 1.0f);
        h.hold (B::south, false);
        h.run (4.0);  // 3 ticks
        EXPECT_NEAR (h.x ("gate", 0), 1.0f - 0.75f * 3.0f / 12.0f, 1e-5f);
        h.hold (B::south, true);
        h.tick();
        EXPECT_FLOAT_EQ (h.x ("gate", 0), 1.0f);
    }
    {  // ramp_ms 0 = jump
        Harness h;
        make (h, "ramp", true, { { "ramp_ms", "0" } });
        h.hold (B::south, true);
        setRt (h, 1.0f);
        h.tick();
        h.hold (B::south, false);
        h.tick();
        EXPECT_FLOAT_EQ (h.x ("gate", 0), 0.25f);
    }
}

//==============================================================================
TEST (DpadSubdiv, SubdivMapLatchesFiresAndRepeatHolds)
{
    Harness h;
    h.add ("dpad", "DPad", { { "diagonal_mode", "off" } });  // diagonals straight from the pad
    h.add ("map", "SubdivMap", { { "up_left", "none" } });
    h.wire ("dpad", 0, "map", 0);
    h.compile();

    h.tick();
    EXPECT_EQ (h.x ("map", 0), static_cast<float> (subdiv ("1/8")));  // initial
    EXPECT_EQ (h.x ("map", 1), 0.0f);

    struct Dir { B a, b; const char* len; };
    const Dir dirs[] = { { B::dpadUp, B::dpadUp, "1/4" }, { B::dpadUp, B::dpadRight, "1/4." }, { B::dpadRight, B::dpadRight, "1/8T" },
                         { B::dpadDown, B::dpadRight, "1/16T" }, { B::dpadDown, B::dpadDown, "1/16" }, { B::dpadDown, B::dpadLeft, "1/32" },
                         { B::dpadLeft, B::dpadLeft, "1/8" } };
    for (const auto& d : dirs)
    {
        h.hold (d.a, true);
        h.hold (d.b, true);
        h.tick();
        EXPECT_EQ (h.x ("map", 0), static_cast<float> (subdiv (d.len))) << d.len;
        EXPECT_EQ (h.x ("map", 1), 1.0f) << d.len;
        EXPECT_EQ (h.x ("map", 2), 0.0f) << d.len;
        h.tick();
        EXPECT_EQ (h.x ("map", 1), 0.0f) << d.len;  // one tick
        h.hold (d.a, false);
        h.hold (d.b, false);
        h.tick();
        EXPECT_EQ (h.x ("map", 0), static_cast<float> (subdiv (d.len))) << d.len;  // latched
    }

    // "none" (up-left here): no change, no trigger, clears repeat_hold
    h.hold (B::dpadUp, true);
    h.hold (B::dpadLeft, true);
    h.tick();
    EXPECT_EQ (h.x ("map", 0), static_cast<float> (subdiv ("1/8")));
    EXPECT_EQ (h.x ("map", 1), 0.0f);
    EXPECT_EQ (h.x ("map", 2), 0.0f);
    h.hold (B::dpadUp, false);
    h.hold (B::dpadLeft, false);
    h.tick();

    // Same length twice: repeat_hold while held, off on release; another length clears it
    h.hold (B::dpadDown, true);
    h.tick();
    EXPECT_EQ (h.x ("map", 2), 0.0f);
    h.hold (B::dpadDown, false);
    h.tick();
    h.hold (B::dpadDown, true);
    h.tick();
    EXPECT_EQ (h.x ("map", 1), 1.0f);
    h.run (50.0);
    EXPECT_EQ (h.x ("map", 2), 1.0f);
    h.hold (B::dpadDown, false);
    h.tick();
    EXPECT_EQ (h.x ("map", 2), 0.0f);
    h.hold (B::dpadDown, true);
    h.tick();
    EXPECT_EQ (h.x ("map", 2), 1.0f);
    h.hold (B::dpadDown, false);
    h.hold (B::dpadRight, true);  // straight to another direction
    h.tick();
    EXPECT_EQ (h.x ("map", 0), static_cast<float> (subdiv ("1/8T")));
    EXPECT_EQ (h.x ("map", 2), 0.0f);
}

TEST (DpadSubdiv, SubdivMapInitialRepeatAndEnable)
{
    // initial 1/8 and left = 1/8: the first left press is already a repeat
    Harness h;
    h.add ("dpad", "DPad");
    h.add ("x", "Button", { { "button", "x" } });
    h.add ("not", "Logic", { { "op", "not" } });
    h.add ("map", "SubdivMap");
    h.wire ("dpad", 0, "map", 0);
    h.wire ("x", 0, "not", 0);
    h.wire ("not", 0, "map", 1);
    h.compile();

    h.hold (B::dpadLeft, true);
    h.tick();
    EXPECT_EQ (h.x ("map", 0), static_cast<float> (subdiv ("1/8")));
    EXPECT_EQ (h.x ("map", 1), 1.0f);
    EXPECT_EQ (h.x ("map", 2), 1.0f);
    h.hold (B::dpadLeft, false);
    h.tick();

    // Disabled (x held): presses are ignored, not deferred
    h.hold (B::west, true);
    h.hold (B::dpadUp, true);
    h.tick();
    EXPECT_EQ (h.x ("map", 0), static_cast<float> (subdiv ("1/8")));
    EXPECT_EQ (h.x ("map", 1), 0.0f);
    EXPECT_EQ (h.x ("map", 2), 0.0f);

    // Re-enabled with up still held: nothing fires until a new press
    h.hold (B::west, false);
    h.run (10.0);
    EXPECT_EQ (h.x ("map", 0), static_cast<float> (subdiv ("1/8")));
    EXPECT_EQ (h.x ("map", 1), 0.0f);
    h.hold (B::dpadUp, false);
    h.tick();
    h.hold (B::dpadUp, true);
    h.tick();
    EXPECT_EQ (h.x ("map", 0), static_cast<float> (subdiv ("1/4")));
    EXPECT_EQ (h.x ("map", 1), 1.0f);

    // State survives a recompile
    h.add ("other", "Button");
    h.compile();
    h.tick();
    EXPECT_EQ (h.x ("map", 0), static_cast<float> (subdiv ("1/4")));
}

//==============================================================================
// DPad -> Layer (LB shift) -> two SubdivMaps -> LFO JB subdiv + 180 Flip; a filter-LFO bank
// locked out while x is held (the stutter stand-in) or the tuba plays; a ValueGate on the
// way. All four blocks tick through Engine::process (RTSan in the rtsan build).
TEST (DpadSubdiv, ThroughTheEngine)
{
    constexpr double rate = 48000.0;
    constexpr int block = 64;
    RigModel model;
    edits::addBlock (model, "Input", {}, 0, 0);
    edits::addBlock (model, "Output", {}, 0, 50);
    edits::connect (model, "input", 0, "output", 0);
    edits::addBlock (model, "LFO", "JB", 100, 0);
    edits::addBlock (model, "LFO", "JB", 200, 0);
    edits::addBlock (model, "Gain", {}, 300, 0);
    Engine engine;
    engine.prepare (rate, block);

    BindingModel b;
    b.addBlock ("dpad", "DPad");
    b.addBlock ("lb", "Button");
    b.set ("lb", "button", "lb");
    b.addBlock ("layer", "Layer");
    b.addBlock ("main", "SubdivMap");
    b.addBlock ("shift", "SubdivMap");
    b.set ("shift", "up", "1/4T");
    b.addBlock ("filt", "SubdivMap");
    b.addBlock ("x", "Button");
    b.set ("x", "button", "x");
    b.addBlock ("playing", "EngineInput");
    b.set ("playing", "signal", "onset");
    b.addBlock ("busy", "Logic");
    b.set ("busy", "op", "or");
    b.addBlock ("free", "Logic");
    b.set ("free", "op", "not");
    b.addBlock ("vg", "ValueGate");
    b.set ("vg", "when_closed", "hold");
    const auto target = [&] (const char* id, const char* node, const char* param)
    {
        b.addBlock (id, "Target");
        b.set (id, "node", node);
        b.set (id, "param", param);
    };
    target ("t_sub", "lfo", "subdiv");
    target ("t_flip", "lfo", "phase_180");
    target ("t_filt", "lfo2", "subdiv");
    target ("t_gain", "gain", "gain_db");
    target ("t_shift", "gain", "trim_out");
    b.connect ("dpad", 0, "layer", 0);
    b.connect ("lb", 0, "layer", 1);
    b.connect ("layer", 0, "main", 0);
    b.connect ("layer", 1, "shift", 0);
    b.connect ("layer", 0, "filt", 0);
    b.connect ("x", 0, "busy", 0);
    b.connect ("playing", 0, "busy", 1);
    b.connect ("busy", 0, "free", 0);
    b.connect ("free", 0, "filt", 1);
    b.connect ("main", 0, "t_sub", 0);
    b.connect ("shift", 0, "t_shift", 0);
    b.connect ("main", 2, "t_flip", 0);
    b.connect ("filt", 0, "t_filt", 0);
    b.connect ("main", 0, "vg", 0);
    b.connect ("free", 0, "vg", 1);
    b.connect ("vg", 0, "t_gain", 0);
    engine.setBindings (BindingDescription::fromModel (b));
    std::this_thread::sleep_for (std::chrono::milliseconds (50));
    ASSERT_EQ (engine.setRigNow (RigDescription::fromModel (model)), "");
    ASSERT_EQ (engine.getBindingError(), "");

    ControllerState pad;
    float in[block] {}, l[block], r[block];
    const float* ins[] = { in };
    float* outs[] = { l, r };
    const auto run = [&] (double seconds)
    {
        for (int i = 0; i < static_cast<int> (seconds * rate / block); ++i)
            engine.process (ins, 1, outs, 2, block, &pad);
    };
    const auto hold = [&] (B btn, bool down)
    {
        if (down)
            pad.buttons |= 1u << static_cast<unsigned> (btn);
        else
            pad.buttons &= ~(1u << static_cast<unsigned> (btn));
    };
    const auto param = [&] (const char* node, const char* id)
    {
        for (const auto& n : engine.getNodes())
            if (n.id == node)
                return n.node->getParam (n.node->findParam (id));
        return -1.0f;
    };

    run (0.02);
    EXPECT_EQ (param ("lfo", "subdiv"), static_cast<float> (subdiv ("1/8")));
    EXPECT_EQ (param ("lfo2", "subdiv"), static_cast<float> (subdiv ("1/8")));

    hold (B::dpadDown, true);  // 1/16 on both LFOs
    run (0.02);
    hold (B::dpadDown, false);
    run (0.02);
    EXPECT_EQ (param ("lfo", "subdiv"), static_cast<float> (subdiv ("1/16")));
    EXPECT_EQ (param ("lfo2", "subdiv"), static_cast<float> (subdiv ("1/16")));
    EXPECT_EQ (param ("lfo", "phase_180"), 0.0f);

    hold (B::dpadDown, true);  // again: the 180 Flip while held
    run (0.02);
    EXPECT_EQ (param ("lfo", "phase_180"), 1.0f);
    hold (B::dpadDown, false);
    run (0.02);
    EXPECT_EQ (param ("lfo", "phase_180"), 0.0f);

    hold (B::west, true);  // stutter held: the filter bank ignores presses, the gain holds
    const float gainBefore = param ("gain", "gain_db");
    hold (B::dpadUp, true);
    run (0.02);
    hold (B::dpadUp, false);
    run (0.02);
    EXPECT_EQ (param ("lfo", "subdiv"), static_cast<float> (subdiv ("1/4")));
    EXPECT_EQ (param ("lfo2", "subdiv"), static_cast<float> (subdiv ("1/16")));
    EXPECT_EQ (param ("gain", "gain_db"), gainBefore);
    hold (B::west, false);
    run (0.02);
    EXPECT_EQ (param ("lfo2", "subdiv"), static_cast<float> (subdiv ("1/16")));  // not deferred
    EXPECT_EQ (param ("gain", "gain_db"), static_cast<float> (subdiv ("1/4")));  // hold: jumps on reopen

    hold (B::leftShoulder, true);  // the shifted bank: main and the filter bank stay
    hold (B::dpadUp, true);
    run (0.02);
    EXPECT_EQ (param ("gain", "trim_out"), static_cast<float> (subdiv ("1/4T")));
    EXPECT_EQ (param ("lfo", "subdiv"), static_cast<float> (subdiv ("1/4")));
    EXPECT_EQ (param ("lfo2", "subdiv"), static_cast<float> (subdiv ("1/16")));
    EXPECT_EQ (engine.getBindingError(), "");
}
