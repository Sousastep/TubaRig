// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <cmath>

namespace tubarig::relock
{

/** The re-lock loop shared by LFO JB and Stutter: after Accel returns to 0 % and a 200 ms
    hold, a 2nd-order loop pulls a free-running phase back onto the beat grid.

        err'' + 2 zeta w err' + w^2 err = 0, with err' = f u

    (err: the phase error in cycles, u: the speed offset, f: the cycle's rate), so
    u' = -(w^2 / f) err - 2 zeta w u. Re-lock (0..100 %) sets the damping: the lower half never
    overshoots, 0 % gently (zeta 1.5) to 50 % critically damped (1); above that it overshoots
    more and more: 70 % zeta 0.5, 90 % rings on (0), 100 % unstable (-0.25). w is half the
    cycle's rate, kept within 0.2..2 Hz; the correction is limited to 0.5x..2x speed.

    Without overshoot (zeta >= 1) the loop also never approaches the grid faster than w x err
    (|err'| <= w |err|), which a critically damped approach from rest never exceeds: so a speed
    left over from the hold, or one the 0.5x..2x limit held back, can't carry the phase past the
    grid. Within snapError cycles and snapSpeed of the tempo's speed, the phase snaps onto it. */
constexpr double holdSeconds = 0.200;
constexpr double minSpeed = 0.5, maxSpeed = 2.0;
constexpr double snapError = 2.0e-3, snapSpeed = 0.01;
constexpr float defaultPct = 40.0f;

/** The loop's damping ratio for Re-lock (0..100 %): 1.5 at 0 %, 1 at 50 %, -0.25 at 100 %. */
constexpr double damping (double pct) noexcept
{
    return pct <= 50.0 ? 1.5 - pct * 0.01 : 1.0 - 2.5 * (pct - 50.0) * 0.01;
}

struct Loop
{
    double kErr = 0.0, kDamp = 0.0, dt = 0.0;
    double approach = 0.0;  // the fastest approach, as a speed offset per cycle of error (w / f); 0 = no limit

    /** For a cycle of `periodSeconds`, Re-lock `pct`, at `sampleRate`. */
    void set (double periodSeconds, double pct, double sampleRate) noexcept
    {
        constexpr double twoPi = 6.283185307179586;
        const double f = 1.0 / std::max (1.0e-4, periodSeconds);
        const double omega = twoPi * std::clamp (0.5 * f, 0.2, 2.0);
        kErr = omega * omega / f;
        kDamp = 2.0 * damping (pct) * omega;
        dt = 1.0 / sampleRate;
        approach = damping (pct) >= 1.0 ? omega / f : 0.0;
    }

    /** One sample: the next speed offset from the error (wrapped, cycles) and the loop's gain g. */
    double step (double u, double err, double g) const noexcept
    {
        u = std::clamp (u + dt * (-kErr * g * err - kDamp * u), minSpeed - 1.0, maxSpeed - 1.0);
        if (approach > 0.0 && u * err < 0.0)  // heading for the grid: no faster than w x err
            u = std::clamp (u, -approach * std::abs (err), approach * std::abs (err));
        return u;
    }

    /** True when the phase may snap onto the grid. */
    static bool canSnap (double g, double err, double u) noexcept
    {
        return g > 0.999 && std::abs (err) < snapError && std::abs (u) < snapSpeed;
    }
};

} // namespace tubarig::relock
