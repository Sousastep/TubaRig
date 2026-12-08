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

/** A raised-cosine S-curve on 0..1: blends driven by a linear smoother start and end with
    zero slope, so a large level change (Comp source) has no slope corner. */
inline double sCurve (double x) noexcept
{
    return 0.5 - 0.5 * std::cos (3.14159265358979323846 * std::clamp (x, 0.0, 1.0));
}

/** Res comp as an output gain in dB, for a filter whose (raw, linear) passband is
    passbandLossDb down and whose highest point is peakDb: comp 0 puts the passband back at
    unity, comp 1 puts the peak at 0 dB, a straight dB blend between. */
inline double resCompDb (double passbandLossDb, double peakDb, double comp) noexcept
{
    return (1.0 - comp) * passbandLossDb - comp * peakDb;
}

} // namespace tubarig::lowpass
