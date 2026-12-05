// SPDX-License-Identifier: GPL-2.0-or-later
#include "ChorusBlocks.h"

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

double wrap01 (double x) { return x - std::floor (x); }
/** RNBO's wrap (x, lo, hi). */
double wrapRange (double x, double lo, double hi) { return lo + wrap01 ((x - lo) / (hi - lo)) * (hi - lo); }
double lerp (double t, double a, double b) { return a + t * (b - a); }
/** RNBO's triangle (phase, 0.5) mapped to −1..1. */
double tri (double ph) { return ph < 0.5 ? 4.0 * ph - 1.0 : 3.0 - 4.0 * ph; }
double onePoleCoeff (double hz, double sr) { return 1.0 - std::exp (-twoPi * hz / sr); }
double logCosh (double u) noexcept
{
    const double a = std::abs (u);
    return a + std::log1p (std::exp (-2.0 * a)) - 0.69314718055994531;
}
double pct (float v) { return 0.01 * static_cast<double> (v); }
double constantPowerDry (double mix) { return std::cos (mix * 0.5 * pi); }
double constantPowerWet (double mix) { return std::sin (mix * 0.5 * pi); }
} // namespace

//==============================================================================
namespace chorus
{
void CubicRing::prepare (int minSize)
{
    int size = 16;
    while (size < minSize)
        size <<= 1;
    buf.assign (static_cast<std::size_t> (size), 0.0f);
    mask = size - 1;
    w = 0;
}

void CubicRing::reset() noexcept
{
    std::fill (buf.begin(), buf.end(), 0.0f);
    w = 0;
}

double CubicRing::read (double delay) const noexcept
{
    double p = static_cast<double> (w) - delay;
    while (p < 0.0)
        p += static_cast<double> (mask + 1);
    const int i = static_cast<int> (p);
    const double a = p - static_cast<double> (i);
    const auto at = [this] (int k) { return static_cast<double> (buf[static_cast<std::size_t> (k & mask)]); };
    const double wv = at (i - 1), x = at (i), y = at (i + 1), z = at (i + 2);
    const double f0 = z - y - wv + x, f1 = wv - x - f0, f2 = y - wv;
    return ((f0 * a + f1) * a + f2) * a + x;
}

double TanhAdaa::tick (double x) noexcept
{
    const double d = x - x1;
    const double y = std::abs (d) < 1.0e-5 ? std::tanh (0.5 * (x + x1)) : (logCosh (x) - logCosh (x1)) / d;
    x1 = x;
    return y;
}
} // namespace chorus

//==============================================================================
std::vector<ParamSpec> BbdChorus::paramSpecs() const
{
    return {
        { "rate_hz", "Rate", 0.08f, 5.0f, 0.45f, Taper::logarithmic, "Hz", mul, 20.0f, "rate" },
        { "depth", "Depth", 0.0f, 100.0f, 55.0f, Taper::linear, "%", lin, 20.0f, "depth" },
        { "clock_khz", "BBD clock", 4.0f, 48.0f, 18.0f, Taper::logarithmic, "kHz", mul, 20.0f, "clock" },
        { "curve", "RC curve", 0.0f, 100.0f, 55.0f, Taper::linear, "%", lin, 20.0f, "curve" },
        { "feedback", "Feedback", -85.0f, 85.0f, 30.0f, Taper::linear, "%", lin, 20.0f, "feedback" },
        { "recon_hz", "Reconstruction", 1500.0f, 18000.0f, 7500.0f, Taper::logarithmic, "Hz", mul, 20.0f, "tone" },
        { "mix", "Mix", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "mix" },
    };
}

void BbdChorus::resetCore() noexcept
{
    side = {};
    lfoPh = 0.0;
}

double BbdChorus::Side::run (double x, double triangle, double dep, double crv, double clockHz, double fbAmt,
                             double recA, double lfoA, double rate) noexcept
{
    // Astable RC clock (Mačák Eq. 9): T = −2τ ln (1 − U_THD), 1 at U_THD = 0.5
    const double t = lfo.tick (triangle, lfoA);
    const double uThd = std::clamp (0.5 + 0.42 * dep * t, 0.06, 0.94);
    const double logPeriod = -std::log (1.0 - uThd) / std::log (2.0);
    const double linPeriod = 1.0 + 0.75 * dep * t;
    const double period = std::clamp (lerp (crv, linPeriod, logPeriod), 0.25, 3.5);
    const double fClk = std::clamp (clockHz / period, 2500.0, rate * 1.8);

    const double u = sat.tick (x + fbAmt * fb);
    const double dt = fClk / rate;
    clkPh += dt;
    double corrCur = 0.0, corrPrev = 0.0;
    while (clkPh >= 1.0)
    {
        // The input at the clock instant, the bucket shifted, and the BLEP residual of the step
        const double d = std::clamp (1.0 - (clkPh - 1.0) / std::max (dt, 1.0e-4), 0.0, 1.0);
        const double newHold = bucket[static_cast<std::size_t> (rIdx)];
        bucket[static_cast<std::size_t> (rIdx)] = prevIn + d * (u - prevIn);
        rIdx = (rIdx + 1) & 255;
        clkPh -= 1.0;
        const double h = newHold - hold;
        const double since = std::clamp (clkPh / std::max (dt, 1.0e-4), 0.0, 1.0);
        corrCur -= 0.5 * h * (1.0 - since) * (1.0 - since);
        corrPrev += 0.5 * h * since * since;
        hold = newHold;
    }
    prevIn = u;
    const double raw = naivePrev + pend + corrPrev;
    naivePrev = hold;
    pend = corrCur;
    fb = rec2.tick (rec1.tick (raw, recA), recA);
    return fb;
}

void BbdChorus::tick (double xl, double xr, double, double& yl, double& yr) noexcept
{
    const double rate = static_cast<double> (next (rateHz));
    const double dep = pct (next (depth));
    const double clockHz = static_cast<double> (next (clockKhz)) * 1000.0;
    const double crv = pct (next (curve));
    const double fbAmt = pct (next (feedback));
    const double recA = onePoleCoeff (static_cast<double> (next (reconHz)), sr);
    const double m = pct (next (mix));

    lfoPh = wrap01 (lfoPh + rate / sr);
    const double lfoA = onePoleCoeff (std::max (rate * 3.5, 1.0), sr);
    const double wl = side[0].run (xl, tri (lfoPh), dep, crv, clockHz, fbAmt, recA, lfoA, sr);
    const double wr = side[1].run (xr, tri (wrap01 (lfoPh + 0.5)), dep, crv, clockHz, fbAmt, recA, lfoA, sr);
    const double dg = constantPowerDry (m), wg = constantPowerWet (m);
    yl = dg * xl + wg * wl;
    yr = dg * xr + wg * wr;
}

//==============================================================================
std::vector<ParamSpec> VelvetChorus::paramSpecs() const
{
    return {
        { "rate_hz", "Shimmer rate", 0.1f, 4.0f, 0.75f, Taper::logarithmic, "Hz", mul, 20.0f, "rate" },
        { "depth", "Shimmer", 0.0f, 100.0f, 45.0f, Taper::linear, "%", lin, 20.0f, "depth" },
        { "length_ms", "Length", 5.0f, 35.0f, 22.0f, Taper::linear, "ms", lin, 20.0f, "length" },
        { "concentration", "Early taps", 0.0f, 100.0f, 65.0f, Taper::linear, "%", lin, 20.0f, "concentration" },
        { "decay_db", "Decay", 3.0f, 24.0f, 12.0f, Taper::linear, "dB", lin, 20.0f, "decay" },
        { "width", "Width", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "width" },
        { "mix", "Mix", 0.0f, 100.0f, 55.0f, Taper::linear, "%", lin, 20.0f, "mix" },
    };
}

void VelvetChorus::prepareCore()
{
    ringL.prepare (static_cast<int> (0.04 * sr) + 16);
    ringR.prepare (static_cast<int> (0.04 * sr) + 16);
}

void VelvetChorus::resetCore() noexcept
{
    ringL.reset();
    ringR.reset();
    ph1 = ph2 = 0.0;
    ctl = 0;
}

void VelvetChorus::tick (double xl, double xr, double, double& yl, double& yr) noexcept
{
    const double rate = static_cast<double> (next (rateHz));
    const double shimmer = pct (next (depth)) * 0.00125 * sr;
    const double total = std::clamp (static_cast<double> (next (lengthMs)) * 0.001 * sr, 64.0, static_cast<double> (ringL.mask - 80) - shimmer);
    const double conc = pct (next (concentration));
    const double decay = static_cast<double> (next (decayDb));
    const double st = pct (next (width));
    const double m = pct (next (mix));

    // Tap positions (log distribution, Eq. 11-12) and the right signs, every 16 samples
    if (ctl-- <= 0)
    {
        ctl = 15;
        for (int k = 0; k < taps; ++k)
        {
            const double kk = static_cast<double> (k);
            const double r2L = wrapRange ((kk + 1.0) * 0.6180339887, 0.1, 0.9);
            const double r2R = wrapRange ((kk + 1.0) * 0.3819660112 + 0.23, 0.1, 0.9);
            const double uL = (kk + r2L) / 16.0, uR = (kk + lerp (st, r2L, r2R)) / 16.0;
            const auto i = static_cast<std::size_t> (k);
            posL[i] = lerp (conc, uL, std::pow (uL, 1.85));
            posR[i] = lerp (conc, uR, std::pow (uR, 1.85));
            // Fixed signs, one bit per tap (the source's search: flat lows, low L/R coherence)
            const double sL = ((9977 >> k) & 1) == 1 ? 1.0 : -1.0;
            const double sR = ((43293 >> k) & 1) == 1 ? 1.0 : -1.0;
            signR[i] = lerp (st, sL, sR);
        }
    }

    ringL.write (xl);
    ringR.write (xr);
    ph1 = wrap01 (ph1 + rate / sr);
    ph2 = wrap01 (ph2 + rate * 1.31 / sr);
    const double s1 = std::sin (twoPi * ph1), c1 = std::cos (twoPi * ph1);
    const double s2 = std::sin (twoPi * ph2), c2 = std::cos (twoPi * ph2);
    const double seg[4] = { 1.0, std::pow (10.0, -0.05 * decay * 0.333), std::pow (10.0, -0.05 * decay * 0.667), std::pow (10.0, -0.05 * decay) };
    double accL = 0.0, accR = 0.0;
    for (int k = 0; k < taps; ++k)
    {
        const auto i = static_cast<std::size_t> (k);
        // sin (2π ph1 + k π/4) and cos (2π ph2 + k π/4) by angle addition
        const double ok = static_cast<double> (k) * 0.785398163397448;
        const double so = std::sin (ok), co = std::cos (ok);
        const double lfoL = (s1 * co + c1 * so) * shimmer;
        const double lfoR = (c2 * co - s2 * so) * shimmer;
        const double sL = ((9977 >> k) & 1) == 1 ? 1.0 : -1.0;
        const double g = seg[k / 4];
        accL += g * sL * ringL.read (std::max (2.0, 2.0 + posL[i] * total + lfoL));
        accR += g * signR[i] * ringR.read (std::max (2.0, 2.0 + posR[i] * total + lfoR));
    }
    ringL.advance();
    ringR.advance();
    const double norm = 1.0 / std::sqrt (4.0 * (seg[0] * seg[0] + seg[1] * seg[1] + seg[2] * seg[2] + seg[3] * seg[3]));
    const double dg = constantPowerDry (m), wg = constantPowerWet (m);
    yl = dg * xl + wg * accL * norm;
    yr = dg * xr + wg * accR * norm;
}

//==============================================================================
std::vector<ParamSpec> JunoChorus::paramSpecs() const
{
    return {
        { "rate_hz", "Rate", 0.1f, 5.0f, 0.55f, Taper::logarithmic, "Hz", mul, 20.0f, "rate" },
        { "depth", "Depth", 0.0f, 100.0f, 60.0f, Taper::linear, "%", lin, 20.0f, "depth" },
        { "delay_ms", "Delay", 1.5f, 15.0f, 3.6f, Taper::logarithmic, "ms", mul, 20.0f, "delay" },
        { "mode", "Mode I / I+II", 0.0f, 100.0f, 35.0f, Taper::linear, "%", lin, 20.0f, "mode" },
        { "compand", "Compander", 0.0f, 100.0f, 55.0f, Taper::linear, "%", lin, 20.0f, "compand" },
        { "warmth", "Warmth", 0.0f, 100.0f, 45.0f, Taper::linear, "%", lin, 20.0f, "warmth" },
        { "mix", "Mix", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "mix" },
    };
}

void JunoChorus::prepareCore()
{
    // The longest delay: 512 stages at the 6 kHz clock floor
    for (auto& s : side)
        s.ring.prepare (static_cast<int> (512.0 * sr / 12000.0) + 16);
}

void JunoChorus::resetCore() noexcept
{
    for (auto& s : side)
    {
        s.ring.reset();
        s.aa1 = s.aa2 = s.rec1 = s.rec2 = {};
        s.sat = {};
        s.compEnv = s.expEnv = 0.1;
        s.compPrev = s.dcX = s.dcY = 0.0;
        s.td = 160.0 * sr / 48000.0;
    }
    ph1 = ph2 = 0.0;
}

void JunoChorus::tick (double xl, double xr, double, double& yl, double& yr) noexcept
{
    const double rate = static_cast<double> (next (rateHz));
    const double dep = pct (next (depth)) * 0.48;
    const double nomDel = static_cast<double> (next (delayMs)) * 0.001;
    const double jMode = pct (next (mode));
    const double compAmt = pct (next (compand));
    const double warm = pct (next (warmth));
    const double m = pct (next (mix));

    const double rectA = 1.0 - std::exp (-1.0 / (0.025 * sr));
    ph1 = wrap01 (ph1 + rate / sr);
    ph2 = wrap01 (ph2 + (rate * 1.618 + 0.45) / sr);
    const double tri1 = tri (ph1), tri2 = tri (ph2);
    const double lfo[2] = { lerp (jMode, tri1, 0.65 * tri1 + 0.35 * tri2), lerp (jMode, -tri1, -0.65 * tri1 + 0.35 * tri2) };
    const double fClock0 = 512.0 / (2.0 * nomDel);
    const double avgA = 1.0 / std::clamp (nomDel * sr, 16.0, 2000.0);
    const double drive = 1.0 + warm * 0.85, bias = warm * 0.08, tb = std::tanh (bias);
    const double x[2] = { xl, xr };
    double wet[2] {};
    for (std::size_t c = 0; c < 2; ++c)
    {
        auto& s = side[c];
        // NE570 1.5:1 feedback compressor before the BBD (25 ms rectifier)
        s.compEnv += (std::abs (s.compPrev) - s.compEnv) * rectA;
        const double compIn = lerp (compAmt, x[c], x[c] * 0.72 / std::clamp (std::sqrt (s.compEnv + 0.0004), 0.12, 3.5));
        s.compPrev = compIn;

        // Clock swept linearly, so the delay warps as 1 / f_clock (Huovilainen Eq. 25)
        const double fClock = std::max (fClock0 * (1.0 + dep * lfo[c]), 6000.0);
        s.td += (512.0 * sr / (2.0 * fClock) - s.td) * avgA;
        const double aaHz = std::clamp (fClock * (0.42 - 0.18 * warm), 1800.0, 18000.0);
        const double aaA = onePoleCoeff (aaHz, sr), recA = onePoleCoeff (aaHz * 0.9, sr);
        const double bbdIn = s.aa2.tick (s.aa1.tick (compIn, aaA), aaA);
        // Charge-transfer asymmetry (opposite bias per side), saturating
        const double b = c == 0 ? bias : -bias;
        s.ring.write ((s.sat.tick (bbdIn * drive + b) - (c == 0 ? tb : -tb)) / drive);
        const double out = s.ring.read (std::clamp (s.td, 2.0, static_cast<double> (s.ring.mask - 6)));
        s.ring.advance();
        const double rec = s.rec2.tick (s.rec1.tick (out, recA), recA);

        // NE570 1:1.5 expander after it, then a DC blocker
        s.expEnv += (std::abs (rec) - s.expEnv) * rectA;
        const double expOut = lerp (compAmt, rec, rec * std::clamp (std::sqrt (s.expEnv + 0.0004) * 1.42, 0.1, 3.0));
        wet[c] = expOut - s.dcX + 0.995 * s.dcY;
        s.dcX = expOut;
        s.dcY = wet[c];
    }
    const double dg = constantPowerDry (m), wg = constantPowerWet (m);
    yl = dg * xl + wg * wet[0];
    yr = dg * xr + wg * wet[1];
}

//==============================================================================
std::vector<ParamSpec> SupersawChorus::paramSpecs() const
{
    return {
        { "rate_hz", "Animator rate", 0.1f, 2.0f, 0.65f, Taper::logarithmic, "Hz", mul, 20.0f, "rate" },
        { "detune", "Detune", 1.0f, 45.0f, 14.0f, Taper::linear, "cents", lin, 20.0f, "detune" },
        { "window_ms", "Window", 12.0f, 45.0f, 24.0f, Taper::linear, "ms", lin, 20.0f, "window" },
        { "depth", "PWM animator", 0.0f, 100.0f, 25.0f, Taper::linear, "%", lin, 20.0f, "depth" },
        { "width", "Spread", 0.0f, 100.0f, 85.0f, Taper::linear, "%", lin, 20.0f, "width" },
        { "voices", "Side voices", 0.0f, 100.0f, 65.0f, Taper::linear, "%", lin, 20.0f, "voices" },
    };
}

void SupersawChorus::prepareCore()
{
    ringL.prepare (static_cast<int> (0.05 * sr) + 16);
    ringR.prepare (static_cast<int> (0.05 * sr) + 16);
}

void SupersawChorus::resetCore() noexcept
{
    ringL.reset();
    ringR.reset();
    ramp = {};
    comp = {};
    t1 = t2 = t3 = pkL = pkR = dcXL = dcYL = dcXR = dcYR = 0.0;
}

double SupersawChorus::Comparator::tick (double u, double c) noexcept
{
    // 0.5 tanh (12 (u − c)) with first-order ADAA over u (c moves slowly)
    const double d = u - u1;
    const double y = std::abs (d) < 1.0e-6 ? 0.5 * std::tanh (12.0 * (0.5 * (u + u1) - c))
                                            : (logCosh (12.0 * (u - c)) - logCosh (12.0 * (u1 - c))) / (24.0 * d);
    u1 = u;
    return y;
}

void SupersawChorus::tick (double xl, double xr, double, double& yl, double& yr) noexcept
{
    const double rate = static_cast<double> (next (rateHz));
    const double cents = static_cast<double> (next (detuneCents)) * 0.3333;
    const double tau = std::clamp (static_cast<double> (next (windowMs)) * 0.001 * sr, 256.0, static_cast<double> (ringL.mask - 12));
    const double pwm = pct (next (depth));
    const double spread = pct (next (width));
    const double sideMix = pct (next (voices));

    ringL.write (xl);
    ringR.write (xr);
    // Four delay-line shifters at s, s^3, 1/s, 1/s^3: the delay grows at (1 − s) per sample (Eq. 25)
    const double s = std::pow (2.0, cents / 1200.0), s3 = s * s * s;
    const double ratios[4] = { s, s3, 1.0 / s, 1.0 / s3 };
    double v[4] {};
    for (std::size_t k = 0; k < 4; ++k)
    {
        ramp[k] = wrap01 (ramp[k] + (1.0 - ratios[k]) / tau);
        const double g1 = ramp[k], g2 = wrap01 (g1 + 0.5);
        const double w1 = 0.5 * (1.0 - std::cos (twoPi * g1));
        const auto& ring = (k == 0 || k == 3) ? ringL : ringR;  // +1 and -3 left, +3 and -1 right
        v[k] = w1 * ring.read (4.0 + g1 * tau) + (1.0 - w1) * ring.read (4.0 + g2 * tau);
    }

    // Three slow triangles: two swept delay voices and the Hutchins comparators
    t1 = wrap01 (t1 + rate * 0.73 / sr);
    t2 = wrap01 (t2 + rate / sr);
    t3 = wrap01 (t3 + rate * 1.37 / sr);
    const double tr1 = tri (t1), tr2 = tri (t2), tr3 = tri (t3);
    const double v5 = ringL.read (std::max (2.0, (3.75 + 2.92 * tr1) * 0.001 * sr));
    const double v6 = ringR.read (std::max (2.0, (4.375 + 2.92 * tr2) * 0.001 * sr));
    ringL.advance();
    ringR.advance();

    // Hutchins PWM animator on the envelope-normalised input (0.70 = the optimal duty width)
    const double pkRel = std::exp (-1.0 / (0.08 * sr));
    pkL = std::max (std::abs (xl), pkL * pkRel);
    pkR = std::max (std::abs (xr), pkR * pkRel);
    const double uL = xl / (pkL + 0.0001), uR = xr / (pkR + 0.0001);
    const double hutchL = xl - pwm * 0.45 * pkL * (comp[0].tick (uL, 0.70 * tr1) + comp[1].tick (uL, 0.70 * tr3));
    const double hutchR = xr - pwm * 0.45 * pkR * (comp[2].tick (uR, 0.70 * tr2) + comp[3].tick (uR, -0.70 * tr3));
    const double cleanL = hutchL - dcXL + 0.995 * dcYL;
    dcXL = hutchL;
    dcYL = cleanL;
    const double cleanR = hutchR - dcXR + 0.995 * dcYR;
    dcXR = hutchR;
    dcYR = cleanR;

    const double cross = 1.0 - 0.75 * spread;
    const double left = v[0] + v[3] + 0.85 * v5, right = v[2] + v[1] + 0.85 * v6;
    const double clusterL = (left + cross * right) * 0.35, clusterR = (right + cross * left) * 0.35;
    const double t = sideMix * 0.75;
    yl = lerp (t, cleanL, cleanL * 0.65 + clusterL);
    yr = lerp (t, cleanR, cleanR * 0.65 + clusterR);
}

//==============================================================================
std::vector<ParamSpec> ItdChorus::paramSpecs() const
{
    return {
        { "rate_hz", "Rate", 0.4f, 9.0f, 3.2f, Taper::logarithmic, "Hz", mul, 20.0f, "rate" },
        { "depth", "Zone", 0.0f, 100.0f, 55.0f, Taper::linear, "%", lin, 20.0f, "depth" },
        { "coupling", "Rate coupling", 0.0f, 100.0f, 85.0f, Taper::linear, "%", lin, 20.0f, "coupling" },
        { "center_ms", "Centre", 0.2f, 2.5f, 0.55f, Taper::logarithmic, "ms", mul, 20.0f, "center" },
        { "width", "Quadrature", 0.0f, 100.0f, 65.0f, Taper::linear, "%", lin, 20.0f, "width" },
        { "blend", "Blend", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "blend" },
        { "split", "Split L/R", 0.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 20.0f, "split" },
    };
}

void ItdChorus::prepareCore()
{
    ringL.prepare (static_cast<int> (0.01 * sr) + 16);
    ringR.prepare (static_cast<int> (0.01 * sr) + 16);
}

void ItdChorus::resetCore() noexcept
{
    ringL.reset();
    ringR.reset();
    ph1 = ph2 = 0.0;
    rate = static_cast<double> (getParam (rateHz));
}

void ItdChorus::tick (double xl, double xr, double, double& yl, double& yr) noexcept
{
    rate += (static_cast<double> (next (rateHz)) - rate) * (1.0 - std::exp (-1.0 / (0.008 * sr)));
    const double zone = pct (next (depth));
    const double coup = pct (next (coupling));
    const double centerParam = static_cast<double> (next (centerMs));
    const double quad = pct (next (width));
    const double m = pct (next (blend));
    const double route = pct (next (split));

    ringL.write (xl);
    ringR.write (xr);
    // Martens & Marui's useful-depth bounds (µs) at this rate (Fig. 2), blended with a fixed depth
    const double rReg = std::clamp (rate, 1.2, 9.0);
    const double lowUs = std::clamp (814.0 / rReg - 66.0, 25.0, 800.0);
    const double highUs = std::clamp (4800.0 / rReg - 350.0, 180.0, 2200.0);
    const double depthMs = lerp (coup, 0.20 + zone * 1.05, (lowUs + zone * (highUs - lowUs)) * 0.001);
    // The centre delay keeps the swing causal: the taps lead and lag the reference
    const double center = std::max (centerParam, depthMs + 0.06) * 0.001 * sr;
    const double swing = depthMs * 0.001 * sr;
    const double hi = static_cast<double> (ringL.mask - 6);
    const double refL = ringL.read (std::clamp (center, 2.0, hi));
    const double refR = ringR.read (std::clamp (center, 2.0, hi));

    ph1 = wrap01 (ph1 + rate / sr);
    ph2 = wrap01 (ph2 + rate * 1.19 / sr);
    const double l1 = std::sin (twoPi * ph1), r1 = std::sin (twoPi * (ph1 + 0.25 + 0.25 * quad));
    const double l2 = std::cos (twoPi * ph2), r2 = -l2;
    const double m1L = ringL.read (std::clamp (center + swing * l1, 2.0, hi));
    const double m1R = ringR.read (std::clamp (center + swing * r1, 2.0, hi));
    const double m2L = ringL.read (std::clamp (center * 1.35 + swing * 0.7 * l2, 2.0, hi));
    const double m2R = ringR.read (std::clamp (center * 1.35 + swing * 0.7 * r2, 2.0, hi));
    ringL.advance();
    ringR.advance();

    const double wetL = lerp (quad * 0.45, m1L, 0.7 * m1L + 0.5 * m2L);
    const double wetR = lerp (quad * 0.45, m1R, 0.7 * m1R + 0.5 * m2R);
    const double dg = constantPowerDry (m), wg = constantPowerWet (m);
    yl = lerp (route, dg * refL + wg * wetL, refL);
    yr = lerp (route, dg * refR + wg * wetR, wetR);
}

} // namespace tubarig
