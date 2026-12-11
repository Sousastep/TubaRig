// SPDX-License-Identifier: GPL-2.0-or-later
// Utility binding blocks (PLAN_APPENDIX §A12): Interval and Rumble, ticked directly and through
// Engine::process (RTSan in the rtsan build).

#include "engine/bindings/BindingEdits.h"
#include "engine/bindings/BindingModel.h"
#include "engine/bindings/BindingProgram.h"
#include "engine/graph/Engine.h"
#include "engine/graph/RigEdits.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <thread>
#include <vector>

using namespace tubarig;

namespace
{
using Settings = std::map<std::string, std::string>;

/** Bindings ticked as the Engine does: time = the sample count / rate at each tick's start. */
struct Harness
{
    explicit Harness (double sampleRate = 48000.0)
        : rate (sampleRate)
    {
    }

    void add (const std::string& id, const std::string& type, Settings settings = {})
    {
        d.blocks.push_back ({ id, type, {} });
        d.blocks.back().settings.values = std::move (settings);
    }

    void wire (const std::string& from, int fromPort, const std::string& to, int toPort) { d.wires.push_back ({ from, to, fromPort, toPort }); }

    void setting (const std::string& id, const std::string& key, const std::string& value)
    {
        for (auto& b : d.blocks)
            if (b.id == id)
                b.settings.values[key] = value;
    }

    void compile()
    {
        auto r = BindingCompiler::compile (d, state, plan);
        ASSERT_EQ (r.error, "");
        program = std::move (r.program);
    }

    /** One device block of n samples starting at `samples`. */
    void tick (int n)
    {
        BindingEnvironment env;
        env.time = static_cast<double> (samples) / rate;
        env.samples = n;
        env.rumble = &rumble;
        program->tick (pad, static_cast<float> (n / rate), nullptr, env);
        samples += n;
    }

    Signal out (const std::string& id, int port) const { return program->getOutput (id, port); }

    void hold (GamepadButton b, bool down)
    {
        if (down)
            pad.buttons |= 1u << static_cast<unsigned> (b);
        else
            pad.buttons &= ~(1u << static_cast<unsigned> (b));
    }

    double rate;
    std::int64_t samples = 0;
    BindingDescription d;
    BindingCompiler::State state;
    RenderPlan plan;
    std::unique_ptr<BindingProgram> program;
    ControllerState pad;
    RumbleQueue rumble;
};

/** The tick start samples on which `id`'s trigger fired, over `total` samples in blocks of n. */
std::vector<std::int64_t> fires (Harness& h, const std::string& id, std::int64_t total, int n)
{
    std::vector<std::int64_t> at;
    while (h.samples < total)
    {
        const auto start = h.samples;
        h.tick (n);
        if (h.out (id, 0).on())
            at.push_back (start);
    }
    return at;
}

/** The first tick start at or after time t (seconds), for blocks of n from sample 0. */
std::int64_t firstTickAtOrAfter (double t, double rate, int n)
{
    const double s = t * rate;
    auto k = static_cast<std::int64_t> (std::ceil (s / n - 1e-9));
    return k * n;
}
} // namespace

//==============================================================================
TEST (UtilityBindings, RegisteredWithInfoDefaultsAndClamps)
{
    for (const char* type : { "Interval", "Rumble" })
    {
        const auto* info = bedits::infoForType (type);
        ASSERT_NE (info, nullptr) << type;
        EXPECT_STREQ (info->group, std::string (type) == "Rumble" ? "Gamepad" : "Utility") << type;
        EXPECT_STRNE (info->description, "") << type;
        BlockConfig c;
        EXPECT_EQ (BindingRegistry::create (type)->configure ({}, c), "") << type;
    }
    BindingModel b;
    b.addBlock ("interval", "Interval");
    b.addBlock ("rumble", "Rumble");
    EXPECT_EQ (bedits::summary (b.findBlock ("interval")), "240");
    EXPECT_EQ (bedits::summary (b.findBlock ("rumble")), "25");

    BlockConfig c;
    BindingSettings s;
    const auto interval = BindingRegistry::create ("Interval");
    interval->configure (s, c);
    EXPECT_FLOAT_EQ (c.num[0], 240.0f);
    EXPECT_FLOAT_EQ (c.num[1], 0.0f);
    s.values = { { "period_s", "0.01" } };
    interval->configure (s, c);
    EXPECT_FLOAT_EQ (c.num[0], 0.1f);
    s.values = { { "period_s", "1000" }, { "start", "immediately" } };
    interval->configure (s, c);
    EXPECT_FLOAT_EQ (c.num[0], 600.0f);
    EXPECT_FLOAT_EQ (c.num[1], 1.0f);
    s.values = { { "start", "later" } };
    EXPECT_NE (interval->configure (s, c), "");

    const auto rumble = BindingRegistry::create ("Rumble");
    s.values = {};
    rumble->configure (s, c);
    EXPECT_FLOAT_EQ (c.num[0], 0.25f);
    EXPECT_FLOAT_EQ (c.num[1], 0.0f);
    EXPECT_FLOAT_EQ (c.num[2], 80.0f);
    EXPECT_FLOAT_EQ (c.num[3], 0.0f);
    s.values = { { "low", "150" }, { "high", "-5" }, { "duration_ms", "1" }, { "pad", "all" } };
    rumble->configure (s, c);
    EXPECT_FLOAT_EQ (c.num[0], 1.0f);
    EXPECT_FLOAT_EQ (c.num[1], 0.0f);
    EXPECT_FLOAT_EQ (c.num[2], 10.0f);
    EXPECT_FLOAT_EQ (c.num[3], 1.0f);
    s.values = { { "duration_ms", "99999" } };
    rumble->configure (s, c);
    EXPECT_FLOAT_EQ (c.num[2], 5000.0f);
    s.values = { { "pad", "second" } };
    EXPECT_NE (rumble->configure (s, c), "");
}

//==============================================================================
// Every trigger on the first tick starting at or after k x period, at any rate and block size
TEST (UtilityBindings, IntervalFiresOnThePeriodAtAnyRateAndBlockSize)
{
    for (const double rate : { 44100.0, 48000.0, 96000.0 })
        for (const int n : { 1, 7, 64, 333, 2048 })
            for (const double period : { 0.1, 1.5, 2.3 })
            {
                Harness h (rate);
                h.add ("i", "Interval", { { "period_s", std::to_string (period) } });
                h.compile();
                const auto total = static_cast<std::int64_t> (7.0 * rate);
                const auto at = fires (h, "i", total, n);
                std::size_t expected = 0;
                while (firstTickAtOrAfter (static_cast<double> (expected + 1) * period, rate, n) < total)
                    ++expected;
                ASSERT_EQ (at.size(), expected) << rate << " " << n << " " << period;
                for (std::size_t k = 0; k < at.size(); ++k)
                    EXPECT_EQ (at[k], firstTickAtOrAfter (static_cast<double> (k + 1) * period, rate, n))
                        << rate << " Hz, block " << n << ", period " << period << ", trigger " << k;
            }

    // The longest period, 600 s, three times
    for (const int n : { 64, 2048 })
    {
        Harness h;
        h.add ("i", "Interval", { { "period_s", "600" } });
        h.compile();
        const auto at = fires (h, "i", static_cast<std::int64_t> (1801.0 * 48000.0), n);
        ASSERT_EQ (at.size(), 3u) << n;
        for (std::size_t k = 0; k < at.size(); ++k)
            EXPECT_EQ (at[k], firstTickAtOrAfter (600.0 * static_cast<double> (k + 1), 48000.0, n));
        // Out of range clamps to 600 s
        Harness g;
        g.add ("i", "Interval", { { "period_s", "5000" } });
        g.compile();
        const auto clamped = fires (g, "i", static_cast<std::int64_t> (601.0 * 48000.0), n);
        ASSERT_EQ (clamped.size(), 1u);
        EXPECT_EQ (clamped[0], firstTickAtOrAfter (600.0, 48000.0, n));
    }
}

//==============================================================================
TEST (UtilityBindings, IntervalPhaseStartEnableResetAndClockJumps)
{
    // Phase ramps 0..1 through the period
    {
        Harness h;
        h.add ("i", "Interval", { { "period_s", "1" } });
        h.compile();
        h.tick (480);
        EXPECT_FLOAT_EQ (h.out ("i", 1).x, 0.0f);  // started on this tick
        for (int k = 0; k < 49; ++k)
            h.tick (480);
        EXPECT_NEAR (h.out ("i", 1).x, 0.49f, 1e-5f);  // this tick starts at 0.49 s
    }

    // start immediately: also fires on the first tick
    {
        Harness h;
        h.add ("i", "Interval", { { "period_s", "0.5" }, { "start", "immediately" } });
        h.compile();
        const auto at = fires (h, "i", 48000, 64);
        ASSERT_EQ (at.size(), 2u);
        EXPECT_EQ (at[0], 0);
        EXPECT_EQ (at[1], 24000);
    }

    // enable wired to a held button: off = no triggers and phase 0; on = starts counting then
    {
        Harness h;
        h.add ("a", "Button");
        h.add ("i", "Interval", { { "period_s", "0.5" } });
        h.wire ("a", 0, "i", 0);
        h.compile();
        EXPECT_TRUE (fires (h, "i", 48000, 64).empty());
        EXPECT_FLOAT_EQ (h.out ("i", 1).x, 0.0f);
        h.hold (GamepadButton::south, true);
        const auto at = fires (h, "i", 96000, 64);
        ASSERT_EQ (at.size(), 1u);
        EXPECT_EQ (at[0], 48000 + 24000);
        // Off clears the count; on again starts from zero
        h.hold (GamepadButton::south, false);
        h.tick (64);
        h.hold (GamepadButton::south, true);
        const auto restartAt = h.samples;
        const auto again = fires (h, "i", restartAt + 24000 + 64, 64);
        ASSERT_EQ (again.size(), 1u);
        EXPECT_EQ (again[0], restartAt + 24000);
    }

    // reset restarts the count (immediately: and fires)
    {
        Harness h;
        h.add ("b", "Button", { { "button", "b" } });
        h.add ("i", "Interval", { { "period_s", "0.5" } });
        h.wire ("b", 1, "i", 1);
        h.compile();
        fires (h, "i", 12000, 64);  // about a quarter of the way
        const auto resetAt = h.samples;
        h.hold (GamepadButton::east, true);
        h.tick (64);
        EXPECT_FALSE (h.out ("i", 0).on());
        h.hold (GamepadButton::east, false);
        const auto at = fires (h, "i", resetAt + 48000, 64);
        ASSERT_EQ (at.size(), 1u);
        EXPECT_EQ (at[0], resetAt + 24000);
        h.setting ("i", "start", "immediately");
        h.compile();
        h.hold (GamepadButton::east, true);
        h.tick (64);
        EXPECT_TRUE (h.out ("i", 0).on());
    }

    // The engine's clock restarting (a device restart: time goes back) keeps the count
    {
        Harness h;
        h.add ("i", "Interval", { { "period_s", "1" } });
        h.compile();
        fires (h, "i", 24000, 64);  // 0.5 s
        h.samples = 0;              // prepare() restarts the clock
        const auto at = fires (h, "i", 48000, 64);
        ASSERT_EQ (at.size(), 1u);
        EXPECT_EQ (at[0], 24000);  // 0.5 s more, as dt says
    }

    // Without an engine clock (samples 0), dt counts the time
    {
        Harness h;
        h.add ("i", "Interval", { { "period_s", "0.1" } });
        h.compile();
        int fired = 0, firstAt = -1;
        for (int k = 0; k < 1000; ++k)
        {
            h.program->tick (h.pad, 0.001f, nullptr, {});
            if (h.out ("i", 0).on())
            {
                ++fired;
                if (firstAt < 0)
                    firstAt = k;
            }
        }
        EXPECT_NEAR (firstAt, 100, 1);
        EXPECT_NEAR (fired, 9, 1);
    }
}

//==============================================================================
TEST (UtilityBindings, IntervalCountSurvivesRecompile)
{
    Harness h;
    h.add ("i", "Interval", { { "period_s", "1" } });
    h.compile();
    fires (h, "i", 30000, 64);
    h.add ("other", "Button");  // an unrelated edit
    h.compile();
    const auto at = fires (h, "i", 96000 + 64, 64);
    ASSERT_EQ (at.size(), 2u);
    EXPECT_EQ (at[0], 48000);
    EXPECT_EQ (at[1], 96000);
    // A shorter period takes effect on the count so far
    h.setting ("i", "period_s", "0.25");
    h.compile();
    const auto after = fires (h, "i", 96000 + 64 + 12000 + 64, 64);
    ASSERT_EQ (after.size(), 1u);
    EXPECT_EQ (after[0], 96000 + 12032);  // the first tick at or after 108000
}

//==============================================================================
TEST (UtilityBindings, RumbleSendsOnePerRisingEdgeWithItsSettings)
{
    Harness h;
    h.add ("a", "Button");
    h.add ("r", "Rumble", { { "low", "40" }, { "high", "10" }, { "duration_ms", "120" }, { "pad", "all" } });
    h.wire ("a", 0, "r", 0);  // the held Gate: one rumble per press, however long
    h.compile();
    h.tick (64);
    RumbleRequest r;
    EXPECT_FALSE (h.rumble.pop (r));
    h.hold (GamepadButton::south, true);
    for (int k = 0; k < 50; ++k)
        h.tick (64);
    ASSERT_TRUE (h.rumble.pop (r));
    EXPECT_FLOAT_EQ (r.low, 0.4f);
    EXPECT_FLOAT_EQ (r.high, 0.1f);
    EXPECT_EQ (r.durationMs, 120u);
    EXPECT_TRUE (r.allPads);
    EXPECT_FALSE (h.rumble.pop (r));
    h.hold (GamepadButton::south, false);
    h.tick (64);
    h.hold (GamepadButton::south, true);
    h.tick (64);
    ASSERT_TRUE (h.rumble.pop (r));
    EXPECT_FALSE (h.rumble.pop (r));

    // A full queue drops requests (never blocks); no queue at all is fine too
    for (int k = 0; k < 200; ++k)
    {
        h.hold (GamepadButton::south, (k & 1) == 0);
        h.tick (64);
    }
    int queued = 0;
    while (h.rumble.pop (r))
        ++queued;
    EXPECT_EQ (queued, static_cast<int> (RumbleQueue::capacity()));
    h.hold (GamepadButton::south, true);
    h.program->tick (h.pad, 0.001f, nullptr, {});
}

//==============================================================================
// Interval -> Rumble through Engine::process (under RTSan in the rtsan build)
TEST (UtilityBindings, KeepAliveThroughTheEngine)
{
    constexpr double rate = 48000.0;
    constexpr int block = 64;
    RigModel model;
    edits::addBlock (model, "Input", {}, 0, 0);
    edits::addBlock (model, "Output", {}, 0, 50);
    edits::connect (model, "input", 0, "output", 0);
    Engine engine;
    engine.prepare (rate, block);
    RumbleQueue queue;
    engine.setRumbleQueue (&queue);

    BindingModel b;
    b.addBlock ("interval", "Interval");
    b.set ("interval", "period_s", 0.1);
    b.set ("interval", "start", "immediately");
    b.addBlock ("rumble", "Rumble");
    b.set ("rumble", "low", 20);
    b.set ("rumble", "duration_ms", 50);
    b.connect ("interval", 0, "rumble", 0);
    engine.setBindings (BindingDescription::fromModel (b));
    std::this_thread::sleep_for (std::chrono::milliseconds (50));
    ASSERT_EQ (engine.setRigNow (RigDescription::fromModel (model)), "");
    ASSERT_EQ (engine.getBindingError(), "");

    float in[block] {}, l[block], r[block];
    const float* ins[] = { in };
    float* outs[] = { l, r };
    for (int k = 0; k < 750; ++k)  // 1 s
        engine.process (ins, 1, outs, 2, block, nullptr);

    int count = 0;
    for (RumbleRequest req; queue.pop (req);)
    {
        ++count;
        EXPECT_FLOAT_EQ (req.low, 0.2f);
        EXPECT_FLOAT_EQ (req.high, 0.0f);
        EXPECT_EQ (req.durationMs, 50u);
        EXPECT_FALSE (req.allPads);
    }
    EXPECT_EQ (count, 10);  // at 0, 0.1, ... 0.9 s

    // Unset: requests are dropped
    engine.setRumbleQueue (nullptr);
    for (int k = 0; k < 750; ++k)
        engine.process (ins, 1, outs, 2, block, nullptr);
    RumbleRequest req;
    EXPECT_FALSE (queue.pop (req));
}
