// SPDX-License-Identifier: GPL-2.0-or-later
#include "TremoloBlocks.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
constexpr double pi = 3.14159265358979323846;
constexpr double twoPi = 2.0 * pi;
constexpr double butterworth = 0.70710678118654752;  // damping 1 / (2 Q)
constexpr auto lin = SmoothMode::linear;
constexpr auto mul = SmoothMode::multiplicative;

double wrap01 (double x) { return x - std::floor (x); }
constexpr int subdivEighth = 5;  // 1/8 of the table (PLAN_TEMPO §1.3)
double pct (float v) { return 0.01 * static_cast<double> (v); }
double slew (double seconds, double sr) { return 1.0 - std::exp (-1.0 / (seconds * sr)); }

/** The held tuba pitch (55 Hz, A1, before the first note), slewed over 20 ms. */
void followPitch (double& f0, double pitchHz, double sr)
{
    const double target = pitchHz > 20.0 && pitchHz < 1200.0 ? pitchHz : f0;
    f0 += (target - f0) * slew (0.02, sr);
}
} // namespace

//==============================================================================
std::vector<ParamSpec> ClassicTremolo::paramSpecs() const
{
    return {
        { "rate_hz", "Rate", 0.05f, 20.0f, 5.0f, Taper::logarithmic, "Hz", mul, 20.0f, "rate" },
        { "depth", "Depth", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "depth" },
        { "shape", "Sine / tri / square", 0.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 20.0f, "shape" },
        { "width", "Spread (autopan)", 0.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 20.0f, "width" },
        tempo::syncParam(),
        tempo::subdivParam (subdivEighth),
    };
}

void ClassicTremolo::tick (double xl, double xr, double, double& yl, double& yr) noexcept
{
    const double rate = static_cast<double> (next (rateHz));
    const double d = pct (next (depth));
    const double s = pct (next (shape));
    const double spread = pct (next (width));
    const double phase = lfo.next (freePhase, rate, sr, beat);

    // Sine → triangle (s = 0.5) → soft square (s = 1), all −1..1 on the same phase
    const auto wave = [s] (double ph)
    {
        const double sine = std::sin (twoPi * ph);
        const double triangle = (2.0 / pi) * std::asin (sine);
        if (s <= 0.5)
            return sine + 2.0 * s * (triangle - sine);
        const double square = std::tanh (4.0 * sine) / std::tanh (4.0);
        return triangle + (2.0 * s - 1.0) * (square - triangle);
    };
    const double gl = 1.0 - d * 0.5 * (1.0 - wave (phase));
    const double gr = 1.0 - d * 0.5 * (1.0 - wave (wrap01 (phase + 0.5 * spread)));
    yl = xl * gl;
    yr = xr * gr;
}

//==============================================================================
std::vector<ParamSpec> HarmonicTremolo2::paramSpecs() const
{
    std::vector<ParamSpec> p {
        { "rate_hz", "Rate", 0.05f, 12.0f, 3.2f, Taper::logarithmic, "Hz", mul, 20.0f, "rate" },
        { "depth", "Depth", 0.0f, 100.0f, 85.0f, Taper::linear, "%", lin, 20.0f, "depth" },
        { "shape", "Sine / square", 0.0f, 100.0f, 25.0f, Taper::linear, "%", lin, 20.0f, "shape" },
        { "width", "Spread", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "width" },
        { "split", "Split", 0.0f, 5.0f, 1.0f, Taper::integer, "x f0", lin, 20.0f, "split" },
    };
    p[split].choices = "2/1|3/1|5/2|4/1|6/1|8/1";
    p.push_back (tempo::syncParam());
    p.push_back (tempo::subdivParam (subdivEighth));
    return p;
}

void HarmonicTremolo2::resetCore() noexcept
{
    lo = {};
    freePhase = 0.0;
    lfo.reset();
    f0 = 55.0;
    xo = 165.0;
}

void HarmonicTremolo2::tick (double xl, double xr, double, double& yl, double& yr) noexcept
{
    const double rate = static_cast<double> (next (rateHz));
    const double d = pct (next (depth));
    const double s = pct (next (shape));
    const double spread = pct (next (width));
    static constexpr double multiples[6] = { 2.0, 3.0, 2.5, 4.0, 6.0, 8.0 };
    const double mult = multiples[std::clamp (static_cast<int> (std::lround (next (split))), 0, 5)];

    followPitch (f0, pitchHz, sr);
    xo += (std::clamp (f0 * mult, 30.0, sr * 0.45) - xo) * slew (0.03, sr);
    const double phase = lfo.next (freePhase, rate, sr, beat);

    // Sine → cube: lingers at the extremes, a squarer tremolo from the same phase
    const auto wave = [s] (double ph)
    {
        const double sine = std::sin (twoPi * ph);
        return sine + s * (sine * sine * sine - sine);
    };
    const double ml = wave (phase), mr = wave (wrap01 (phase + 0.5 * spread));
    const double a = 1.0 - std::exp (-twoPi * std::clamp (xo, 30.0, sr * 0.45) / sr);
    lo[0] += a * (xl - lo[0]);
    lo[1] += a * (lo[0] - lo[1]);
    lo[2] += a * (xr - lo[2]);
    lo[3] += a * (lo[2] - lo[3]);
    // Complementary bands, gains in antiphase: depth 0 is the input exactly
    yl = lo[1] * std::max (1.0 - d * ml, 0.0) + (xl - lo[1]) * std::max (1.0 + d * ml, 0.0);
    yr = lo[3] * std::max (1.0 - d * mr, 0.0) + (xr - lo[3]) * std::max (1.0 + d * mr, 0.0);
}

//==============================================================================
std::vector<ParamSpec> HarmonicTremolo3::paramSpecs() const
{
    return {
        { "rate_hz", "Rate", 0.05f, 12.0f, 1.0f, Taper::logarithmic, "Hz", mul, 20.0f, "rate" },
        { "depth", "Depth", 0.0f, 100.0f, 75.0f, Taper::linear, "%", lin, 20.0f, "depth" },
        { "rotation", "Rotation", 0.0f, 100.0f, 85.0f, Taper::linear, "%", lin, 20.0f, "rotation" },
        { "low_split", "Low split", 3.0f, 6.0f, 4.0f, Taper::linear, "x f0", lin, 20.0f, "low_split" },
        { "high_split", "High split", 7.0f, 12.0f, 8.0f, Taper::linear, "x f0", lin, 20.0f, "high_split" },
        { "sub_hold", "Sub hold", 0.0f, 100.0f, 70.0f, Taper::linear, "%", lin, 20.0f, "sub_hold" },
        tempo::syncParam(),
        tempo::subdivParam (subdivEighth),
    };
}

void HarmonicTremolo3::resetCore() noexcept
{
    bands = {};
    freePhase = 0.0;
    lfo.reset();
    f0 = 55.0;
    spLo = 220.0;
    spHi = 440.0;
}

void HarmonicTremolo3::Bands::split (double x, const SvfCoeffs& lo, const SvfCoeffs& hi, double& low, double& mid, double& high) noexcept
{
    // LR4 = two Butterworth stages; the low band passes the upper crossover's allpass
    const auto first = a.tick (x, lo);
    const double lowRaw = b.tick (first.lp, lo).lp;
    const double rest = c.tick (first.hp, lo).hp;
    const auto second = d.tick (rest, hi);
    mid = e.tick (second.lp, hi).lp;
    high = f.tick (second.hp, hi).hp;
    low = lowRaw - 4.0 * hi.r * g.tick (lowRaw, hi).bp;
}

void HarmonicTremolo3::tick (double xl, double xr, double, double& yl, double& yr) noexcept
{
    const double rate = static_cast<double> (next (rateHz));
    const double d = pct (next (depth));
    const double rotAmt = pct (next (rotation));
    const double multLo = static_cast<double> (next (lowSplit));
    const double multHi = static_cast<double> (next (highSplit));
    const double hold = pct (next (subHold));

    followPitch (f0, pitchHz, sr);
    const double k = slew (0.03, sr);
    spLo += (std::clamp (f0 * multLo, 25.0, sr * 0.2) - spLo) * k;
    spHi += (std::clamp (f0 * multHi, 25.0, sr * 0.45) - spHi) * k;
    const double fLo = std::clamp (spLo, 25.0, sr * 0.2);
    loC.set (fLo, sr, butterworth);
    hiC.set (std::clamp (std::max (spHi, fLo * 1.05), 25.0, sr * 0.45), sr, butterworth);

    // Three phases; at rotation 1 a third of a cycle apart, so the gains sum to 3
    const double phase = lfo.next (freePhase, rate, sr, beat);
    const double rot = rotAmt / 3.0;
    const double sA = std::sin (twoPi * phase), sB = std::sin (twoPi * (phase + rot)), sC = std::sin (twoPi * (phase + 2.0 * rot));
    const double eNet = (1.0 - hold) * sA + sB + sC;
    const double comp = 0.5 * rotAmt * d * eNet;
    const double gLo = std::max (1.0 - d * (1.0 - hold) * sA, 0.0);
    const double gMid = std::max (1.0 - d * sB + comp, 0.0);
    const double gHi = std::max (1.0 - d * sC + comp, 0.0);

    double low = 0.0, mid = 0.0, high = 0.0;
    bands[0].split (xl, loC, hiC, low, mid, high);
    yl = low * gLo + mid * gMid + high * gHi;
    bands[1].split (xr, loC, hiC, low, mid, high);
    yr = low * gLo + mid * gMid + high * gHi;
}

} // namespace tubarig
