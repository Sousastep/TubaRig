// SPDX-License-Identifier: GPL-2.0-or-later
// Small RNBO/gen~ building blocks shared by the ports of the human's RNBO patches (Stutter,
// Looper, LFO JB). Sample counts are set by the caller from times, so they are rate-independent.
#pragma once

#include <algorithm>
#include <cmath>

namespace tubarig::rnbo
{

/** The 7th-degree smoothstep (zero 1st..3rd derivatives at both ends), clamped to 0..1. */
inline double smoothstep3 (double x) noexcept
{
    const double c = std::clamp (x, 0.0, 1.0);
    return c * c * c * c * (((-20.0 * c + 70.0) * c - 84.0) * c + 35.0);
}

/** RNBO rampsmooth~: a new linear segment toward each new input value, `up` samples long
    when rising, `down` when falling; holds the input once there. */
class RampSmooth
{
public:
    void setTimes (double upSamples, double downSamples) noexcept
    {
        up = upSamples;
        down = downSamples;
    }
    void reset (double v) noexcept
    {
        y = last = v;
        remaining = 0;
    }
    double process (double x) noexcept
    {
        if (x != last)
        {
            const double n = std::max (1.0, x > y ? up : down);
            remaining = static_cast<long> (std::lround (n));
            inc = (x - y) / static_cast<double> (remaining);
            last = x;
        }
        if (remaining > 0)
            y = --remaining > 0 ? y + inc : x;
        else
            y = x;
        return y;
    }
    double value() const noexcept { return y; }

private:
    double y = 0.0, last = 0.0, inc = 0.0, up = 1.0, down = 1.0;
    long remaining = 0;
};

/** RNBO slide~ (a one-pole over `samples`). */
class Slide
{
public:
    void setSamples (double s) noexcept { k = 1.0 / std::max (1.0, s); }
    void reset (double v) noexcept { y = v; }
    double process (double x) noexcept { return y += (x - y) * k; }
    double value() const noexcept { return y; }

private:
    double y = 0.0, k = 1.0;
};

} // namespace tubarig::rnbo
