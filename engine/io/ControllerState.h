// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <array>
#include <cstdint>

namespace tubarig
{

/** Gamepad axes, in SDL_GamepadAxis order. Sticks are -1..1 with **up and right
    positive** (SDL's Y is flipped at the source). Triggers are 0..1. */
enum class GamepadAxis : std::uint8_t
{
    leftX, leftY, rightX, rightY, leftTrigger, rightTrigger,
    count
};

/** Gamepad buttons, in SDL_GamepadButton order (SDL3). */
enum class GamepadButton : std::uint8_t
{
    south, east, west, north,            // A B X Y on Xbox
    back, guide, start,
    leftStick, rightStick,
    leftShoulder, rightShoulder,
    dpadUp, dpadDown, dpadLeft, dpadRight,
    misc1,                                // Xbox share button
    rightPaddle1, leftPaddle1, rightPaddle2, leftPaddle2,  // Elite paddles
    touchpad, misc2, misc3, misc4, misc5, misc6,
    count
};

/** One gamepad event, carried from the main thread to the audio thread.
    Trivially copyable so it can sit in an SpscQueue. */
struct GamepadEvent
{
    enum class Kind : std::uint8_t { none, added, removed, axis, buttonDown, buttonUp };

    std::uint64_t timestampNs = 0;  // SDL event timestamp (SDL_GetTicksNS clock)
    std::uint32_t deviceId = 0;     // SDL_JoystickID
    Kind kind = Kind::none;
    std::uint8_t index = 0;         // GamepadAxis or GamepadButton
    float value = 0.0f;             // axis value (normalised), 1/0 for buttons
};

/** The current state of one gamepad. apply() is real-time safe. */
struct ControllerState
{
    static constexpr int numAxes = static_cast<int> (GamepadAxis::count);
    static constexpr int numButtons = static_cast<int> (GamepadButton::count);

    bool connected = false;
    std::uint32_t deviceId = 0;
    std::uint64_t lastTimestampNs = 0;
    std::array<float, numAxes> axes {};
    std::uint32_t buttons = 0;  // bit per GamepadButton

    float axis (GamepadAxis a) const noexcept { return axes[static_cast<std::size_t> (a)]; }

    bool button (GamepadButton b) const noexcept
    {
        return (buttons >> static_cast<unsigned> (b)) & 1u;
    }

    /** 8-way D-pad: 0 = centred, 1 = up, then clockwise to 8 = up-left. */
    int dpadDirection() const noexcept
    {
        const int x = (button (GamepadButton::dpadRight) ? 1 : 0) - (button (GamepadButton::dpadLeft) ? 1 : 0);
        const int y = (button (GamepadButton::dpadUp) ? 1 : 0) - (button (GamepadButton::dpadDown) ? 1 : 0);
        constexpr int table[3][3] = {
            // x = -1  0  1
            { 6, 5, 4 },  // y = -1 (down)
            { 7, 0, 3 },  // y =  0
            { 8, 1, 2 },  // y =  1 (up)
        };
        return table[y + 1][x + 1];
    }

    void apply (const GamepadEvent& e) noexcept
    {
        switch (e.kind)
        {
            case GamepadEvent::Kind::added:
                *this = {};
                connected = true;
                deviceId = e.deviceId;
                break;

            case GamepadEvent::Kind::removed:
                if (e.deviceId == deviceId)
                    *this = {};
                return;

            case GamepadEvent::Kind::axis:
                if (e.deviceId != deviceId || static_cast<int> (e.index) >= numAxes)
                    return;
                axes[static_cast<std::size_t> (e.index)] = e.value;
                break;

            case GamepadEvent::Kind::buttonDown:
            case GamepadEvent::Kind::buttonUp:
                if (e.deviceId != deviceId || static_cast<int> (e.index) >= numButtons)
                    return;
                if (e.kind == GamepadEvent::Kind::buttonDown)
                    buttons |= (1u << static_cast<unsigned> (e.index));
                else
                    buttons &= ~(1u << static_cast<unsigned> (e.index));
                break;

            case GamepadEvent::Kind::none:
                return;
        }

        lastTimestampNs = e.timestampNs;
    }
};

} // namespace tubarig
