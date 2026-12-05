// SPDX-License-Identifier: GPL-2.0-or-later
// Small DSP pieces shared by the 7j/7k modulation ports (defined in ChorusBlocks.cpp).
#pragma once

#include <cmath>
#include <vector>

namespace tubarig
{

namespace modfx
{
/** A delay ring read the way the sources read theirs: RNBO's `cubicinterp` at
    (write index − delay), after the current sample is written. */
struct CubicRing
{
    std::vector<float> buf;
    int mask = 0, w = 0;
    void prepare (int minSize);
    void reset() noexcept;
    void write (double x) noexcept { buf[static_cast<std::size_t> (w)] = static_cast<float> (x); }
    double read (double delay) const noexcept;
    void advance() noexcept { w = (w + 1) & mask; }
};

/** RNBO's `onepole`: y += (1 − e^(−2π f / sr)) (x − y). */
struct OnePole
{
    double y = 0.0;
    double tick (double x, double a) noexcept { return y += a * (x - y); }
};

/** First-order antiderivative anti-aliasing of tanh (Parker et al., DAFx-16; rule 4). */
struct TanhAdaa
{
    double x1 = 0.0;
    double tick (double x) noexcept;
};
/** First-order allpass y = a x + x1 − a y1, i.e. (a + z^-1) / (1 + a z^-1). */
struct Allpass1
{
    double x1 = 0.0, y1 = 0.0;
    double tick (double x, double a) noexcept
    {
        const double y = a * x + x1 - a * y1;
        x1 = x;
        y1 = y;
        return y;
    }
};

inline double onePoleCoeff (double hz, double sampleRate) { return 1.0 - std::exp (-6.283185307179586 * hz / sampleRate); }
inline double wrap01 (double x) { return x - std::floor (x); }
/** RNBO's triangle (phase, 0.5): 0 at 0, 1 at 0.5. */
inline double triangle01 (double ph) { return ph < 0.5 ? 2.0 * ph : 2.0 - 2.0 * ph; }
} // namespace modfx

} // namespace tubarig
