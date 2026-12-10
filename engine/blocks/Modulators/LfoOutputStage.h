// SPDX-License-Identifier: GPL-2.0-or-later
// The output stage both LFO variants share: no smoothing while the wave is continuous, a short
// triggered de-click on jumps, and an optional continuous slew (the `smooth` param).
#pragma once

#include "engine/dsp/RnboHelpers.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

/** `smooth` (0..100 %):
    - 0 %: the raw wave, jumps and all.
    - 0..25 %: no continuous smoothing; a jump is crossfaded from the last output into the wave
      with a smoothstep3 over 0..2.5 ms (2.5 ms at the default 25 %). A jump is either a
      trigger() (a param change or retrigger that moves the phase) or a sample-to-sample step
      in the raw wave over `jumpThreshold` (square edges, S&H steps, saw wraps). Once the
      crossfade ends, the output is the raw wave again, sample for sample.
    - 25..100 %: the 2.5 ms de-click plus a one-pole slew from 0 ms at 25 % to 40 ms at 100 %
      (tau = 40 ms x u^2.5, u = (smooth - 25) / 75). */
class LfoOutputStage
{
public:
    static constexpr double declickMaxMs = 2.5, slewMaxMs = 40.0, jumpThreshold = 0.05;

    void prepare (double sampleRate) noexcept { sr = sampleRate; }

    /** No transient: the output starts at `v`. */
    void reset (double v) noexcept
    {
        out = lastOut = lastRaw = v;
        declickPhase = 1.0;
    }

    /** Once per block, before process(). */
    void setSmooth (double pct) noexcept
    {
        pct = std::clamp (pct, 0.0, 100.0);
        declickMs = declickMaxMs * std::min (1.0, pct / 25.0);
        const double u = std::clamp ((pct - 25.0) / 75.0, 0.0, 1.0);
        const double tauMs = slewMaxMs * std::pow (u, 2.5);
        slewCoeff = tauMs > 0.0 ? 1.0 - std::exp (-1.0 / (tauMs * 0.001 * sr)) : 1.0;
    }

    /** Start a de-click from the last output (the next process() blends into the wave). */
    void trigger() noexcept
    {
        if (declickMs <= 0.0)
            return;
        declickFrom = lastOut;
        declickPhase = 0.0;
        declickStep = 1.0 / std::max (1.0, declickMs * 0.001 * sr);
    }

    double process (double raw) noexcept
    {
        if (std::abs (raw - lastRaw) > jumpThreshold)
            trigger();
        lastRaw = raw;
        double declicked = raw;
        if (declickPhase < 1.0)
        {
            declickPhase = std::min (1.0, declickPhase + declickStep);
            declicked = declickFrom + (raw - declickFrom) * rnbo::smoothstep3 (declickPhase);
        }
        out = slewCoeff >= 1.0 ? declicked : out + (declicked - out) * slewCoeff;
        lastOut = out;
        return out;
    }

    bool isDeclicking() const noexcept { return declickPhase < 1.0; }

private:
    double sr = 48000.0, out = 0.0, lastOut = 0.0, lastRaw = 0.0;
    double declickMs = declickMaxMs, slewCoeff = 1.0;
    double declickFrom = 0.0, declickPhase = 1.0, declickStep = 1.0;
};

} // namespace tubarig
