// SPDX-License-Identifier: GPL-2.0-or-later
// Shared by the Filter family's lowpasses (JB LPF, Dual-SVF, OTA, Sallen-Key): Bass suck and
// Res comp (the human's design, 2026-12-08; from jb.lpf.gendsp).
#pragma once

#include <algorithm>
#include <cmath>

namespace tubarig::lowpass
{

/** 7th-degree (C3) smoothstep. */
inline double smootheststep (double x) noexcept
{
    x = std::clamp (x, 0.0, 1.0);
    return x * x * x * x * (x * (x * (-20.0 * x + 70.0) - 84.0) + 35.0);
}

/** Bass suck's share of the resonance to remove at cutoff fc: 0 at >= 400 Hz, 1 at <= 100 Hz,
    smootheststep between, times suck (0..1). */
inline double bassSuck (double fc, double suck) noexcept
{
    const double t = (400.0 - std::clamp (fc, 100.0, 400.0)) / 300.0;
    return smootheststep (t) * std::clamp (suck, 0.0, 1.0);
}

/** A one-pole after a linear smoother, rounding its corners: a big level change driven by
    Comp source then starts and ends without a slope corner (a click on low notes). */
struct CornerRounder
{
    double y = 0.0, coeff = 1.0;

    void prepare (double sampleRate, double ms) noexcept { coeff = 1.0 - std::exp (-1.0 / (ms * 0.001 * sampleRate)); }
    void reset (double value) noexcept { y = value; }
    double next (double x) noexcept
    {
        y += (x - y) * coeff;
        if (std::abs (x - y) < 1.0e-9)
            y = x;  // land exactly, so "at rest" tests (== 0, == 1) hold
        return y;
    }
};

/** Res comp as an output gain in dB, for a filter whose (raw, linear) passband is
    passbandLossDb down and whose highest point is peakDb: comp 0 puts the passband back at
    unity, comp 1 puts the peak at 0 dB, a straight dB blend between. */
inline double resCompDb (double passbandLossDb, double peakDb, double comp) noexcept
{
    return (1.0 - comp) * passbandLossDb - comp * peakDb;
}

} // namespace tubarig::lowpass
