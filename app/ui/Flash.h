// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cmath>

/** How a flash moves (Canvas::flash, Inspector::showParam): made to be noticed from the corner of the
    eye. Three slow pulses, each with a ring closing in on the thing, then a fade. Pulses stay
    well under 3 a second (the photosensitivity limit). With Reduce Motion: steady, no ring. */
namespace tubarig::flash
{

constexpr double seconds = 2.4, pulseSeconds = 0.6, pulsesEnd = 1.8;

/** Strength 0..1, `s` seconds after the start. */
inline float level (double s, bool still) noexcept
{
    constexpr double pi = 3.14159265358979;
    if (s < 0.0 || s >= seconds)
        return 0.0f;
    if (still)
        return 1.0f;
    if (s < pulsesEnd)
        return static_cast<float> (0.7 + 0.3 * std::cos (2.0 * pi * s / pulseSeconds));
    return static_cast<float> (0.5 + 0.5 * std::cos (pi * (s - pulsesEnd) / (seconds - pulsesEnd)));
}

/** The closing ring's distance, 1 (far) to 0 (arrived), or -1 when there is none. */
inline float ringDistance (double s, bool still) noexcept
{
    if (still || s < 0.0 || s >= pulsesEnd)
        return -1.0f;
    const double left = 1.0 - std::fmod (s, pulseSeconds) / pulseSeconds;
    return static_cast<float> (left * left);
}

} // namespace tubarig::flash
