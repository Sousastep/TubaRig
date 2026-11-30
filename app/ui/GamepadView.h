// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/io/ControllerState.h"

#include <yup_gui/yup_gui.h>

namespace tubarig
{

/** Pd-style gamepad visualizer: both sticks with the scaled-radial deadzone circle
    (raw position as a hollow dot, processed output as a filled dot), triggers, buttons
    and the 8-way D-pad. Reads a ControllerState owned by the main thread. */
class GamepadView final : public yup::Component
{
public:
    explicit GamepadView (const ControllerState& state);

    void setDeadzone (float newDeadzone);
    float getDeadzone() const noexcept { return deadzone; }

    void setControllerName (const yup::String& name);

    void paint (yup::Graphics& g) override;

private:
    void paintStick (yup::Graphics& g, yup::Rectangle<float> area, float x, float y, bool pressed, const char* label);
    void paintTrigger (yup::Graphics& g, yup::Rectangle<float> area, float value, const char* label);
    void paintButton (yup::Graphics& g, yup::Rectangle<float> area, bool down, const char* label);
    void paintDpad (yup::Graphics& g, yup::Rectangle<float> area, int direction);
    void label (yup::Graphics& g, const yup::String& text, yup::Rectangle<float> area, float height = 12.0f);

    const ControllerState& state;
    float deadzone = 0.15f;
    yup::String controllerName;
};

} // namespace tubarig
