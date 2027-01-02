// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/ui/GamepadArt.h"
#include "app/ui/GamepadColors.h"
#include "app/ui/GamepadLayout.h"
#include "engine/io/ControllerState.h"

#include <yup_gui_widgets/yup_gui_widgets.h>

#include <array>
#include <cstdint>
#include <optional>

namespace tubarig
{

/** The gamepad as the player holds it: both sticks moving in their rings (raw position; deadzones are
    binding blocks), triggers that fill, the 8-way D-pad and every button, in Kenney's Xbox artwork.
    Reads a ControllerState owned by the main thread; its owner repaints it when input arrives. Where
    everything goes is in GamepadLayout.h. */
class GamepadView final : public yup::Component
{
public:
    explicit GamepadView (const ControllerState& state);

    void setControllerName (const yup::String& name);
    /** Shows or hides optional controls (Share and P1-P4) based on the live controller's capabilities. */
    void setOptionalButtons (gamepadlayout::OptionalButtons buttons);
    /** While a take replays (PLAN_CAPTURE 12c): show this pad instead (null: the live one). */
    void setReplayed (const ControllerState* pad)
    {
        if (pad == replayed)
            return;
        const bool noticeBefore = wantsNotice();
        const auto buttonsBefore = activeOptionalButtons();
        replayed = pad;
        if (wantsNotice() != noticeBefore || activeOptionalButtons() != buttonsBefore)
            updateLayout();
        repaint();
    }
    /** For snapshots (--gamepad-demo): show this instead of any live or replayed input. */
    void setDemo (std::optional<gamepadlayout::GamepadDemo> value);
    /** Shows a subtle note when macOS Input Monitoring is off (so Elite paddles can't be read). */
    void setInputMonitoringGranted (bool granted);

    /** False if an embedded picture didn't load. */
    bool hasAllArt() const noexcept { return art.isComplete(); }

    void resized() override;
    void paint (yup::Graphics& g) override;

private:
    enum class Shape { round, box };

    bool wantsNotice() const noexcept;
    gamepadlayout::OptionalButtons activeOptionalButtons() const noexcept;
    void updateLayout();
    void updateFaceStyles();
    void paintHeader (yup::Graphics& g, const yup::String& text, bool shrinkToFit);
    void paintNotice (yup::Graphics& g, gamepadlayout::Rect area);
    void paintTrigger (yup::Graphics& g, gamepadlayout::Rect area, const GamepadArt::ButtonArt& pictures, float raw, const char* label);
    void paintRing (yup::Graphics& g, const gamepadlayout::StickLayout& stick, bool clicked);
    void paintCap (yup::Graphics& g, const gamepadlayout::StickLayout& stick, const GamepadArt::Icon& picture, float x, float y, bool clicked, const char* label);
    void paintDpad (yup::Graphics& g, int direction);
    void paintButton (yup::Graphics& g, gamepadlayout::Rect area, const GamepadArt::ButtonArt& pictures, bool down, yup::Color tint, const char* label, Shape shape);
    void paintPaddle (yup::Graphics& g, const gamepadlayout::PaddleLayout& place, const GamepadArt::ButtonArt& pictures, bool down, const char* label);

    const ControllerState& liveState;
    const ControllerState* replayed = nullptr;
    std::optional<gamepadlayout::GamepadDemo> demo;
    gamepadlayout::OptionalButtons optionalButtons {};
    bool inputMonitoringGranted = true;
    yup::String controllerName;

    const GamepadArt art;
    gamepadlayout::Layout layout;

    // The face buttons' colours, worked out again when the palette changes
    std::array<gamepadcolors::FaceStyle, gamepadlayout::numFace> faceStyles;
    std::uint32_t styledSurface = 0, styledInk = 0;
    bool styledMonochrome = false, facesStyled = false;

    // The header as it fits, measured again when its text or room changes
    yup::String headerSource, headerShown;
    float headerWidth = -1.0f, headerFontHeight = 0.0f;
};

} // namespace tubarig
