// SPDX-License-Identifier: GPL-2.0-or-later
// The Utility binding blocks (PLAN_APPENDIX §A12): Interval (a trigger every N seconds of wall-
// clock time) and Rumble (rumbles the controller on a trigger). Together they make a controller
// keep-alive: many controllers turn off after ~15 minutes without input.
#include "UtilityBindingBlocks.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
using P = PortType;
using K = SettingSpec::Kind;

int choice (const BindingSettings& s, const char* key, std::initializer_list<const char*> names, const char* fallback, std::string& error)
{
    const auto v = s.str (key, fallback);
    int i = 0;
    for (const auto* n : names)
    {
        if (v == n)
            return i;
        ++i;
    }
    error = std::string (key) + ": unknown value '" + v + "'";
    return 0;
}

#define TUBARIG_BINDING_INFO(...)                        \
    const BindingBlockInfo& info() const override        \
    {                                                    \
        static const BindingBlockInfo i { __VA_ARGS__ }; \
        return i;                                        \
    }

//==============================================================================
/** A trigger every `period_s` (0.1..600 s) of wall-clock time, independent of the tempo and the
    transport. Time is the engine's sample clock (TickContext::time) when it has one, else the
    ticks' dt; the trigger fires on the first tick that starts at or after each period (within a
    microsecond). `start`:
    after_period (default: the first trigger one period after it starts) or immediately (it also
    fires on the tick it starts). It starts on its first tick, on a `reset` trigger, and when
    `enable` turns on; an unwired `enable` is on, and turning it off stops and clears the count.
    Out `trigger` and `phase` (0..1 through the current period). At most one trigger per tick. */
class IntervalBlock final : public BindingBlock
{
public:
    static constexpr float minPeriod = 0.1f, maxPeriod = 600.0f;

    TUBARIG_BINDING_INFO ("Interval", { { "enable", P::gate }, { "reset", P::trigger } }, { { "trigger", P::trigger }, { "phase", P::value } },
                          { { "period_s", K::number, "", 240.0f, "", true }, { "start", K::choice, "after_period|immediately" } },
                          "a trigger every period_s seconds (up to 600), whatever the tempo or transport", "Utility")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        std::string e;
        c.num[0] = std::clamp (s.num ("period_s", 240.0f), minPeriod, maxPeriod);
        c.num[1] = static_cast<float> (choice (s, "start", { "after_period", "immediately" }, "after_period", e));
        return e;
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext& ctx) noexcept override
    {
        // How long the previous tick lasted: the engine's clock if it advanced, else its dt
        const bool timed = ctx.samples > 0;
        const double step = timed && haveTime && ctx.time >= lastTime ? ctx.time - lastTime : lastDt;
        haveTime = timed;
        lastTime = ctx.time;
        lastDt = static_cast<double> (ctx.dt);

        const bool enabled = (c.connected & 1u) == 0 || in[0]->on();
        const double period = static_cast<double> (c.num[0]);
        bool fire = false;
        if (! enabled)
        {
            running = false;
            elapsed = 0.0;
        }
        else if (! running || in[1]->on())
        {
            running = true;
            elapsed = 0.0;
            fire = c.num[1] > 0.5f;
        }
        else
        {
            elapsed += step;
            if (elapsed >= period - 1.0e-6)  // a microsecond's slack: periods are floats, the clock exact
            {
                fire = true;
                elapsed = std::max (0.0, std::fmod (elapsed - period, period));
            }
        }
        out[0].x = fire ? 1.0f : 0.0f;
        out[1].x = running ? static_cast<float> (std::clamp (elapsed / period, 0.0, 1.0)) : 0.0f;
    }

private:
    double elapsed = 0.0, lastTime = 0.0, lastDt = 0.0;
    bool running = false, haveTime = false;
};

//==============================================================================
/** On each rising edge of `trigger` (a Gate inlet, so a Trigger or a held Gate both work: a
    held button rumbles once per press), rumbles the controller: `low` and `high` motor strength
    (0..100 %; low = the heavy left motor, high = the light right one), for `duration_ms`
    (10..5000), on the active gamepad or `pad` all. The request goes to the gamepad poll thread
    (SDL_RumbleGamepad there); a new rumble replaces one still running. */
class RumbleBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("Rumble", { { "trigger", P::gate } }, {},
                          { { "low", K::number, "", 25.0f, "", true }, { "high", K::number, "", 0.0f }, { "duration_ms", K::number, "", 80.0f },
                            { "pad", K::choice, "active|all" } },
                          "on a trigger: rumbles the controller (low and high motor, duration)", "Utility")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        std::string e;
        c.num[0] = std::clamp (s.num ("low", 25.0f), 0.0f, 100.0f) * 0.01f;
        c.num[1] = std::clamp (s.num ("high", 0.0f), 0.0f, 100.0f) * 0.01f;
        c.num[2] = std::round (std::clamp (s.num ("duration_ms", 80.0f), 10.0f, 5000.0f));
        c.num[3] = static_cast<float> (choice (s, "pad", { "active", "all" }, "active", e));
        return e;
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal*, const TickContext& ctx) noexcept override
    {
        const bool on = in[0]->on();
        if (on && ! wasOn)
            ctx.sendRumble ({ c.num[0], c.num[1], static_cast<std::uint32_t> (c.num[2]), c.num[3] > 0.5f });
        wasOn = on;
    }

private:
    bool wasOn = false;
};

#undef TUBARIG_BINDING_INFO

template <class T>
BindingRegistry::Entry entry()
{
    return { T().info().type, [] { return BindingBlockPtr (std::make_shared<T>()); } };
}
} // namespace

std::vector<BindingRegistry::Entry> utilityBindingEntries()
{
    return { entry<IntervalBlock>(), entry<RumbleBlock>() };
}

} // namespace tubarig
