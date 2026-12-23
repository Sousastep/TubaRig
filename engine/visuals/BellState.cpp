// SPDX-License-Identifier: GPL-2.0-or-later
#include "BellState.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
/** NaN counts as 0. */
float limited (float v, float low, float high) noexcept { return v > low ? std::min (v, high) : low; }

/** 0..1 -> 0..255 */
std::uint8_t unit (float v) noexcept { return static_cast<std::uint8_t> (limited (v, 0.0f, 1.0f) * 255.0f + 0.5f); }

/** Turns -> 0..65535, where 65536 would be 0 again. */
int phase16 (float turns) noexcept
{
    const float f = std::isfinite (turns) ? turns - std::floor (turns) : 0.0f;
    return static_cast<int> (f * 65536.0f) & 65535;
}

std::uint8_t phase (float turns) noexcept { return static_cast<std::uint8_t> (phase16 (turns) >> 8); }
std::uint8_t phaseLow (float turns) noexcept { return static_cast<std::uint8_t> (phase16 (turns) & 255); }
} // namespace

BellBytes encodeBell (const BellState& s, float maximum, BellMask mask) noexcept
{
    float divisions = limited (s.divisions, 1.0f / 256.0f, 255.99f);
    if (mask == BellMask::angle && divisions > 3.5f && divisions < 4.5f)
        divisions = divisions < 4.0f ? 3.0f : 5.0f;
    // The firmware reads high + low / 256, so a whole number has to arrive with low = 0
    const int fixed = std::clamp (static_cast<int> (std::lround (divisions * 256.0f)), 1, 65535);
    // 127 is as near to straight as a byte gets, and what the firmware boots with
    const auto curve = static_cast<std::uint8_t> ((limited (s.curve, -1.0f, 1.0f) + 1.0f) * 127.5f);
    return { unit (limited (s.brightness, 0.0f, 1.0f) * limited (maximum, 0.0f, 1.0f)),
             unit (s.radius),
             static_cast<std::uint8_t> (fixed >> 8),
             static_cast<std::uint8_t> (fixed & 255),
             unit (s.width),
             curve,
             phase (s.rotation),
             unit (s.fadeIn),
             unit (s.fadeOut),
             unit (s.peak),
             static_cast<std::uint8_t> (std::clamp (s.pattern, 0, numBellPatterns - 1)),
             phase (s.gradient),
             static_cast<std::uint8_t> (mask == BellMask::index ? 1 : 0),
             phase (s.hue),
             unit (s.hueSpan),
             unit (s.volume),
             unit (s.volumeSwing),
             unit (s.saturation),
             phaseLow (s.rotation),
             phaseLow (s.gradient) };
}

BellBytes blackBell() noexcept
{
    BellState dark;
    dark.brightness = 0.0f;
    return encodeBell (dark, 0.0f, BellMask::angle);
}

std::size_t frameBell (const BellBytes& bytes, std::array<std::uint8_t, maxBellFrame>& frame, std::size_t count) noexcept
{
    // COBS (Consistent Overhead Byte Stuffing) for fewer than 254 bytes: each 0 becomes the
    // distance to the next one, so a 0 only ever ends a frame
    std::size_t code = 0, out = 1;
    for (std::size_t i = 0; i < std::min (count, bytes.size()); ++i)
    {
        const auto b = bytes[i];
        if (b == 0)
        {
            frame[code] = static_cast<std::uint8_t> (out - code);
            code = out++;
        }
        else
        {
            frame[out++] = b;
        }
    }
    frame[code] = static_cast<std::uint8_t> (out - code);
    frame[out++] = 0;
    return out;
}

} // namespace tubarig
