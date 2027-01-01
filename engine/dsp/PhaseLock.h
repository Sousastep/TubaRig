// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <cmath>

namespace tubarig
{

/** Reads the level and phase of the partial at a known frequency, and keeps an oscillator
    locked to it. From tuba_freq_tracker_v3, section 5: two unity-peak TPT bandpasses at the
    frequency (Q 3.3, ~20 ms at Bb1; an octave up is 28 dB down), then a phase ramp at the
    frequency, pulled gently toward the partial's phase.

    Different from the source: the quadrature is the second filter's own lowpass (exactly 90
    degrees behind its bandpass at the centre, at any sample rate) instead of the Hilbert pair,
    whose fixed coefficients shift an octave up at 96 kHz; and the pull is a time constant
    of 8 ms (the source's is 1.4 ms at 48 kHz, fast enough to let
    the 2nd harmonic's leakage wobble the phase, which colours the sine).

    Give it a frequency each block (setFrequency) and a sample each tick; it glides (5 ms). */
class PhaseLock
{
public:
    void prepare (double sampleRate) noexcept
    {
        sr = sampleRate;
        glide = 1.0 - std::exp (-1.0 / (0.005 * sr));
        pull = 1.0 - std::exp (-1.0 / (pullMs * 0.001 * sr));
        reset();
    }

    void reset() noexcept
    {
        a = b = {};
        logF = logTarget = 0.0;
        started = false;
        phase = 0.0;
        amplitude = aligned = 0.0;
        update();
    }

    void setFrequency (double hz) noexcept
    {
        logTarget = std::log (std::clamp (hz, 15.0, 0.2 * sr));
        if (! started)
        {
            logF = logTarget;
            started = true;
            update();
        }
    }

    /** One sample. `trust` (0..1) scales the pull: at 0 the oscillator runs free. */
    void tick (double x, double trust) noexcept
    {
        if (std::abs (logTarget - logF) > 1.0e-7)
        {
            logF += (logTarget - logF) * glide;
            update();
        }
        double lp = 0.0;
        a.tick (x, g, a1, lp);
        b.tick (a.band, g, a1, lp);
        const double bp = b.band;
        const double quad = damping * lp;
        amplitude = std::sqrt (bp * bp + quad * quad);

        phase += step;
        if (amplitude > 1.0e-7)
        {
            double error = std::atan2 (quad, bp) - phase;
            error -= twoPi * std::floor (error / twoPi + 0.5);
            phase += pull * trust * error;
            aligned = std::max (0.0, std::cos (error));
        }
        phase -= twoPi * std::floor (phase / twoPi);
    }

    /** The oscillator, in phase with the partial, amplitude 1; less while it is still turning
        toward the partial (a new note), and 0 while it would cancel it. */
    double wave() const noexcept { return aligned * std::cos (phase); }
    /** The oscillator's phase, 0 .. 2 pi: the partial is a cosine at it once locked. It never
        jumps, and runs on at the frequency while `trust` is 0. */
    double getPhase() const noexcept { return phase; }
    /** The partial's amplitude (peak). */
    double getAmplitude() const noexcept { return amplitude; }

private:
    static constexpr double twoPi = 6.283185307179586, damping = 0.3, pullMs = 8.0;

    struct Stage
    {
        double s1 = 0.0, s2 = 0.0, band = 0.0;
        void tick (double x, double gain, double scale, double& low) noexcept
        {
            const double v3 = x - s2;
            const double v1 = scale * (s1 + gain * v3);
            const double v2 = s2 + gain * v1;
            s1 = 2.0 * v1 - s1;
            s2 = 2.0 * v2 - s2;
            low = v2;
            band = damping * v1;
        }
    };

    void update() noexcept
    {
        const double f = std::exp (logF);
        g = std::tan (0.5 * twoPi * f / sr);
        a1 = 1.0 / (1.0 + g * (g + damping));
        step = twoPi * f / sr;
    }

    double sr = 48000.0, glide = 1.0, pull = 0.0;
    Stage a, b;
    double logF = 0.0, logTarget = 0.0, g = 0.0, a1 = 1.0, step = 0.0, phase = 0.0, amplitude = 0.0, aligned = 0.0;
    bool started = false;
};

} // namespace tubarig
