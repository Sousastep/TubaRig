// SPDX-License-Identifier: GPL-2.0-or-later
// The feedback law every Delay variant shares (from Delay JB, a port of the human's SousaFX
// gp.filterdelaywrap): Feedback 0..100 % on the patch's curve, times Bar boost, so at 100 % the
// loop swells Bar boost dB per bar at any echo length. And a plain peak limiter for loops that
// had none.
#pragma once

#include "engine/core/Params.h"

#include <algorithm>
#include <cmath>

namespace tubarig::delayfb
{

/** The loop gain may go this far above unity (a limiter or saturation in the loop bounds it). */
constexpr double maxLoopGain = 2.0;

/** Feedback (0..100 %) as a gain, before the bar boost: -12 dB + 12 dB x u (u = % / 100), and
    below -11 dB a quadratic fall (in dB) to -127 dB at 0 %, which is silence here. */
inline double curve (double percent) noexcept
{
    const double u = std::clamp (percent * 0.01, 0.0, 1.0);
    if (u <= 0.0)
        return 0.0;
    const double raw = -12.0 + 12.0 * u;
    double db = raw;
    if (raw < -11.0)
    {
        const double norm = -11.0 - raw;  // 0..1
        db = -11.0 - 116.0 * norm * norm;
    }
    return std::pow (10.0, db / 20.0);
}

/** The Feedback % that gives a gain (the inverse of curve(); 100 % for a gain of 1 or more). */
inline double percentFor (double gain) noexcept
{
    if (gain <= 0.0)
        return 0.0;
    if (gain >= 1.0)
        return 100.0;
    const double db = 20.0 * std::log10 (gain);
    if (db >= -11.0)
        return (db + 12.0) / 12.0 * 100.0;
    const double norm = std::sqrt (std::min (1.0, (-11.0 - db) / 116.0));
    return (1.0 - norm) / 12.0 * 100.0;
}

/** The bar boost for an echo period and a bar length (seconds): boost x period / bar dB. */
inline double barGain (double boostDb, double periodSeconds, double barSeconds) noexcept
{
    if (barSeconds <= 0.0)
        return 1.0;
    return std::pow (10.0, boostDb * (periodSeconds / barSeconds) / 20.0);
}

/** The loop gain: curve x bar boost, 0..maxLoopGain. */
inline double loopGain (double percent, double boostDb, double periodSeconds, double barSeconds) noexcept
{
    return std::clamp (curve (percent) * barGain (boostDb, periodSeconds, barSeconds), 0.0, maxLoopGain);
}

/** The Feedback param every Delay variant shares (role `feedback`). */
inline ParamSpec feedbackParam (float def, float smoothMs = 20.0f)
{
    return { "feedback", "Feedback", 0.0f, 100.0f, def, Taper::linear, "%", SmoothMode::linear, smoothMs, "feedback" };
}

/** The Bar boost param every Delay variant shares (role `bar_boost`, so a swap keeps it). */
inline ParamSpec barBoostParam()
{
    return { "bar_boost_db", "Bar boost", 0.0f, 9.0f, 4.5f, Taper::linear, "dB", SmoothMode::linear, 20.0f, "bar_boost" };
}

/** A stereo-linked peak limiter on what recirculates (Delay Digital's): instant attack, 100 ms
    release; it lets the loop swell to its ceiling and no further. No lookahead, so the echo
    times don't move. */
class LoopLimiter
{
public:
    static constexpr double ceiling = 0.70794578438413791;  // -3 dBFS

    void prepare (double sampleRate) noexcept { release = std::exp (-1.0 / (0.1 * sampleRate)); }
    void reset() noexcept { env = 0.0; }

    /** The gain for this sample's recirculating peak (after the loop gain). */
    double gain (double peak) noexcept
    {
        env = std::max (peak, env * release);
        if (env < 1.0e-20)
            env = 0.0;
        return env > ceiling ? ceiling / env : 1.0;
    }

private:
    double env = 0.0, release = 0.999;
};

} // namespace tubarig::delayfb
