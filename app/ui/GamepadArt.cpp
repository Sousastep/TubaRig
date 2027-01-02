// SPDX-License-Identifier: GPL-2.0-or-later
#include "GamepadArt.h"

#include <TubaRigGamepadArt/GamepadArtData.h>

#include <cstdio>
#include <utility>

namespace tubarig
{

// The generated names are the files' names
#define TUBARIG_GAMEPAD_ICON(name, bounds) load (#name, gamepadart::name##_data, gamepadart::name##_size, bounds)
#define TUBARIG_GAMEPAD_BUTTON(name, bounds) ButtonArt { TUBARIG_GAMEPAD_ICON (name##_outline, bounds), TUBARIG_GAMEPAD_ICON (name, bounds) }

GamepadArt::GamepadArt()
{
    namespace gl = gamepadlayout;

    yup::String failed;
    const auto load = [&failed] (const char* name, const std::uint8_t* data, std::size_t size, gl::Rect bounds)
    {
        Icon icon { {}, bounds };
        constexpr int side = static_cast<int> (gl::artSize);
        if (auto decoded = yup::Image::loadFromData ({ data, size });
            decoded.wasOk() && decoded.getReference().isValid() && decoded.getReference().getWidth() == side && decoded.getReference().getHeight() == side)
            icon.image = std::move (decoded.getReference());
        else
            failed << " " << name;
        return icon;
    };

    lt = TUBARIG_GAMEPAD_BUTTON (xbox_lt, gl::triggerArt);
    rt = TUBARIG_GAMEPAD_BUTTON (xbox_rt, gl::triggerArt);
    lb = TUBARIG_GAMEPAD_BUTTON (xbox_lb, gl::wideArt);
    rb = TUBARIG_GAMEPAD_BUTTON (xbox_rb, gl::wideArt);

    leftCap = TUBARIG_GAMEPAD_ICON (xbox_stick_top_l, gl::squareArt);
    rightCap = TUBARIG_GAMEPAD_ICON (xbox_stick_top_r, gl::squareArt);

    dpadBase = TUBARIG_GAMEPAD_ICON (xbox_dpad_none, gl::squareArt);
    dpadArms[0] = TUBARIG_GAMEPAD_ICON (xbox_dpad_up_outline, gl::squareArt);
    dpadArms[1] = TUBARIG_GAMEPAD_ICON (xbox_dpad_right_outline, gl::squareArt);
    dpadArms[2] = TUBARIG_GAMEPAD_ICON (xbox_dpad_down_outline, gl::squareArt);
    dpadArms[3] = TUBARIG_GAMEPAD_ICON (xbox_dpad_left_outline, gl::squareArt);

    face[gl::faceY] = { TUBARIG_GAMEPAD_BUTTON (xbox_button_color_y, gl::squareArt), TUBARIG_GAMEPAD_BUTTON (xbox_button_y, gl::squareArt) };
    face[gl::faceX] = { TUBARIG_GAMEPAD_BUTTON (xbox_button_color_x, gl::squareArt), TUBARIG_GAMEPAD_BUTTON (xbox_button_x, gl::squareArt) };
    face[gl::faceB] = { TUBARIG_GAMEPAD_BUTTON (xbox_button_color_b, gl::squareArt), TUBARIG_GAMEPAD_BUTTON (xbox_button_b, gl::squareArt) };
    face[gl::faceA] = { TUBARIG_GAMEPAD_BUTTON (xbox_button_color_a, gl::squareArt), TUBARIG_GAMEPAD_BUTTON (xbox_button_a, gl::squareArt) };

    system[gl::systemView] = TUBARIG_GAMEPAD_BUTTON (xbox_button_view, gl::squareArt);
    system[gl::systemGuide] = TUBARIG_GAMEPAD_BUTTON (xbox_guide, gl::squareArt);
    system[gl::systemMenu] = TUBARIG_GAMEPAD_BUTTON (xbox_button_menu, gl::squareArt);
    system[gl::systemShare] = TUBARIG_GAMEPAD_BUTTON (xbox_button_share, gl::wideArt);

    paddles[gl::paddleP1] = TUBARIG_GAMEPAD_BUTTON (xbox_elite_paddle_top_right, gl::upperPaddleArt);
    paddles[gl::paddleP2] = TUBARIG_GAMEPAD_BUTTON (xbox_elite_paddle_top_left, gl::upperPaddleArt);
    paddles[gl::paddleP3] = TUBARIG_GAMEPAD_BUTTON (xbox_elite_paddle_bottom_right, gl::lowerPaddleArt);
    paddles[gl::paddleP4] = TUBARIG_GAMEPAD_BUTTON (xbox_elite_paddle_bottom_left, gl::lowerPaddleArt);

    complete = failed.isEmpty();
    if (! complete)
        std::fprintf (stderr, "gamepad art: could not load%s (drawn natively)\n", failed.toRawUTF8());
}

#undef TUBARIG_GAMEPAD_BUTTON
#undef TUBARIG_GAMEPAD_ICON

} // namespace tubarig
