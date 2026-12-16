// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/Params.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

/** The Delay variants' echo-time glide: critically damped (two equal one-poles in series, so a
    step never overshoots), with a settle time per direction. `up` is used while the time gets
    shorter (the pitch rises while it moves), `down` while it gets longer (the pitch falls).
    The settle time is how long a step takes to come within 1 % of where it is going. Every
    change of the echo time goes through it: the Time knob, Sync, Subdivision and the tempo.
    Units are the caller's (samples or seconds): the glide only scales the distance. */
class TimeGlide
{
public:
    static constexpr double minMs = 250.0, maxMs = 10000.0, defaultUpMs = 8000.0, defaultDownMs = 3000.0;
    /** x where 1 - (1 + x) e^-x = 0.99: a critically damped step's 99 % point, in time constants. */
    static constexpr double settleTaus = 6.638352067993813;

    /** The per-sample coefficient for a settle time (clamped to minMs..maxMs). */
    static double coefficient (double settleMs, double sampleRate) noexcept
    {
        const double tau = std::clamp (settleMs, minMs, maxMs) * 0.001 / settleTaus;
        return 1.0 - std::exp (-1.0 / (tau * sampleRate));
    }

    /** Once per block, from the block's Smooth up / Smooth down params. */
    void setTimes (double upMs, double downMs, double sampleRate) noexcept
    {
        kUp = coefficient (upMs, sampleRate);
        kDown = coefficient (downMs, sampleRate);
    }

    /** Jump to a value (nothing in flight). */
    void snap (double v) noexcept { a = b = v; }

    /** One sample toward `target`; returns the glided value. */
    double next (double target) noexcept
    {
        const double k = target < b ? kUp : kDown;
        a += k * (target - a);
        b += k * (a - b);
        return b;
    }

    double value() const noexcept { return b; }

private:
    double a = 0.0, b = 0.0, kUp = 0.0, kDown = 0.0;
};

/** The Smooth up / Smooth down params every Delay variant shares (role-tagged, so a variant swap
    keeps them). Read once per block, not smoothed themselves. */
inline ParamSpec smoothUpParam (float def = static_cast<float> (TimeGlide::defaultUpMs))
{
    return { "smooth_up_ms", "Smooth up", static_cast<float> (TimeGlide::minMs), static_cast<float> (TimeGlide::maxMs),
             def, Taper::linear, "ms", SmoothMode::none, 20.0f, "smooth_up" };
}

inline ParamSpec smoothDownParam (float def = static_cast<float> (TimeGlide::defaultDownMs))
{
    return { "smooth_down_ms", "Smooth down", static_cast<float> (TimeGlide::minMs), static_cast<float> (TimeGlide::maxMs),
             def, Taper::linear, "ms", SmoothMode::none, 20.0f, "smooth_down" };
}

} // namespace tubarig
