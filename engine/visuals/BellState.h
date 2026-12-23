// SPDX-License-Identifier: GPL-2.0-or-later
// The LED bell's parameters (PLAN_VFX §5, §6): in real units on the canvas, as bytes on the wire.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <tuple>

namespace tubarig
{

/** Everything a `look` cord carries. 0..1 unless it says otherwise; never bytes, LED counts or
    anything else of one player's bell. The palette's defaults are the firmware's own at boot. */
struct BellState
{
    float brightness = 1.0f;
    float radius = 1.0f;      // how far out from the center it is lit
    float width = 0.5f;       // how much of each division is lit
    float curve = 0.0f;       // -1..1, 0 = straight divisions
    float divisions = 3.0f;   // how many the circle has; not always whole
    float rotation = 0.0f;    // phase: 1 = turned by one division, which looks like 0
    float gradient = 0.0f;    // phase of the colors along the palette
    float fadeIn = 1.0f;      // brightness at a division's first edge (1 = no fade)
    float fadeOut = 1.0f;     // ... and at its last
    float peak = 0.5f;        // where in the lit part it is brightest
    int pattern = 0;          // bellPatterns
    float hue = 0.0f;         // turns: 0 red, 0.25 yellow, 0.375 green, 0.625 blue, 0.75 purple
    float hueSpan = 1.0f;     // turns the hue moves over the palette
    float volume = 0.9f;      // the palette's own brightness
    float volumeSwing = 0.2f; // how much that varies over the palette
    float saturation = 0.94f;
};

/** The firmware's patterns, by number (SousaVFX/patterns.h). */
inline constexpr const char* bellPatterns = "divisions|outward|inward|clockwise|counterclockwise|north|north_east|east|south_east|south|"
                                            "south_west|west|north_west|rainbow|rainbow_glitter|confetti|sinelon|juggle|bpm";
inline constexpr int numBellPatterns = 19;

/** VFXParams (SousaVFX/serial_params.h), byte by byte. The last two are rotation's and gradient's low bytes, 1/256 of
    a step: without them the two step at different moments, and LEDs flicker. */
using BellBytes = std::array<std::uint8_t, 20>;
/** What firmware from before 2026-12-22 takes: the same without the low bytes. It ignores any other length. */
inline constexpr std::size_t oldBellBytes = 18;

/** angle: divisions by angle, with a seam unless they are whole. index: by each LED's place from the center. */
enum class BellMask { angle, index };

/** maximum: 0..1, scales the brightness. With the angle mask, nothing between 3.5 and 4.5
    divisions is ever sent (4 curved arms are a swastika): the nearer of 3 and 5 is. */
BellBytes encodeBell (const BellState& state, float maximum, BellMask mask) noexcept;

/** All dark: the firmware shows its last frame until another comes. */
BellBytes blackBell() noexcept;

/** A frame as sent: COBS-encoded, then a 0, of the first `count` bytes. Returns its length. */
inline constexpr std::size_t maxBellFrame = std::tuple_size_v<BellBytes> + 2;
std::size_t frameBell (const BellBytes& bytes, std::array<std::uint8_t, maxBellFrame>& frame, std::size_t count = std::tuple_size_v<BellBytes>) noexcept;

} // namespace tubarig
