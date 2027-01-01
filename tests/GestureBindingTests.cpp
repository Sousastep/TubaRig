// SPDX-License-Identifier: GPL-2.0-or-later
// The Latch, ChangeWhen, AllNew, MultiTap and Polar binding blocks.

#include "engine/bindings/BindingEdits.h"
#include "engine/bindings/BindingProgram.h"
#include "engine/core/Looper.h"
#include "engine/graph/Engine.h"

#include <gtest/gtest.h>

#include <array>
#include <cmath>

using namespace tubarig;

namespace
{
using Settings = std::map<std::string, std::string>;
using B = GamepadButton;

/** Bindings ticked in blocks of `block` samples at 48 kHz, as the Engine does. */
struct Harness
{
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
        env.samples = block;
        program->tick (pad, static_cast<float> (block) / 48000.0f, nullptr, env);
    }
    float out (const std::string& id, int port = 0) const { return program->getOutput (id, port).x; }
    bool on (const std::string& id, int port = 0) const { return program->getOutput (id, port).on(); }
    void hold (B b, bool down)
    {
        const auto bit = 1u << static_cast<unsigned> (b);
        pad.buttons = down ? pad.buttons | bit : pad.buttons & ~bit;
    }

    int block = 64;
    BindingDescription d;
    BindingCompiler::State state;
    RenderPlan plan;
    std::unique_ptr<BindingProgram> program;
    ControllerState pad;
};

/** A MultiTap on button a; counts what it fires. */
struct Taps : Harness
{
    explicit Taps (Settings settings, int blockSize = 64)
    {
        block = blockSize;
        add ("a", "Button");
        add ("mt", "MultiTap", std::move (settings));
        wire ("a", 0, "mt", 0);
        compile();
        run (10);
    }
    void run (double ms)
    {
        const int n = static_cast<int> (std::ceil (ms * 48.0 / block));
        for (int i = 0; i < n; ++i)
        {
            tick();
            for (int p = 0; p < 5; ++p)
                fired[static_cast<std::size_t> (p)] += on ("mt", p) ? 1 : 0;
        }
    }
    void tap (double downMs = 50, double upMs = 50)
    {
        hold (B::south, true);
        run (downMs);
        hold (B::south, false);
        run (upMs);
    }
    float count() const { return out ("mt", 5); }
    float live() const { return out ("mt", 6); }

    using Fired = std::array<int, 5>;  // tap1..tap4, hold
    Fired fired {};
};
} // namespace

TEST (GestureBinding, Registered)
{
    for (const auto& [type, group] : { std::pair { "Latch", "Logic" }, { "ChangeWhen", "Logic" }, { "AllNew", "Logic" }, { "MultiTap", "Logic" }, { "Polar", "Gamepad" } })
    {
        const auto* info = bedits::infoForType (type);
        ASSERT_NE (info, nullptr) << type;
        EXPECT_STREQ (info->group, group);
    }
}

TEST (LatchBinding, RemembersTheLastOfSetAndReset)
{
    Harness h;
    h.add ("a", "Button", { { "button", "a" } });
    h.add ("b", "Button", { { "button", "b" } });
    h.add ("latch", "Latch");
    h.wire ("a", 0, "latch", 0);
    h.wire ("b", 0, "latch", 1);
    h.compile();
    const auto press = [&h] (bool a, bool b) { h.hold (B::south, a); h.hold (B::east, b); h.tick(); h.tick(); return h.on ("latch"); };

    EXPECT_FALSE (press (false, false));
    EXPECT_TRUE (press (true, false));
    EXPECT_TRUE (press (false, false));
    EXPECT_TRUE (press (true, false));  // set again: still on
    EXPECT_FALSE (press (true, true));  // reset while set is held
    EXPECT_FALSE (press (true, false));
    EXPECT_FALSE (press (false, true));
    EXPECT_TRUE (press (true, true));  // set while reset is held
    EXPECT_TRUE (press (false, false));
    EXPECT_FALSE (press (true, true));  // together: reset wins

    // It keeps its state over a recompile
    EXPECT_FALSE (press (false, false));
    EXPECT_TRUE (press (true, false));
    h.hold (B::south, false);
    h.compile();
    h.tick();
    EXPECT_TRUE (h.on ("latch"));
}

TEST (LatchBinding, StartsAtInitialAndTakesTriggers)
{
    Harness h;
    h.add ("a", "Button");
    h.add ("latch", "Latch", { { "initial", "1" } });
    h.wire ("a", 1, "latch", 1);  // the press trigger
    h.compile();
    h.tick();
    EXPECT_TRUE (h.on ("latch"));
    h.hold (B::south, true);
    h.tick();
    EXPECT_FALSE (h.on ("latch"));
}

TEST (ChangeWhenBinding, ChangesOnlyWhileWhenIsOn)
{
    Harness h;
    h.add ("a", "Button", { { "button", "a" } });
    h.add ("b", "Button", { { "button", "b" } });
    h.add ("lb", "Button", { { "button", "lb" } });
    h.add ("both", "ChangeWhen");  // on, off, when
    h.add ("follow", "ChangeWhen");  // on, when
    h.add ("free", "ChangeWhen");  // on, off
    h.wire ("a", 0, "both", 0);
    h.wire ("b", 0, "both", 1);
    h.wire ("lb", 0, "both", 2);
    h.wire ("a", 0, "follow", 0);
    h.wire ("lb", 0, "follow", 2);
    h.wire ("a", 0, "free", 0);
    h.wire ("b", 0, "free", 1);
    h.compile();
    const auto step = [&h] (bool a, bool b, bool when)
    {
        h.hold (B::south, a), h.hold (B::east, b), h.hold (B::leftShoulder, when);
        h.tick();
        return std::array { h.on ("both"), h.on ("follow"), h.on ("free") };
    };
    using R = std::array<bool, 3>;
    EXPECT_EQ (step (false, false, true), (R { false, false, false }));
    EXPECT_EQ (step (true, false, false), (R { false, false, true }));   // not allowed yet
    EXPECT_EQ (step (true, false, true), (R { true, true, true }));      // on is still on: now
    EXPECT_EQ (step (false, false, false), (R { true, true, true }));    // holds
    EXPECT_EQ (step (false, false, true), (R { true, false, true }));    // without off: off as on ends
    EXPECT_EQ (step (false, true, false), (R { true, false, false }));
    EXPECT_EQ (step (false, false, true), (R { true, false, false }));   // an off that ended meanwhile is forgotten
    EXPECT_EQ (step (true, true, true), (R { false, true, false }));     // together: off
    EXPECT_EQ (step (true, false, true), (R { true, true, true }));

    // It keeps its state over a recompile
    step (true, false, false);
    h.compile();
    EXPECT_EQ (step (false, false, false), (R { true, true, true }));
}

/** What it replaces: and (gate, rest) -> set, and (not gate, rest) -> reset of a Latch. */
TEST (ChangeWhenBinding, IsTheTwoAndsAndALatchOfBefore)
{
    Harness h;
    h.add ("a", "Button", { { "button", "a" } });
    h.add ("rest", "Button", { { "button", "lb" } });
    h.add ("not", "Compare", { { "op", "==" }, { "value", "0" } });
    h.add ("and1", "Logic");
    h.add ("and2", "Logic");
    h.add ("latch", "Latch");
    h.add ("new", "ChangeWhen");
    h.wire ("a", 0, "not", 0);
    h.wire ("a", 0, "and1", 0);
    h.wire ("rest", 0, "and1", 1);
    h.wire ("not", 0, "and2", 0);
    h.wire ("rest", 0, "and2", 1);
    h.wire ("and1", 0, "latch", 0);
    h.wire ("and2", 0, "latch", 1);
    h.wire ("a", 0, "new", 0);
    h.wire ("rest", 0, "new", 2);
    h.compile();
    unsigned random = 1;
    int changes = 0;
    bool was = false;
    for (int i = 0; i < 5000; ++i)
    {
        random = random * 1664525u + 1013904223u;
        h.hold (B::south, (random >> 20 & 3u) != 0 ? h.pad.button (B::south) : ! h.pad.button (B::south));
        h.hold (B::leftShoulder, (random >> 24 & 3u) == 0);
        h.tick();
        ASSERT_EQ (h.on ("latch"), h.on ("new")) << i;
        changes += h.on ("new") != was ? 1 : 0;
        was = h.on ("new");
    }
    EXPECT_GT (changes, 100);
}

TEST (AllNewBinding, FiresOnceAllHaveComeOnAgain)
{
    Harness h;
    h.add ("a", "Button", { { "button", "a" } });
    h.add ("b", "Button", { { "button", "b" } });
    h.add ("lb", "Button", { { "button", "lb" } });
    h.add ("all", "AllNew");
    h.add ("free", "AllNew");   // no when
    h.add ("empty", "AllNew");  // nothing wired
    h.wire ("a", 0, "all", 0);
    h.wire ("b", 0, "all", 1);
    h.wire ("lb", 0, "all", 4);
    h.wire ("a", 0, "free", 0);
    h.wire ("b", 0, "free", 3);
    h.hold (B::south, true);
    h.compile();
    const auto step = [&h] (bool a, bool b, bool when)
    {
        h.hold (B::south, a), h.hold (B::east, b), h.hold (B::leftShoulder, when);
        h.tick();
        EXPECT_FALSE (h.on ("empty"));
        return std::array { h.on ("all"), h.on ("free") };
    };
    using R = std::array<bool, 2>;
    EXPECT_EQ (step (true, false, true), (R { false, false }));
    EXPECT_EQ (step (true, true, true), (R { false, false }));   // a was on from the start: old
    EXPECT_EQ (step (false, true, true), (R { false, false }));
    EXPECT_EQ (step (true, true, true), (R { true, true }));
    EXPECT_EQ (step (true, true, true), (R { false, false }));   // once
    EXPECT_EQ (step (true, false, true), (R { false, false }));
    EXPECT_EQ (step (true, true, true), (R { false, false }));   // only b came again
    EXPECT_EQ (step (false, true, false), (R { false, false }));
    EXPECT_EQ (step (true, true, false), (R { false, true }));
    h.compile();                                                 // what it waits for survives a recompile
    EXPECT_EQ (step (true, true, true), (R { true, false }));    // when came last
    EXPECT_EQ (step (false, false, true), (R { false, false }));
    EXPECT_EQ (step (true, false, true), (R { false, false }));
    EXPECT_EQ (step (false, false, true), (R { false, false }));
    EXPECT_EQ (step (false, true, true), (R { false, false }));  // a came but is off again
    EXPECT_EQ (step (true, true, true), (R { true, true }));
}

/** A new song once two loopers have ended, one of them by playing out: three blocks on the Visuals
    canvas, against the rule in plain code, over random playing. */
TEST (AllNewBinding, NewSongOnceBothLoopersHaveEnded)
{
    struct FakeLooper final : LooperSource
    {
        LooperStatus status;
        LooperStatus getLooperStatus() const noexcept override { return status; }
    };
    std::array<FakeLooper, 2> loopers;
    Harness h;
    h.add ("drum", "LooperState");
    h.add ("bass", "LooperState");
    h.add ("one played out", "Logic", { { "op", "or" } });
    h.add ("song", "AllNew");
    h.wire ("drum", 5, "song", 0);
    h.wire ("bass", 5, "song", 1);
    h.wire ("drum", 6, "one played out", 0);
    h.wire ("bass", 6, "one played out", 1);
    h.wire ("one played out", 0, "song", 4);
    h.compile();
    for (std::size_t i = 0; i < h.program->steps.size(); ++i)
        for (std::size_t n = 0; n < 2; ++n)
            if (h.program->ids[i] == (n == 0 ? "drum" : "bass"))
                h.program->steps[i].config.looper = &loopers[n];

    std::array<bool, 2> ended {}, playedOut {};  // since the last song; how the last one ended
    unsigned random = 1;
    int songs = 0, cleared = 0;
    for (int i = 0; i < 20000; ++i)
    {
        for (std::size_t n = 0; n < 2; ++n)
        {
            random = random * 1664525u + 1013904223u;
            if ((random >> 20 & 3u) != 0)
                continue;
            auto& s = loopers[n].status;
            const bool clear = s.state != LooperState::stopped && (random >> 24 & 3u) == 0;
            if (clear || s.state == LooperState::stopping)
            {
                s.finishes += clear ? 0u : 1u;
                s.state = LooperState::stopped;
                ended[n] = true, playedOut[n] = ! clear;
                cleared += clear ? 1 : 0;
            }
            else
            {
                s.state = s.state == LooperState::stopped ? LooperState::recording : s.state == LooperState::recording ? LooperState::playing : LooperState::stopping;
                ended[n] = false;
            }
        }
        h.tick();
        const bool song = ended[0] && ended[1] && (playedOut[0] || playedOut[1]);
        ASSERT_EQ (h.on ("song"), song) << i;
        if (song)
            ended = {}, ++songs;
    }
    EXPECT_GT (songs, 100);
    EXPECT_GT (cleared, 100);
}

/** Allowed once LB is pressed, denied once LB is released and the stick is in its deadzone. */
TEST (LatchBinding, ResetWaitsForResetWhen)
{
    Harness h;
    h.add ("lb", "Button", { { "button", "lb" } });
    h.add ("stick", "Stick", { { "side", "left" } });
    h.add ("dz", "Deadzone");
    h.add ("latch", "Latch");
    h.wire ("stick", 0, "dz", 0);
    h.wire ("lb", 0, "latch", 0);
    h.wire ("lb", 2, "latch", 1);  // the release trigger
    h.wire ("dz", 1, "latch", 2);
    h.compile();
    const auto step = [&h] (bool lb, float x)
    {
        h.hold (B::leftShoulder, lb);
        h.pad.axes[static_cast<std::size_t> (GamepadAxis::leftX)] = x;
        h.tick();
        h.tick();
        return h.on ("latch");
    };
    EXPECT_FALSE (step (false, 0.0f));
    EXPECT_TRUE (step (true, 0.0f));
    EXPECT_TRUE (step (true, 0.8f));
    EXPECT_TRUE (step (false, 0.8f));   // released, stick still out: waits
    EXPECT_FALSE (step (false, 0.0f));  // back at rest
    EXPECT_FALSE (step (false, 0.8f));

    // Pressed again during the wait: the reset is forgotten
    EXPECT_TRUE (step (true, 0.8f));
    EXPECT_TRUE (step (false, 0.8f));
    EXPECT_TRUE (step (true, 0.8f));
    EXPECT_TRUE (step (true, 0.0f));
    EXPECT_FALSE (step (false, 0.0f));
}

TEST (MultiTapBinding, CountsOneToFourTaps)
{
    for (int block : { 64, 441, 1024 })
        for (int n = 1; n <= 4; ++n)
        {
            SCOPED_TRACE (std::to_string (n) + " taps, blocks of " + std::to_string (block));
            Taps t ({ { "max_taps", "5" } }, block);
            for (int i = 0; i < n; ++i)
                t.tap();
            EXPECT_EQ (t.fired, Taps::Fired {});
            EXPECT_EQ (t.live(), static_cast<float> (n));
            EXPECT_EQ (t.count(), 0.0f);
            t.run (400);
            Taps::Fired expected {};
            expected[static_cast<std::size_t> (n - 1)] = 1;
            EXPECT_EQ (t.fired, expected);
            EXPECT_EQ (t.live(), 0.0f);
            EXPECT_EQ (t.count(), static_cast<float> (n));
        }
}

TEST (MultiTapBinding, DecidedFiresWithEachCountUpToSixteen)
{
    Harness h;
    h.add ("a", "Button");
    h.add ("mt", "MultiTap", { { "max_taps", "16" }, { "min_taps", "3" }, { "default_value", "4" } });
    h.wire ("a", 0, "mt", 0);
    h.compile();
    int decided = 0;
    const auto ticks = [&] (int n) { for (int i = 0; i < n; ++i) { h.tick(); decided += h.on ("mt", 7) ? 1 : 0; } };
    const auto taps = [&] (int n) { for (int i = 0; i < n; ++i) { h.hold (B::south, true); ticks (10); h.hold (B::south, false); ticks (10); } ticks (600); };
    ticks (10);
    EXPECT_EQ (decided, 0);
    taps (7);
    EXPECT_EQ (h.out ("mt", 5), 7.0f);
    EXPECT_EQ (decided, 1);
    taps (2);  // too few
    EXPECT_EQ (h.out ("mt", 5), 7.0f);
    EXPECT_EQ (decided, 1);
    taps (16);
    EXPECT_EQ (h.out ("mt", 5), 16.0f);
    EXPECT_EQ (decided, 2);
    h.hold (B::south, true);
    ticks (600);
    EXPECT_EQ (h.out ("mt", 5), 4.0f);
    EXPECT_EQ (decided, 3);
}

TEST (MultiTapBinding, MaxAnswersAtOnceAndMinIgnoresFewer)
{
    Taps t ({ { "max_taps", "2" }, { "min_taps", "2" }, { "offset", "-1" } });
    t.tap();
    t.run (400);
    EXPECT_EQ (t.fired, Taps::Fired {});
    EXPECT_EQ (t.count(), 0.0f);

    t.tap();
    t.hold (B::south, true);
    t.run (1);  // one tick: answers on the press
    EXPECT_EQ (t.fired, (Taps::Fired { 0, 1, 0, 0, 0 }));
    EXPECT_EQ (t.count(), 1.0f);
    t.run (1000);  // held on: nothing more
    t.hold (B::south, false);
    t.run (400);
    EXPECT_EQ (t.fired, (Taps::Fired { 0, 1, 0, 0, 0 }));
}

TEST (MultiTapBinding, TapsFurtherApartThanTheWindowAreSeparate)
{
    Taps t ({ { "window_ms", "200" } });
    t.tap (50, 250);
    t.tap (50, 250);
    EXPECT_EQ (t.fired, (Taps::Fired { 2, 0, 0, 0, 0 }));
}

TEST (MultiTapBinding, AHoldIsntATap)
{
    Taps t ({ { "default_value", "7" } });
    EXPECT_EQ (t.count(), 7.0f);
    t.tap();
    t.run (400);
    EXPECT_EQ (t.count(), 1.0f);

    t.tap (600, 400);
    EXPECT_EQ (t.fired, (Taps::Fired { 1, 0, 0, 0, 1 }));
    EXPECT_EQ (t.count(), 7.0f);

    // Longer than the window but not a hold: one tap, on its release
    t.hold (B::south, true);
    t.run (400);
    EXPECT_EQ (t.fired[0], 1);
    t.hold (B::south, false);
    t.run (2);
    EXPECT_EQ (t.fired, (Taps::Fired { 2, 0, 0, 0, 1 }));

    // hold_ms 0: no holds, the tap is decided when the window closes
    Taps off ({ { "hold_ms", "0" } });
    off.tap (1000, 100);
    EXPECT_EQ (off.fired, (Taps::Fired { 1, 0, 0, 0, 0 }));

    // One tap at most, without holds: at once
    Taps one ({ { "hold_ms", "0" }, { "max_taps", "1" } });
    one.hold (B::south, true);
    one.run (1);
    EXPECT_EQ (one.fired[0], 1);
}

TEST (PolarBinding, MagnitudeAndAngleClockwiseFromUp)
{
    Harness h;
    h.add ("stick", "Stick", { { "side", "left" } });
    h.add ("axes", "SplitAxes");
    h.add ("polar", "Polar");
    h.wire ("stick", 0, "axes", 0);
    h.wire ("stick", 0, "polar", 0);
    h.compile();
    // `up` as TubaRig's Stick gives it, whatever the pad's own sign
    h.pad.axes[static_cast<std::size_t> (GamepadAxis::leftY)] = 1.0f;
    h.tick();
    const float up = h.out ("axes", 1);
    ASSERT_EQ (std::abs (up), 1.0f);
    const auto push = [&] (float x, float y)
    {
        h.pad.axes[static_cast<std::size_t> (GamepadAxis::leftX)] = x;
        h.pad.axes[static_cast<std::size_t> (GamepadAxis::leftY)] = y * up;
        h.tick();
    };

    struct Case { float x, y, magnitude, angle; };
    for (const auto& c : { Case { 0, 1, 1, 0 }, { 0.5f, 0.5f, 0.7071f, 0.125f }, { 1, 0, 1, 0.25f }, { 0, -0.5f, 0.5f, 0.5f },
                           { -1, 0, 1, 0.75f }, { -0.3f, 0.3f, 0.4243f, 0.875f }, { 1, 1, 1, 0.125f } })
    {
        SCOPED_TRACE (std::to_string (c.x) + ", " + std::to_string (c.y));
        push (c.x, c.y);
        EXPECT_NEAR (h.out ("polar", 0), c.magnitude, 1e-3f);
        EXPECT_NEAR (h.out ("polar", 1), c.angle, 1e-3f);
    }

    // Let go: the magnitude falls, the angle stays; below hold_below it doesn't move either
    push (-1, 0);
    push (0, 0);
    EXPECT_EQ (h.out ("polar", 0), 0.0f);
    EXPECT_NEAR (h.out ("polar", 1), 0.75f, 1e-3f);
    push (0.03f, 0);
    EXPECT_NEAR (h.out ("polar", 0), 0.03f, 1e-3f);
    EXPECT_NEAR (h.out ("polar", 1), 0.75f, 1e-3f);

    // Always below 1, even a hair left of up
    push (-1e-9f, 1);
    EXPECT_LT (h.out ("polar", 1), 1.0f);
}
