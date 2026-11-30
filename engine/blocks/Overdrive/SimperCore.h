// SPDX-License-Identifier: GPL-2.0-or-later
// Op-amp overdrive with antiparallel diodes in the feedback loop, solved exactly every sample.
// Ported from sousa_fx_generator's simper_overdrive (circuit from a lecture by Andrew Simper
// (Cytomic), gen~ implementation by quails, solver hardening by sousastep). Yeh, Abel & Smith,
// DAFx-07 §4.2; Albertini, Bernardini & Sarti, JAES 2021 §7.2.
//
// Differences from that port: the tone lowpass and dry/wet mix live in OverdriveBlock, the
// output trim is the block's common trim_out, and it runs oversampled (OverdriveBlock), as
// the gen~ original did.
#pragma once

#include "engine/core/ChannelBuffer.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

class SimperCore
{
public:
    void prepare (double oversampledRate)
    {
        sr = oversampledRate;
        kSmooth = 1.0 - std::exp (-1.0 / (0.02 * sr));
        lastDrive = lastGain = lastTight = lastAsym = -999.0;
        started = false;
        reset();
    }

    void reset() noexcept
    {
        for (int ch = 0; ch < maxPortChannels; ++ch)
            hpZ[ch] = dcZ[ch] = vdPrev[ch] = 0.0;
    }

    /** driveDb -24..36, gainDb 0..40, tightHz 10..1000, asymPct 0..100. */
    void setParams (double driveDb, double gainDb, double tightHz, double asymPct) noexcept
    {
        driveDb = std::clamp (driveDb, -24.0, 36.0);
        gainDb = std::clamp (gainDb, 0.0, 40.0);
        tightHz = std::clamp (tightHz, 10.0, 1000.0);
        asymPct = std::clamp (asymPct, 0.0, 100.0);

        n2 = 1.0 + asymPct * 0.01;
        gF = 1.0 / (std::max (dbToGainD (gainDb) - 1.0, 0.01) * R1);
        driveTarget = dbToGainD (driveDb);

        const double gHp = std::tan (pi * std::min (tightHz, sr * 0.45) / sr);
        ggHp = gHp / (1.0 + gHp);
        const double gDc = std::tan (pi * 10.0 / sr);
        ggDc = gDc / (1.0 + gDc);

        // Level matching: static solve at the reference level, only when something changed
        if (driveDb != lastDrive || gainDb != lastGain || tightHz != lastTight || asymPct != lastAsym)
        {
            lastDrive = driveDb;
            lastGain = gainDb;
            lastTight = tightHz;
            lastAsym = asymPct;
            const double aRef = aRefLevel * driveTarget;
            const double hpMag = fRef / std::sqrt (fRef * fRef + tightHz * tightHz);
            const double iRef = aRef * hpMag / R1;
            const double vdP = diodeSolve (iRef, 0.0, 60);
            const double vdN = diodeSolve (-iRef, 0.0, 60);
            const double peakOut = 0.5 * (railClip (aRef + vdP) - railClip (-aRef + vdN));
            makeupTarget = aRefLevel / std::max (peakOut, 1.0e-6);
        }

        if (! started)
        {
            started = true;
            sDrive = driveTarget;
            sMakeup = makeupTarget;
        }
    }

    /** In place, at the oversampled rate. */
    void process (float* const* channels, int numChannels, int n) noexcept
    {
        for (int i = 0; i < n; ++i)
        {
            sDrive += (driveTarget - sDrive) * kSmooth;
            sMakeup += (makeupTarget - sMakeup) * kSmooth;

            for (int ch = 0; ch < numChannels; ++ch)
            {
                const double v = static_cast<double> (channels[ch][i]) * sDrive;

                // Ground-leg current through R1, high-passed by C1
                const double iLeg = (v - lp1 (hpZ[ch], v, ggHp)) / R1;

                double vd = diodeSolve (iLeg, vdPrev[ch], 20);
                if (! (std::abs (vd) < 10.0))
                    vd = 0.0;
                vdPrev[ch] = vd;

                double wet = railClip (v + vd) * sMakeup;
                wet -= lp1 (dcZ[ch], wet, ggDc);  // output coupling cap; asym makes DC
                channels[ch][i] = static_cast<float> (wet);
            }
        }
    }

private:
    static constexpr double pi = 3.141592653589793;
    static constexpr double R1 = 10000.0;
    static constexpr double aRefLevel = 0.25;  // -12 dBFS
    static constexpr double fRef = 200.0;

    static double dbToGainD (double db) noexcept { return std::pow (10.0, db * 0.05); }

    /** TPT one-pole lowpass; gg = g / (1 + g). */
    static double lp1 (double& z, double x, double gg) noexcept
    {
        const double v = (x - z) * gg;
        const double y = v + z;
        z = y + v;
        return y;
    }

    /** Solves vd*gF + Is(e^(vd/(n2 Vt)) - 1) - Is(e^(-vd/Vt) - 1) = iLeg with a warm-started,
        bracketed Newton iteration (the left side is strictly increasing). */
    double diodeSolve (double iLeg, double seed, int maxIter) const noexcept
    {
        constexpr double is = 1.0e-15, vt = 0.026, vdClamp = 1.2, expClamp = 85.0, stepTol = 1.0e-12;
        const double invVt = 1.0 / vt;
        const double invVt2 = invVt / n2;
        double lo = -vdClamp, hi = vdClamp * n2;
        double vd = std::clamp (seed, lo, hi);
        double ePos = std::exp (std::clamp (vd * invVt2, -expClamp, expClamp));
        double eNeg = std::exp (std::clamp (-vd * invVt, -expClamp, expClamp));
        double f = vd * gF + is * (ePos - 1.0) - is * (eNeg - 1.0) - iLeg;
        for (int i = 0; i < maxIter; ++i)
        {
            if (f > 0.0)
                hi = vd;
            else
                lo = vd;
            const double df = gF + is * ePos * invVt2 + is * eNeg * invVt;
            double vdNew = vd - f / df;
            if (! (vdNew > lo && vdNew < hi))
                vdNew = 0.5 * (lo + hi);
            const double step = std::abs (vdNew - vd);
            vd = vdNew;
            ePos = std::exp (std::clamp (vd * invVt2, -expClamp, expClamp));
            eNeg = std::exp (std::clamp (-vd * invVt, -expClamp, expClamp));
            f = vd * gF + is * (ePos - 1.0) - is * (eNeg - 1.0) - iLeg;
            if (step < stepTol)
                break;
        }
        return vd;
    }

    /** Op-amp output swing on a 9 V supply: linear to 3.2 V, then a tanh shoulder to 4.5 V. */
    static double railClip (double v) noexcept
    {
        constexpr double rail = 4.5, knee = 3.2, span = rail - knee;
        const double a = std::abs (v);
        if (a <= knee)
            return v;
        return std::copysign (knee + span * std::tanh ((a - knee) / span), v);
    }

    double sr = 192000.0, kSmooth = 0.0;
    double n2 = 1.0, gF = 1.0e-5, ggHp = 0.0, ggDc = 0.0;
    double driveTarget = 1.0, makeupTarget = 1.0, sDrive = 1.0, sMakeup = 1.0;
    double lastDrive = -999.0, lastGain = -999.0, lastTight = -999.0, lastAsym = -999.0;
    bool started = false;
    double hpZ[maxPortChannels] {}, dcZ[maxPortChannels] {}, vdPrev[maxPortChannels] {};
};

} // namespace tubarig
