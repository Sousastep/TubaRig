// SPDX-License-Identifier: GPL-2.0-or-later
// What the bell shows for a frame of parameters: the firmware's own drawing (SousaVFX), done here for
// the preview (PLAN_VFX §5). A guide: the bell is the truth for color and brightness.
#pragma once

#include "engine/visuals/BellState.h"

#include <cstdint>
#include <vector>

namespace tubarig
{

/** Where a bell's LEDs are, as the firmware's coordinate maps have them. */
struct BellLayout
{
    struct Led
    {
        float x = 0.0f, y = 0.0f;           // -1..1, y up, the bell's edge at 1
        float angle = 0.0f;                 // degrees, counterclockwise from the right
        float radius = 0.0f;                // 0 (the innermost LED) .. 255 (the outermost)
        int index = 0;                      // its place from the center (the index mask)
        std::uint8_t x8 = 0, y8 = 0, angle8 = 0, radius8 = 0;
    };
    std::vector<Led> leds;
    float spacing = 0.1f;                   // about how far apart they are, in the units of x and y

    /** The human's: 200 LEDs on a Fibonacci spiral, in order from the center. */
    static BellLayout spiral();
    /** Straight strips from the center to the edge, evenly around, the first pointing up; strip by
        strip, each from the center out. */
    static BellLayout spokes (int strips, int ledsPerStrip);
};

/** Draws the 13 palette patterns with their mask, bit for bit as the firmware does (the tests compare).
    The six patterns after them are FastLED's demos, which move by themselves or at random: they
    come out as the palette along the spiral, dimmed by the same mask. The firmware's 40 W limit is left
    out: only a nearly white, fully lit bell reaches it. */
class BellRenderer
{
public:
    explicit BellRenderer (BellLayout bellLayout = BellLayout::spiral());

    struct Rgb
    {
        std::uint8_t r = 0, g = 0, b = 0;
        bool operator== (const Rgb&) const = default;
    };

    static constexpr int numPalettePatterns = 13;

    /** One frame, `seconds` after the last (the firmware fades palette changes over about a second). */
    void advance (const BellBytes& bytes, float seconds);

    const BellLayout& getLayout() const noexcept { return layout; }
    /** As the LEDs get them (linear light), one per LED of the layout. */
    const std::vector<Rgb>& getPixels() const noexcept { return pixels; }

private:
    struct Knobs
    {
        float hueBase = 0.0f, hueSpan = 0.0f, volume = 0.0f, volumeSwing = 0.0f, saturation = 0.0f;
        bool operator== (const Knobs&) const = default;
    };
    void blendPalette (const Knobs& target, float dt);
    void buildPalette();
    /** scale: 0..65535 */
    Rgb fromPalette (std::uint16_t index, std::uint32_t scale) const;
    void findPlaces (const BellBytes& bytes);
    void draw (const BellBytes& bytes);

    BellLayout layout;
    std::vector<Rgb> pixels;
    std::vector<std::uint16_t> colors;  // ... along the palette
    std::vector<std::uint16_t> places;  // of each LED within its division
    Rgb palette[16];
    Knobs knobs, velocity;
    bool settled = false, first = true;
};

} // namespace tubarig
