// SPDX-License-Identifier: GPL-2.0-or-later
// Dattorro plate (JAES 1997), as laid out in Beltrán et al., "Matlab Implementation of
// Reverberation Algorithms", DAFx-99 §3 and Table 1. Ported from sousa_fx_generator's
// rev_plate_dattorro (revision 3): bandwidth lowpass -> four input allpasses -> two
// cross-coupled tank halves (modulated allpass -> delay -> damping -> decay -> allpass ->
// delay -> decay), read by seven output taps per side. The decay gain is solved from the
// half-loop length, so decay_s is a true RT60.
//
// Differences from that port: predelay, mix and output gain live in ReverbBlock; buffers are
// sized in prepare() for the actual rate; the wobble allpass read uses Hermite cubic.
#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace tubarig
{

class PlateCore
{
public:
    struct Params
    {
        double decayS = 2.5, dampHz = 6000.0, width = 1.0, diffuse = 0.65, wobbleMs = 0.8, wobbleHz = 0.35;
    };

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        const double scale = sr / 29761.0;
        auto len = [scale] (double samplesAt29k) { return std::max (4, static_cast<int> (std::floor (samplesAt29k * scale + 0.5))); };

        const int inLens[4] = { len (142), len (107), len (379), len (277) };
        for (int s = 0; s < 4; ++s)
            for (int ch = 0; ch < 2; ++ch)
                inAp[ch][s].allocate (inLens[s]);

        baseA = 672.0 * scale;
        baseB = 908.0 * scale;
        const int apMax = static_cast<int> (std::ceil (std::max (baseA, baseB) + 3.0 * 0.001 * sr)) + 8;
        tankAp[0].allocate (apMax);
        tankAp[1].allocate (apMax);

        const int t1[2] = { len (4453), len (4217) }, t2[2] = { len (1800), len (2656) }, t3[2] = { len (3720), len (3163) };
        for (int h = 0; h < 2; ++h)
        {
            t1Line[h].allocate (t1[h]);
            t2Line[h].allocate (t2[h]);
            t3Line[h].allocate (t3[h]);
        }
        halfSeconds = (0.5 * (t1[0] + t2[0] + t3[0] + t1[1] + t2[1] + t3[1]) + baseA + baseB + 1.0) / sr;

        const double taps[14] = { 266, 2974, 1913, 1996, 1990, 187, 1066, 353, 3627, 1228, 2673, 2111, 335, 121 };
        for (int i = 0; i < 14; ++i)
            tap[i] = len (taps[i]);

        smoothK = 1.0 - std::exp (-1.0 / (0.02 * sr));
        started = false;
        reset();
    }

    void reset() noexcept
    {
        for (auto& row : inAp)
            for (auto& ap : row)
                ap.clear();
        for (int h = 0; h < 2; ++h)
        {
            tankAp[h].clear();
            t1Line[h].clear();
            t2Line[h].clear();
            t3Line[h].clear();
            bw[h] = damp[h] = xfb[h] = 0.0;
        }
        wobblePhase = 0.0;
    }

    void setParams (const Params& p) noexcept
    {
        tDiffuse = 0.40 + 0.35 * std::clamp (p.diffuse, 0.0, 1.0);
        tDecay = std::clamp (std::exp (-3.4538776 * halfSeconds / std::clamp (p.decayS, 0.8, 20.0)), 0.0, 0.97);
        tDamp = 1.0 - std::exp (-2.0 * pi * std::clamp (p.dampHz, 200.0, sr * 0.45) / sr);
        tWobble = std::clamp (p.wobbleMs, 0.0, 3.0) * 0.001 * sr;
        tWidth = std::clamp (p.width, 0.0, 1.0);
        wobbleInc = std::clamp (p.wobbleHz, 0.01, 5.0) / sr;
        if (! started)
        {
            started = true;
            gDiffuse = tDiffuse;
            gDecay = tDecay;
            gDamp = tDamp;
            gWobble = tWobble;
            gWidth = tWidth;
        }
    }

    /** inL/inR -> wetL/wetR (100 % wet). */
    void process (const float* inL, const float* inR, float* outL, float* outR, int n) noexcept
    {
        for (int i = 0; i < n; ++i)
        {
            gDiffuse += (tDiffuse - gDiffuse) * smoothK;
            gDecay += (tDecay - gDecay) * smoothK;
            gDamp += (tDamp - gDamp) * smoothK;
            gWobble += (tWobble - gWobble) * smoothK;
            gWidth += (tWidth - gWidth) * smoothK;

            // Bandwidth lowpass (Dattorro's 0.9995) and input diffusion
            const double x[2] = { static_cast<double> (inL[i]), static_cast<double> (inR[i]) };
            double diff[2];
            for (int ch = 0; ch < 2; ++ch)
            {
                bw[ch] += 0.9995 * (x[ch] - bw[ch]);
                double v = bw[ch];
                for (auto& ap : inAp[ch])
                    v = ap.allpass (v, gDiffuse);
                diff[ch] = v;
            }

            // Wobble on the decay-diffusion-1 allpasses; right half a quarter cycle behind
            wobblePhase += wobbleInc;
            if (wobblePhase >= 1.0)
                wobblePhase -= 1.0;
            const double apLen[2] = { baseA + std::sin (2.0 * pi * wobblePhase) * gWobble,
                                      baseB + std::sin (2.0 * pi * (wobblePhase + 0.25)) * gWobble };

            double tail[2];
            for (int h = 0; h < 2; ++h)
            {
                const double a = diff[h] + xfb[h];
                const double yA = tankAp[h].modulatedAllpass (a, std::max (4.0, apLen[h]), -0.7);
                const double d = t1Line[h].pushPop (yA);
                damp[h] += gDamp * (d - damp[h]);
                const double yB = t2Line[h].allpassInternal (damp[h] * gDecay, 0.5);
                tail[h] = t3Line[h].pushPop (yB);
            }

            // Output taps, DAFx-99 Table 1: tap k = the value written k samples before this one
            const double rawL = t1Line[1].tapBack (tap[0]) + t1Line[1].tapBack (tap[1]) - t2Line[1].tapBack (tap[2])
                              + t3Line[1].tapBack (tap[3]) - t1Line[0].tapBack (tap[4]) - t2Line[0].tapBack (tap[5])
                              - t3Line[0].tapBack (tap[6]);
            const double rawR = t1Line[0].tapBack (tap[7]) + t1Line[0].tapBack (tap[8]) - t2Line[0].tapBack (tap[9])
                              + t3Line[0].tapBack (tap[10]) - t1Line[1].tapBack (tap[11]) - t2Line[1].tapBack (tap[12])
                              - t3Line[1].tapBack (tap[13]);

            xfb[0] = tail[1] * gDecay;
            xfb[1] = tail[0] * gDecay;

            const double gHalf = gDecay * gDecay;
            const double norm = 0.28 * std::sqrt (std::max (1.0 - gHalf * gHalf, 0.0001));
            const double wl = rawL * norm, wr = rawR * norm;
            const double mid = 0.5 * (wl + wr), side = 0.5 * (wl - wr) * gWidth;
            outL[i] = static_cast<float> (mid + side);
            outR[i] = static_cast<float> (mid - side);
        }

        for (auto& v : xfb)
            if (std::abs (v) < 1.0e-30)
                v = 0.0;
    }

private:
    static constexpr double pi = 3.141592653589793;

    /** Circular double buffer of a fixed delay length (plus headroom for modulation). */
    class Line
    {
    public:
        void allocate (int delaySamples)
        {
            length = delaySamples;
            int size = 8;
            while (size < delaySamples + 8)
                size <<= 1;
            mask = size - 1;
            buf.assign (static_cast<std::size_t> (size), 0.0);
            pos = 0;
        }
        void clear() noexcept
        {
            std::fill (buf.begin(), buf.end(), 0.0);
            pos = 0;
        }
        double at (int back) const noexcept { return buf[static_cast<std::size_t> ((pos - back) & mask)]; }

        /** Value written `back` samples before the most recent write. */
        double tapBack (int back) const noexcept { return at (back + 1); }

        /** Plain delay of `length` samples. */
        double pushPop (double x) noexcept
        {
            const double y = at (length);
            write (x);
            return y;
        }

        /** Schroeder allpass, integer length: v = x + g*z, y = z - g*v. */
        double allpass (double x, double g) noexcept
        {
            const double z = at (length);
            const double v = x + g * z;
            write (v);
            return z - g * v;
        }

        /** Dattorro's decay-diffusion-2 form: v = x + g*z stored, y = z - g*v. */
        double allpassInternal (double x, double g) noexcept { return allpass (x, g); }

        /** Allpass with a fractional (Hermite) length; coefficient g as in v = x - g*z. */
        double modulatedAllpass (double x, double delay, double g) noexcept
        {
            const double p = static_cast<double> (pos) - delay;
            const double whole = std::floor (p);
            const double t = p - whole;
            const int i = static_cast<int> (whole);
            auto s = [this] (int k) { return buf[static_cast<std::size_t> (k & mask)]; };
            const double xm1 = s (i - 1), x0 = s (i), x1 = s (i + 1), x2 = s (i + 2);
            const double c1 = 0.5 * (x1 - xm1);
            const double c2 = xm1 - 2.5 * x0 + 2.0 * x1 - 0.5 * x2;
            const double c3 = 0.5 * (x2 - xm1) + 1.5 * (x0 - x1);
            const double z = ((c3 * t + c2) * t + c1) * t + x0;
            const double v = x + g * z;
            write (v);
            return z - g * v;
        }

    private:
        void write (double v) noexcept
        {
            buf[static_cast<std::size_t> (pos)] = v;
            pos = (pos + 1) & mask;
        }

        std::vector<double> buf;
        int length = 1, mask = 7, pos = 0;
    };

    double sr = 48000.0, baseA = 1000.0, baseB = 1400.0, halfSeconds = 0.5, smoothK = 0.0, wobblePhase = 0.0, wobbleInc = 0.0;
    double tDiffuse = 0.6, tDecay = 0.5, tDamp = 0.5, tWobble = 0.0, tWidth = 1.0;
    double gDiffuse = 0.6, gDecay = 0.5, gDamp = 0.5, gWobble = 0.0, gWidth = 1.0;
    bool started = false;
    Line inAp[2][4], tankAp[2], t1Line[2], t2Line[2], t3Line[2];
    double bw[2] {}, damp[2] {}, xfb[2] {};
    int tap[14] {};
};

} // namespace tubarig
