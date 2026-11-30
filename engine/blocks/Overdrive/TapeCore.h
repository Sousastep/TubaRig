// SPDX-License-Identifier: GPL-2.0-or-later AND MIT
// Tape: a port of Airwindows ToTape9 by Chris Johnson.
//
//   Copyright (c) 2018 Chris Johnson (airwindows). MIT License:
//   Permission is hereby granted, free of charge, to any person obtaining a copy of this
//   software and associated documentation files (the "Software"), to deal in the Software
//   without restriction, including without limitation the rights to use, copy, modify, merge,
//   publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons
//   to whom the Software is furnished to do so, subject to the following conditions: The above
//   copyright notice and this permission notice shall be included in all copies or substantial
//   portions of the Software. THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
//   EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS
//   FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT
//   HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF
//   CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE
//   USE OR OTHER DEALINGS IN THE SOFTWARE.
//
// Stages, in order: input gain, "Dubly" encode, flutter, bias, hysteresis, TapeHack2, head
// bump, Dubly decode, output gain, ClipOnly3. Knobs are mapped as in sousa_fx_generator's
// ToTape9 port (input_db, tilt, shape, flutter ms/Hz, bias, head bump, head Hz, output_db).
//
// Changes from the original: each channel runs independently (the original cross-couples the
// flutter random walk of L and R); the flutter line is always written, so flutter depth 0 is
// exact and turning it up never reads stale samples; input/output gain and flutter depth are
// smoothed per sample, the other knobs once per block; the final 32-bit dither and the
// denormal guard are left out (the engine runs with denormals flushed).
#pragma once

#include "engine/core/ChannelBuffer.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace tubarig
{

class TapeCore
{
public:
    static constexpr double maxFlutterMs = 10.0;

    void prepare (double oversampledRate)
    {
        sr = oversampledRate;
        overallscale = sr / 44100.0;
        spacing = std::clamp (static_cast<int> (std::floor (overallscale)), 1, 16);
        slewsing = std::clamp (static_cast<int> (std::floor (overallscale * 2.0)), 2, 32);
        flutSize = static_cast<int> (std::ceil (2.0 * maxFlutterMs * 0.001 * sr)) + 4;
        for (auto& c : chans)
            c.d.assign (static_cast<std::size_t> (flutSize), 0.0);
        kSmooth = 1.0 - std::exp (-1.0 / (0.02 * sr));
        started = false;
        reset();
    }

    void reset() noexcept
    {
        std::uint32_t seed = 0x9E3779B9u;
        for (auto& c : chans)
        {
            c.resetState();
            std::fill (c.d.begin(), c.d.end(), 0.0);
            c.fpd = seed;
            seed = seed * 1664525u + 1013904223u;
            if (c.fpd < 16386u)
                c.fpd += 16386u;
        }
    }

    struct Params
    {
        double inputDb = 0.0, tiltPct = 0.0, shapePct = 0.0, flutterMs = 0.0177, flutterHz = 17.6,
               biasPct = 0.0, headBumpPct = 50.0, headHz = 68.75, outputDb = 0.0;
    };

    /** Once per block, before process(). nOversampled = the block length at this rate. */
    void setParams (const Params& p, int nOversampled) noexcept
    {
        if (! started)
        {
            started = true;
            knobs = p;
            inGain = targetIn (p);
            outGain = targetOut (p);
            flutDepth = targetDepth (p);
        }
        // Block-rate one-pole smoothing (~20 ms) of the knobs that only set coefficients
        const double k = 1.0 - std::exp (-static_cast<double> (nOversampled) / (0.02 * sr));
        auto glide = [k] (double& v, double t) { v += (t - v) * k; };
        glide (knobs.tiltPct, p.tiltPct);
        glide (knobs.shapePct, p.shapePct);
        glide (knobs.biasPct, p.biasPct);
        glide (knobs.headBumpPct, p.headBumpPct);
        glide (knobs.headHz, p.headHz);
        glide (knobs.flutterHz, p.flutterHz);
        inTarget = targetIn (p);
        outTarget = targetOut (p);
        depthTarget = targetDepth (p);

        const double B = 0.5 + knobs.tiltPct / 200.0;
        const double C = 0.5 + knobs.shapePct / 200.0;
        dublyAmount = B * 2.0;
        outlyAmount = std::max ((1.0 - B) * -2.0, -1.0);
        iirEncFreq = (1.0 - C) / overallscale;
        iirDecFreq = C / overallscale;
        flutFrequency = 2.0 * pi * std::clamp (knobs.flutterHz, 0.01, 140.0) / sr;

        bias = std::clamp (knobs.biasPct / 100.0, -1.0, 1.0);
        underBias = (std::pow (bias, 4.0) * 0.25) / overallscale;
        double overBias = std::pow (1.0 - bias, 3.0) / overallscale;
        if (bias > 0.0)
            underBias = 0.0;
        if (bias < 0.0)
            overBias = 1.0 / overallscale;
        for (int x = numBiasStages - 1; x >= 0; --x)  // threshold9 = overBias, each earlier stage * phi
        {
            threshold[x] = overBias;
            overBias *= 1.618033988749894848204586;
        }

        const double G = std::clamp (knobs.headBumpPct / 100.0, 0.0, 1.0);
        headBumpDrive = (G * 0.1) / overallscale;
        headBumpMix = G * 0.5;
        designBandpass (hdbA, std::clamp (knobs.headHz, 25.0, 200.0) / sr);
        designBandpass (hdbB, std::clamp (knobs.headHz, 25.0, 200.0) / sr * 0.9375);
    }

    /** In place, at the oversampled rate. */
    void process (float* const* channels, int numChannels, int n) noexcept
    {
        for (int i = 0; i < n; ++i)
        {
            inGain += (inTarget - inGain) * kSmooth;
            outGain += (outTarget - outGain) * kSmooth;
            flutDepth += (depthTarget - flutDepth) * kSmooth;
            for (int ch = 0; ch < numChannels; ++ch)
                channels[ch][i] = static_cast<float> (tick (chans[ch], static_cast<double> (channels[ch][i])));
        }
    }

private:
    static constexpr double pi = 3.14159265358979323846;
    static constexpr int numBiasStages = 9;

    struct Channel
    {
        double iirEnc, iirDec, compEnc, compDec, avgEnc, avgDec;
        std::vector<double> d;
        double sweep, nextmax;
        int gcount;
        double biasPrev[numBiasStages];
        double hysteresis, headBump;
        double hdbA1, hdbA2, hdbB1, hdbB2;
        double avg32[33], avg16[17], avg8[9], avg4[5], avg2[3];
        double post32[33], post16[17], post8[9], post4[5], post2[3];
        double lastDark;
        int avgPos;
        double lastSample, intermediate[18], slew[34];
        bool wasPosClip, wasNegClip;
        std::uint32_t fpd = 17;

        void resetState() noexcept
        {
            iirEnc = iirDec = 0.0;
            compEnc = compDec = 1.0;
            avgEnc = avgDec = 0.0;
            sweep = pi;
            nextmax = 0.5;
            gcount = 0;
            std::fill (std::begin (biasPrev), std::end (biasPrev), 0.0);
            hysteresis = headBump = 0.0;
            hdbA1 = hdbA2 = hdbB1 = hdbB2 = 0.0;
            for (auto* a : { avg32, post32 }) std::fill (a, a + 33, 0.0);
            for (auto* a : { avg16, post16 }) std::fill (a, a + 17, 0.0);
            for (auto* a : { avg8, post8 }) std::fill (a, a + 9, 0.0);
            for (auto* a : { avg4, post4 }) std::fill (a, a + 5, 0.0);
            for (auto* a : { avg2, post2 }) std::fill (a, a + 3, 0.0);
            lastDark = 0.0;
            avgPos = 0;
            lastSample = 0.0;
            std::fill (std::begin (intermediate), std::end (intermediate), 0.0);
            std::fill (std::begin (slew), std::end (slew), 0.0);
            wasPosClip = wasNegClip = false;
        }
    };

    struct Bandpass { double a0 = 0.0, a2 = 0.0, b1 = 0.0, b2 = 0.0; };  // a1 = 0

    static void designBandpass (Bandpass& f, double normFreq) noexcept
    {
        constexpr double reso = 0.618033988749894848204586;
        const double K = std::tan (pi * normFreq);
        const double norm = 1.0 / (1.0 + K / reso + K * K);
        f.a0 = K / reso * norm;
        f.a2 = -f.a0;
        f.b1 = 2.0 * (K * K - 1.0) * norm;
        f.b2 = (1.0 - K / reso + K * K) * norm;
    }

    static double dbToGainD (double db) noexcept { return std::pow (10.0, db * 0.05); }
    static double targetIn (const Params& p) noexcept { return dbToGainD (std::clamp (p.inputDb, -24.0, 36.0)); }
    static double targetOut (const Params& p) noexcept { return dbToGainD (std::clamp (p.outputDb, -24.0, 6.0)); }
    double targetDepth (const Params& p) const noexcept { return std::clamp (p.flutterMs, 0.0, maxFlutterMs) * 0.001 * sr; }

    static void xorshift (std::uint32_t& s) noexcept
    {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
    }

    /** Box average of the last `len` values, as TapeHack2's cascade of 32/16/8/4/2. */
    static double boxAverage (double* ring, int len, int pos, double x) noexcept
    {
        ring[pos % len] = x;
        double sum = 0.0;
        for (int k = 0; k < len; ++k)
            sum += ring[k];
        return sum / len;
    }

    double darken (Channel& c, double x, bool post) const noexcept
    {
        if (slewsing > 31) x = boxAverage (post ? c.post32 : c.avg32, 32, c.avgPos, x);
        if (slewsing > 15) x = boxAverage (post ? c.post16 : c.avg16, 16, c.avgPos, x);
        if (slewsing > 7) x = boxAverage (post ? c.post8 : c.avg8, 8, c.avgPos, x);
        if (slewsing > 3) x = boxAverage (post ? c.post4 : c.avg4, 4, c.avgPos, x);
        if (slewsing > 1) x = boxAverage (post ? c.post2 : c.avg2, 2, c.avgPos, x);
        return x;
    }

    static double dublyHigh (double x, double& iir, double& avg, double freq, double k1, double k2) noexcept
    {
        iir = (iir * (1.0 - freq)) + (x * freq);
        double highPart = (x - iir) * k1;
        highPart += avg;
        avg = (x - iir) * k2;
        return std::clamp (highPart, -1.0, 1.0);
    }

    static double dublyAmountFor (double highPart, double& comp, double freq) noexcept
    {
        double dubly = std::abs (highPart);
        const double adjust = std::log (1.0 + (255.0 * dubly)) / 2.40823996531;
        if (adjust > 0.0)
            dubly /= adjust;
        comp = (comp * (1.0 - freq)) + (dubly * freq);
        return highPart * comp;
    }

    double tick (Channel& c, double s) noexcept
    {
        s *= inGain;

        // Dubly encode
        {
            const double highPart = dublyHigh (s, c.iirEnc, c.avgEnc, iirEncFreq, 2.848, 1.152);
            if (std::abs (highPart) > 0.0)
                s += dublyAmountFor (highPart, c.compEnc, iirEncFreq) * dublyAmount;
        }

        // Flutter (always written; depth 0 reads the sample just written)
        {
            if (c.gcount < 0 || c.gcount > flutSize - 1)
                c.gcount = flutSize - 1;
            c.d[static_cast<std::size_t> (c.gcount)] = s;
            int count = c.gcount;
            const double offset = flutDepth + (flutDepth * std::sin (c.sweep));
            c.sweep += c.nextmax * flutFrequency;
            if (c.sweep > (pi * 2.0))
            {
                c.sweep -= pi * 2.0;
                const double flutA = 0.24 + (c.fpd / static_cast<double> (UINT32_MAX) * 0.74);
                xorshift (c.fpd);
                const double flutB = 0.24 + (c.fpd / static_cast<double> (UINT32_MAX) * 0.74);
                const double ref = std::sin (c.sweep + c.nextmax);
                c.nextmax = std::abs (flutA - ref) < std::abs (flutB - ref) ? flutA : flutB;
            }
            const double whole = std::floor (offset);
            const double frac = offset - whole;
            count += static_cast<int> (whole);
            auto at = [&] (int idx) { return c.d[static_cast<std::size_t> (idx >= flutSize ? idx - flutSize : idx)]; };
            s = at (count) * (1.0 - frac) + at (count + 1) * frac;
            c.gcount--;
        }

        // Bias
        if (std::abs (bias) > 0.001)
        {
            for (int x = 0; x < numBiasStages; ++x)
            {
                const double prev = c.biasPrev[x];
                if (underBias > 0.0)
                {
                    const double stuck = std::abs (s - (prev / 0.975)) / underBias;
                    if (stuck < 1.0)
                        s = (s * stuck) + ((prev / 0.975) * (1.0 - stuck));
                }
                if ((s - prev) > threshold[x]) s = prev + threshold[x];
                if (-(s - prev) > threshold[x]) s = prev - threshold[x];
                c.biasPrev[x] = s * 0.975;
            }
        }

        // Tiny hysteresis
        {
            const double apply = (1.0 - std::abs (s)) * (1.0 - std::abs (s)) * 0.012;
            c.hysteresis = std::clamp (c.hysteresis + (s * std::abs (s)), -0.011449, 0.011449) * 0.999;
            s += c.hysteresis * apply;
        }

        // TapeHack2: slew-dependent darkening around the TapeHack sine-ish saturator
        if (c.avgPos > 31)
            c.avgPos = 0;
        double dark = darken (c, s, false);
        double avgSlew = std::min (std::abs (c.lastDark - s) * 0.12 * overallscale, 1.0);
        avgSlew = 1.0 - (1.0 - avgSlew * 1.0 - avgSlew);
        s = (s * (1.0 - avgSlew)) + (dark * avgSlew);
        c.lastDark = dark;

        s = std::clamp (s, -2.305929007734908, 2.305929007734908);
        {
            const double addtwo = s * s;
            double empower = s * addtwo;
            s -= empower / 6.0;
            empower *= addtwo;
            s += empower / 69.0;
            empower *= addtwo;
            s -= empower / 2530.08;
            empower *= addtwo;
            s += empower / 224985.6;
            empower *= addtwo;
            s -= empower / 9979200.0;
        }

        dark = darken (c, s, true);
        c.avgPos++;
        s = (s * (1.0 - avgSlew)) + (dark * avgSlew);

        // Head bump
        double headBumpSample = 0.0;
        if (headBumpMix > 0.0)
        {
            c.headBump += s * headBumpDrive;
            c.headBump -= c.headBump * c.headBump * c.headBump * (0.0618 / std::sqrt (overallscale));
            const double biq = (c.headBump * hdbA.a0) + c.hdbA1;
            c.hdbA1 = -(biq * hdbA.b1) + c.hdbA2;
            c.hdbA2 = (c.headBump * hdbA.a2) - (biq * hdbA.b2);
            headBumpSample = (biq * hdbB.a0) + c.hdbB1;
            c.hdbB1 = -(headBumpSample * hdbB.b1) + c.hdbB2;
            c.hdbB2 = (biq * hdbB.a2) - (headBumpSample * hdbB.b2);
        }
        s += headBumpSample * headBumpMix;

        // Dubly decode
        {
            const double highPart = dublyHigh (s, c.iirDec, c.avgDec, iirDecFreq, 2.628, 1.372);
            if (std::abs (highPart) > 0.0)
                s += dublyAmountFor (highPart, c.compDec, iirDecFreq) * outlyAmount;
        }

        s *= outGain;

        // ClipOnly3
        {
            constexpr double ceiling = 0.9085097;
            double noise = 1.0 - ((static_cast<double> (c.fpd) / UINT32_MAX) * 0.076);
            if (c.wasPosClip)
            {
                if (s < c.lastSample) c.lastSample = (ceiling * noise) + (s * (1.0 - noise));
                else c.lastSample = 0.94;
            }
            c.wasPosClip = false;
            if (s > ceiling)
            {
                c.wasPosClip = true;
                s = (ceiling * noise) + (c.lastSample * (1.0 - noise));
            }
            if (c.wasNegClip)
            {
                if (s > c.lastSample) c.lastSample = (-ceiling * noise) + (s * (1.0 - noise));
                else c.lastSample = -0.94;
            }
            c.wasNegClip = false;
            if (s < -ceiling)
            {
                c.wasNegClip = true;
                s = (-ceiling * noise) + (c.lastSample * (1.0 - noise));
            }
            c.slew[spacing * 2] = std::abs (c.lastSample - s);
            for (int x = spacing * 2; x > 0; x--)
                c.slew[x - 1] = c.slew[x];
            c.intermediate[spacing] = s;
            s = c.lastSample;  // latency is however many samples equal one 44.1k sample
            for (int x = spacing; x > 0; x--)
                c.intermediate[x - 1] = c.intermediate[x];
            c.lastSample = c.intermediate[0];
            if (c.wasPosClip || c.wasNegClip)
            {
                for (int x = spacing; x > 0; x--)
                    c.lastSample += c.intermediate[x];
                c.lastSample /= spacing;
            }
            double finalSlew = 0.0;
            for (int x = spacing * 2; x >= 0; x--)
                finalSlew = std::max (finalSlew, c.slew[x]);
            const double postclip = 0.94 / (1.0 + (finalSlew * 1.3986013));
            s = std::clamp (s, -postclip, postclip);
        }

        xorshift (c.fpd);  // the original advances its generator in the final dither
        return s;
    }

    double sr = 192000.0, overallscale = 4.35, kSmooth = 0.0;
    int spacing = 4, slewsing = 8, flutSize = 1000;
    bool started = false;
    Params knobs;
    double inGain = 1.0, outGain = 1.0, flutDepth = 0.0, inTarget = 1.0, outTarget = 1.0, depthTarget = 0.0;
    double dublyAmount = 1.0, outlyAmount = -1.0, iirEncFreq = 0.1, iirDecFreq = 0.1, flutFrequency = 0.0;
    double bias = 0.0, underBias = 0.0, threshold[numBiasStages] {};
    double headBumpDrive = 0.0, headBumpMix = 0.0;
    Bandpass hdbA, hdbB;
    Channel chans[maxPortChannels];
};

} // namespace tubarig
