// SPDX-License-Identifier: GPL-2.0-or-later
#include "RotaryBlocks.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
constexpr double pi = 3.14159265358979323846;
constexpr double twoPi = 2.0 * pi;
constexpr auto lin = SmoothMode::linear;
constexpr auto mul = SmoothMode::multiplicative;

using modfx::onePoleCoeff;
using modfx::wrap01;
double pct (float v) { return 0.01 * static_cast<double> (v); }
double lerp (double t, double a, double b) { return a + t * (b - a); }
double slew (double seconds, double sr) { return 1.0 - std::exp (-1.0 / (seconds * sr)); }
} // namespace

//==============================================================================
std::vector<ParamSpec> LeslieRotary::paramSpecs() const
{
    return {
        { "speed", "Speed (chorale-tremolo)", 0.0f, 100.0f, 25.0f, Taper::linear, "%", lin, 20.0f, "speed" },
        { "depth", "Horn Doppler", 0.0f, 100.0f, 65.0f, Taper::linear, "%", lin, 20.0f, "depth" },
        { "dispersion", "Dispersion", 0.0f, 100.0f, 70.0f, Taper::linear, "%", lin, 20.0f, "dispersion" },
        { "am_depth", "Rotor AM", 0.0f, 100.0f, 55.0f, Taper::linear, "%", lin, 20.0f, "am_depth" },
        { "growl_db", "Growl", 0.0f, 18.0f, 4.5f, Taper::linear, "dB", lin, 20.0f, "drive" },
        { "width", "Cabinet width", 0.0f, 100.0f, 80.0f, Taper::linear, "%", lin, 20.0f, "width" },
        { "mix", "Mix", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "mix" },
    };
}

void LeslieRotary::prepareCore()
{
    for (auto& s : side)
        s.horn.prepare (static_cast<int> (0.004 * sr) + 16);
}

void LeslieRotary::resetCore() noexcept
{
    for (auto& s : side)
    {
        s.amp = {};
        s.x1 = s.x2 = {};
        s.horn.reset();
        s.treble = {};
        s.bass = {};
    }
    hornHz = 0.85 + 5.35 * pct (getParam (speed));
    drumHz = hornHz - 0.1;
    hornPh = drumPh = 0.0;
}

void LeslieRotary::tick (double xl, double xr, double, double& yl, double& yr) noexcept
{
    const double spd = pct (next (speed));
    const double dop = pct (next (depth));
    const double sdf = pct (next (dispersion));
    const double am = pct (next (amDepth)) * 0.45;
    const double growl = std::pow (10.0, 0.05 * static_cast<double> (next (growlDb)));
    const double crossMix = 1.0 - 0.65 * pct (next (width));
    const double m = pct (next (mix));

    // Motors with inertia: the horn spins up in ~0.8 s, the drum in ~2.5 s, 0.1 Hz slower
    const double target = 0.85 + 5.35 * spd;
    hornHz += (target - hornHz) * slew (0.18, sr);
    drumHz += (target - 0.1 - drumHz) * slew (0.55, sr);
    hornPh = wrap01 (hornPh + hornHz / sr);
    drumPh = wrap01 (drumPh + drumHz / sr);
    const double sinHorn[2] = { std::sin (twoPi * hornPh), -std::sin (twoPi * hornPh) };  // horn B opposite
    const double sinDrum[2] = { std::sin (twoPi * drumPh), std::cos (twoPi * drumPh) };

    const double norm = 0.25 / std::tanh (growl * 0.7 * 0.25);  // level-matched at −12 dBFS
    const double xA = onePoleCoeff (800.0, sr);
    const double centre = 0.0012 * sr, dopDepth = 0.00055 * dop * sr;
    const double x[2] = { xl, xr };
    double hornOut[2] {}, drumOut[2] {};
    for (std::size_t c = 0; c < 2; ++c)
    {
        auto& s = side[c];
        const double amp = s.amp.tick (x[c] * growl * 0.7) * norm;
        const double bassIn = s.x2.tick (s.x1.tick (amp, xA), xA);
        // Treble: the horn's Doppler tap, then a 4-stage spectral delay swept with it
        s.horn.write (amp - bassIn);
        double t = s.horn.read (std::clamp (centre + dopDepth * sinHorn[c], 2.0, static_cast<double> (s.horn.mask - 6)));
        s.horn.advance();
        const double mTreb = std::clamp (-0.75 + 0.20 * sdf * sinHorn[c], -0.96, 0.96);
        for (auto& ap : s.treble)
            t = ap.tick (t, mTreb);
        // Bass: a 3-stage spectral delay on the drum
        double bsig = bassIn;
        const double mBass = std::clamp (-0.92 + 0.04 * sdf * sinDrum[c], -0.97, -0.50);
        for (auto& ap : s.bass)
            bsig = ap.tick (bsig, mBass);
        // Loudest when the horn points at the mic (its closest, zero-Doppler point)
        hornOut[c] = t * (1.0 - am * sinHorn[c]);
        drumOut[c] = bsig * (1.0 + am * 0.7 * sinDrum[c]);
    }
    // Opposite horns cross-mix inside the cabinet; cabGain keeps coherent bass level constant
    const double cabGain = 1.11 / (1.0 + crossMix);
    const double cabL = (hornOut[0] + crossMix * hornOut[1] + drumOut[0] + crossMix * drumOut[1]) * cabGain;
    const double cabR = (hornOut[1] + crossMix * hornOut[0] + drumOut[1] + crossMix * drumOut[0]) * cabGain;
    yl = lerp (m, xl, cabL);
    yr = lerp (m, xr, cabR);
}

//==============================================================================
std::vector<ParamSpec> UnivibeRotary::paramSpecs() const
{
    return {
        { "rate_hz", "Speed", 0.2f, 7.6f, 1.35f, Taper::logarithmic, "Hz", mul, 20.0f, "rate" },
        { "depth", "Intensity", 0.0f, 100.0f, 78.0f, Taper::linear, "%", lin, 20.0f, "depth" },
        { "throb", "Throb", 0.0f, 100.0f, 75.0f, Taper::linear, "%", lin, 20.0f, "throb" },
        { "grit", "Grit", 0.0f, 100.0f, 35.0f, Taper::linear, "%", lin, 20.0f, "grit" },
        { "width", "Lamp spread", 0.0f, 100.0f, 45.0f, Taper::linear, "%", lin, 20.0f, "width" },
        { "vibrato", "Chorus / vibrato", 0.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 20.0f, "vibrato" },
    };
}

void UnivibeRotary::resetCore() noexcept
{
    stages = {};
    phase = 0.0;
}

void UnivibeRotary::tick (double xl, double xr, double, double& yl, double& yr) noexcept
{
    const double rate = static_cast<double> (next (rateHz));
    const double inten = pct (next (depth));
    const double throbAmt = pct (next (throb));
    const double gr = pct (next (grit));
    const double spread = pct (next (width)) * 0.35;
    const double vib = pct (next (vibrato));

    // The phase-shift oscillator runs a little faster at high intensity (§2.1)
    phase = wrap01 (phase + rate * (1.0 + 0.08 * inten) / sr);
    // Lamp + CdS light curve: fast filament peak, slow recovery, skewed with intensity (Fig. 8)
    const auto ldr = [inten] (double ph)
    {
        const double wave = 0.5 * (1.0 - std::cos (twoPi * std::pow (ph, 1.0 - 0.38 * inten)));
        return std::pow (wave, 1.8 + 1.4 * inten) * inten;
    };
    const double light[2] = { ldr (phase), ldr (wrap01 (phase + spread)) };

    // Per stage: sweep range (Hz), Table 1 alpha / beta, and Cp / (Cp + C_DC)
    static constexpr double fMin[4] = { 24.0, 4.5, 680.0, 75.0 }, fMax[4] = { 1150.0, 185.0, 14500.0, 4200.0 };
    static constexpr double alphaN[4] = { 1.01, 0.98, 0.97, 0.95 }, betaN[4] = { 1.11, 1.09, 1.10, 1.09 };
    static constexpr double kcBase[4] = { 0.06, 0.48, 0.003, 0.025 };
    const double drive = 0.35 + 0.85 * gr, bias = 0.12 * gr, tb = std::tanh (bias);

    const double x[2] = { xl, xr };
    double y[2] {};
    for (std::size_t c = 0; c < 2; ++c)
    {
        double sig = x[c];
        const double b = c == 0 ? bias : -bias;
        for (std::size_t n = 0; n < 4; ++n)
        {
            auto& st = stages[c][n];
            const double kc = kcBase[n] * throbAmt, ke = 1.0 - kc;
            const double alpha = lerp (throbAmt, 1.0, alphaN[n]), beta = lerp (throbAmt, 1.0, betaN[n]);
            // Asymmetric emitter follower, then its DC block (Fig. 7)
            const double nl = (st.sat.tick (sig * drive + b) - (c == 0 ? tb : -tb)) / drive;
            const double dc = nl - st.dcX + 0.996 * st.dcY;
            st.dcX = nl;
            st.dcY = dc;
            // Pre-warped bilinear stage (Eq. 19-21)
            const double f = std::clamp (fMin[n] * std::pow (fMax[n] / fMin[n], light[c]), 4.0, sr * 0.44);
            const double w0 = std::tan (pi * f / sr), nrm = 1.0 / (w0 + 1.0);
            const double b0 = (alpha * ke * w0 - beta * (kc * w0 + 1.0)) * nrm;
            const double b1 = (alpha * ke * w0 - beta * (kc * w0 - 1.0)) * nrm;
            const double a1 = (w0 - 1.0) * nrm;
            sig = b0 * dc + b1 * st.x1 - a1 * st.y1;
            st.x1 = dc;
            st.y1 = sig;
        }
        y[c] = lerp (vib, 0.55 * (x[c] + sig), sig);
    }
    yl = y[0];
    yr = y[1];
}

//==============================================================================
std::vector<ParamSpec> ScannerRotary::paramSpecs() const
{
    return {
        { "scan_depth", "Depth (1-3)", 1.0f, 3.0f, 2.5f, Taper::linear, "", lin, 20.0f, "scan_depth" },
        { "rate_hz", "Rate", 0.5f, 12.0f, 6.87f, Taper::logarithmic, "Hz", mul, 20.0f, "rate" },
        { "cutoff_hz", "Line cutoff", 1800.0f, 12000.0f, 4800.0f, Taper::logarithmic, "Hz", mul, 20.0f, "tone" },
        { "ripple", "Ripple", 0.0f, 75.0f, 35.0f, Taper::linear, "%", lin, 20.0f, "ripple" },
        { "width", "Rotor spread", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "width" },
        { "vibrato", "Chorus / vibrato", 0.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 20.0f, "vibrato" },
    };
}

void ScannerRotary::resetCore() noexcept
{
    lines = {};
    phase = 0.0;
}

double ScannerRotary::scan (const Line& line, double ph, double depthValue) const noexcept
{
    // There-and-back-again across terminals t1..t9; the V2 / V3 tables spread over more nodes
    const double tri = modfx::triangle01 (ph) * 8.0;
    const int t0 = std::clamp (static_cast<int> (tri), 0, 7), t1 = t0 + 1;
    const double eta = tri - static_cast<double> (t0);
    const auto v2 = [] (int t) { return t <= 2 ? t : (t <= 6 ? 2 + (t - 2) * 2 : t + 4); };
    const auto v3 = [] (int t) { return t <= 1 ? t : (t == 2 ? 3 : (t <= 6 ? 3 + (t - 2) * 3 : t + 10)); };
    const auto tap = [&line, eta] (int a, int b)
    { return (1.0 - eta) * line.node[static_cast<std::size_t> (a)] + eta * line.node[static_cast<std::size_t> (b)]; };
    const double o1 = tap (t0, t1), o2 = tap (v2 (t0), v2 (t1)), o3 = tap (v3 (t0), v3 (t1));
    return depthValue <= 2.0 ? lerp (depthValue - 1.0, o1, o2) : lerp (depthValue - 2.0, o2, o3);
}

void ScannerRotary::tick (double xl, double xr, double, double& yl, double& yr) noexcept
{
    const double depthValue = std::clamp (static_cast<double> (next (scanDepth)), 1.0, 3.0);
    phase = wrap01 (phase + static_cast<double> (next (rateHz)) / sr);
    const double fc = static_cast<double> (next (cutoffHz));
    const double rip = pct (next (ripple));
    const double spread = pct (next (width)) * 0.5;
    const double vib = pct (next (vibrato));

    // ~0.85 ms over 18 sections with the passband edge near 7 kHz, both scaled by the cutoff
    const double stageDelay = 0.00085 * (7075.0 / fc) * sr / 18.0;
    const double g = std::clamp ((1.0 - stageDelay) / (1.0 + stageDelay), -0.95, 0.95);
    const double lpA = std::clamp (onePoleCoeff (fc * 5.1, sr), 0.05, 0.999);
    const double x[2] = { xl, xr }, ph[2] = { phase, wrap01 (phase + spread) };
    double y[2] {};
    for (std::size_t c = 0; c < 2; ++c)
    {
        auto& ln = lines[c];
        ln.node[0] = x[c];
        double cur = x[c];
        for (std::size_t k = 0; k < 18; ++k)
        {
            // Backward-wave coupling from the next node (last sample's), the ladder's ripple
            const double nextNode = k < 17 ? ln.node[k + 1] : 0.0;
            const double in = cur + rip * 0.06 * (nextNode - cur);
            ln.lp[k] += (ln.ap[k].tick (in, g) - ln.lp[k]) * lpA;
            cur = ln.lp[k] * (k < 6 ? 0.988 : 0.996);
            ln.node[k + 1] = cur;
        }
        const double s = scan (ln, ph[c], depthValue);
        y[c] = lerp (vib, 0.58 * (x[c] + s), s);
    }
    yl = y[0];
    yr = y[1];
}

} // namespace tubarig
