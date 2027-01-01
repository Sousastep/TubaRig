// SPDX-License-Identifier: GPL-2.0-or-later
// The mini-rig binding blocks (PLAN.md §4.2; semantics PLAN_APPENDIX §A3, §A4).
#include "engine/bindings/BindingBlock.h"
#include "engine/bindings/blocks/MidiBindingBlocks.h"
#include "engine/bindings/blocks/OscBindingBlocks.h"
#include "engine/bindings/blocks/TempoBindingBlocks.h"
#include "engine/bindings/blocks/UtilityBindingBlocks.h"
#include "engine/visuals/VisualBlocks.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>

namespace tubarig
{

namespace
{
using P = PortType;

/** Maps a setting to one of several names; "" if it isn't one of them. */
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

#define TUBARIG_BINDING_INFO(...)                                                \
    const BindingBlockInfo& info() const override                                \
    {                                                                            \
        static const BindingBlockInfo i { __VA_ARGS__ };                        \
        return i;                                                                \
    }

//==============================================================================
// A. Sources

int buttonIndex (const std::string& name)
{
    static const std::pair<const char*, GamepadButton> names[] = {
        { "a", GamepadButton::south }, { "b", GamepadButton::east }, { "x", GamepadButton::west }, { "y", GamepadButton::north },
        { "south", GamepadButton::south }, { "east", GamepadButton::east }, { "west", GamepadButton::west }, { "north", GamepadButton::north },
        { "back", GamepadButton::back }, { "view", GamepadButton::back }, { "guide", GamepadButton::guide },
        { "start", GamepadButton::start }, { "menu", GamepadButton::start },
        { "ls", GamepadButton::leftStick }, { "rs", GamepadButton::rightStick },
        { "lb", GamepadButton::leftShoulder }, { "rb", GamepadButton::rightShoulder },
        { "up", GamepadButton::dpadUp }, { "down", GamepadButton::dpadDown }, { "left", GamepadButton::dpadLeft }, { "right", GamepadButton::dpadRight },
        { "share", GamepadButton::misc1 },
        { "p1", GamepadButton::rightPaddle1 }, { "p2", GamepadButton::leftPaddle1 }, { "p3", GamepadButton::rightPaddle2 }, { "p4", GamepadButton::leftPaddle2 },
    };
    for (const auto& [n, b] : names)
        if (name == n)
            return static_cast<int> (b);
    return -1;
}

/** Out: held Gate, press Trigger, release Trigger. Setting button (a, b, x, y, lb, rb, ls, rs,
    start, back, guide, share, up/down/left/right, p1..p4). */
class ButtonBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("Button", {}, { { "held", P::gate }, { "press", P::trigger }, { "release", P::trigger } },
                          { { "button", SettingSpec::Kind::choice, "a|b|x|y|lb|rb|ls|rs|start|back|guide|share|up|down|left|right|p1|p2|p3|p4", 0, "", true } },
                          "a gamepad button: \"held\", \"press\", \"release\"", "Gamepad")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        const int b = buttonIndex (s.str ("button", "a"));
        if (b < 0)
            return "button: unknown '" + s.str ("button", "a") + "'";
        c.num[0] = static_cast<float> (b);
        return {};
    }

    void tick (const BlockConfig& c, const Signal* const*, Signal* out, const TickContext& ctx) noexcept override
    {
        const bool held = ctx.pad.button (static_cast<GamepadButton> (static_cast<int> (c.num[0])));
        out[0].x = held ? 1.0f : 0.0f;
        out[1].x = held && ! wasHeld ? 1.0f : 0.0f;
        out[2].x = ! held && wasHeld ? 1.0f : 0.0f;
        wasHeld = held;
    }

private:
    bool wasHeld = false;
};

/** Analog trigger, 0..1. Setting side (left, right). */
class AnalogTriggerBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("AnalogTrigger", {}, { { "value", P::value } }, { { "side", SettingSpec::Kind::choice, "left|right", 0, "", true } }, "LT or RT, 0..1", "Gamepad")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        std::string e;
        c.num[0] = static_cast<float> (choice (s, "side", { "left", "right" }, "left", e) == 0 ? GamepadAxis::leftTrigger : GamepadAxis::rightTrigger);
        return e;
    }

    void tick (const BlockConfig& c, const Signal* const*, Signal* out, const TickContext& ctx) noexcept override
    {
        out[0].x = ctx.pad.axis (static_cast<GamepadAxis> (static_cast<int> (c.num[0])));
    }
};

/** Raw stick, -1..1, up and right positive. Setting side (left, right). */
class StickBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("Stick", {}, { { "xy", P::vec2 } }, { { "side", SettingSpec::Kind::choice, "left|right", 0, "", true } }, "a raw stick, -1..1, up and right positive", "Gamepad")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        std::string e;
        c.num[0] = static_cast<float> (choice (s, "side", { "left", "right" }, "left", e));
        return e;
    }

    void tick (const BlockConfig& c, const Signal* const*, Signal* out, const TickContext& ctx) noexcept override
    {
        const bool right = c.num[0] > 0.5f;
        out[0] = { ctx.pad.axis (right ? GamepadAxis::rightX : GamepadAxis::leftX), ctx.pad.axis (right ? GamepadAxis::rightY : GamepadAxis::leftY) };
    }
};

/** 8-way D-pad with the jb.diagonally anti-ghosting state machine. Out: `direction` Index
    (0 released, 1 up, clockwise to 8 up-left), a debounced Gate per cardinal, `pressed` (any
    raw D-pad button held), `press` (Trigger when `direction` changes to a non-zero value) and
    `release` (Trigger when the last D-pad button lets go).
    `diagonal_mode` latch (default): a diagonal commits at once and locks the cardinals out
    until the whole D-pad is released (rolling off one switch of a diagonal never fires the
    other's cardinal). delay: the lock-out ends `release_delay_ms` (60) after leaving the
    diagonal, then a still-held cardinal commits at once. off: the raw pad (the pre-2026-12-10
    behaviour). `cardinal_delay_ms` (0..100, default 0): how long a cardinal must be held alone
    before it commits, giving a diagonal's second switch time to arrive (an Elite 2 reports every
    8 ms over USB, ~23 ms over Bluetooth, so useful values are above that). */
class DPadBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("DPad", {},
                          { { "direction", P::index }, { "up", P::gate }, { "down", P::gate }, { "left", P::gate }, { "right", P::gate },
                            { "pressed", P::gate }, { "press", P::trigger }, { "release", P::trigger } },
                          { { "diagonal_mode", SettingSpec::Kind::choice, "latch|delay|off", 0, "", true },
                            { "cardinal_delay_ms", SettingSpec::Kind::number, "", 0.0f },
                            { "release_delay_ms", SettingSpec::Kind::number, "", 60.0f } },
                          "8-way D-pad (0 released, 1 up, clockwise to 8) with diagonal anti-ghosting", "Gamepad")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        std::string e;
        c.num[0] = static_cast<float> (choice (s, "diagonal_mode", { "latch", "delay", "off" }, "latch", e));
        c.num[1] = std::clamp (s.num ("cardinal_delay_ms", 0.0f), 0.0f, 100.0f) * 0.001f;
        c.num[2] = std::clamp (s.num ("release_delay_ms", 60.0f), 0.0f, 250.0f) * 0.001f;
        return e;
    }

    void tick (const BlockConfig& c, const Signal* const*, Signal* out, const TickContext& ctx) noexcept override
    {
        const int mode = static_cast<int> (c.num[0]);  // 0 latch, 1 delay, 2 off
        const float cardinalDelay = c.num[1], releaseDelay = c.num[2];
        const bool rawU = ctx.pad.button (GamepadButton::dpadUp), rawD = ctx.pad.button (GamepadButton::dpadDown);
        const bool rawL = ctx.pad.button (GamepadButton::dpadLeft), rawR = ctx.pad.button (GamepadButton::dpadRight);
        const bool rawPressed = rawU || rawD || rawL || rawR;
        const int rawDir = ctx.pad.dpadDirection();
        const bool isDiag = rawDir == 2 || rawDir == 4 || rawDir == 6 || rawDir == 8;
        const bool isCard = rawDir == 1 || rawDir == 3 || rawDir == 5 || rawDir == 7;

        int outDir = 0;
        if (mode == 2)
        {
            outDir = rawDir;
            out[1].x = rawU ? 1.0f : 0.0f;
            out[2].x = rawD ? 1.0f : 0.0f;
            out[3].x = rawL ? 1.0f : 0.0f;
            out[4].x = rawR ? 1.0f : 0.0f;
            clearLatch (true);
        }
        else
        {
            if (isDiag)
            {
                outDir = rawDir;
                diagActive = true;
                clearLatch (false);
            }
            else if (! rawPressed)
            {
                diagActive = false;
                clearLatch (true);
            }
            else  // a cardinal, or opposite buttons cancelling to 0 while held
            {
                if (diagActive)
                    diagActive = false, releaseTimer = 0.0f;
                if (! cardinalGateOpen)
                {
                    if (mode == 1)
                    {
                        releaseTimer += ctx.dt;
                        if (releaseTimer >= releaseDelay)
                        {
                            cardinalGateOpen = true;  // commits at once (jb.diagonally's t b 1)
                            committedCardDir = rawDir;
                            outDir = rawDir;
                        }
                    }
                }
                else if (! isCard)
                {
                    pendingCardDir = 0, cardTimer = 0.0f, committedCardDir = 0;
                }
                else if (cardinalDelay <= 0.0f || rawDir == committedCardDir)
                {
                    committedCardDir = rawDir;
                    outDir = rawDir;
                }
                else
                {
                    if (rawDir != pendingCardDir)
                        pendingCardDir = rawDir, cardTimer = 0.0f;
                    cardTimer += ctx.dt;
                    if (cardTimer >= cardinalDelay)
                    {
                        committedCardDir = rawDir;
                        outDir = rawDir;
                    }
                }
            }
            out[1].x = outDir == 1 ? 1.0f : 0.0f;
            out[2].x = outDir == 5 ? 1.0f : 0.0f;
            out[3].x = outDir == 7 ? 1.0f : 0.0f;
            out[4].x = outDir == 3 ? 1.0f : 0.0f;
        }

        out[0].x = static_cast<float> (outDir);
        out[5].x = rawPressed ? 1.0f : 0.0f;
        out[6].x = outDir != 0 && outDir != prevOutDir ? 1.0f : 0.0f;
        out[7].x = ! rawPressed && prevRawPressed ? 1.0f : 0.0f;
        prevOutDir = outDir;
        prevRawPressed = rawPressed;
    }

private:
    void clearLatch (bool gateOpen) noexcept
    {
        cardinalGateOpen = gateOpen;
        releaseTimer = 0.0f;
        pendingCardDir = 0;
        cardTimer = 0.0f;
        committedCardDir = 0;
    }

    bool diagActive = false, cardinalGateOpen = true, prevRawPressed = false;
    float releaseTimer = 0.0f, cardTimer = 0.0f;
    int pendingCardDir = 0, committedCardDir = 0, prevOutDir = 0;
};

//==============================================================================
// B. Stick geometry

/** Settings mode (scaled_radial default, radial, axial), inner 0.15, outer 1.0.
    Scaled radial: m = |v|; out = m < dz ? 0 : (v/m) * clamp ((m - dz) / (outer - dz), 0, 1). */
class DeadzoneBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("Deadzone", { { "xy", P::vec2 } }, { { "xy", P::vec2 }, { "inDeadzone", P::gate } },
                          { { "mode", SettingSpec::Kind::choice, "scaled_radial|radial|axial", 0, "", true }, { "inner", SettingSpec::Kind::number, "", 0.15f }, { "outer", SettingSpec::Kind::number, "", 1.0f } },
                          "stick deadzone; \"inDeadzone\" is on while inside it", "Gamepad")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        std::string e;
        c.num[0] = static_cast<float> (choice (s, "mode", { "scaled_radial", "radial", "axial" }, "scaled_radial", e));
        c.num[1] = std::clamp (s.num ("inner", 0.15f), 0.0f, 0.95f);
        c.num[2] = std::clamp (s.num ("outer", 1.0f), c.num[1] + 0.01f, 1.0f);
        return e;
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext&) noexcept override
    {
        const auto v = *in[0];
        const float inner = c.num[1], outer = c.num[2];
        const int mode = static_cast<int> (c.num[0]);
        if (mode == 2)  // axial
        {
            const auto axis = [&] (float a) { return std::abs (a) < inner ? 0.0f : std::copysign (std::min (1.0f, (std::abs (a) - inner) / (outer - inner)), a); };
            out[0] = { axis (v.x), axis (v.y) };
            out[1].x = out[0].x == 0.0f && out[0].y == 0.0f ? 1.0f : 0.0f;
            return;
        }
        const float m = std::sqrt (v.x * v.x + v.y * v.y);
        if (m < inner || m <= 0.0f)
        {
            out[0] = {};
            out[1].x = 1.0f;
            return;
        }
        const float scaled = mode == 0 ? std::clamp ((m - inner) / (outer - inner), 0.0f, 1.0f) : std::min (m / outer, 1.0f);
        out[0] = { v.x / m * scaled, v.y / m * scaled };
        out[1].x = 0.0f;
    }
};

/** Vec2 -> X, Y (-1..1) and the half-axes Up, Down, Left, Right (0..1). */
class SplitAxesBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("SplitAxes", { { "xy", P::vec2 } },
                          { { "x", P::value }, { "y", P::value }, { "up", P::value }, { "down", P::value }, { "left", P::value }, { "right", P::value } },
                          {}, "stick -> \"x\", \"y\" (-1..1) and \"up\", \"down\", \"left\", \"right\" (0..1)", "Gamepad")

    std::string configure (const BindingSettings&, BlockConfig&) const override { return {}; }

    void tick (const BlockConfig&, const Signal* const* in, Signal* out, const TickContext&) noexcept override
    {
        const auto v = *in[0];
        out[0].x = v.x;
        out[1].x = v.y;
        out[2].x = std::max (v.y, 0.0f);
        out[3].x = std::max (-v.y, 0.0f);
        out[4].x = std::max (-v.x, 0.0f);
        out[5].x = std::max (v.x, 0.0f);
    }
};

/** Vec2 -> magnitude (0..1, clamped: a square stick's corners exceed 1) and angle (0..1 of a turn,
    clockwise from up, as the D-pad counts: 0.25 right, 0.5 down, 0.75 left). Below `hold_below`
    the angle keeps its last value: a centred stick has no direction. */
class PolarBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("Polar", { { "xy", P::vec2 } }, { { "magnitude", P::value }, { "angle", P::value } },
                          { { "hold_below", SettingSpec::Kind::number, "", 0.05f } },
                          "stick -> how far it is pushed (0..1) and which way (0..1, clockwise from up)", "Gamepad")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        c.num[0] = std::clamp (s.num ("hold_below", 0.05f), 0.0f, 1.0f);
        return {};
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext&) noexcept override
    {
        const auto v = *in[0];
        const float m = std::sqrt (v.x * v.x + v.y * v.y);
        if (m > 0.0f && m >= c.num[0])
        {
            constexpr float turn = 6.28318530718f;
            angle = std::atan2 (v.x, v.y) / turn;
            if (angle < 0.0f)
                angle += 1.0f;
            if (angle >= 1.0f)
                angle = 0.0f;  // a hair left of up rounds to a whole turn
        }
        out[0].x = std::min (m, 1.0f);
        out[1].x = angle;
    }

private:
    float angle = 0.0f;
};

//==============================================================================
// C. Button gestures

/** Trigger flips a Gate; reset Trigger turns it off. Setting initial (0/1). */
class ToggleBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("Toggle", { { "toggle", P::trigger }, { "reset", P::trigger } }, { { "on", P::gate } },
                          { { "initial", SettingSpec::Kind::number, "", 0.0f } }, "a trigger flips it on and off", "Logic")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        c.num[0] = s.num ("initial", 0.0f) > 0.5f ? 1.0f : 0.0f;
        return {};
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext&) noexcept override
    {
        if (! started)
            on = c.num[0] > 0.5f, started = true;
        if (in[0]->on())
            on = ! on;
        if (in[1]->on())
            on = false;
        out[0].x = on ? 1.0f : 0.0f;
    }

private:
    bool on = false, started = false;
};

/** Gate held for ms -> long Trigger (once); released sooner -> short Trigger. Setting ms 500. */
class LongPressBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("LongPress", { { "gate", P::gate } }, { { "long", P::trigger }, { "short", P::trigger } },
                          { { "ms", SettingSpec::Kind::number, "", 500.0f } }, "held for ms: \"long\"; released sooner: \"short\"", "Logic")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        c.num[0] = std::max (1.0f, s.num ("ms", 500.0f)) * 0.001f;
        return {};
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext& ctx) noexcept override
    {
        out[0].x = out[1].x = 0.0f;
        if (in[0]->on())
        {
            held += ctx.dt;
            if (! fired && held >= c.num[0])
                out[0].x = 1.0f, fired = true;
        }
        else
        {
            if (held > 0.0f && ! fired)
                out[1].x = 1.0f;
            held = 0.0f;
            fired = false;
        }
    }

private:
    float held = 0.0f;
    bool fired = false;
};

/** Counts quick presses of one Gate. Each press restarts the `window_ms` wait; when it runs out (or
    at once on reaching `max_taps`) the taps are decided: tap1..tap4 fire, `count` becomes taps +
    `offset` and keeps it, and `decided` fires (also on a hold). Fewer than `min_taps`: nothing. A first press held for `hold_ms` (0 = off)
    is a hold instead: `hold` fires and `count` goes back to `default_value`; until it is released
    or becomes a hold, it isn't decided. The first tick only looks. */
class MultiTapBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("MultiTap", { { "gate", P::gate } },
                          { { "tap1", P::trigger }, { "tap2", P::trigger }, { "tap3", P::trigger }, { "tap4", P::trigger },
                            { "hold", P::trigger }, { "count", P::index }, { "live", P::index }, { "decided", P::trigger } },
                          { { "window_ms", SettingSpec::Kind::number, "", 300.0f }, { "max_taps", SettingSpec::Kind::number, "", 3.0f },
                            { "min_taps", SettingSpec::Kind::number, "", 1.0f }, { "offset", SettingSpec::Kind::number, "", 0.0f },
                            { "hold_ms", SettingSpec::Kind::number, "", 500.0f }, { "default_value", SettingSpec::Kind::number, "", 0.0f } },
                          "counts quick taps: one, two, three or four, or a hold", "Logic")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        c.num[0] = std::clamp (s.num ("window_ms", 300.0f), 1.0f, 5000.0f) * 0.001f;
        c.num[1] = std::clamp (std::round (s.num ("max_taps", 3.0f)), 1.0f, 16.0f);
        c.num[2] = std::clamp (std::round (s.num ("min_taps", 1.0f)), 1.0f, c.num[1]);
        c.num[3] = std::round (s.num ("offset", 0.0f));
        c.num[4] = std::clamp (s.num ("hold_ms", 500.0f), 0.0f, 60000.0f) * 0.001f;
        c.num[5] = std::round (s.num ("default_value", 0.0f));
        return {};
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext& ctx) noexcept override
    {
        const bool down = in[0]->on();
        if (! started)
            value = c.num[5], was = down, started = true;
        for (int i = 0; i < 5; ++i)
            out[i].x = 0.0f;
        out[7].x = 0.0f;

        since += ctx.dt;
        if (down && ! was)
            ++taps, since = 0.0f;
        was = down;
        out[6].x = static_cast<float> (taps);

        if (taps == 1 && down && c.num[4] > 0.0f)
        {
            if (since >= c.num[4])
                out[4].x = out[7].x = 1.0f, value = c.num[5], taps = 0;
        }
        else if (taps > 0 && (taps >= static_cast<int> (c.num[1]) || since >= c.num[0]))
        {
            if (taps >= static_cast<int> (c.num[2]))
            {
                value = static_cast<float> (taps) + c.num[3];
                out[7].x = 1.0f;
                if (taps <= 4)
                    out[taps - 1].x = 1.0f;
            }
            taps = 0;
        }
        out[5].x = value;
    }

private:
    int taps = 0;
    float since = 0.0f, value = 0.0f;
    bool was = false, started = false;
};

/** Set / reset memory: `set` turning on turns it on, `reset` turning on turns it off, the later one
    wins (together: reset). Both are Gates read at their rise, so a Compare, a held button or a
    trigger all work. `reset_when`, if wired: a reset waits until it is on (a new set cancels the
    wait), e.g. denied once LB is released and the stick is back in its deadzone. */
class LatchBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("Latch", { { "set", P::gate }, { "reset", P::gate }, { "reset_when", P::gate } }, { { "on", P::gate } },
                          { { "initial", SettingSpec::Kind::number, "", 0.0f } }, "\"set\" turns it on, \"reset\" turns it off; it remembers in between", "Logic")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        c.num[0] = s.num ("initial", 0.0f) > 0.5f ? 1.0f : 0.0f;
        return {};
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext&) noexcept override
    {
        if (! started)
            on = c.num[0] > 0.5f, started = true;
        const bool set = in[0]->on(), reset = in[1]->on();
        if (set && ! wasSet)
            on = true, waiting = false;
        if (reset && ! wasReset)
            waiting = true;
        if (waiting && ((c.connected & 4u) == 0 || in[2]->on()))
            on = false, waiting = false;
        wasSet = set;
        wasReset = reset;
        out[0].x = on ? 1.0f : 0.0f;
    }

private:
    bool on = false, started = false, wasSet = false, wasReset = false, waiting = false;
};

/** On/off memory that may change only while `when` is on, e.g. while a stick is at rest: then it goes on
    with `on` and off with `off` (together: off; `off` unwired: whenever `on` is off). Otherwise it
    holds. Unlike Latch these are levels, not rises: what `on` and `off` did while `when` was off is
    forgotten. `when` unwired = always. */
class ChangeWhenBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("ChangeWhen", { { "on", P::gate }, { "off", P::gate }, { "when", P::gate } }, { { "on", P::gate } }, {},
                          "goes on with \"on\" and off with \"off\" (unwired: the opposite of \"on\"), but only while \"when\" is on; otherwise it holds", "Logic")

    std::string configure (const BindingSettings&, BlockConfig&) const override { return {}; }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext&) noexcept override
    {
        if ((c.connected & 4u) == 0 || in[2]->on())
        {
            if ((c.connected & 2u) != 0 ? in[1]->on() : ! in[0]->on())
                on = false;
            else if (in[0]->on())
                on = true;
        }
        out[0].x = on ? 1.0f : 0.0f;
    }

private:
    bool on = false;
};

/** Fires once every wired inlet a..d is on and each has come on anew since the last time it fired.
    An inlet that goes off and on again before that still counts once. `when` (unwired = always)
    must be on at that moment, but needn't have come on anew. What is on at the first tick counts as
    old, as in Edge. */
class AllNewBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("AllNew", { { "a", P::gate }, { "b", P::gate }, { "c", P::gate }, { "d", P::gate }, { "when", P::gate } }, { { "out", P::trigger } }, {},
                          "a trigger when all the wired inlets are on, each having come on anew since the last time; \"when\" must be on too", "Logic")

    std::string configure (const BindingSettings&, BlockConfig&) const override { return {}; }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext&) noexcept override
    {
        unsigned now = 0;
        for (unsigned i = 0; i < 4; ++i)
            now |= in[i]->on() ? 1u << i : 0u;
        if (started)
            fresh |= now & ~was;
        was = now;
        started = true;
        const unsigned wired = c.connected & 15u;
        const bool fire = wired != 0 && (now & fresh & wired) == wired && ((c.connected & 16u) == 0 || in[4]->on());
        if (fire)
            fresh = 0;
        out[0].x = fire ? 1.0f : 0.0f;
    }

private:
    unsigned was = 0, fresh = 0;  // a bit per inlet
    bool started = false;
};

/** Gate -> rise (a Trigger on the tick it turns on) and fall (on the tick it turns off).
    The first tick only looks (no edge), as the other blocks' triggers. */
class EdgeBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("Edge", { { "in", P::gate } }, { { "rise", P::trigger }, { "fall", P::trigger } }, {},
                          "a trigger when an on/off signal turns on (\"rise\") or off (\"fall\")", "Logic")

    std::string configure (const BindingSettings&, BlockConfig&) const override { return {}; }

    void tick (const BlockConfig&, const Signal* const* in, Signal* out, const TickContext&) noexcept override
    {
        const bool now = in[0]->on();
        out[0].x = started && now && ! was ? 1.0f : 0.0f;
        out[1].x = started && ! now && was ? 1.0f : 0.0f;
        was = now;
        started = true;
    }

private:
    bool was = false, started = false;
};

/** A Value let go quickly -> snap (a Trigger) and released (a Gate, on from the snap until the
    value rises above rearm again). Quick: it fell by at least `drop` within `window_ms` and
    ended below `rearm`. Easing it back never snaps. The recent maximum is kept in 8 time bins
    of window / 8 (plus the previous tick, for ticks longer than the window). */
class QuickReleaseBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("QuickRelease", { { "value", P::value } }, { { "snap", P::trigger }, { "released", P::gate } },
                          { { "drop", SettingSpec::Kind::number, "", 0.22f },
                            { "window_ms", SettingSpec::Kind::number, "", 20.0f },
                            { "rearm", SettingSpec::Kind::number, "", 0.1f } },
                          "a value let go quickly (e.g. a stick snapping back)", "Logic")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        c.num[0] = std::clamp (s.num ("drop", 0.22f), 0.01f, 2.0f);
        c.num[1] = std::clamp (s.num ("window_ms", 20.0f), 1.0f, 500.0f) * 0.001f;
        c.num[2] = std::clamp (s.num ("rearm", 0.1f), -1.0f, 1.0f);
        return {};
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext& ctx) noexcept override
    {
        const float v = in[0]->x;
        const double width = static_cast<double> (c.num[1]) / 8.0;
        out[0].x = 0.0f;
        if (started)
        {
            float recent = previous;
            const auto now = static_cast<long long> (std::floor (clock / width));
            for (const auto& b : bins)
                if (b.index >= now - 8 && b.index <= now)
                    recent = std::max (recent, b.max);
            if (! released && recent - v >= c.num[0] && v < c.num[2])
            {
                out[0].x = 1.0f;
                released = true;
            }
        }
        if (released && v > c.num[2])
            released = false;
        out[1].x = released ? 1.0f : 0.0f;

        clock += static_cast<double> (ctx.dt);
        const auto idx = static_cast<long long> (std::floor (clock / width));
        auto& b = bins[static_cast<std::size_t> (idx & 15)];
        if (b.index != idx)
            b = { idx, v };
        else
            b.max = std::max (b.max, v);
        previous = v;
        started = true;
    }

private:
    struct Bin
    {
        long long index = -1000;
        float max = 0.0f;
    };
    std::array<Bin, 16> bins {};
    double clock = 0.0;
    float previous = 0.0f;
    bool started = false, released = false;
};

//==============================================================================
// D. Logic & routing

/** Setting op (and, or, xor, not) over the connected inputs (not: of input a). */
class LogicBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("Logic", { { "a", P::gate }, { "b", P::gate }, { "c", P::gate }, { "d", P::gate } }, { { "out", P::gate } },
                          { { "op", SettingSpec::Kind::choice, "and|or|xor|not", 0, "", true } }, "and / or / xor over the wired inlets; not flips \"a\"", "Logic")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        std::string e;
        c.num[0] = static_cast<float> (choice (s, "op", { "and", "or", "xor", "not" }, "and", e));
        return e;
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext&) noexcept override
    {
        const int op = static_cast<int> (c.num[0]);
        bool r = op == 0;
        int count = 0, used = 0;
        for (int i = 0; i < 4; ++i)
        {
            if ((c.connected & (1u << i)) == 0)
                continue;
            const bool v = in[i]->on();
            ++used;
            count += v ? 1 : 0;
            r = op == 0 ? (r && v) : (r || v);
        }
        if (op == 0 && used == 0)
            r = false;
        if (op == 2)
            r = (count % 2) == 1;
        if (op == 3)
            r = ! in[0]->on();
        out[0].x = r ? 1.0f : 0.0f;
    }
};

/** Compares `a` with `b` (unwired: with the setting `value`) by `op`. For the four greater / less
    ops the gate, once on, turns off only when `a` is `hysteresis` past the point where it would
    otherwise (0 = a plain comparison); for == and != `tolerance` is how close counts as equal. */
class CompareBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("Compare", { { "a", P::value }, { "b", P::value } }, { { "out", P::gate } },
                          { { "op", SettingSpec::Kind::choice, ">=|>|==|!=|<=|<", 0, "", true },
                            { "value", SettingSpec::Kind::number, "", 0.5f, "", true, 1 },
                            { "hysteresis", SettingSpec::Kind::number, "", 0.0f },
                            { "tolerance", SettingSpec::Kind::number, "", 0.0001f } },
                          "on while \"a\" is >=, >, ==, !=, <= or < \"b\" (or a typed value)", "Logic")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        std::string e;
        c.num[0] = static_cast<float> (choice (s, "op", { ">=", ">", "==", "!=", "<=", "<" }, ">=", e));
        c.num[1] = s.num ("value", 0.5f);
        c.num[2] = std::max (s.num ("hysteresis", 0.0f), 0.0f);
        c.num[3] = std::max (s.num ("tolerance", 0.0001f), 0.0f);
        return e;
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext&) noexcept override
    {
        const int op = static_cast<int> (c.num[0]);
        if (op != lastOp)
            state = false;  // the old op's hysteresis doesn't hold the new one on
        lastOp = op;

        const float a = in[0]->x;
        const float b = (c.connected & 2u) != 0 ? in[1]->x : c.num[1];
        const float h = state ? c.num[2] : 0.0f;
        switch (op)
        {
            case 0: state = a >= b - h; break;
            case 1: state = a > b - h; break;
            case 2: state = std::abs (a - b) <= c.num[3]; break;
            case 3: state = std::abs (a - b) > c.num[3]; break;
            case 4: state = a <= b + h; break;
            default: state = a < b + h; break;
        }
        out[0].x = state ? 1.0f : 0.0f;
    }

private:
    int lastOp = -1;
    bool state = false;
};

/** Index chooses one of four Values. Setting offset (subtracted from the index, default 0). */
class SelectBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("Select", { { "index", P::index }, { "value 0", P::value }, { "value 1", P::value }, { "value 2", P::value }, { "value 3", P::value } },
                          { { "out", P::value } }, { { "offset", SettingSpec::Kind::number, "", 0.0f } }, "the index picks one of four values", "Logic")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        c.num[0] = std::round (s.num ("offset", 0.0f));
        return {};
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext&) noexcept override
    {
        const int i = std::clamp (in[0]->index() - static_cast<int> (c.num[0]), 0, 3);
        out[0].x = in[1 + i]->x;
    }
};

/** Routes an Index (a D-pad direction) or a Gate (a button) to one of four outputs by two held
    modifiers: `none`, `a` (mod_a only), `b` (mod_b only), `ab` (both). Unwired mod_b = a two-way
    shift. `on_switch` says what a modifier does while `in` is held:
      zero (default): the held value moves to the new bank, the old one reads 0;
      hold: it moves to the new bank, the old one keeps its last value;
      press: a press belongs to the bank it began in, and no other bank ever sees it. Each bank's
      `*_change` then says what a layer change before the release does to it:
        keep: nothing, it follows `in` until the release;
        latch: released in another layer, it stays on (SousaFX's "perma-enable"); pressing and
        releasing it in its own layer turns it off;
        off: it goes to 0 at once, and stays there until the next press. */
class LayerBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("Layer", { { "in", P::index }, { "mod_a", P::gate }, { "mod_b", P::gate } },
                          { { "none", P::index }, { "a", P::index }, { "b", P::index }, { "ab", P::index } },
                          { { "on_switch", SettingSpec::Kind::choice, "zero|hold|press", 0, "", false },
                            { "none_change", SettingSpec::Kind::choice, "keep|latch|off" },
                            { "a_change", SettingSpec::Kind::choice, "keep|latch|off" },
                            { "b_change", SettingSpec::Kind::choice, "keep|latch|off" },
                            { "ab_change", SettingSpec::Kind::choice, "keep|latch|off" } },
                          "routes a button or an index to one of four banks by two held modifiers", "Logic")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        std::string e;
        c.num[0] = static_cast<float> (choice (s, "on_switch", { "zero", "hold", "press" }, "zero", e));
        const char* keys[] = { "none_change", "a_change", "b_change", "ab_change" };
        for (std::size_t i = 0; i < 4; ++i)
            c.num[1 + i] = static_cast<float> (choice (s, keys[i], { "keep", "latch", "off" }, "keep", e));
        return e;
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext&) noexcept override
    {
        const int mode = static_cast<int> (c.num[0]);
        const int active = (in[1]->on() ? 1 : 0) + (in[2]->on() ? 2 : 0);
        const float v = static_cast<float> (in[0]->index());
        if ((mode == 2) != pressMode)
            held = {}, owner = -1, pressMode = mode == 2;  // the setting changed: start clean
        if (pressMode)
        {
            tickPress (c, active, v);
            for (std::size_t i = 0; i < 4; ++i)
                out[i].x = held[i];
            return;
        }
        held[static_cast<std::size_t> (active)] = v;
        for (std::size_t i = 0; i < 4; ++i)
            out[i].x = static_cast<int> (i) == active ? v : (mode == 1 ? held[i] : 0.0f);
    }

private:
    enum Change { keep = 0, latch = 1, off = 2 };

    void tickPress (const BlockConfig& c, int active, float v) noexcept
    {
        const auto change = [&c] (int bank) { return static_cast<int> (c.num[static_cast<std::size_t> (bank) + 1]); };
        // Only a latch outlives its press (a bank changed from latch lets go)
        for (int i = 0; i < 4; ++i)
            if (i != owner && change (i) != latch)
                held[static_cast<std::size_t> (i)] = 0.0f;

        if (v != 0.0f)
        {
            if (owner < 0)
                owner = active, cancelled = false;
            cancelled = change (owner) == off && (cancelled || active != owner);
            held[static_cast<std::size_t> (owner)] = cancelled ? 0.0f : v;
        }
        else if (owner >= 0)
        {
            if (change (owner) != latch || active == owner)
                held[static_cast<std::size_t> (owner)] = 0.0f;
            owner = -1;
        }
    }

    std::array<float, 4> held {};  // press: what each bank reads; else its last value
    int owner = -1;                // press: the bank the held press began in, -1 = released
    bool pressMode = false;
    bool cancelled = false;        // press, off: the layer has changed since
};

/** Passes `in` while `open` is high (or unwired). Closed, `when_closed` decides: ignore
    (default): the output keeps its value and only follows changes made while open, so a
    change made while closed never lands on reopen; hold: keeps the value, then jumps to the
    input on reopen; default: jumps to `default_value`; ramp: moves there linearly over
    `ramp_ms` (50). */
class ValueGateBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("ValueGate", { { "in", P::value }, { "open", P::gate } }, { { "out", P::value } },
                          { { "when_closed", SettingSpec::Kind::choice, "ignore|hold|default|ramp", 0, "", true },
                            { "default_value", SettingSpec::Kind::number, "", 0.0f }, { "ramp_ms", SettingSpec::Kind::number, "", 50.0f } },
                          "passes a value while open; closed: ignore changes, hold, jump or ramp to a default", "Logic")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        std::string e;
        c.num[0] = static_cast<float> (choice (s, "when_closed", { "ignore", "hold", "default", "ramp" }, "ignore", e));
        c.num[1] = s.num ("default_value", 0.0f);
        c.num[2] = std::clamp (s.num ("ramp_ms", 50.0f), 0.0f, 10000.0f) * 0.001f;
        return e;
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext& ctx) noexcept override
    {
        const bool isOpen = (c.connected & 2u) == 0 || in[1]->on();
        const int mode = static_cast<int> (c.num[0]);  // 0 ignore, 1 hold, 2 default, 3 ramp
        const float x = in[0]->x, def = c.num[1], rampTime = c.num[2];
        if (! started)
        {
            value = isOpen || mode <= 1 ? x : def;
            lastIn = x;
            started = true;
        }

        if (isOpen)
        {
            if (mode != 0 || x != lastIn)
                value = x;
            ramping = false;
        }
        else if (mode == 2)
            value = def;
        else if (mode == 3)
        {
            if (! ramping)
                rampStart = value, rampElapsed = 0.0f, ramping = true;
            rampElapsed += ctx.dt;
            const float t = rampTime <= 0.0f ? 1.0f : std::min (rampElapsed / rampTime, 1.0f);
            value = rampStart + t * (def - rampStart);
        }
        lastIn = x;
        out[0].x = value;
    }

private:
    float value = 0.0f, lastIn = 0.0f, rampStart = 0.0f, rampElapsed = 0.0f;
    bool started = false, ramping = false;
};

//==============================================================================
// E. Shaping

/** in_min..in_max -> out_min..out_max (swap out_* to invert; -1..1 <-> 0..1 by ranges);
    clamp 1 (default) or 0. */
class ScaleBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("Scale", { { "in", P::value } }, { { "out", P::value } },
                          { { "in_min", SettingSpec::Kind::number, "", 0.0f }, { "in_max", SettingSpec::Kind::number, "", 1.0f }, { "out_min", SettingSpec::Kind::number, "", 0.0f },
                            { "out_max", SettingSpec::Kind::number, "", 1.0f }, { "clamp", SettingSpec::Kind::number, "", 1.0f } },
                          "maps in_min..in_max to out_min..out_max", "Shape")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        c.num = { s.num ("in_min", 0.0f), s.num ("in_max", 1.0f), s.num ("out_min", 0.0f), s.num ("out_max", 1.0f), s.num ("clamp", 1.0f) };
        return c.num[0] == c.num[1] ? "in_min and in_max must differ" : "";
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext&) noexcept override
    {
        float t = (in[0]->x - c.num[0]) / (c.num[1] - c.num[0]);
        if (c.num[4] > 0.5f)
            t = std::clamp (t, 0.0f, 1.0f);
        out[0].x = c.num[2] + t * (c.num[3] - c.num[2]);
    }
};

/** Setting shape (power, exp, log, scurve, audio), amount 2, bipolar 0/1 (curve each side of 0). */
class CurveBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("Curve", { { "in", P::value } }, { { "out", P::value } },
                          { { "shape", SettingSpec::Kind::choice, "power|exp|log|scurve|audio", 0, "", true }, { "amount", SettingSpec::Kind::number, "", 2.0f }, { "bipolar", SettingSpec::Kind::number, "", 0.0f } },
                          "bends 0..1 (or -1..1 when bipolar)", "Shape")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        std::string e;
        c.num[0] = static_cast<float> (choice (s, "shape", { "power", "exp", "log", "scurve", "audio" }, "power", e));
        c.num[1] = std::max (0.01f, s.num ("amount", 2.0f));
        c.num[2] = s.num ("bipolar", 0.0f);
        return e;
    }

    static float shape (int kind, float k, float t) noexcept
    {
        switch (kind)
        {
            case 0: return std::pow (t, k);
            case 1: return (std::exp (k * t) - 1.0f) / (std::exp (k) - 1.0f);
            case 2: return std::log1p ((std::exp (k) - 1.0f) * t) / k;
            case 3: return t * t * (3.0f - 2.0f * t);
            default: return (std::pow (10.0f, k * t) - 1.0f) / (std::pow (10.0f, k) - 1.0f);
        }
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext&) noexcept override
    {
        const float x = in[0]->x;
        const int kind = static_cast<int> (c.num[0]);
        if (c.num[2] > 0.5f)
            out[0].x = std::copysign (shape (kind, c.num[1], std::min (std::abs (x), 1.0f)), x);
        else
            out[0].x = shape (kind, c.num[1], std::clamp (x, 0.0f, 1.0f));
    }
};

//==============================================================================
// F. Time & motion

/** One-pole lag with separate up_ms (default 50) and down_ms (200) time constants. Starts at
    its first input. */
class SmoothBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("Smooth", { { "in", P::value } }, { { "out", P::value } },
                          { { "up_ms", SettingSpec::Kind::number, "", 50.0f }, { "down_ms", SettingSpec::Kind::number, "", 200.0f } }, "lag with separate rise and fall times", "Shape")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        c.num[0] = std::max (0.0f, s.num ("up_ms", 50.0f)) * 0.001f;
        c.num[1] = std::max (0.0f, s.num ("down_ms", 200.0f)) * 0.001f;
        return {};
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext& ctx) noexcept override
    {
        const float x = in[0]->x;
        if (! started)
            y = x, started = true;
        const float tau = x > y ? c.num[0] : c.num[1];
        y = tau <= 0.0f ? x : y + (x - y) * (1.0f - std::exp (-ctx.dt / tau));
        out[0].x = y;
    }

private:
    float y = 0.0f;
    bool started = false;
};

//==============================================================================
// H. State & menus

/** Index state: next / prev Triggers step it, set Trigger jumps to the value input.
    Settings items (or names "a,b,c" — shown in the Perform view later), wrap 1, initial 0. */
class MenuBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("Menu", { { "next", P::trigger }, { "prev", P::trigger }, { "set", P::trigger }, { "value", P::index } },
                          { { "index", P::index } },
                          { { "items", SettingSpec::Kind::number, "", 4.0f }, { "wrap", SettingSpec::Kind::number, "", 1.0f },
                            { "initial", SettingSpec::Kind::number, "", 0.0f }, { "names", SettingSpec::Kind::text } },
                          "an index stepped by \"next\" / \"prev\"", "Logic")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        const auto names = s.str ("names", "");
        int items = static_cast<int> (s.num ("items", 4.0f));
        if (! names.empty())
            items = static_cast<int> (std::count (names.begin(), names.end(), ',')) + 1;
        if (items < 1)
            return "items must be at least 1";
        c.num[0] = static_cast<float> (items);
        c.num[1] = s.num ("wrap", 1.0f);
        c.num[2] = std::clamp (std::round (s.num ("initial", 0.0f)), 0.0f, c.num[0] - 1.0f);
        return {};
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext&) noexcept override
    {
        const int items = static_cast<int> (c.num[0]);
        if (! started)
            index = static_cast<int> (c.num[2]), started = true;
        int step = (in[0]->on() ? 1 : 0) - (in[1]->on() ? 1 : 0);
        if (in[2]->on())
            index = in[3]->index(), step = 0;
        index += step;
        index = c.num[1] > 0.5f ? ((index % items) + items) % items : std::clamp (index, 0, items - 1);
        if (index >= items || index < 0)
            index = std::clamp (index, 0, items - 1);
        out[0].x = static_cast<float> (index);
    }

private:
    int index = 0;
    bool started = false;
};

//==============================================================================
// I. Sinks

/** Writes a Rig parameter. Settings node, param; mode absolute (input in the parameter's
    units, default), normalized (0..1 along its taper; -1..1 when a -1..1 source such as stick x
    feeds a parameter centred on 0, see BindingCompiler) or relative (input x rate = normalized
    units per second, accumulated from the parameter's value when the binding starts);
    combine last (default), add, multiply, max, min, priority; priority N (default 0): a
    higher-priority writer to the same parameter always wins, equal ones combine. Writes every
    tick while its input is wired, so it re-asserts after every recompile. An unresolved
    node or param compiles to a no-op. */
class TargetBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("Target", { { "in", P::value } }, {},
                          { { "node", SettingSpec::Kind::node, "", 0, "", true }, { "param", SettingSpec::Kind::param, "", 0, "", true },
                            { "mode", SettingSpec::Kind::choice, "absolute|normalized|relative" }, { "combine", SettingSpec::Kind::choice, "last|add|multiply|max|min|priority" },
                            { "priority", SettingSpec::Kind::number, "", 0.0f }, { "rate", SettingSpec::Kind::number, "", 1.0f },
                            { "node_type", SettingSpec::Kind::text } },
                          "writes a Rig parameter (if its node is gone: the first block of `node_type` with that param)", "Rig")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        std::string e;
        c.num[0] = static_cast<float> (choice (s, "mode", { "absolute", "normalized", "relative" }, "absolute", e));
        c.num[1] = static_cast<float> (choice (s, "combine", { "last", "add", "multiply", "max", "min", "priority" }, "last", e));
        c.num[2] = s.num ("priority", 0.0f);
        c.num[3] = s.num ("rate", 1.0f);
        return e;
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal*, const TickContext& ctx) noexcept override
    {
        if (c.slot < 0 || (c.connected & 1u) == 0)
            return;
        const auto& slot = ctx.slots[c.slot];
        const auto& spec = slot.node->getParamSpecs()[static_cast<std::size_t> (slot.param)];
        const float x = in[0]->x;
        float v = 0.0f;
        switch (static_cast<int> (c.num[0]))
        {
            case 0: v = std::clamp (x, spec.min, spec.max); break;
            case 1: v = fromNormalized (spec, c.bipolar ? 0.5f * (x + 1.0f) : x); break;
            default:
                if (! started)
                    position = toNormalized (spec, slot.node->getParam (slot.param)), started = true;
                position = std::clamp (position + x * c.num[3] * ctx.dt, 0.0f, 1.0f);
                v = fromNormalized (spec, position);
                break;
        }
        ctx.write (c.slot, v, static_cast<Combine> (static_cast<int> (c.num[1])), c.num[2]);
    }

private:
    float position = 0.0f;
    bool started = false;
};

/** Whether a Noise Gate, chosen by `node` (a Rig block id; `node_type` is the fallback, as for
    Target), is fully open or fully closed: two Gates, both off while its attack or release runs.
    Read once per device block, as of the last one. No such gate: closed. */
class GateStateBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("GateState", {}, { { "open", P::gate }, { "closed", P::gate } },
                          { { "node", SettingSpec::Kind::node, "Noise Gate", 0, "", true }, { "node_type", SettingSpec::Kind::text } },
                          "whether a Noise Gate is fully open or fully closed", "Rig")

    std::string configure (const BindingSettings&, BlockConfig&) const override { return {}; }

    void tick (const BlockConfig& c, const Signal* const*, Signal* out, const TickContext&) noexcept override
    {
        const float closed = c.gate != nullptr ? c.gate->getGateClosed() : 1.0f;
        out[0].x = closed <= 0.0f ? 1.0f : 0.0f;
        out[1].x = closed >= 1.0f ? 1.0f : 0.0f;
    }
};

/** What is in a Delay's feedback loop (DelaySource::getLoopLevel()): `sounding` while its peak is
    over `threshold_db`, `level` as 0..1 for -60..0 dB. Read once per device block, as of the last
    one. No such Delay: silent. */
class DelayStateBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("DelayState", {}, { { "sounding", P::gate }, { "level", P::value } },
                          { { "node", SettingSpec::Kind::node, "Delay", 0, "", true },
                            { "node_type", SettingSpec::Kind::text },
                            { "threshold_db", SettingSpec::Kind::number, "", -54.0f } },
                          "whether a Delay has sound in its feedback loop, and how loud", "Rig")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        c.num[0] = std::pow (10.0f, std::clamp (s.num ("threshold_db", -54.0f), -100.0f, 0.0f) / 20.0f);
        return {};
    }

    void tick (const BlockConfig& c, const Signal* const*, Signal* out, const TickContext&) noexcept override
    {
        const float level = c.delay != nullptr ? c.delay->getLoopLevel() : 0.0f;
        out[0].x = level > c.num[0] ? 1.0f : 0.0f;
        out[1].x = std::clamp ((20.0f * std::log10 (std::max (level, 1.0e-6f)) + 60.0f) / 60.0f, 0.0f, 1.0f);
    }
};

/** On a Trigger, asks the main thread to change the Rig. Settings action (bypass, variant,
    preset), node (the Rig block id), arg (bypass: toggle/on/off; variant: next/prev/<name>;
    preset: <name>). */
class GraphActionBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("GraphAction", { { "trigger", P::trigger } }, {},
                          { { "action", SettingSpec::Kind::choice, "bypass|variant|preset", 0, "", true }, { "node", SettingSpec::Kind::node, "", 0, "", true }, { "arg", SettingSpec::Kind::arg, "", 0, "", true } },
                          "on a trigger: bypass, swap variant or load a preset", "Rig")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        std::string e;
        const int kind = choice (s, "action", { "bypass", "variant", "preset" }, "bypass", e);
        c.action.kind = static_cast<GraphAction::Kind> (kind);
        copyText (c.action.node, s.str ("node", ""));
        copyText (c.action.arg, s.str ("arg", kind == 0 ? "toggle" : (kind == 1 ? "next" : "")));
        if (kind != 2 && s.str ("node", "").empty())
            e = "node: required";
        if (kind == 2 && s.str ("arg", "").empty())
            e = "arg: preset name required";
        return e;
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal*, const TickContext& ctx) noexcept override
    {
        const bool on = in[0]->on();
        if (on && ! wasOn && ctx.actions != nullptr)
            ctx.actions->push (c.action);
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

//==============================================================================
const std::vector<BindingRegistry::Entry>& BindingRegistry::entries()
{
    static const std::vector<Entry> all = []
    {
        std::vector<Entry> v {
            // Palette sections in this order (Rumble, listed with the utilities, joins Gamepad)
            entry<ButtonBlock>(), entry<AnalogTriggerBlock>(), entry<StickBlock>(), entry<DPadBlock>(),
            entry<DeadzoneBlock>(), entry<SplitAxesBlock>(), entry<PolarBlock>(), // Gamepad
        };
        for (auto& e : midiBindingEntries())                                     // MIDI
            v.push_back (std::move (e));
        for (auto& e : oscBindingEntries())                                      // OSC
            v.push_back (std::move (e));
        for (auto& e : std::vector<Entry> {
            entry<ScaleBlock>(), entry<CurveBlock>(), entry<SmoothBlock>(),      // Shape
            entry<ToggleBlock>(), entry<LatchBlock>(), entry<ChangeWhenBlock>(), entry<AllNewBlock>(), entry<LongPressBlock>(), entry<MultiTapBlock>(), entry<EdgeBlock>(), entry<QuickReleaseBlock>(),
            entry<LogicBlock>(), entry<CompareBlock>(),
            entry<SelectBlock>(), entry<MenuBlock>(), entry<LayerBlock>(), entry<ValueGateBlock>(),   // Logic
            entry<TargetBlock>(), entry<GraphActionBlock>(), entry<GateStateBlock>(), entry<DelayStateBlock>(), toVisualsEntry(), // Rig
         })
            v.push_back (std::move (e));
        for (auto& e : tempoBindingEntries())
            v.push_back (std::move (e));
        for (auto& e : utilityBindingEntries())
            v.push_back (std::move (e));
        return v;
    }();
    return all;
}

BindingBlockPtr BindingRegistry::create (const std::string& type)
{
    for (const auto& e : entries())
        if (type == e.type)
            return e.create();
    return nullptr;
}

const char* toString (PortType t) noexcept
{
    switch (t)
    {
        case PortType::value: return "Value";
        case PortType::gate: return "Gate";
        case PortType::trigger: return "Trigger";
        case PortType::index: return "Index";
        case PortType::vec2: return "Vec2";
        case PortType::look: return "Look";
    }
    return "?";
}

bool canConnect (PortType from, PortType to) noexcept
{
    return from == to || (from == PortType::gate && to == PortType::value) || (from == PortType::value && to == PortType::gate)
        || (from == PortType::trigger && to == PortType::gate) || (from == PortType::index && to == PortType::value)
        || (from == PortType::gate && to == PortType::index) || (from == PortType::index && to == PortType::gate);  // a button through a Layer
}

float BindingSettings::num (const std::string& key, float fallback) const
{
    const auto it = values.find (key);
    if (it == values.end() || it->second.empty())
        return fallback;
    char* end = nullptr;
    const float v = std::strtof (it->second.c_str(), &end);
    return end != it->second.c_str() ? v : fallback;
}

std::string BindingSettings::str (const std::string& key, const std::string& fallback) const
{
    const auto it = values.find (key);
    return it != values.end() && ! it->second.empty() ? it->second : fallback;
}

void TickContext::write (int slot, float value, Combine mode, float priority) const noexcept
{
    // Higher priority always wins; equal priorities combine by the later writer's mode
    auto& s = slots[slot];
    if (! s.written || priority > s.priority)
    {
        s.written = true;
        s.value = value;
        s.priority = priority;
        return;
    }
    if (priority < s.priority)
        return;
    switch (mode)
    {
        case Combine::last:
        case Combine::priority: s.value = value; break;
        case Combine::add: s.value += value; break;
        case Combine::multiply: s.value *= value; break;
        case Combine::max: s.value = std::max (s.value, value); break;
        case Combine::min: s.value = std::min (s.value, value); break;
    }
}

} // namespace tubarig
