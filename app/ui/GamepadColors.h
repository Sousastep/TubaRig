// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/ui/BiomeData.h"
#include "app/ui/GamepadLayout.h"
#include "app/ui/ThemeData.h"

#include <array>
#include <cstdint>

/** The colours of Y, X, B and A in the gamepad display: pure, so the headless tests check every biome. */
namespace tubarig::gamepadcolors
{

/** The colours in Kenney's artwork, by gamepadlayout::FaceIndex. */
inline constexpr std::array<std::uint32_t, gamepadlayout::numFace> faceOriginals {
    0xfffeb504u, // Y
    0xff009febu, // X
    0xffef4e29u, // B
    0xff7db700u, // A
};

inline constexpr double faceContrast = 4.5;  // the letters are small text

/** Which artwork a face button uses and the tint to draw it with (a tint multiplies: only white
    artwork takes any colour). */
struct FaceStyle
{
    bool originalArtwork = false;
    std::uint32_t tintArgb = 0xff000000u;
};

/** The button's own colour where it can be read on this surface, else as little of the ink mixed in
    as makes it readable. `monochrome`: always the ink. */
inline FaceStyle faceStyle (std::uint32_t original, std::uint32_t surface, std::uint32_t ink, bool monochrome) noexcept
{
    if (monochrome)
        return { false, ink };
    if (theme::contrastRatio (original, surface) >= faceContrast)
        return { true, 0xffffffffu };
    for (int step = 1; step <= 100; ++step)
        if (const auto candidate = biome::mixed (original, ink, static_cast<double> (step) / 100.0);
            theme::contrastRatio (candidate, surface) >= faceContrast)
            return { false, candidate };
    return { false, ink };
}

} // namespace tubarig::gamepadcolors
