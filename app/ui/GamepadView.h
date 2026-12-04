// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/io/ControllerState.h"

#include <yup_gui_widgets/yup_gui_widgets.h>

namespace tubarig
{

/** Pd-style gamepad visualizer, laid out like the controller: triggers and shoulders,
    both sticks (raw position; deadzones are binding blocks), the 8-way D-pad, face buttons
    and the small buttons. Reads a ControllerState owned by the main thread. */
class GamepadView final : public yup::Component
{
public:
    explicit GamepadView (const ControllerState& state);

    void setControllerName (const yup::String& name);

    void paint (yup::Graphics& g) override;

private:
    void paintStick (yup::Graphics& g, yup::Rectangle<float> area, float x, float y, bool pressed, const char* label);
    void paintTrigger (yup::Graphics& g, yup::Rectangle<float> area, float value, const char* label);
    void paintButton (yup::Graphics& g, yup::Rectangle<float> area, bool down, const char* label);
    void paintRoundButton (yup::Graphics& g, yup::Point<float> centre, float radius, bool down, const char* label);
    void paintDpad (yup::Graphics& g, yup::Rectangle<float> area, int direction);
    void label (yup::Graphics& g, const yup::String& text, yup::Rectangle<float> area, float height = 12.0f);

    const ControllerState& state;
    yup::String controllerName;
};

} // namespace tubarig
