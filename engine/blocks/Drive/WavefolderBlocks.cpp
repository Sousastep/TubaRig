// SPDX-License-Identifier: GPL-2.0-or-later
#include "WavefolderBlocks.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
constexpr auto lin = SmoothMode::linear;
constexpr auto mul = SmoothMode::multiplicative;
constexpr double pi = 3.141592653589793;

double dbToGain (double db) { return std::exp (db * 0.11512925464970229); }
double logCosh (double u)
{
    const double a = std::abs (u);
    return a + std::log1p (std::exp (-2.0 * a)) - 0.6931471805599453;
}
} // namespace

//==============================================================================
namespace
{
// The 259's five deadband cells (Esqueda et al. eq. 13-18): threshold, slope, offset, weight
struct Cell
{
    double t, m, o, w;
};
constexpr std::array<Cell, 5> cells { {
    { 0.6000, 0.8333, 0.5000, -12.000 },
    { 2.9940, 0.3768, 1.1281, -27.777 },
    { 5.4600, 0.2829, 1.5446, -21.428 },
    { 1.8000, 0.5743, 1.0338, 17.647 },
    { 4.0800, 0.2673, 1.0907, 36.363 },
} };

/** The transfer V'out (v), scaled by 0.22 so ±5 V peaks map to ±1. */
double buchla (double v)
{
    const double av = std::abs (v), s = v >= 0.0 ? 1.0 : -1.0;
    double y = 5.0 * v;
    for (const auto& c : cells)
        if (av > c.t)
            y += c.w * (c.m * v - c.o * s);
    return y * 0.22;
}

/** Its antiderivative (each cell: m (|v| - T)^2 / 2), for ADAA. */
double buchlaF (double v)
{
    const double av = std::abs (v);
    double f = 2.5 * v * v;
    for (const auto& c : cells)
    {
        const double dd = std::max (av - c.t, 0.0);
        f += c.w * 0.5 * c.m * dd * dd;
    }
    return f * 0.22;
}
} // namespace

ParamSpec BuchlaWavefolder::driveSpec() const
{
    return { "timbre_v", "Timbre", 0.2f, 10.0f, 4.2f, Taper::linear, "V", lin, 20.0f, "timbre" };
}

ParamSpec BuchlaWavefolder::modSpec() const
{
    return { "mod_v", "Mod depth", -10.0f, 10.0f, 3.0f, Taper::linear, "V", lin, 20.0f, "mod_depth" };
}

std::vector<ParamSpec> BuchlaWavefolder::extraParams() const
{
    return {
        { "symmetry_v", "Symmetry", -2.5f, 2.5f, 0.0f, Taper::linear, "V", lin, 20.0f, "" },
        { "lowpass_hz", "Lowpass", 300.0f, 16000.0f, 2800.0f, Taper::logarithmic, "Hz", mul, 20.0f, "" },
        { "env_amount", "Envelope", 0.0f, 100.0f, 35.0f, Taper::linear, "%", lin, 20.0f, "" },
        { "wobble", "Wobble", 0.0f, 100.0f, 25.0f, Taper::linear, "%", lin, 20.0f, "" },
    };
}

void BuchlaWavefolder::resetVariant() noexcept
{
    v1.fill (0.0);
    f1.fill (0.0);
    lp.fill (0.0);
    dcX.fill (0.0);
    dcY.fill (0.0);
    env = wobblePh = 0.0;
    dcPole = 1.0 - 2.0 * pi * 10.0 / coreRate;
}

void BuchlaWavefolder::controlVariant (double inL, double inR) noexcept
{
    // The input's own envelope (2 ms / 150 ms peak), scaled so a -14 dBFS-peak take reaches ~0.6
    const double peak = 0.5 * (std::abs (inL) + std::abs (inR));
    env += (peak - env) * (1.0 - std::exp (-1.0 / ((peak > env ? 0.002 : 0.150) * sr)));
    const double envIn = std::clamp (env * 3.0, 0.0, 1.5);
    effDrive = std::clamp (driveNow + std::clamp (next (envAmount), 0.0, 100.0) * 0.01 * envIn * 5.0, 0.2, 11.0);
    wobblePh = modfx::wrap01 (wobblePh + 0.5 / sr);
    sym = std::clamp (next (symmetryV), -2.5, 2.5) + std::sin (2.0 * pi * wobblePh) * std::clamp (next (wobble), 0.0, 100.0) * 0.014;
    aLp = modfx::onePoleCoeff (std::clamp (next (lowpassHz), 300.0, 16000.0), coreRate);
}

void BuchlaWavefolder::tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept
{
    const auto run = [this] (std::size_t c, double x, double s)
    {
        const double v = std::clamp (x * effDrive + s, -11.0, 11.0);
        const double f = buchlaF (v);
        const double dv = v - v1[c];
        const double y = std::abs (dv) > 1.0e-5 ? (f - f1[c]) / dv : buchla (0.5 * (v + v1[c]));
        v1[c] = v;
        f1[c] = f;
        // Less the resting output (what silence gives), the summing amp's lowpass, DC blocker
        lp[c] += aLp * (y - buchla (std::clamp (s, -11.0, 11.0)) - lp[c]);
        const double o = lp[c] - dcX[c] + dcPole * dcY[c];
        dcX[c] = lp[c];
        dcY[c] = o;
        return o;
    };
    yl = run (0, xl, sym);
    yr = run (1, mono ? xl : xr, -sym);
}

//==============================================================================
namespace
{
double lockhart (double x) { return std::sin (pi * x) + 0.5 * std::tanh (x); }
double lockhartF (double x) { return -std::cos (pi * x) / pi + 0.5 * logCosh (x); }
double chebSum (double c)
{
    const double c2 = c * c, c3 = c2 * c, c4 = c2 * c2, c5 = c4 * c;
    return 0.45 * c + 0.25 * (2.0 * c2 - 1.0) + 0.35 * (4.0 * c3 - 3.0 * c) + 0.18 * (8.0 * c4 - 8.0 * c2 + 1.0)
           + 0.22 * (16.0 * c5 - 20.0 * c3 + 5.0 * c);
}
} // namespace

ParamSpec ChebyshevWavefolder::driveSpec() const
{
    return { "drive_db", "Drive", 0.0f, 30.0f, 12.0f, Taper::linear, "dB", lin, 20.0f, "drive" };
}

std::vector<ParamSpec> ChebyshevWavefolder::extraParams() const
{
    return {
        { "fold_cheby", "Fold / Cheby", 0.0f, 100.0f, 35.0f, Taper::linear, "%", lin, 20.0f, "" },
        { "asymmetry", "Asymmetry", -60.0f, 60.0f, 15.0f, Taper::linear, "%", lin, 20.0f, "asymmetry" },
        { "sub_keep", "Sub keep", 0.0f, 100.0f, 45.0f, Taper::linear, "%", lin, 20.0f, "" },
    };
}

void ChebyshevWavefolder::resetVariant() noexcept
{
    u1.fill (0.0);
    f1.fill (lockhartF (0.0));  // F (0) = -1 / pi: the first sample is no spike
    dcX.fill (0.0);
    dcY.fill (0.0);
    sub = {};
    aSub = modfx::onePoleCoeff (95.0, coreRate);
    dcPole = 1.0 - 2.0 * pi * 15.0 / coreRate;
}

void ChebyshevWavefolder::controlVariant (double, double) noexcept
{
    gain = dbToGain (driveNow);
    bias = std::clamp (next (asymmetry), -60.0, 60.0) * 0.01;
    morph = std::clamp (next (foldCheby), 0.0, 100.0) * 0.01;
    subMix = std::pow (std::clamp (next (subKeep), 0.0, 100.0) * 0.01, 1.2);
}

double ChebyshevWavefolder::run (int ch, double x, double biasSign) noexcept
{
    const auto c = static_cast<std::size_t> (ch);
    const double lows = sub[c].tick (x, aSub);
    const double b = bias * biasSign;  // opposite bias on R for width
    const double u = std::clamp (x * gain + b, -8.0, 8.0);
    const double f = lockhartF (u);
    const double du = u - u1[c];
    const double folded = std::abs (du) > 1.0e-5 ? (f - f1[c]) / du : lockhart (0.5 * (u + u1[c]));
    u1[c] = u;
    f1[c] = f;
    double dist = folded * 0.7 + (chebSum (std::tanh (u * 0.45)) - folded * 0.7) * morph;
    // Less the output at the bias point (what silence gives), then the DC blocker
    dist -= lockhart (b) * 0.7 + (chebSum (std::tanh (b * 0.45)) - lockhart (b) * 0.7) * morph;
    const double clean = dist - dcX[c] + dcPole * dcY[c];
    dcX[c] = dist;
    dcY[c] = clean;
    return clean * (1.0 - 0.35 * subMix) + lows * subMix * 1.4;
}

void ChebyshevWavefolder::tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept
{
    yl = run (0, xl, 1.0);
    yr = run (1, mono ? xl : xr, -1.0);
}

//==============================================================================
ParamSpec LiquidWavefolder::driveSpec() const
{
    return { "drive_db", "Drive", 0.0f, 30.0f, 12.0f, Taper::linear, "dB", lin, 20.0f, "drive" };
}

std::vector<ParamSpec> LiquidWavefolder::extraParams() const
{
    return {
        { "bias", "Asymmetry", -60.0f, 60.0f, 15.0f, Taper::linear, "%", lin, 20.0f, "asymmetry" },
        { "keytrack", "Key track", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "" },
        { "bar_swell", "Swell", 0.0f, 100.0f, 40.0f, Taper::linear, "%", lin, 20.0f, "" },
        { "swell_div", "Swells per cycle", 1.0f, 16.0f, 4.0f, Taper::integer, "", lin, 20.0f, "" },
        { "xover_hz", "Crossover", 40.0f, 300.0f, 110.0f, Taper::logarithmic, "Hz", mul, 20.0f, "" },
    };
}

void LiquidWavefolder::resetVariant() noexcept
{
    u1.fill (0.0);
    low = {};
    dc = {};
    f0 = 55.0;
    bar = envInt = 0.0;
    gSm = g = dbToGain (static_cast<double> (getParam (driveDb)));
    aDc = modfx::onePoleCoeff (10.0, coreRate);
}

void LiquidWavefolder::controlVariant (double inL, double inR) noexcept
{
    // f0: the 7b pitch (held between notes), 55 Hz before the first
    const double pitch = static_cast<double> (analysis->pitchHz);
    f0 += ((pitch > 0.0 ? std::clamp (pitch, 20.0, 1000.0) : 55.0) - f0) * (1.0 - std::exp (-1.0 / (0.004 * sr)));
    // The internal 2 s bar (120 BPM 4/4) until the tempo milestone
    bar = modfx::wrap01 (bar + 0.5 / sr);
    // The input's own envelope (5 / 120 ms)
    const double absMono = 0.5 * (std::abs (inL) + std::abs (inR));
    envInt += (absMono - envInt) * (1.0 - std::exp (-1.0 / ((absMono > envInt ? 0.005 : 0.120) * sr)));
    const double env = std::clamp (std::sqrt (std::max (envInt, 0.0)) * 1.6, 0.0, 1.0);

    // Drive: base x key tracking x bar swell x envelope
    const double div = std::round (std::clamp (next (swellDiv), 1.0, 16.0));
    const double shape = 0.5 - 0.5 * std::cos (2.0 * pi * modfx::wrap01 (bar * div));
    const double sw = std::clamp (next (barSwell), 0.0, 100.0) * 0.01;
    const double kt = std::clamp (next (keytrack), 0.0, 100.0) * 0.01;
    const double gT = dbToGain (driveNow) * std::pow (55.0 / f0, 0.5 * kt) * (1.0 - sw + sw * shape) * (0.5 + 0.5 * env);
    gSm += (gT - gSm) * (1.0 - std::exp (-1.0 / (0.005 * sr)));
    g = std::max (gSm, 0.05);
    makeup = 1.0 / std::sqrt (std::max (g, 1.0));
    bs = std::clamp (next (biasPct), -60.0, 60.0) * 0.01;
    rest = std::sin (0.5 * pi * bs);
    aLow = modfx::onePoleCoeff (std::clamp (next (xoverHz), 40.0, 300.0), coreRate);
}

double LiquidWavefolder::run (int ch, double x, double biasSign) noexcept
{
    const auto c = static_cast<std::size_t> (ch);
    const double lo = low[c].tick (x, aLow);
    const double hi = x - lo;
    // ADAA sine folder (F = -cos), less its resting value, with makeup
    const double u = 0.5 * pi * (g * hi + bs * biasSign);
    const double du = u - u1[c];
    const double y = std::abs (du) < 1.0e-5 ? std::sin (0.5 * (u + u1[c])) : (std::cos (u1[c]) - std::cos (u)) / du;
    u1[c] = u;
    const double f = (y - rest * biasSign) * makeup;
    return lo + f - dc[c].tick (f, aDc);  // asymmetric folds make DC: block it
}

void LiquidWavefolder::tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept
{
    yl = run (0, xl, 1.0);
    yr = run (1, mono ? xl : xr, -1.0);
}

//==============================================================================
ParamSpec PitchHoldBitcrusher::driveSpec() const
{
    return { "bits", "Bits", 1.0f, 16.0f, 6.0f, Taper::linear, "", lin, 20.0f, "bits" };
}

ParamSpec PitchHoldBitcrusher::modSpec() const
{
    return { "mod_bits", "Mod depth", -15.0f, 15.0f, -8.0f, Taper::linear, "bits", lin, 20.0f, "mod_depth" };
}

std::vector<ParamSpec> PitchHoldBitcrusher::extraParams() const
{
    return {
        { "hold_hz", "Free rate", 200.0f, 48000.0f, 4000.0f, Taper::logarithmic, "Hz", mul, 20.0f, "" },
        { "pitch_ratio", "Pitch ratio", 1.0f, 64.0f, 16.0f, Taper::logarithmic, "x", mul, 20.0f, "" },
        { "pitch_lock", "Pitch lock", 0.0f, 1.0f, 1.0f, Taper::toggle, "", lin, 20.0f, "" },
    };
}

void PitchHoldBitcrusher::resetVariant() noexcept
{
    xPrev.fill (0.0);
    held.fill (0.0);
    pend.fill (0.0);
    clk = d = 0.0;
    tick = thru = false;
}

void PitchHoldBitcrusher::controlVariant (double, double) noexcept
{
    q = std::exp2 (std::clamp (driveNow, 1.0, 16.0) - 1.0);
    const double pitch = static_cast<double> (analysis->pitchHz);
    const bool locked = next (pitchLock) >= 0.5 && pitch > 0.0;
    const double ratio = std::clamp (next (pitchRatio), 1.0, 64.0);
    const double freeHz = std::clamp (next (holdHz), 200.0, 48000.0);
    const double rate = locked ? std::clamp (pitch, 20.0, 2000.0) * ratio : freeHz;
    const double inc = std::clamp (rate, 20.0, sr) / sr;
    thru = inc >= 1.0;
    tick = false;
    d = 0.0;
    clk += inc;
    if (clk >= 1.0)
    {
        clk -= 1.0;
        tick = true;
        d = std::clamp (clk / inc, 0.0, 1.0);
    }
}

double PitchHoldBitcrusher::crush (int ch, double x) noexcept
{
    const auto c = static_cast<std::size_t> (ch);
    const double xp = xPrev[c];
    xPrev[c] = x;
    double out = pend[c];
    if (thru)
    {
        held[c] = std::floor (x * q + 0.5) / q;
        pend[c] = held[c];
    }
    else if (tick)
    {
        // Latch the input interpolated at the tick, quantize (mid-tread), polyBLEP the step
        const double nv = std::floor ((xp + (1.0 - d) * (x - xp)) * q + 0.5) / q;
        const double h = nv - held[c];
        held[c] = nv;
        out = pend[c] + h * 0.5 * d * d;
        pend[c] = nv - h * 0.5 * (1.0 - d) * (1.0 - d);
    }
    else
    {
        pend[c] = held[c];
    }
    return out;
}

void PitchHoldBitcrusher::tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept
{
    yl = crush (0, xl);
    if (mono)
    {
        // Keep the right channel's state in step, so a later stereo input starts clean
        xPrev[1] = xPrev[0];
        held[1] = held[0];
        pend[1] = pend[0];
        yr = yl;
    }
    else
    {
        yr = crush (1, xr);
    }
}

//==============================================================================
std::vector<ParamSpec> SpeakerCab::paramSpecs() const
{
    return {
        { "resonance_hz", "Resonance", 50.0f, 150.0f, 100.0f, Taper::logarithmic, "Hz", mul, 20.0f, "" },
        { "excursion_db", "Excursion", 0.0f, 30.0f, 20.0f, Taper::linear, "dB", lin, 20.0f, "drive" },
        { "breakup_hz", "Breakup", 1000.0f, 5000.0f, 2500.0f, Taper::logarithmic, "Hz", mul, 20.0f, "" },
        { "closed", "Closed back", 0.0f, 100.0f, 70.0f, Taper::linear, "%", lin, 20.0f, "" },
        { "mic_hz", "Mic", 2000.0f, 10000.0f, 5000.0f, Taper::logarithmic, "Hz", mul, 20.0f, "" },
        { "mix", "Mix", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "mix" },
    };
}

void SpeakerCab::prepareCore()
{
    for (auto& s : smooth)
        s.prepare (sr, 20.0f);
    ggDip = std::tan (pi * 150.0 / coreRate);
    ggDip /= 1.0 + ggDip;
}

void SpeakerCab::resetCore() noexcept
{
    chans = {};
    for (int i = 0; i < static_cast<int> (smooth.size()); ++i)
        smooth[static_cast<std::size_t> (i)].reset (getParam (i));
    dBreak = -1.0;
    controlTick (0.0, 0.0, 0.0);
    for (int i = 0; i < static_cast<int> (smooth.size()); ++i)
        smooth[static_cast<std::size_t> (i)].reset (getParam (i));
}

void SpeakerCab::beginBlock (int) noexcept
{
    for (int i = 0; i < static_cast<int> (smooth.size()); ++i)
        smooth[static_cast<std::size_t> (i)].setTarget (getParam (i));
}

void SpeakerCab::controlTick (double, double, double) noexcept
{
    const auto nx = [this] (int i) { return static_cast<double> (smooth[static_cast<std::size_t> (i)].next()); };
    closed = std::clamp (nx (closedPct), 0.0, 100.0) * 0.01;
    // A sealed box's air spring raises the resonance and the Q
    const double w = 2.0 * pi * std::clamp (nx (resonanceHz), 50.0, 150.0) * (1.0 + 0.4 * closed);
    w2 = w * w;
    damp = w / (0.7 + 1.3 * closed);
    gain = dbToGain (std::clamp (nx (excursionDb), 0.0, 30.0)) * 2.0;
    const double fB = std::min (std::clamp (nx (breakupHz), 1000.0, 5000.0), coreRate * 0.3);
    if (fB != dBreak)
    {
        dBreak = fB;
        const double aP = std::pow (10.0, 6.0 / 40.0), wP = 2.0 * pi * fB / coreRate;
        const double al = std::sin (wP) / 3.0, a0 = 1.0 + al / aP;
        pb0 = (1.0 + al * aP) / a0;
        pb1 = -2.0 * std::cos (wP) / a0;
        pb2 = (1.0 - al * aP) / a0;
        pa2 = (1.0 - al / aP) / a0;
        gBreak = std::tan (pi * std::min (1.6 * fB, coreRate * 0.45) / coreRate);
    }
    gMic = std::tan (pi * std::min (std::clamp (nx (micHz), 2000.0, 10000.0), coreRate * 0.45) / coreRate);
}

double SpeakerCab::run (Chan& c, double in) const noexcept
{
    // The cone (mass 1, semi-implicit Euler); pressure ~ acceleration; wet / the drive
    const double dt = 1.0 / coreRate;
    const double u = in * gain;
    const double ex = std::clamp (c.x * w2, -50.0, 50.0);
    const double f = u / (1.0 + 0.15 * ex * ex) - w2 * (1.0 + 0.3 * ex * ex) * c.x - damp * c.v;
    c.v += f * dt;
    c.x += c.v * dt;
    double p = f / gain;

    // Box: an open back cancels (dipole) below ~150 Hz
    const double vv = (p - c.dip) * ggDip;
    const double lowp = vv + c.dip;
    c.dip = lowp + vv;
    p = closed * p + (1.0 - closed) * (p - lowp);

    // Cone breakup: +6 dB peak (Q 1.5), then a 2-pole lowpass at 1.6 x (Q 0.8)
    const double o = pb0 * p + c.s1;
    c.s1 = pb1 * p - pb1 * o + c.s2;
    c.s2 = pb2 * p - pa2 * o;
    const auto svfLp = [] (double x, double g, double kd, double& ic1, double& ic2)
    {
        const double a1 = 1.0 / (1.0 + g * (g + kd)), a2 = g * a1, a3 = g * a2;
        const double v3 = x - ic2;
        const double v1 = a1 * ic1 + a2 * v3;
        const double v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0 * v1 - ic1;
        ic2 = 2.0 * v2 - ic2;
        return v2;
    };
    p = svfLp (o, gBreak, 1.25, c.bic1, c.bic2);
    // Off-axis mic (Q 0.6)
    return svfLp (p, gMic, 1.6666666666666667, c.mic1, c.mic2);
}

void SpeakerCab::tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept
{
    yl = run (chans[0], xl);
    yr = mono ? yl : run (chans[1], xr);
}

} // namespace tubarig
