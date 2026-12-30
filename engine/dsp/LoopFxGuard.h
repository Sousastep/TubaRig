// SPDX-License-Identifier: GPL-2.0-or-later
// Keeps effects that were already sounding out of a new loop: SousaFX's `timefxbypass`, as the
// `fx` inlet of both Loopers.
#pragma once

#include <algorithm>
#include <cmath>

namespace tubarig
{

/** The share of a Looper's `fx` inlet that is recorded (the player always hears all of it).

    Effects still sounding when a recording starts (a stutter, a delay's echoes) belong to what
    came before, so they are left out until they have been silent once: below -60 dBFS, on a peak
    envelope that falls with a 100 ms time constant. From then on, everything the effects do is
    recorded, faded in over 33 ms. Effects that are silent at the start are recorded from the
    first sample.

    timefxbypass closes again once the effects are silent after the recording; here every start
    decides afresh, so echoes that never paused since the last loop don't get into the next. */
class LoopFxGuard
{
public:
    static constexpr double silence = 0.001;  // -60 dBFS
    static constexpr double releaseSeconds = 0.100, openSeconds = 0.033;

    void prepare (double sampleRate) noexcept
    {
        release = 1.0 / std::max (1.0, releaseSeconds * sampleRate);
        step = static_cast<float> (1.0 / std::max (1.0, openSeconds * sampleRate));
        reset();
    }

    void reset() noexcept
    {
        env = 0.0;
        open = true;
        gain = 1.0f;
    }

    /** A recording starts with the next sample. */
    void start() noexcept
    {
        open = env < silence;
        gain = open ? 1.0f : 0.0f;
    }

    /** One sample of the effects, recording or not: how much of it to record. */
    float process (float left, float right) noexcept
    {
        const auto x = static_cast<double> (std::max (std::abs (left), std::abs (right)));
        env = x > env ? x : env + (x - env) * release;
        open = open || env < silence;
        gain = open ? std::min (1.0f, gain + step) : 0.0f;
        return gain;
    }

private:
    double env = 0.0, release = 1.0;
    bool open = true;
    float gain = 1.0f, step = 1.0f;
};

} // namespace tubarig
