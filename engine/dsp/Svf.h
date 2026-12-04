// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cmath>

namespace tubarig
{

/** Zero-delay-feedback (TPT) state variable filter, after Zavalishin, "The Art of VA Filter
    Design", ch. 4, the same structure as yup's VAStateVariableFilter. Split into shared
    coefficients and per-channel state, so a cutoff modulated at audio rate costs one tan()
    per sample for all channels. Trapezoidal integrators keep it stable and click-free under
    audio-rate cutoff changes. Real-time safe. */
struct SvfCoeffs
{
    double g = 0.0, r = 0.70710678, h = 1.0;

    /** cutoff in Hz (keep it below ~0.45 x rate), damping r = 1 / (2 Q). */
    void set (double cutoffHz, double sampleRate, double damping) noexcept
    {
        g = std::tan (3.14159265358979323846 * cutoffHz / sampleRate);
        setDamping (damping);
    }
    void setDamping (double damping) noexcept
    {
        r = damping;
        h = 1.0 / (1.0 + 2.0 * r * g + g * g);
    }
};

struct SvfState
{
    double s1 = 0.0, s2 = 0.0;

    struct Out
    {
        double lp, bp, hp;  // bp: constant skirt; the unity-peak bandpass is 2 r bp
    };

    Out tick (double x, const SvfCoeffs& c) noexcept
    {
        const double hp = (x - (2.0 * c.r + c.g) * s1 - s2) * c.h;
        const double bp = c.g * hp + s1;
        const double lp = c.g * bp + s2;
        s1 = c.g * hp + bp;
        s2 = c.g * bp + lp;
        return { lp, bp, hp };
    }

    void reset() noexcept { s1 = s2 = 0.0; }
};

} // namespace tubarig
