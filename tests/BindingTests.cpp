// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine/bindings/BindingEdits.h"
#include "engine/bindings/BindingModel.h"
#include "engine/graph/Engine.h"
#include "engine/graph/RigEdits.h"

#include <gtest/gtest.h>

#include <cmath>
#include <chrono>
#include <functional>
#include <thread>

using namespace tubarig;

namespace
{
constexpr double rate = 48000.0;
constexpr int block = 64;

/** Input -> Gain -> Delay -> Output, an engine to run it, and a gamepad to press. */
struct Rig
{
    Rig()
    {
        edits::addBlock (model, "Input", {}, 0, 0);
        edits::addBlock (model, "Gain", {}, 0, 50);
        edits::addBlock (model, "Delay", "Digital", 0, 100);
        edits::addBlock (model, "Output", {}, 0, 150);
        edits::connect (model, "input", 0, "gain", 0);
        edits::connect (model, "gain", 0, "delay", 0);
        edits::connect (model, "delay", 0, "output", 0);
        engine.prepare (rate, block);
    }

    /** Compiles the rig with these bindings now (setRigNow uses the current bindings). */
    std::string apply (const BindingModel& b)
    {
        engine.setBindings (BindingDescription::fromModel (b));
        // setBindings queues a background recompile; let it land first, so it can't publish
        // in the middle of a test's trace (a race in the test, seen under RTSan)
        std::this_thread::sleep_for (std::chrono::milliseconds (50));
        return engine.setRigNow (RigDescription::fromModel (model));
    }

    void run (double seconds)
    {
        float in[block] {}, l[block], r[block];
        const float* ins[] = { in };
        float* outs[] = { l, r };
        for (int i = 0; i < static_cast<int> (seconds * rate / block); ++i)
            engine.process (ins, 1, outs, 2, block, &pad);
    }

    float param (const char* node, const char* id) const
    {
        for (const auto& n : engine.getNodes())
            if (n.id == node)
                return n.node->getParam (n.node->findParam (id));
        return -1.0f;
    }

    void press (GamepadButton b, bool down)
    {
        if (down)
            pad.buttons |= 1u << static_cast<unsigned> (b);
        else
            pad.buttons &= ~(1u << static_cast<unsigned> (b));
    }

    RigModel model;
    Engine engine;
    ControllerState pad;
};

int popActions (Engine& e, GraphAction* last = nullptr)
{
    int n = 0;
    GraphAction a;
    while (e.popGraphAction (a))
    {
        ++n;
        if (last != nullptr)
            *last = a;
    }
    return n;
}
} // namespace

// The 5b scenario, headless: left stick Y -> delay feedback, with deadzone, curve and smoothing
TEST (Bindings, StickToDelayFeedback)
{
    Rig rig;
    BindingModel b;
    b.addBlock ("stick", "Stick");
    b.addBlock ("dz", "Deadzone");
    b.set ("dz", "inner", 0.2);
    b.addBlock ("axes", "SplitAxes");
    b.addBlock ("curve", "Curve");
    b.addBlock ("smooth", "Smooth");
    b.addBlock ("scale", "Scale");
    b.addBlock ("fb", "Target");
    b.set ("smooth", "up_ms", 100);
    b.set ("scale", "out_max", 100);
    b.set ("fb", "node", "delay");
    b.set ("fb", "param", "feedback");
    b.connect ("stick", 0, "dz", 0);
    b.connect ("dz", 0, "axes", 0);
    b.connect ("axes", 2, "curve", 0);  // up
    b.connect ("curve", 0, "smooth", 0);
    b.connect ("smooth", 0, "scale", 0);
    b.connect ("scale", 0, "fb", 0);
    ASSERT_EQ (rig.apply (b), "");
    EXPECT_EQ (rig.engine.getBindingError(), "");

    rig.pad.axes[static_cast<std::size_t> (GamepadAxis::leftY)] = 0.15f;  // inside the deadzone
    rig.run (0.1);
    EXPECT_FLOAT_EQ (rig.param ("delay", "feedback"), 0.0f);

    rig.pad.axes[static_cast<std::size_t> (GamepadAxis::leftY)] = 0.6f;  // (0.6-0.2)/0.8 = 0.5, squared = 0.25
    rig.run (0.02);
    EXPECT_GT (rig.param ("delay", "feedback"), 0.5f);
    EXPECT_LT (rig.param ("delay", "feedback"), 20.0f);  // smoothing: not there yet
    rig.run (1.0);
    EXPECT_NEAR (rig.param ("delay", "feedback"), 25.0f, 0.1f);

    rig.pad.axes[static_cast<std::size_t> (GamepadAxis::leftY)] = -1.0f;  // down: "up" half-axis is 0
    rig.run (2.0);
    EXPECT_NEAR (rig.param ("delay", "feedback"), 0.0f, 0.1f);
}

TEST (Bindings, ButtonsToggleLongPressAndGraphActions)
{
    Rig rig;
    BindingModel b;
    b.addBlock ("a", "Button");
    b.addBlock ("toggle", "Toggle");
    b.addBlock ("long", "LongPress");
    b.addBlock ("bypass", "GraphAction");
    b.addBlock ("swap", "GraphAction");
    b.set ("long", "ms", 300);
    b.set ("bypass", "node", "delay");
    b.set ("swap", "action", "variant");
    b.set ("swap", "node", "delay");
    b.connect ("a", 1, "toggle", 0);  // press -> toggle
    b.connect ("a", 0, "long", 0);    // held -> long press
    b.connect ("long", 1, "bypass", 0);  // short press -> bypass toggle
    b.connect ("long", 0, "swap", 0);    // long press -> next variant
    ASSERT_EQ (rig.apply (b), "");

    // Tap (100 ms): toggle on, one bypass request on release, no swap
    rig.press (GamepadButton::south, true);
    rig.run (0.1);
    rig.press (GamepadButton::south, false);
    rig.run (0.05);
    GraphAction a;
    EXPECT_EQ (popActions (rig.engine, &a), 1);
    EXPECT_EQ (a.kind, GraphAction::Kind::bypass);
    EXPECT_STREQ (a.node.data(), "delay");
    EXPECT_STREQ (a.arg.data(), "toggle");

    // Hold (500 ms): toggle off again, one variant request at 300 ms, nothing on release
    rig.press (GamepadButton::south, true);
    rig.run (0.5);
    EXPECT_EQ (popActions (rig.engine, &a), 1);
    EXPECT_EQ (a.kind, GraphAction::Kind::variant);
    EXPECT_STREQ (a.arg.data(), "next");
    rig.press (GamepadButton::south, false);
    rig.run (0.05);
    EXPECT_EQ (popActions (rig.engine), 0);
}

TEST (Bindings, MenuSelectLogicAndCombine)
{
    Rig rig;
    BindingModel b;
    b.addBlock ("up", "Button");
    b.addBlock ("lb", "Button");
    b.addBlock ("rb", "Button");
    b.addBlock ("menu", "Menu");
    b.addBlock ("pick", "Select");
    b.addBlock ("both", "Logic");
    b.addBlock ("either", "Logic");
    b.addBlock ("mix", "Target");
    b.addBlock ("t1", "Target");
    b.addBlock ("t2", "Target");
    b.set ("up", "button", "up");
    b.set ("lb", "button", "lb");
    b.set ("rb", "button", "rb");
    b.set ("menu", "names", "dry,half,full");
    b.set ("either", "op", "or");
    b.set ("mix", "node", "delay");
    b.set ("mix", "param", "delay_send");
    b.set ("mix", "mode", "normalized");
    for (const char* t : { "t1", "t2" })
    {
        b.set (t, "node", "gain");
        b.set (t, "param", "trim_out");
        b.set (t, "combine", "add");
    }
    b.connect ("up", 1, "menu", 0);
    b.connect ("menu", 0, "pick", 0);
    b.connect ("lb", 0, "both", 0);
    b.connect ("rb", 0, "both", 1);
    b.connect ("lb", 0, "either", 0);
    b.connect ("rb", 0, "either", 1);
    b.connect ("both", 0, "pick", 2);    // Gate -> Value: menu 1 = both held (0/1)
    b.connect ("either", 0, "pick", 3);  // menu 2 = either held
    b.connect ("pick", 0, "mix", 0);
    b.addBlock ("dpad", "DPad");  // ticks every block type through Engine::process (RTSan build)
    b.addBlock ("dir", "Target");
    b.set ("dir", "node", "delay");
    b.set ("dir", "param", "lp_hz");
    b.set ("dir", "mode", "normalized");
    b.connect ("dpad", 0, "dir", 0);  // Index -> Value
    b.connect ("either", 0, "t1", 0);    // Gate -> Value, 0/1 dB each, combined by add
    b.connect ("both", 0, "t2", 0);
    ASSERT_EQ (rig.apply (b), "");

    rig.press (GamepadButton::leftShoulder, true);
    rig.run (0.01);
    EXPECT_FLOAT_EQ (rig.param ("delay", "delay_send"), -60.0f);  // menu 0: in0 unwired = 0
    EXPECT_FLOAT_EQ (rig.param ("gain", "trim_out"), 1.0f);  // either 1 + both 0

    const auto step = [&]
    {
        rig.press (GamepadButton::dpadUp, true);
        rig.run (0.01);
        rig.press (GamepadButton::dpadUp, false);
        rig.run (0.01);
    };
    step();  // menu 1: both (lb only) = 0
    EXPECT_FLOAT_EQ (rig.param ("delay", "delay_send"), -60.0f);
    EXPECT_FLOAT_EQ (rig.param ("delay", "lp_hz"), 500.0f);  // D-pad released: 0 -> its minimum
    step();  // menu 2: either = 1 -> send 0 dB
    EXPECT_FLOAT_EQ (rig.param ("delay", "delay_send"), 0.0f);
    step();  // wraps to 0
    EXPECT_FLOAT_EQ (rig.param ("delay", "delay_send"), -60.0f);
    step();  // 1, then hold both shoulders
    rig.press (GamepadButton::rightShoulder, true);
    rig.run (0.01);
    EXPECT_FLOAT_EQ (rig.param ("delay", "delay_send"), 0.0f);
    EXPECT_FLOAT_EQ (rig.param ("gain", "trim_out"), 2.0f);
}

TEST (Bindings, TargetModes)
{
    Rig rig;
    BindingModel b;
    b.addBlock ("rt", "AnalogTrigger");
    b.addBlock ("time", "Target");
    b.addBlock ("fb", "Target");
    b.addBlock ("hi", "Target");
    b.set ("rt", "side", "right");
    b.set ("time", "node", "delay");
    b.set ("time", "param", "time_ms");
    b.set ("time", "mode", "normalized");
    b.set ("fb", "node", "delay");
    b.set ("fb", "param", "feedback");
    b.set ("fb", "mode", "relative");
    b.set ("fb", "rate", 0.5);
    b.set ("hi", "node", "delay");  // a second writer with higher priority wins
    b.set ("hi", "param", "time_ms");
    b.set ("hi", "combine", "priority");
    b.set ("hi", "priority", 1);
    b.connect ("rt", 0, "time", 0);
    b.connect ("rt", 0, "fb", 0);
    ASSERT_EQ (rig.apply (b), "");

    rig.pad.axes[static_cast<std::size_t> (GamepadAxis::rightTrigger)] = 0.5f;
    rig.run (1.0);
    // time_ms: log taper, halfway between its min and max geometrically
    const auto* delay = findCatalogEntry ("Delay", "Digital");
    const auto& spec = delay->params[0];
    EXPECT_NEAR (rig.param ("delay", "time_ms"), std::sqrt (spec.min * spec.max), 0.01f * spec.max);
    // feedback: starts at its default 34 % (0..100), + 0.5 x 0.5/s x 1 s = +0.25
    EXPECT_NEAR (rig.param ("delay", "feedback"), (34.0f / 100.0f + 0.25f) * 100.0f, 1.0f);

    b.connect ("rt", 0, "hi", 0);  // absolute 0.5 ms -> clamped to the minimum, and it wins
    ASSERT_EQ (rig.apply (b), "");
    rig.run (0.01);
    EXPECT_FLOAT_EQ (rig.param ("delay", "time_ms"), spec.min);
}

// A -1..1 source (stick x) into a normalized Target on a parameter centred on 0 (the DJ
// Filter's sweep, -100..100 %) covers the whole range: -1 -> -100 %, 0 -> 0, 1 -> 100 %. A
// 0..1 source (a half-axis), or a -1..1 one into a 0..1 parameter, keeps 0..1 = min..max.
TEST (Bindings, NormalizedTargetReadsBipolarSources)
{
    Rig rig;
    const auto dj = edits::addBlock (rig.model, "DJ Filter", "Sweep", 0, 125);
    edits::connect (rig.model, "delay", 0, dj, 0);
    edits::connect (rig.model, dj, 0, "output", 0);
    BindingModel b;
    b.addBlock ("stick", "Stick");
    b.addBlock ("axes", "SplitAxes");
    b.addBlock ("smooth", "Smooth");  // passes the polarity on
    b.addBlock ("sweep", "Target");
    b.addBlock ("half", "Target");
    b.addBlock ("mix", "Target");
    b.set ("smooth", "up_ms", 0);
    b.set ("smooth", "down_ms", 0);
    b.set ("sweep", "node", dj.c_str());
    b.set ("sweep", "param", "sweep");
    b.set ("sweep", "mode", "normalized");
    b.set ("half", "node", dj.c_str());
    b.set ("half", "param", "resonance");
    b.set ("half", "mode", "normalized");
    b.set ("mix", "node", "delay");
    b.set ("mix", "param", "feedback");
    b.set ("mix", "mode", "normalized");
    b.connect ("stick", 0, "axes", 0);
    b.connect ("axes", 0, "smooth", 0);  // x
    b.connect ("smooth", 0, "sweep", 0);
    b.connect ("axes", 5, "half", 0);  // right, 0..1
    b.connect ("axes", 0, "mix", 0);   // x into a 0..1 parameter: as before
    ASSERT_EQ (rig.apply (b), "");

    const auto& res = findCatalogEntry ("DJ Filter", "Sweep")->params[1];
    for (const float x : { -1.0f, -0.5f, 0.0f, 0.5f, 1.0f })
    {
        rig.pad.axes[static_cast<std::size_t> (GamepadAxis::leftX)] = x;
        rig.run (0.05);
        EXPECT_NEAR (rig.param (dj.c_str(), "sweep"), 100.0f * x, 0.01f) << x;
        EXPECT_NEAR (rig.param (dj.c_str(), "resonance"), res.min + std::max (x, 0.0f) * (res.max - res.min), 1.0e-3f * (res.max - res.min)) << x;
        EXPECT_NEAR (rig.param ("delay", "feedback"), 100.0f * std::max (x, 0.0f), 0.01f) << x;
    }
}

TEST (Bindings, StateSurvivesRecompile)
{
    Rig rig;
    BindingModel b;
    b.addBlock ("a", "Button");
    b.addBlock ("toggle", "Toggle");
    b.addBlock ("bypass", "Target");
    b.set ("bypass", "node", "delay");
    b.set ("bypass", "param", "bypass");
    b.connect ("a", 1, "toggle", 0);
    b.connect ("toggle", 0, "bypass", 0);
    ASSERT_EQ (rig.apply (b), "");
    rig.press (GamepadButton::south, true);
    rig.run (0.01);
    rig.press (GamepadButton::south, false);
    rig.run (0.01);
    EXPECT_FLOAT_EQ (rig.param ("delay", "bypass"), 1.0f);

    // Edit the bindings and the rig: the latch holds (and re-asserts over the model's 0)
    b.addBlock ("other", "Smooth");
    edits::setParam (rig.model, "delay", "feedback", 50.0f);
    ASSERT_EQ (rig.apply (b), "");
    rig.run (0.01);
    EXPECT_FLOAT_EQ (rig.param ("delay", "bypass"), 1.0f);

    // A block whose type changes starts fresh
    b.removeBlock ("toggle");
    b.addBlock ("toggle", "LongPress");
    ASSERT_EQ (rig.apply (b), "");
    EXPECT_EQ (rig.engine.getBindingError(), "");  // (removeBlock took its wires with it)
}

// Step 5a gate: deleting a targeted node turns the binding into a no-op
TEST (Bindings, DeletedTargetIsANoOp)
{
    Rig rig;
    BindingModel b;
    b.addBlock ("rt", "AnalogTrigger");
    b.addBlock ("fb", "Target");
    b.set ("fb", "node", "delay");
    b.set ("fb", "param", "feedback");
    b.set ("fb", "mode", "normalized");
    b.connect ("rt", 0, "fb", 0);
    ASSERT_EQ (rig.apply (b), "");
    rig.pad.axes[static_cast<std::size_t> (GamepadAxis::leftTrigger)] = 0.25f;
    rig.run (0.05);
    EXPECT_FLOAT_EQ (rig.param ("delay", "feedback"), 25.0f);
    const auto oldDelay = rig.engine.getNodes()[2].node;

    edits::deleteBlocks (rig.model, { "delay" });
    ASSERT_EQ (rig.engine.setRigNow (RigDescription::fromModel (rig.model)), "");
    EXPECT_EQ (rig.engine.getUnresolvedTargets(), std::vector<std::string> { "fb" });
    EXPECT_NE (rig.engine.getLastWarnings().find ("delay.feedback"), std::string::npos);
    rig.pad.axes[static_cast<std::size_t> (GamepadAxis::leftTrigger)] = 1.0f;
    rig.run (1.0);  // the old delay rings out as a ghost; nothing writes to it
    EXPECT_FLOAT_EQ (oldDelay->getParam (oldDelay->findParam ("feedback")), 25.0f);
    EXPECT_EQ (rig.param ("gain", "trim_out"), 0.0f);

    // Put a delay back: the binding finds it again
    edits::addBlock (rig.model, "Delay", "Digital", 0, 100);
    edits::insertOnCord (rig.model, "delay", 1);
    ASSERT_EQ (rig.engine.setRigNow (RigDescription::fromModel (rig.model)), "");
    EXPECT_TRUE (rig.engine.getUnresolvedTargets().empty());
    rig.run (0.05);
    EXPECT_FLOAT_EQ (rig.param ("delay", "feedback"), 100.0f);
}

TEST (Bindings, CompileErrors)
{
    Rig rig;
    const auto error = [&] (const std::function<void (BindingModel&)>& build)
    {
        BindingModel b;
        build (b);
        rig.apply (b);
        return rig.engine.getBindingError();
    };
    EXPECT_NE (error ([] (BindingModel& b) { b.addBlock ("s", "Stick"); b.addBlock ("t", "Target"); b.connect ("s", 0, "t", 0); }).find ("Vec2 can't feed Value"), std::string::npos);
    EXPECT_NE (error ([] (BindingModel& b) { b.addBlock ("d", "DPad"); b.addBlock ("m", "Menu"); b.connect ("d", 1, "m", 0); }).find ("Gate can't feed Trigger"), std::string::npos);
    EXPECT_NE (error ([] (BindingModel& b) {
        b.addBlock ("x", "Smooth"); b.addBlock ("y", "Smooth"); b.connect ("x", 0, "y", 0); b.connect ("y", 0, "x", 0);
    }).find ("loop"), std::string::npos);
    EXPECT_NE (error ([] (BindingModel& b) { b.addBlock ("b", "Button"); b.set ("b", "button", "z9"); }).find ("unknown 'z9'"), std::string::npos);
    EXPECT_NE (error ([] (BindingModel& b) { b.addBlock ("c", "Curve"); b.set ("c", "shape", "wiggly"); }).find ("wiggly"), std::string::npos);
    // The rig still plays with failed bindings
    EXPECT_EQ (rig.engine.getNodes().size(), 4u);
}

TEST (Bindings, Deterministic)
{
    const auto trace = []
    {
        Rig rig;
        BindingModel b;
        b.addBlock ("stick", "Stick");
        b.addBlock ("dz", "Deadzone");
        b.addBlock ("axes", "SplitAxes");
        b.addBlock ("smooth", "Smooth");
        b.addBlock ("fb", "Target");
        b.set ("fb", "node", "delay");
        b.set ("fb", "param", "feedback");
        b.set ("fb", "mode", "normalized");
        b.connect ("stick", 0, "dz", 0);
        b.connect ("dz", 0, "axes", 0);
        b.connect ("axes", 0, "smooth", 0);
        b.connect ("smooth", 0, "fb", 0);
        rig.apply (b);
        std::vector<float> t;
        for (int i = 0; i < 200; ++i)
        {
            rig.pad.axes[0] = std::sin (static_cast<float> (i) * 0.1f);
            rig.run (0.005);
            t.push_back (rig.param ("delay", "feedback"));
        }
        return t;
    };
    EXPECT_EQ (trace(), trace());
}

TEST (Bindings, ModelRoundTripAndDeadzoneModes)
{
    BindingModel b;
    b.addBlock ("stick", "Stick", 10, 20);
    b.addBlock ("dz", "Deadzone");
    b.set ("dz", "mode", "axial");
    b.set ("dz", "inner", 0.25);
    b.connect ("stick", 0, "dz", 0);
    const auto json = b.toJsonString();
    BindingModel loaded;
    ASSERT_TRUE (BindingModel::fromJsonString (json, loaded).wasOk());
    EXPECT_EQ (loaded.toJsonString(), json);
    EXPECT_NE (json.indexOf ("\"kind\": \"bindings\""), -1);
    EXPECT_TRUE (BindingModel::fromJsonString (RigModel().toJsonString(), loaded).getErrorMessage().contains ("rig preset, not a bindings"));
    b.addBlock ("bad", "Nope");
    EXPECT_TRUE (b.validate().failed());

    // Deadzone modes, through a tiny program
    const auto run = [] (const char* mode, float x, float y)
    {
        BindingDescription d;
        d.blocks.push_back ({ "dz", "Deadzone", {} });
        d.blocks[0].settings.values = { { "mode", mode }, { "inner", "0.2" } };
        RenderPlan plan;
        BindingCompiler::State state;
        auto r = BindingCompiler::compile (d, state, plan);
        r.program->unwired = { x, y };
        ControllerState pad;
        r.program->tick (pad, 0.001f, nullptr);
        return std::pair { r.program->getOutput ("dz", 0), r.program->getOutput ("dz", 1).on() };
    };
    auto [v, in] = run ("scaled_radial", 0.6f, 0.0f);
    EXPECT_FLOAT_EQ (v.x, 0.5f);
    EXPECT_FALSE (in);
    std::tie (v, in) = run ("scaled_radial", 0.1f, 0.1f);
    EXPECT_TRUE (in);
    EXPECT_FLOAT_EQ (v.x, 0.0f);
    std::tie (v, in) = run ("radial", 0.6f, 0.0f);
    EXPECT_FLOAT_EQ (v.x, 0.6f);
    std::tie (v, in) = run ("axial", 0.6f, 0.1f);
    EXPECT_FLOAT_EQ (v.x, 0.5f);
    EXPECT_FLOAT_EQ (v.y, 0.0f);
    EXPECT_FALSE (in);
}

// The demo fixture compiles against full_chain with every target resolved
TEST (Bindings, DemoFixtureResolves)
{
    RigModel m;
    ASSERT_TRUE (RigModel::loadFromFile (yup::File (TUBARIG_FIXTURES_DIR).getChildFile ("rigs/full_chain.tubarig.json"), m).wasOk());
    BindingModel b;
    ASSERT_TRUE (BindingModel::loadFromFile (yup::File (TUBARIG_FIXTURES_DIR).getChildFile ("bindings/full_chain_demo.tubabind.json"), b).wasOk());
    Engine e;
    e.prepare (rate, block);
    e.setBindings (BindingDescription::fromModel (b));
    ASSERT_EQ (e.setRigNow (RigDescription::fromModel (m)), "");
    EXPECT_EQ (e.getBindingError(), "");
    EXPECT_TRUE (e.getUnresolvedTargets().empty());
}

// Step 5b: the Binding editor's operations, each one undoable
TEST (BindingEdits, OperationsAndUndo)
{
    BindingModel m;
    std::vector<std::pair<const char*, std::function<void()>>> ops {
        { "add stick", [&] { EXPECT_EQ (bedits::addBlock (m, "Stick", 0, 0), "stick"); } },
        { "add deadzone", [&] { EXPECT_EQ (bedits::addBlock (m, "Deadzone", 0, 40), "deadzone"); } },
        { "add target", [&] { EXPECT_EQ (bedits::addBlock (m, "Target", 0, 80), "target"); } },
        { "connect", [&] { EXPECT_TRUE (bedits::connect (m, "stick", 0, "deadzone", 0)); } },
        { "set", [&] { bedits::set (m, "target", "node", "delay"); } },
        { "move", [&] { bedits::moveBlock (m, "target", 10, 90); } },
        { "add split", [&] { bedits::addBlock (m, "SplitAxes", 0, 60); } },
        { "connect split", [&] { EXPECT_TRUE (bedits::connect (m, "deadzone", 0, "splitaxes", 0)); } },
        { "connect up", [&] { EXPECT_TRUE (bedits::connect (m, "splitaxes", 2, "target", 0)); } },
        { "replace the wire into target", [&] { EXPECT_TRUE (bedits::connect (m, "splitaxes", 0, "target", 0)); } },
        { "disconnect", [&] { bedits::disconnect (m, 0); } },
        { "paste", [&] { EXPECT_EQ (bedits::pasteBlocks (m, bedits::copyBlocks (m, { "deadzone", "splitaxes" }), 50, 0).size(), 2u); } },
        { "delete", [&] { bedits::deleteBlocks (m, { "deadzone" }); } },
    };
    for (const auto& [name, op] : ops)
    {
        SCOPED_TRACE (name);
        const auto before = m.toJsonString();
        op();
        const auto after = m.toJsonString();
        ASSERT_NE (before, after);
        ASSERT_TRUE (m.getUndoManager().undo());
        EXPECT_EQ (m.toJsonString(), before);
        ASSERT_TRUE (m.getUndoManager().redo());
        EXPECT_EQ (m.toJsonString(), after);
        EXPECT_TRUE (m.validate().wasOk());
    }
    EXPECT_EQ (bedits::wires (m).size(), 2u);  // splitaxes -> target, and the pasted pair's inner wire
}

TEST (BindingEdits, RefusalsLabelsAndStyles)
{
    BindingModel m;
    bedits::addBlock (m, "Stick", 0, 0);
    bedits::addBlock (m, "Target", 0, 0);
    bedits::addBlock (m, "Smooth", 0, 0);
    bedits::addBlock (m, "Smooth", 0, 0);
    bedits::addBlock (m, "Button", 0, 0);
    bedits::addBlock (m, "Menu", 0, 0);
    EXPECT_FALSE (bedits::canWire (m, "stick", 0, "target", 0));   // the editor's red port agrees
    EXPECT_TRUE (bedits::canWire (m, "button", 1, "menu", 0));
    EXPECT_FALSE (bedits::connect (m, "stick", 0, "target", 0));   // Vec2 -> Value
    EXPECT_FALSE (bedits::connect (m, "button", 0, "menu", 0));    // Gate -> Trigger
    EXPECT_TRUE (bedits::connect (m, "button", 1, "menu", 0));     // Trigger -> Trigger
    EXPECT_TRUE (bedits::connect (m, "button", 0, "smooth", 0));   // Gate -> Value
    EXPECT_TRUE (bedits::connect (m, "smooth", 0, "smooth2", 0));
    EXPECT_FALSE (bedits::connect (m, "smooth2", 0, "smooth", 0)); // loop
    EXPECT_FALSE (bedits::connect (m, "menu", 5, "smooth", 0));    // no such port
    EXPECT_EQ (bedits::addBlock (m, "Nope", 0, 0), "");

    bedits::set (m, "target", "node", "delay");
    bedits::set (m, "target", "param", "feedback");
    EXPECT_EQ (bedits::summary (m.findBlock ("target")), "delay.feedback");
    EXPECT_EQ (bedits::summary (m.findBlock ("button")), "a");  // the default choice
    EXPECT_EQ (bedits::summary (m.findBlock ("smooth")), "");

    // Compare shows what it compares with, unless b is wired
    m.addBlock ("cmp", "Compare");
    EXPECT_EQ (bedits::summary (m.findBlock ("cmp")), ">= 0.5");
    m.set ("cmp", "op", "<=");
    m.set ("cmp", "value", static_cast<double> (0.1f));
    EXPECT_EQ (bedits::summary (m.findBlock ("cmp")), "<= 0.1");
    m.connect ("smooth", 0, "cmp", 0);
    EXPECT_EQ (bedits::summary (m.findBlock ("cmp")), "<= 0.1");
    m.connect ("smooth", 0, "cmp", 1);
    EXPECT_EQ (bedits::summary (m.findBlock ("cmp")), "<=");
    EXPECT_EQ (bedits::outputType (m, "button", 1), PortType::trigger);
    EXPECT_EQ (bedits::outputType (m, "stick", 0), PortType::vec2);

    // Every block describes its settings, and the default of a choice is its first item
    for (const auto& e : BindingRegistry::entries())
    {
        const auto* info = bedits::infoForType (e.type);
        ASSERT_NE (info, nullptr);
        EXPECT_STRNE (info->description, "") << e.type;
        BlockConfig config;
        EXPECT_EQ (e.create()->configure ({}, config).empty(), std::string (e.type) != "GraphAction") << e.type;  // GraphAction needs a node
        // ...and sits in a named palette section (none are left ungrouped)
        const std::string group = info->group;
        EXPECT_TRUE (group == "Gamepad" || group == "MIDI" || group == "OSC" || group == "Shape" || group == "Logic" || group == "Rig" || group == "Tempo" || group == "Utility")
            << e.type << ": '" << group << "'";
    }
    EXPECT_STREQ (bedits::infoForType ("Rumble")->group, "Gamepad");
    EXPECT_STREQ (bedits::infoForType ("Target")->group, "Rig");
}

TEST (Bindings, LiveValuesForNumberBoxes)
{
    Rig rig;
    BindingModel b;
    b.addBlock ("rt", "AnalogTrigger");
    b.addBlock ("a", "Button");
    b.addBlock ("fb", "Target");
    b.set ("rt", "side", "right");
    b.set ("fb", "node", "delay");
    b.set ("fb", "param", "feedback");
    b.connect ("rt", 0, "fb", 0);
    ASSERT_EQ (rig.apply (b), "");
    // setBindings also queued a background recompile: let it land, so the values read below
    // come from the program that ran (a fresh program reads 0 until its first tick)
    std::this_thread::sleep_for (std::chrono::milliseconds (100));
    rig.pad.axes[static_cast<std::size_t> (GamepadAxis::rightTrigger)] = 0.75f;
    rig.press (GamepadButton::south, true);
    rig.run (0.01);
    const auto values = rig.engine.getBindingValues();
    ASSERT_EQ (values.size(), 3u);
    EXPECT_FLOAT_EQ (values.at ("rt")[0].x, 0.75f);
    EXPECT_EQ (values.at ("a").size(), 3u);
    EXPECT_TRUE (values.at ("a")[0].on());   // held
    EXPECT_FALSE (values.at ("a")[1].on());  // press was a tick ago
    EXPECT_FLOAT_EQ (values.at ("fb")[0].x, 0.75f);  // a sink shows its input

    // Edge counts: the press fired once (a one-tick Trigger the UI would miss), held went on once;
    // a release and a second press count again, so the editor can hold each pulse lit
    auto edges = rig.engine.getBindingEdges();
    ASSERT_EQ (edges.at ("a").size(), 3u);
    EXPECT_EQ (edges.at ("a")[0], 1u);  // held
    EXPECT_EQ (edges.at ("a")[1], 1u);  // press
    EXPECT_EQ (edges.at ("a")[2], 0u);  // release
    rig.press (GamepadButton::south, false);
    rig.run (0.01);
    rig.press (GamepadButton::south, true);
    rig.run (0.01);
    edges = rig.engine.getBindingEdges();
    EXPECT_EQ (edges.at ("a")[0], 2u);
    EXPECT_EQ (edges.at ("a")[1], 2u);
    EXPECT_EQ (edges.at ("a")[2], 1u);
}

TEST (BindingEdits, InsertOnWireAndExtract)
{
    BindingModel m;
    for (const char* t : { "Stick", "Deadzone", "SplitAxes", "Curve", "Target", "Smooth" })
        bedits::addBlock (m, t, 0, 0);
    ASSERT_TRUE (bedits::connect (m, "stick", 0, "deadzone", 0));
    ASSERT_TRUE (bedits::connect (m, "deadzone", 0, "splitaxes", 0));
    ASSERT_TRUE (bedits::connect (m, "splitaxes", 2, "curve", 0));
    ASSERT_TRUE (bedits::connect (m, "curve", 0, "target", 0));
    const auto wireIndex = [&] (const char* from, const char* to)
    {
        const auto all = bedits::wires (m);
        for (std::size_t i = 0; i < all.size(); ++i)
            if (all[i].getProperty (bids::from).toString() == from && all[i].getProperty (bids::to).toString() == to)
                return static_cast<int> (i);
        return -1;
    };

    // Drop checks: types at both ends of the wire
    EXPECT_TRUE (bedits::canInsertOnCord (m, "smooth", wireIndex ("curve", "target")));
    EXPECT_FALSE (bedits::canInsertOnCord (m, "smooth", wireIndex ("stick", "deadzone")));      // Vec2 into a Value inlet
    EXPECT_FALSE (bedits::canInsertTypeOnCord (m, "Stick", wireIndex ("curve", "target")));     // no inlet
    EXPECT_TRUE (bedits::canInsertTypeOnCord (m, "Deadzone", wireIndex ("stick", "deadzone")));
    EXPECT_FALSE (bedits::canInsertOnCord (m, "curve", wireIndex ("stick", "deadzone")));       // wired already

    auto before = m.toJsonString();
    ASSERT_TRUE (bedits::insertOnCord (m, "smooth", wireIndex ("curve", "target")));
    EXPECT_GE (wireIndex ("curve", "smooth"), 0);
    EXPECT_GE (wireIndex ("smooth", "target"), 0);
    EXPECT_EQ (wireIndex ("curve", "target"), -1);
    ASSERT_TRUE (m.getUndoManager().undo());
    EXPECT_EQ (m.toJsonString(), before);

    // Extract: only blocks wired on inlet 0 / outlet 0
    EXPECT_FALSE (bedits::canExtract (m, "splitaxes"));  // its wire leaves outlet 2
    EXPECT_FALSE (bedits::canExtract (m, "smooth"));     // no wires
    before = m.toJsonString();
    ASSERT_TRUE (bedits::extractBlock (m, "deadzone"));
    EXPECT_GE (wireIndex ("stick", "splitaxes"), 0);      // Vec2 -> Vec2 joined
    EXPECT_EQ (wireIndex ("stick", "deadzone"), -1);
    ASSERT_TRUE (m.getUndoManager().undo());
    EXPECT_EQ (m.toJsonString(), before);

    // A block fed from another block's later outlet comes out too (only its own ports count)
    ASSERT_TRUE (bedits::extractBlock (m, "curve"));
    EXPECT_GE (wireIndex ("splitaxes", "target"), 0);     // Value -> Value joined
}

// A box dropped on several wires: only wires from one outlet can share its inlet (an inlet takes
// one wire); it then feeds every target.
TEST (BindingEdits, InsertOnSeveralWires)
{
    BindingModel m;
    for (const char* t : { "AnalogTrigger", "Scale", "Curve", "AnalogTrigger", "Target", "Smooth" })
        bedits::addBlock (m, t, 0, 0);
    ASSERT_TRUE (bedits::connect (m, "analogtrigger", 0, "scale", 0));
    ASSERT_TRUE (bedits::connect (m, "analogtrigger", 0, "curve", 0));
    ASSERT_TRUE (bedits::connect (m, "analogtrigger2", 0, "target", 0));
    const auto wireIndex = [&] (const char* from, const char* to)
    {
        const auto all = bedits::wires (m);
        for (std::size_t i = 0; i < all.size(); ++i)
            if (all[i].getProperty (bids::from).toString() == from && all[i].getProperty (bids::to).toString() == to)
                return static_cast<int> (i);
        return -1;
    };
    const int a = wireIndex ("analogtrigger", "scale"), b = wireIndex ("analogtrigger", "curve"), c = wireIndex ("analogtrigger2", "target");
    EXPECT_EQ (bedits::insertableCords (m, "smooth", { a, c, b }), (std::vector<int> { a, b }));  // c has another source
    EXPECT_EQ (bedits::insertableCordsForType (m, "Smooth", { c, a }), std::vector<int> { c });
    EXPECT_FALSE (bedits::insertOnCords (m, "smooth", { a, c }));

    const auto before = m.toJsonString();
    ASSERT_TRUE (bedits::insertOnCords (m, "smooth", { a, b }));
    EXPECT_GE (wireIndex ("analogtrigger", "smooth"), 0);
    EXPECT_GE (wireIndex ("smooth", "scale"), 0);
    EXPECT_GE (wireIndex ("smooth", "curve"), 0);
    EXPECT_EQ (wireIndex ("analogtrigger", "scale"), -1);
    EXPECT_EQ (bedits::wires (m).size(), 4u);
    ASSERT_TRUE (m.getUndoManager().undo());  // one undo step
    EXPECT_EQ (m.toJsonString(), before);
}

// Right-clicking a LooperState goes to the Looper it reads: the one it names, or, when that is
// gone, the one the compiler puts in its place.
TEST (BindingEdits, AStateBlockFindsTheRigBlockItReads)
{
    RigModel rig;
    BindingModel m;
    const auto gain = edits::addBlock (rig, "Gain", {}, 0, 0);
    for (const std::string type : { "Looper", "Delay" })
    {
        const auto first = edits::addBlock (rig, type, {}, 0, 50), second = edits::addBlock (rig, type, {}, 0, 100);
        const auto id = bedits::addBlock (m, type + "State", 0, 0);
        const auto read = [&] { return bedits::rigBlockRead (m.findBlock (yup::String (id)), rig); };
        ASSERT_FALSE (second.empty()) << type;
        EXPECT_EQ (read(), "") << "nothing chosen";
        m.set (yup::String (id), "node", yup::String (second));
        EXPECT_EQ (read(), second);
        m.set (yup::String (id), "node", "gone");
        EXPECT_EQ (read(), "gone") << "nothing stands in for it";
        m.set (yup::String (id), "node_type", yup::String (type));
        EXPECT_EQ (read(), first);
        m.set (yup::String (id), "node", yup::String (gain));
        EXPECT_EQ (read(), first) << "a Gain isn't a " << type;
    }
    const auto target = bedits::addBlock (m, "Target", 0, 0);
    m.set (yup::String (target), "node", yup::String (gain));
    EXPECT_EQ (bedits::rigBlockRead (m.findBlock (yup::String (target)), rig), "") << "a Target isn't one";
}
