// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/ui/GamepadLayout.h"

#include <yup_graphics/yup_graphics.h>

#include <array>

namespace tubarig
{

/** The gamepad display's pictures: Kenney's Input Prompts 1.5A (CC0, app/resources/gamepad), embedded
    in the app. Decoded once, when this is made. */
class GamepadArt final
{
public:
    struct Icon
    {
        yup::Image image;
        gamepadlayout::Rect sourceBounds;  // its visible pixels

        bool isValid() const noexcept { return image.isValid(); }
    };

    struct ButtonArt
    {
        Icon outline, filled;
    };

    struct FaceArt
    {
        ButtonArt original, monochrome;
    };

    GamepadArt();

    /** False if a picture didn't load (named on stderr): the display draws that control natively. */
    bool isComplete() const noexcept { return complete; }

    ButtonArt lt, rt, lb, rb;
    Icon leftCap, rightCap;
    Icon dpadBase;
    std::array<Icon, 4> dpadArms;                                   // up, right, down, left: as Layout::dpadArms
    std::array<FaceArt, gamepadlayout::numFace> face;               // FaceIndex
    std::array<ButtonArt, gamepadlayout::numSystem> system;         // SystemIndex
    std::array<ButtonArt, gamepadlayout::numPaddles> paddles;       // PaddleIndex

private:
    bool complete = true;
};

} // namespace tubarig
