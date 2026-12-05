// SPDX-License-Identifier: GPL-2.0-or-later
#include "DistortionBlocks.h"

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
double softplus (double z) { return z > 30.0 ? z : std::log1p (std::exp (z)); }
double tptGain (double hz, double rate)
{
    const double g = std::tan (pi * std::min (hz, rate * 0.45) / rate);
    return g / (1.0 + g);
}
/** TPT one-pole lowpass on state z. */
double lp1 (double& z, double x, double gg)
{
    const double v = (x - z) * gg;
    const double y = v + z;
    z = y + v;
    return y;
}
double logCosh (double u)
{
    const double a = std::abs (u);
    return a + std::log1p (std::exp (-2.0 * a)) - 0.6931471805599453;
}
double tanhAdaa (double& u1, double u)
{
    const double d = u - u1;
    const double y = std::abs (d) < 1.0e-5 ? std::tanh (0.5 * (u + u1)) : (logCosh (u) - logCosh (u1)) / d;
    u1 = u;
    return y;
}
} // namespace

//==============================================================================
std::vector<ParamSpec> DriveFxBlock::paramSpecs() const
{
    std::vector<ParamSpec> p {
        driveSpec(),
        modSpec(),
        { "mix", "Mix", 0.0f, 100.0f, mixDefault(), Taper::linear, "%", lin, 20.0f, "mix" },
    };
    for (auto& e : extraParams())
        p.push_back (e);
    return p;
}

ParamSpec DriveFxBlock::modSpec() const
{
    return { "mod_db", "Mod depth", -24.0f, 24.0f, 12.0f, Taper::linear, "dB", lin, 20.0f, "mod_depth" };
}

void DriveFxBlock::prepareCore()
{
    for (auto& s : smooth)
        s.prepare (sr, 20.0f);
}

void DriveFxBlock::resetCore() noexcept
{
    const int count = std::min (numBlockParams(), static_cast<int> (smooth.size()));
    for (int i = 0; i < count; ++i)
        smooth[static_cast<std::size_t> (i)].reset (getParam (i));
    resetVariant();
    driveNow = static_cast<double> (getParam (driveDb));
    controlVariant (0.0, 0.0);  // derived values at their settings
    for (int i = 0; i < count; ++i)
        smooth[static_cast<std::size_t> (i)].reset (getParam (i));
}

void DriveFxBlock::beginBlock (int) noexcept
{
    const int count = std::min (numBlockParams(), static_cast<int> (smooth.size()));
    for (int i = 0; i < count; ++i)
        smooth[static_cast<std::size_t> (i)].setTarget (getParam (i));
}

void DriveFxBlock::controlTick (double inL, double inR, double mod) noexcept
{
    const double d = next (driveDb);
    driveNow = d + next (modDb) * mod;
    controlVariant (inL, inR);
}

//==============================================================================
ParamSpec RectifierDistortion::driveSpec() const
{
    return { "drive_db", "Drive", 0.0f, 40.0f, 20.0f, Taper::linear, "dB", lin, 20.0f, "drive" };
}

std::vector<ParamSpec> RectifierDistortion::extraParams() const
{
    return {
        { "sag", "Sag", 0.0f, 100.0f, 70.0f, Taper::linear, "%", lin, 20.0f, "" },
        { "recovery_ms", "Recovery", 20.0f, 1000.0f, 150.0f, Taper::logarithmic, "ms", mul, 20.0f, "" },
    };
}

void RectifierDistortion::resetVariant() noexcept
{
    sat = {};
    dc = {};
    rail = 1.0;
    aDc = modfx::onePoleCoeff (10.0, coreRate);
}

void RectifierDistortion::controlVariant (double, double) noexcept
{
    gain = dbToGain (driveNow);
    sag = 1.5 * std::clamp (next (sagPct), 0.0, 100.0) * 0.01;
    recharge = 1.0 / (std::clamp (next (recoveryMs), 20.0, 1000.0) * 0.001 * coreRate);
}

void RectifierDistortion::tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept
{
    // The power stage on the present rail: headroom follows it, gain its square root
    const double bp = rail;
    const double gEff = gain / std::sqrt (std::max (bp, 0.05));
    const double l = bp * sat[0].tick (gEff * xl);
    const double r = mono ? l : bp * sat[1].tick (gEff * xr);
    // The reservoir cap: recharged through R, drained by the plate current (one supply)
    rail = std::clamp (rail + recharge * (1.0 - rail - sag * 0.5 * (std::abs (l) + std::abs (r))), 0.05, 1.0);
    const double wl = 0.5 * l, wr = 0.5 * r;
    yl = wl - dc[0].tick (wl, aDc);
    yr = mono ? yl : wr - dc[1].tick (wr, aDc);
}

//==============================================================================
ParamSpec RatDistortion::driveSpec() const
{
    return { "drive_db", "Distortion", 0.0f, 60.0f, 36.0f, Taper::linear, "dB", lin, 20.0f, "drive" };
}

std::vector<ParamSpec> RatDistortion::extraParams() const
{
    return {
        { "slew_v_us", "Slew", 0.001f, 0.3f, 0.005f, Taper::logarithmic, "V/us", mul, 20.0f, "" },
        { "filter_hz", "Filter", 400.0f, 12000.0f, 3000.0f, Taper::logarithmic, "Hz", mul, 20.0f, "" },
    };
}

void RatDistortion::resetVariant() noexcept
{
    chans = {};
    ggHp = tptGain (60.0, coreRate);
    ggDc = tptGain (10.0, coreRate);
}

void RatDistortion::controlVariant (double, double) noexcept
{
    g = std::max (dbToGain (driveNow) - 1.0, 0.0);
    ggGbw = tptGain (1.0e6 / (1.0 + g), coreRate);
    ggFil = tptGain (std::clamp (next (filterHz), 400.0, 12000.0), coreRate);
    maxStep = std::clamp (next (slewVus), 0.001, 0.3) * 1.0e6 / coreRate;
}

double RatDistortion::Chan::run (double x, const RatDistortion& d) noexcept
{
    // Op amp: gain branch above 60 Hz, GBW lowpass, ±4.5 V rails, slew limit
    double v = x + d.g * (x - lp1 (hp, x, d.ggHp));
    v = lp1 (gbw, v, d.ggGbw);
    v = 4.5 * std::tanh (v / 4.5);
    slew += std::clamp (v - slew, -d.maxStep, d.maxStep);
    // 1N914 pair to ground: ADAA hard clip at 0.6 V (F (u) = u^2 / 2 inside, |u| - 1/2 outside)
    const double u = slew / 0.6;
    const auto clipF = [] (double t) { const double a = std::abs (t); return a <= 1.0 ? 0.5 * t * t : a - 0.5; };
    const double du = u - u1;
    const double c = std::abs (du) < 1.0e-5 ? std::clamp (0.5 * (u + u1), -1.0, 1.0) : (clipF (u) - clipF (u1)) / du;
    u1 = u;
    // Filter knob; 0.6 V is -6 dBFS; output coupling cap
    const double w = lp1 (fil, 0.6 * c, d.ggFil) * 0.8333333333333334;
    return w - lp1 (dc, w, d.ggDc);
}

void RatDistortion::tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept
{
    yl = chans[0].run (xl, *this);
    yr = mono ? yl : chans[1].run (xr, *this);
}

//==============================================================================
namespace
{
constexpr std::array<double, 3> stageBias { 0.25, -0.15, 0.1 };
constexpr std::array<double, 3> stageLpHz { 8000.0, 6000.0, 5000.0 };
} // namespace

ParamSpec HighGainDistortion::driveSpec() const
{
    return { "drive_db", "Gain", 0.0f, 60.0f, 40.0f, Taper::linear, "dB", lin, 20.0f, "drive" };
}

std::vector<ParamSpec> HighGainDistortion::extraParams() const
{
    return {
        { "tight_hz", "Tight", 20.0f, 400.0f, 90.0f, Taper::logarithmic, "Hz", mul, 20.0f, "" },
        { "bass_db", "Bass", -12.0f, 12.0f, 0.0f, Taper::linear, "dB", lin, 20.0f, "" },
        { "mid_db", "Mid", -12.0f, 12.0f, -4.0f, Taper::linear, "dB", lin, 20.0f, "" },
        { "treble_db", "Treble", -12.0f, 12.0f, 2.0f, Taper::linear, "dB", lin, 20.0f, "" },
    };
}

void HighGainDistortion::prepareCore()
{
    DriveFxBlock::prepareCore();
    for (std::size_t s = 0; s < 3; ++s)
        ggLp[s] = tptGain (stageLpHz[s], coreRate);
    ggHp = tptGain (25.0, coreRate);
}

void HighGainDistortion::resetVariant() noexcept
{
    chans = {};
    for (auto& c : chans)
        c.u1 = stageBias;  // the ADAA memory starts at each stage's idle input
    dBass = dMid = dTreble = -99.0;
}

void HighGainDistortion::designStack (double bass, double mid, double treble) noexcept
{
    if (bass == dBass && mid == dMid && treble == dTreble)
        return;
    dBass = bass;
    dMid = mid;
    dTreble = treble;
    const double sq2 = std::sqrt (2.0);
    {  // low shelf 100 Hz, S = 1
        const double a = std::pow (10.0, bass / 40.0), w = 2.0 * pi * 100.0 / coreRate;
        const double c = std::cos (w), al = 0.5 * std::sin (w) * sq2, r = 2.0 * std::sqrt (a) * al;
        const double a0 = (a + 1.0) + (a - 1.0) * c + r;
        stack[0] = { a * ((a + 1.0) - (a - 1.0) * c + r) / a0, 2.0 * a * ((a - 1.0) - (a + 1.0) * c) / a0,
                     a * ((a + 1.0) - (a - 1.0) * c - r) / a0, -2.0 * ((a - 1.0) + (a + 1.0) * c) / a0,
                     ((a + 1.0) + (a - 1.0) * c - r) / a0 };
    }
    {  // peak 650 Hz, Q 0.7
        const double a = std::pow (10.0, mid / 40.0), w = 2.0 * pi * 650.0 / coreRate;
        const double c = std::cos (w), al = std::sin (w) / 1.4;
        const double a0 = 1.0 + al / a;
        stack[1] = { (1.0 + al * a) / a0, -2.0 * c / a0, (1.0 - al * a) / a0, -2.0 * c / a0, (1.0 - al / a) / a0 };
    }
    {  // high shelf 3 kHz, S = 1
        const double a = std::pow (10.0, treble / 40.0), w = 2.0 * pi * std::min (3000.0, coreRate * 0.45) / coreRate;
        const double c = std::cos (w), al = 0.5 * std::sin (w) * sq2, r = 2.0 * std::sqrt (a) * al;
        const double a0 = (a + 1.0) - (a - 1.0) * c + r;
        stack[2] = { a * ((a + 1.0) + (a - 1.0) * c + r) / a0, -2.0 * a * ((a - 1.0) + (a + 1.0) * c) / a0,
                     a * ((a + 1.0) + (a - 1.0) * c - r) / a0, 2.0 * ((a - 1.0) - (a + 1.0) * c) / a0,
                     ((a + 1.0) - (a - 1.0) * c - r) / a0 };
    }
}

void HighGainDistortion::controlVariant (double, double) noexcept
{
    g1 = dbToGain (driveNow) * 2.0;
    gTight = std::tan (pi * std::clamp (next (tightHz), 20.0, 400.0) / coreRate);
    const double bass = std::clamp (next (bassDb), -12.0, 12.0);
    const double mid = std::clamp (next (midDb), -12.0, 12.0);
    const double treble = std::clamp (next (trebleDb), -12.0, 12.0);
    designStack (bass, mid, treble);
}

double HighGainDistortion::run (Chan& c, double x) const noexcept
{
    // Tight pre-high-pass (linear TPT SVF, Q 0.707)
    constexpr double k = 1.4142135623730951;
    const double a1 = 1.0 / (1.0 + gTight * (gTight + k)), a2 = gTight * a1, a3 = gTight * a2;
    const double v3 = x - c.ic2;
    const double v1 = a1 * c.ic1 + a2 * v3;
    const double v2 = c.ic2 + a2 * c.ic1 + a3 * v3;
    c.ic1 = 2.0 * v1 - c.ic1;
    c.ic2 = 2.0 * v2 - c.ic2;
    double y = x - k * v1 - v2;

    // Three gain stages: biased tanh (ADAA), lowpass, coupling cap
    const std::array<double, 3> gains { g1, 4.0, 3.0 };
    for (std::size_t s = 0; s < 3; ++s)
    {
        double t = tanhAdaa (c.u1[s], gains[s] * y + stageBias[s]) - std::tanh (stageBias[s]);
        t = lp1 (c.lp[s], t, ggLp[s]);
        y = t - lp1 (c.hp[s], t, ggHp);
    }

    // Tone stack (TDF-II biquads)
    for (std::size_t f = 0; f < 3; ++f)
    {
        const auto& q = stack[f];
        const double o = q.b0 * y + c.s1[f];
        c.s1[f] = q.b1 * y - q.a1 * o + c.s2[f];
        c.s2[f] = q.b2 * y - q.a2 * o;
        y = o;
    }
    return 0.35 * y;
}

void HighGainDistortion::tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept
{
    yl = run (chans[0], xl);
    yr = mono ? yl : run (chans[1], xr);
}

//==============================================================================
namespace
{
/** Pentode plate current, normalised to a plate limit of 1 (Koren's softplus knee ^ 1.5). */
double plate (double v, double bias, double gm)
{
    const double base = softplus (16.0 * (v + bias)) * 0.0625;
    return std::tanh (gm * base * std::sqrt (base));
}
} // namespace

ParamSpec PushPullDistortion::driveSpec() const
{
    return { "drive_db", "Drive", 0.0f, 40.0f, 18.0f, Taper::linear, "dB", lin, 20.0f, "drive" };
}

std::vector<ParamSpec> PushPullDistortion::extraParams() const
{
    return {
        { "bias", "Bias", 0.0f, 100.0f, 15.0f, Taper::linear, "%", lin, 20.0f, "" },
        { "mismatch", "Mismatch", 0.0f, 50.0f, 10.0f, Taper::linear, "%", lin, 20.0f, "" },
        { "neg_fb", "Neg. feedback", 0.0f, 100.0f, 30.0f, Taper::linear, "%", lin, 20.0f, "" },
    };
}

void PushPullDistortion::resetVariant() noexcept
{
    yPrev.fill (0.0);
    dc = {};
    aDc = modfx::onePoleCoeff (10.0, coreRate);
    dBias = dMismatch = -1.0;
}

void PushPullDistortion::controlVariant (double, double) noexcept
{
    g = dbToGain (driveNow);
    const double bp = std::clamp (next (biasPct), 0.0, 100.0);
    const double mm = std::clamp (next (mismatchPct), 0.0, 50.0);
    // |beta * dy/dv| < 1 keeps the one-sample loop stable (dy/dv peaks near 1.1)
    beta = std::clamp (next (negFbPct), 0.0, 100.0) * 0.01 * 0.85;
    if (bp != dBias || mm != dMismatch)
    {
        dBias = bp;
        dMismatch = mm;
        b = -0.1 + 0.6 * bp * 0.01;
        const double m = mm * 0.01;
        gm2 = 1.0 - m;
        b2 = b * (1.0 - 0.5 * m);
        ip0a = plate (0.0, b, 1.0);
        ip0b = plate (0.0, b2, gm2);
    }
}

double PushPullDistortion::run (int ch, double x) noexcept
{
    const auto c = static_cast<std::size_t> (ch);
    const double v = g * x - beta * yPrev[c];
    const double y = (plate (v, b, 1.0) - ip0a) - (plate (-v, b2, gm2) - ip0b);
    yPrev[c] = y;
    const double w = 0.5 * y;  // the plate limit at -6 dBFS
    return w - dc[c].tick (w, aDc);  // mismatch makes signal-dependent DC
}

void PushPullDistortion::tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept
{
    yl = run (0, xl);
    yr = mono ? yl : run (1, xr);
}

//==============================================================================
ParamSpec HeterodyneDistortion::driveSpec() const
{
    return { "drive_db", "Mode drive", 0.0f, 24.0f, 9.0f, Taper::linear, "dB", lin, 20.0f, "drive" };
}

std::vector<ParamSpec> HeterodyneDistortion::extraParams() const
{
    return {
        { "decay_ms", "Decay", 5.0f, 600.0f, 45.0f, Taper::logarithmic, "ms", mul, 20.0f, "" },
        { "invert", "Invert", 0.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 20.0f, "" },
        { "shift_st", "Shift", -12.0f, 12.0f, 0.0f, Taper::linear, "st", lin, 20.0f, "" },
        { "tilt", "Odd/even", -100.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 20.0f, "" },
    };
}

void HeterodyneDistortion::resetVariant() noexcept
{
    anaPh.fill (0.0);
    synPh.fill (0.0);
    re1.fill (0.0);
    im1.fill (0.0);
    re2.fill (0.0);
    im2.fill (0.0);
    track = {};
    prevSig = zcCount = 0.0;
    zcHz = f0 = 58.27;
}

void HeterodyneDistortion::controlVariant (double inL, double inR) noexcept
{
    // Pitch: the 7b tracker (held between notes), else a zero-crossing fallback
    const double low = track.tick (0.5 * (inL + inR), modfx::onePoleCoeff (190.0, sr));
    zcCount += 1.0;
    if (prevSig <= 0.0 && low > 0.0)
    {
        if (zcCount > sr / 500.0 && zcCount < sr / 22.0)
            zcHz = sr / zcCount;
        zcCount = 0.0;
    }
    prevSig = low;
    const double tracked = static_cast<double> (analysis->pitchHz);
    const double raw = tracked > 20.0 && tracked < 1000.0 ? tracked : zcHz;
    f0 += (raw - f0) * (1.0 - std::exp (-1.0 / (0.006 * sr)));

    alpha = 1.0 - std::exp (-6.907755 / (std::clamp (next (decayMs), 5.0, 600.0) * 0.001 * coreRate));
    drive = dbToGain (driveNow);
    invert = std::clamp (next (invertPct), 0.0, 100.0) * 0.01;
    ratio = std::pow (2.0, std::clamp (next (shiftSt), -12.0, 12.0) / 12.0);
    tilt = std::clamp (next (tiltPct), -100.0, 100.0) * 0.01;
}

void HeterodyneDistortion::tickFrame (double xl, double xr, bool, double& yl, double& yr) noexcept
{
    const double mono = 0.5 * (xl + xr);
    const double fc = std::clamp (f0, 24.0, 1000.0);
    double sumRe = 0.0, sumIm = 0.0;
    for (std::size_t m = 0; m < 4; ++m)
    {
        const double harm = static_cast<double> (m + 1);
        // Heterodyne the mode to DC
        anaPh[m] = modfx::wrap01 (anaPh[m] + std::clamp (fc * harm, 20.0, coreRate * 0.45) / coreRate);
        const double ph = 2.0 * pi * anaPh[m];
        // Two-stage complex smoothing (the mode's bandwidth / sustain)
        re1[m] += (mono * std::cos (ph) - re1[m]) * alpha;
        im1[m] += (-mono * std::sin (ph) - im1[m]) * alpha;
        re2[m] += (re1[m] - re2[m]) * alpha;
        im2[m] += (im1[m] - im2[m]) * alpha;
        const double er = re2[m] * 3.5, ei = im2[m] * 3.5;
        // Re-modulate at the new frequency: mirrored order (1 <-> 4, 2 <-> 3) and shift
        const double target = harm + (5.0 - harm - harm) * invert;
        synPh[m] = modfx::wrap01 (synPh[m] + std::clamp (fc * target * ratio, 20.0, coreRate * 0.45) / coreRate);
        const double ps = 2.0 * pi * synPh[m];
        const double mc = std::cos (ps), ms = std::sin (ps);
        // Distort each narrowband mode on its own (no intermodulation), odd/even weights
        const double weight = (m & 1u) == 1u ? 1.0 + 0.6 * tilt : 1.0 - 0.6 * tilt;
        sumRe += std::tanh ((er * mc - ei * ms) * drive) * weight;
        sumIm += std::tanh ((er * ms + ei * mc) * drive) * weight;
    }
    yl = sumRe * 0.45;
    yr = sumIm * 0.45;
}

} // namespace tubarig
