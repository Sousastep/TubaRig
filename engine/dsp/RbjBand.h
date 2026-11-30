// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/ChannelBuffer.h"
#include "engine/core/Params.h"

#include <yup_dsp/yup_dsp.h>

#include <algorithm>
#include <cmath>

namespace tubarig
{

/** One RBJ cookbook biquad (yup_dsp) per channel with smoothed frequency, Q and gain.

    Frequency and Q are smoothed multiplicatively (one-pole on their logarithms), gain in dB
    linearly (one-pole), as PLAN.md rule 2 asks. Coefficients are recomputed by advance(),
    once per control sub-block, only while something is still moving.

    Bells and shelves at 0 dB are skipped; when they become active again the filter state
    is cleared first, which is inaudible because the gain is still ~0 dB at that moment.

    prepare() on a non-audio thread; everything else is real-time safe. */
class RbjBand
{
public:
    void prepare (double sampleRate, yup::FilterModeType filterMode, float smoothMs = 20.0f)
    {
        sr = sampleRate;
        mode = filterMode;
        gainType = mode.test (yup::FilterMode::peak) || mode.test (yup::FilterMode::lowshelf)
                || mode.test (yup::FilterMode::highshelf);
        tauSamples = std::max (1.0, sampleRate * static_cast<double> (smoothMs) * 0.001);
        for (auto& f : filters)
        {
            f.setTopology (yup::Biquad<float>::Topology::transposedDirectFormII);
            f.prepare (sampleRate, 1);
        }
        snap();
    }

    void setTarget (float hz, float q, float gainDb) noexcept
    {
        const double lh = std::log (std::clamp (static_cast<double> (hz), 5.0, 0.49 * sr));
        const double lq = std::log (std::clamp (static_cast<double> (q), 0.05, 50.0));
        const double g = static_cast<double> (gainDb);
        if (lh != tHz || lq != tQ || g != tGain)
        {
            tHz = lh;
            tQ = lq;
            tGain = g;
            settled = false;
        }
    }

    /** Jump to the targets and clear the filter state. */
    void snap() noexcept
    {
        cHz = tHz;
        cQ = tQ;
        cGain = tGain;
        settled = true;
        design();
        reset();
    }

    void reset() noexcept
    {
        for (int ch = 0; ch < maxPortChannels; ++ch)
        {
            filters[ch].reset();
            idle[ch] = false;
        }
    }

    /** Moves the smoothed values on by n samples and redesigns if they changed. */
    void advance (int n) noexcept
    {
        if (settled)
            return;
        const double k = 1.0 - std::exp (-static_cast<double> (n) / tauSamples);
        cHz += (tHz - cHz) * k;
        cQ += (tQ - cQ) * k;
        cGain += (tGain - cGain) * k;
        if (std::abs (tHz - cHz) < 1.0e-5 && std::abs (tQ - cQ) < 1.0e-5 && std::abs (tGain - cGain) < 1.0e-4)
        {
            cHz = tHz;
            cQ = tQ;
            cGain = tGain;
            settled = true;
        }
        design();
    }

    bool isIdentity() const noexcept { return gainType && settled && cGain == 0.0; }

    void process (int ch, float* data, int n) noexcept
    {
        if (isIdentity())
        {
            idle[ch] = true;
            return;
        }
        if (idle[ch])
        {
            filters[ch].reset();
            idle[ch] = false;
        }
        filters[ch].processBlock (data, data, n);
    }

    /** Magnitude of the current coefficients at hz (for tests and the UI). */
    double magnitudeAt (double hz) const { return filters[0].getMagnitudeResponse (hz); }

private:
    void design() noexcept
    {
        const auto c = yup::FilterDesigner<double>::designRbj (mode, std::exp (cHz), std::exp (cQ), cGain, sr);
        for (auto& f : filters)
            f.setCoefficients (c);
    }

    double sr = 48000.0, tauSamples = 960.0;
    yup::FilterModeType mode = yup::FilterMode::peak;
    bool gainType = true;
    double tHz = std::log (1000.0), tQ = 0.0, tGain = 0.0;
    double cHz = std::log (1000.0), cQ = 0.0, cGain = 0.0;
    bool settled = true;
    yup::Biquad<float> filters[maxPortChannels];
    bool idle[maxPortChannels] {};
};

/** Butterworth high- or low-pass, 12 or 24 dB/oct, with smoothed on/off and slope
    (both are crossfades, so switching never clicks). */
class PassFilter
{
public:
    static constexpr int maxSub = 16;

    void prepare (double sampleRate, bool isHighPass)
    {
        const auto m = isHighPass ? yup::FilterMode::highpass : yup::FilterMode::lowpass;
        s12.prepare (sampleRate, m);
        s24a.prepare (sampleRate, m);
        s24b.prepare (sampleRate, m);
        enable.prepare (sampleRate, 20.0f);
        slope.prepare (sampleRate, 20.0f);
    }

    void setTarget (bool on, float hz, bool is24) noexcept
    {
        s12.setTarget (hz, 0.70710678f, 0.0f);
        s24a.setTarget (hz, 0.54119610f, 0.0f);
        s24b.setTarget (hz, 1.30656296f, 0.0f);
        enable.setTarget (on ? 1.0f : 0.0f);
        slope.setTarget (is24 ? 1.0f : 0.0f);
    }

    void snap() noexcept
    {
        s12.snap();
        s24a.snap();
        s24b.snap();
        enable.reset (enable.getTarget());
        slope.reset (slope.getTarget());
    }

    void reset() noexcept
    {
        s12.reset();
        s24a.reset();
        s24b.reset();
    }

    /** Advances smoothing by n (<= maxSub) samples; call once per sub-block before process(). */
    void advance (int n) noexcept
    {
        s12.advance (n);
        s24a.advance (n);
        s24b.advance (n);
        active = enable.isSmoothing() || enable.getCurrent() > 0.0f;
        if (! active)
        {
            slope.reset (slope.getTarget());
            if (! wasIdle)
                reset();
            wasIdle = true;
            return;
        }
        wasIdle = false;
        for (int i = 0; i < n; ++i)
        {
            enableValues[i] = enable.next();
            slopeValues[i] = slope.next();
        }
    }

    void process (int ch, float* data, int n) noexcept
    {
        if (! active)
            return;
        float a[maxSub], b[maxSub];
        std::copy (data, data + n, a);
        std::copy (data, data + n, b);
        s12.process (ch, a, n);
        s24a.process (ch, b, n);
        s24b.process (ch, b, n);
        for (int i = 0; i < n; ++i)
        {
            const float filtered = a[i] + (b[i] - a[i]) * slopeValues[i];
            data[i] += (filtered - data[i]) * enableValues[i];
        }
    }

private:
    RbjBand s12, s24a, s24b;
    LinearSmoother enable, slope;
    float enableValues[maxSub] {}, slopeValues[maxSub] {};
    bool active = false, wasIdle = true;
};

} // namespace tubarig
