// SPDX-License-Identifier: GPL-2.0-or-later
#include "OverdriveVariants.h"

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
double logCosh (double u)
{
    const double a = std::abs (u);
    return a + std::log1p (std::exp (-2.0 * a)) - 0.6931471805599453;
}
double glideCoeff (double rate) { return 1.0 - std::exp (-1.0 / (0.02 * rate)); }
double param (const EffectNode& node, int i) { return static_cast<double> (node.getParam (i)); }
} // namespace

double odfx::tptGain (double hz, double rate)
{
    const double g = std::tan (pi * std::min (hz, rate * 0.45) / rate);
    return g / (1.0 + g);
}

//==============================================================================
ParamSpec TriodeOverdrive::driveSpec() const
{
    return { "drive_db", "Drive", 0.0f, 40.0f, 6.0f, Taper::linear, "dB", lin, 20.0f, "drive" };
}

std::vector<ParamSpec> TriodeOverdrive::variantParams() const
{
    return {
        { "bias", "Bias", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "" },
        { "blocking_ms", "Blocking", 5.0f, 500.0f, 60.0f, Taper::logarithmic, "ms", mul, 20.0f, "" },
        { "stages", "Stages", 1.0f, 3.0f, 1.0f, Taper::integer, "", lin, 20.0f, "" },
    };
}

void TriodeOverdrive::prepareCore (double oversampledRate)
{
    rate = oversampledRate;
    kGlide = glideCoeff (rate);
    ggMiller = odfx::tptGain (10000.0, rate);
    ggDc = odfx::tptGain (10.0, rate);
}

void TriodeOverdrive::resetCore() noexcept
{
    drive.snap();
    bias.snap();
    blocking.snap();
    for (auto& s : vc)
        s.fill (0.0);
    miller = {};
    dc = {};
    bpNow = -1.0;
    operatingPoint (0.2 + 0.6 * bias.v);
}

void TriodeOverdrive::updateCore (int) noexcept
{
    drive.set (param (*this, driveDb));
    bias.set (std::clamp (param (*this, biasPct), 0.0, 100.0) * 0.01);
    blocking.set (std::clamp (param (*this, blockingMs), 5.0, 500.0));
    stageCount = std::clamp (static_cast<int> (std::lround (param (*this, numStages))), 1, 3);
}

// The idle point: the grid-conduction squash at vg = 0 is softplus (0) / 8; the small-signal
// slope there makes each stage unity gain
void TriodeOverdrive::operatingPoint (double bp) noexcept
{
    if (bp == bpNow)
        return;
    bpNow = bp;
    const double ve0 = -0.9 * 0.6931471805599453 * 0.125;
    const double base0 = softplus (6.0 * (ve0 + bp)) / 6.0;
    ip0 = base0 * std::sqrt (base0);
    const double sig0 = 1.0 / (1.0 + std::exp (-6.0 * (ve0 + bp)));
    invSlope = 1.0 / std::max (1.5 * std::sqrt (base0) * sig0 * 0.55, 0.0001);
}

void TriodeOverdrive::processCore (float* const* ch, int numCh, int n) noexcept
{
    for (int i = 0; i < n; ++i)
    {
        const double gIn = dbToGain (drive.next (kGlide)) * 2.0 * static_cast<double> (driveMod[i]);
        operatingPoint (0.2 + 0.6 * bias.next (kGlide));
        const double a = 1.0 / (blocking.next (kGlide) * 0.001 * rate);
        const double kc = std::min (100.0 * a, 0.5);
        // Odd stage counts invert: flip back; the cutoff ceiling is -6 dBFS at any bias
        const double scl = (stageCount == 2 ? 1.0 : -1.0) * 0.5 / std::max (ip0 * invSlope, 0.0001);
        for (int c = 0; c < numCh; ++c)
        {
            double y = static_cast<double> (ch[c][i]) * gIn;
            for (int s = 0; s < stageCount; ++s)
            {
                const double vin = y * (s == 0 ? 1.0 : 3.0);
                double& v = vc[static_cast<std::size_t> (s)][static_cast<std::size_t> (c)];
                const double vg = vin - v;
                v += a * vg + kc * std::max (vg, 0.0);
                const double ve = vg - 0.9 * softplus (8.0 * vg) * 0.125;
                const double base = softplus (6.0 * (ve + bpNow)) / 6.0;
                const double ip = base * std::sqrt (base);
                y = miller[static_cast<std::size_t> (s)][static_cast<std::size_t> (c)].tick ((ip0 - ip) * invSlope, ggMiller);
            }
            const double yo = y * scl;
            ch[c][i] = static_cast<float> (yo - dc[static_cast<std::size_t> (c)].tick (yo, ggDc));
        }
    }
}

//==============================================================================
ParamSpec TransformerOverdrive::driveSpec() const
{
    return { "drive_db", "Drive", 0.0f, 36.0f, 9.0f, Taper::linear, "dB", lin, 20.0f, "drive" };
}

std::vector<ParamSpec> TransformerOverdrive::variantParams() const
{
    return {
        { "core_size", "Core size", 0.1f, 2.0f, 1.0f, Taper::logarithmic, "", mul, 20.0f, "" },
        { "hysteresis", "Hysteresis", 0.0f, 100.0f, 40.0f, Taper::linear, "%", lin, 20.0f, "" },
        { "primary_hz", "Primary", 5.0f, 200.0f, 30.0f, Taper::logarithmic, "Hz", mul, 20.0f, "" },
    };
}

void TransformerOverdrive::prepareCore (double oversampledRate)
{
    rate = oversampledRate;
    kGlide = glideCoeff (rate);
    ggLeak = odfx::tptGain (8000.0, rate);
}

void TransformerOverdrive::resetCore() noexcept
{
    drive.snap();
    size.snap();
    hyst.snap();
    primary.snap();
    ucore.fill (0.0);
    play.fill (0.0);
    leak = {};
}

void TransformerOverdrive::updateCore (int) noexcept
{
    drive.set (std::clamp (param (*this, driveDb), 0.0, 36.0));
    size.set (std::clamp (param (*this, coreSize), 0.1, 2.0));
    hyst.set (std::clamp (param (*this, hysteresisPct), 0.0, 100.0) * 0.01);
    primary.set (std::clamp (param (*this, primaryHz), 5.0, 200.0));
}

void TransformerOverdrive::processCore (float* const* ch, int numCh, int n) noexcept
{
    const double dt = 1.0 / rate;
    for (int i = 0; i < n; ++i)
    {
        const double g = dbToGain (drive.next (kGlide)) * static_cast<double> (driveMod[i]);
        const double hy = hyst.next (kGlide);
        const double a = 2.0 * pi * primary.next (kGlide) / (1.0 + 3.0 * hy);
        const double phis = 0.0004 * size.next (kGlide);
        const double hc = 0.3 * phis * hy;
        const double w = 0.1 * phis;
        const double c = dt * a;
        for (int k = 0; k < numCh; ++k)
        {
            const auto kk = static_cast<std::size_t> (k);
            // One implicit Euler step: phis (tanh u' + c u') = flux + dt (v - a ih), Newton in u
            const double u0 = ucore[kk];
            const double ph = phis * std::tanh (u0);
            const double p = std::clamp (play[kk], ph - w, ph + w);
            const double ih = hc * (ph - p) / w;
            const double rhs = ph + dt * (g * static_cast<double> (ch[k][i]) - a * ih);
            double u = u0;
            for (int it = 0; it < 4; ++it)
            {
                const double t = std::tanh (u);
                const double du = (phis * (t + c * u) - rhs) / (phis * (1.0 - t * t + c));
                u -= std::clamp (du, -2.0, 2.0);
            }
            ucore[kk] = u;
            const double phNew = phis * std::tanh (u);
            play[kk] = std::clamp (p, phNew - w, phNew + w);
            ch[k][i] = static_cast<float> (leak[kk].tick ((phNew - ph) / dt, ggLeak) / g);
        }
    }
}

//==============================================================================
ParamSpec TubeScreamerOverdrive::driveSpec() const
{
    return { "drive_db", "Drive", 0.0f, 40.0f, 15.0f, Taper::linear, "dB", lin, 20.0f, "drive" };
}

std::vector<ParamSpec> TubeScreamerOverdrive::variantParams() const
{
    return {
        { "bass_cut_hz", "Bass cut", 40.0f, 800.0f, 250.0f, Taper::logarithmic, "Hz", mul, 20.0f, "" },
    };
}

void TubeScreamerOverdrive::prepareCore (double oversampledRate)
{
    rate = oversampledRate;
    kGlide = glideCoeff (rate);
    ggBranch = odfx::tptGain (6000.0, rate);
    ggDc = odfx::tptGain (10.0, rate);
}

void TubeScreamerOverdrive::resetCore() noexcept
{
    drive.snap();
    bassCut.snap();
    hp = {};
    branch = {};
    dc = {};
    u1.fill (0.0);
}

void TubeScreamerOverdrive::updateCore (int) noexcept
{
    drive.set (std::clamp (param (*this, driveDb), 0.0, 40.0));
    bassCut.set (std::clamp (param (*this, bassCutHz), 40.0, 800.0));
}

void TubeScreamerOverdrive::processCore (float* const* ch, int numCh, int n) noexcept
{
    constexpr double vd = 0.3;  // the diode knee in digital full scale
    for (int i = 0; i < n; ++i)
    {
        const double g = std::max (dbToGain (drive.next (kGlide)) * static_cast<double> (driveMod[i]) - 1.0, 0.0);
        const double ggHp = odfx::tptGain (bassCut.next (kGlide), rate);
        for (int k = 0; k < numCh; ++k)
        {
            const auto kk = static_cast<std::size_t> (k);
            const double x = static_cast<double> (ch[k][i]);
            const double b = branch[kk].tick (g * (x - hp[kk].tick (x, ggHp)), ggBranch);
            // Diode limiter in the feedback loop: dry + limited branch (ADAA tanh)
            const double u = b / vd;
            const double du = u - u1[kk];
            const double lim = std::abs (du) < 1.0e-5 ? std::tanh (0.5 * (u + u1[kk])) : (logCosh (u) - logCosh (u1[kk])) / du;
            u1[kk] = u;
            const double y = x + vd * lim;
            ch[k][i] = static_cast<float> (y - dc[kk].tick (y, ggDc));
        }
    }
}

//==============================================================================
ParamSpec ConsoleOverdrive::driveSpec() const
{
    return { "drive_db", "Input", -24.0f, 24.0f, 0.0f, Taper::linear, "dB", lin, 20.0f, "drive" };
}

std::vector<ParamSpec> ConsoleOverdrive::variantParams() const
{
    std::vector<ParamSpec> p {
        { "level_drive_db", "Level drive", -12.0f, 12.0f, 0.0f, Taper::linear, "dB", lin, 20.0f, "" },
        { "comp", "Comp", 1.0f, 10.0f, 2.0f, Taper::linear, "", lin, 20.0f, "" },
        { "attack_ms", "Attack", 0.1f, 10.0f, 0.5f, Taper::logarithmic, "ms", mul, 20.0f, "attack" },
        { "release_ms", "Release", 10.0f, 1000.0f, 500.0f, Taper::logarithmic, "ms", mul, 20.0f, "release" },
        { "auto_gain", "Auto gain", 0.0f, 1.0f, 0.0f, Taper::toggle, "", lin, 20.0f, "auto_gain" },
        { "mode", "Mode", 0.0f, 1.0f, 0.0f, Taper::integer, "", lin, 20.0f, "" },
    };
    p.back().choices = "AC1|AC101";
    return p;
}

void ConsoleOverdrive::prepareCore (double oversampledRate)
{
    rate = oversampledRate;
    kGlide = glideCoeff (rate);
}

void ConsoleOverdrive::resetCore() noexcept
{
    input.snap();
    levelDrive.snap();
    comp.snap();
    attack.snap();
    release.snap();
    levelS = 0.0;
}

void ConsoleOverdrive::updateCore (int) noexcept
{
    input.set (std::clamp (param (*this, driveDb), -24.0, 24.0));
    levelDrive.set (std::clamp (param (*this, levelDriveDb), -12.0, 12.0));
    comp.set (std::clamp (param (*this, compAmount), 1.0, 10.0));
    attack.set (std::clamp (param (*this, attackMs), 0.1, 10.0));
    release.set (std::clamp (param (*this, releaseMs), 10.0, 1000.0));
    autoOn = param (*this, autoGain) >= 0.5;
    ac101 = param (*this, curveMode) >= 0.5;
}

void ConsoleOverdrive::processCore (float* const* ch, int numCh, int n) noexcept
{
    for (int i = 0; i < n; ++i)
    {
        const double mod = static_cast<double> (driveMod[i]);
        const double inGain = dbToGain (input.next (kGlide)) * mod;
        const double ld = dbToGain (levelDrive.next (kGlide));
        const double cv = comp.next (kGlide);
        const double a = 0.75 - (cv - 1.0) * 0.075;
        const double attackK = 1.0 / (rate * attack.next (kGlide) * 0.001);
        const double releaseK = 1.0 / (rate * release.next (kGlide) * 0.001);
        // Auto gain compensates the input (the knob and the mod) and the curve's knee
        const double out = autoOn ? std::min ((1.0 / (1.0 - (cv - 1.0) * 0.075)) / inGain, 16.0) : 1.0;

        // Stereo-linked level (before the input gain, as the source)
        double level = 0.0;
        for (int k = 0; k < numCh; ++k)
            level = std::max (level, std::abs (static_cast<double> (ch[k][i])));
        levelS += (level - levelS) * (level > levelS ? attackK : releaseK);
        const double xl = levelS * inGain * ld;
        double gr = std::min ((xl * xl * 0.5 - 1.0) * (xl * xl * 0.5 - 1.0) + xl * a, 1.0);
        if (ac101 && xl > 1.0)
            gr = 1.0 / (xl + 0.00001) * (a + 0.25);
        const double gain = inGain * gr * out;
        for (int k = 0; k < numCh; ++k)
            ch[k][i] = static_cast<float> (static_cast<double> (ch[k][i]) * gain);
    }
}

//==============================================================================
namespace
{
using odfx::Filter2;

Filter2 normalised (double a0, double a1, double a2, double b0, double b1, double b2)
{
    return { a0 / b0, a1 / b0, a2 / b0, -b1 / b0, -b2 / b0 };
}

Filter2 highpass (double fk, double q, bool secondOrder)
{
    const double t = std::tan (fk * pi), t2 = t * t;
    if (secondOrder)
        return normalised (1.0, -2.0, 1.0, q * t + 1.0 + t2, t2 * 2.0 - 2.0, 1.0 - q * t + t2);
    return normalised (1.0, -1.0, 0.0, t + 1.0, t - 1.0, 0.0);
}

/** One first-order shelf section (a0, a1, b1 normalised by b0); `tanFirst` selects the
    source's two forms (t * g + 1 vs t + g). */
struct Shelf1
{
    double a0, a1, b1;
};

Shelf1 shelf1 (double fk, double gainDb, bool tanTimesGain)
{
    const double t = std::tan (fk * pi);
    const double k = dbToGain (gainDb);
    const double boost = gainDb >= 0.0 ? k : 1.0;
    const double cut = gainDb < 0.0 ? 1.0 / k : 1.0;
    double a0, a1, b0, b1;
    if (tanTimesGain)
    {
        a0 = t * boost + 1.0;
        a1 = t * boost - 1.0;
        b0 = t * cut + 1.0;
        b1 = t * cut - 1.0;
    }
    else
    {
        a0 = t + boost;
        a1 = t - boost;
        b0 = t + cut;
        b1 = t - cut;
    }
    return { a0 / b0, a1 / b0, b1 / b0 };
}

Filter2 combine (const Shelf1& f, const Shelf1& s)
{
    return { f.a0 * s.a0, f.a0 * s.a1 + f.a1 * s.a0, f.a1 * s.a1, -(f.b1 + s.b1), -(f.b1 * s.b1) };
}

Filter2 bump1 (double fkA, double dbA, double fkB, double dbB) { return combine (shelf1 (fkA, dbA, true), shelf1 (fkB, dbB, true)); }

Filter2 bump2 (double fk, double gainDb, double dryMix)
{
    const double t = std::tan (fk * pi), t2 = t * t;
    const double k = dbToGain (gainDb);
    const double scale = std::sqrt (std::abs (gainDb / 12.0));
    const double boost = gainDb >= 0.0 ? k : 1.0;
    const double cut = gainDb < 0.0 ? 1.0 / k : 1.0;
    const double m = std::pow (dryMix, fk * 10.0 + 0.1);
    const double half = 1.0 - m * 0.5;
    const double sq2 = std::sqrt (2.0);
    double A = gainDb >= 0.0 ? scale * half * -6.0 + sq2 : scale * half * -6.4 + sq2;
    double B = gainDb >= 0.0 ? scale * half * -6.4 + sq2 : scale * half * -6.0 + sq2;
    A *= std::sqrt (boost) * t;
    B *= std::sqrt (cut) * t;
    const double da0 = 1.0 + A + t2 * boost, da1 = boost * 2.0 * t2 - 2.0, da2 = 1.0 - A + t2 * boost;
    const double db0 = 1.0 + B + t2 * cut, db1 = cut * 2.0 * t2 - 2.0, db2 = 1.0 - B + t2 * cut;
    const double wa0 = boost * t + 1.0, wa1 = boost * t - 1.0;
    const double wb0 = cut * t + 1.0, wb1 = cut * t - 1.0;
    return normalised (da0 * m + wa0 * (1.0 - m), da1 * m + wa1 * (1.0 - m), da2 * m,
                       db0 * m + wb0 * (1.0 - m), db1 * m + wb1 * (1.0 - m), db2 * m);
}

Filter2 bump3 (double fk, double gainDb)
{
    const double t = std::tan (fk * pi), t2 = t * t;
    const double scale = std::abs (gainDb / 12.0);
    const double k = dbToGain (gainDb);
    const double k1 = (t + 1.0) * 0.5;
    double s1, s2, sA, sB;
    if (gainDb < 0.0)
    {
        s1 = k1;
        s2 = k1 / k;
        sA = (s2 * fk + 1.0 - fk) * scale + 1.0 - scale;
        sB = 1.0;
    }
    else
    {
        s1 = k * k1;
        s2 = k1;
        sA = 1.0;
        sB = (s1 * fk + 1.0 - fk) * scale + 1.0 - scale;
    }
    return normalised (t * s1 + sB + t2, t2 * 2.0 - sB * 2.0, sB - s1 * t + t2,
                       s2 * t + sA + t2, t2 * 2.0 - sA * 2.0, sA - s2 * t + t2);
}

double tapeCurve (bool modern, int speed) { return (modern ? 0.3 : 0.05) + 0.05 * speed; }
} // namespace

ParamSpec Tape2Overdrive::driveSpec() const
{
    return { "drive_db", "Input", -24.0f, 24.0f, 0.0f, Taper::linear, "dB", lin, 20.0f, "drive" };
}

std::vector<ParamSpec> Tape2Overdrive::variantParams() const
{
    std::vector<ParamSpec> p {
        { "rolloff_hz", "Rolloff", 20.0f, 100.0f, 35.0f, Taper::logarithmic, "Hz", mul, 20.0f, "" },
        { "bump", "Bump", 0.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 20.0f, "" },
        { "model", "Model", 0.0f, 5.0f, 0.0f, Taper::integer, "", lin, 20.0f, "" },
        { "bias_db", "Bias", -12.0f, 12.0f, 0.0f, Taper::linear, "dB", lin, 20.0f, "" },
        { "release_ms", "Release", 10.0f, 1000.0f, 500.0f, Taper::logarithmic, "ms", mul, 20.0f, "release" },
        { "speed", "Speed", 0.0f, 2.0f, 1.0f, Taper::integer, "", lin, 20.0f, "" },
        { "eq", "EQ", 0.0f, 1.0f, 0.0f, Taper::integer, "", lin, 20.0f, "" },
        { "tape", "Tape", 0.0f, 1.0f, 0.0f, Taper::integer, "", lin, 20.0f, "" },
        { "auto_gain", "Auto gain", 0.0f, 1.0f, 0.0f, Taper::toggle, "", lin, 20.0f, "auto_gain" },
    };
    p[2].choices = "Swiss|Japan-O|USA-M|USA-A|Japan-S|Japan-T";
    p[5].choices = "7.5 ips|15 ips|30 ips";
    p[6].choices = "IEC 1|IEC 2";
    p[7].choices = "Vintage|Modern";
    return p;
}

void Tape2Overdrive::prepareCore (double oversampledRate)
{
    rate = oversampledRate;
    levelK = 1.0 / (rate * 0.003);
    attackK = 1.0 / (rate * 0.003);
    kSample = glideCoeff (rate);
}

void Tape2Overdrive::resetCore() noexcept
{
    input.snap();
    rolloff.snap();
    bump.snap();
    bias.snap();
    release.snap();
    chans = {};
    dRolloff = -1.0;  // force a design
    design();
}

void Tape2Overdrive::updateCore (int numOversampled) noexcept
{
    kBlock = 1.0 - std::exp (-static_cast<double> (numOversampled) / (0.02 * rate));
    input.set (std::clamp (param (*this, driveDb), -24.0, 24.0));
    rolloff.set (std::clamp (param (*this, rolloffHz), 20.0, 100.0));
    bump.set (std::clamp (param (*this, bumpPct), 0.0, 100.0) * 0.01);
    bias.set (std::clamp (param (*this, biasDb), -12.0, 12.0));
    release.set (std::clamp (param (*this, releaseMs), 10.0, 1000.0));
    autoOn = param (*this, autoGain) >= 0.5;
    // Block-rate glides: the filters are redesigned once per block while they move
    rolloff.next (kBlock);
    bump.next (kBlock);
    bias.next (kBlock);
    release.next (kBlock);
    design();
}

void Tape2Overdrive::design() noexcept
{
    const int model = std::clamp (static_cast<int> (std::lround (param (*this, machine))), 0, 5);
    const int speed = std::clamp (static_cast<int> (std::lround (param (*this, tapeSpeed))), 0, 2);
    const int eq = std::clamp (static_cast<int> (std::lround (param (*this, eqType))), 0, 1);
    const int tape = std::clamp (static_cast<int> (std::lround (param (*this, tapeType))), 0, 1);
    modern = tape == 1;
    curveA = tapeCurve (modern, speed);
    releaseK = 1.0 / (rate * release.v * 0.001);
    biasLin = dbToGain (bias.v);

    // Auto gain (the source's get_auto_gain): the input knob comes back out in processCore
    {
        const double bl = bias.v < 0.0 ? dbToGain (bias.v) : 1.0;
        const double x = (bl / 2.0 - 1.0) * (bl / 2.0 - 1.0);
        outGain = 1.0 / std::min (curveA * bl + x, 1.0);
    }

    if (rolloff.v == dRolloff && bump.v == dBump && bias.v == dBias && model == dMachine && speed == dSpeed && eq == dEq && tape == dTape)
        return;
    dRolloff = rolloff.v;
    dBump = bump.v;
    dBias = bias.v;
    dMachine = model;
    dSpeed = speed;
    dEq = eq;
    dTape = tape;

    const double r = rolloff.v / rate, sb = std::sqrt (bump.v);
    switch (model)
    {
        case 0: flt1 = highpass (r, 1.614 - sb * 1.164, true); flt2 = bump1 (r, 0.0, r, 0.0); break;
        case 1: flt1 = highpass (r * 0.5, 2.0, true); flt2 = bump2 (r, 2.2 * sb, 0.98); break;
        case 2: flt1 = highpass (r, 1.414, false); flt2 = bump1 (r * 1.5, 18.0 * sb, r * 8.0, -9.0 * sb); break;
        case 3: flt1 = highpass (r, 1.414 - sb * 1.014, true); flt2 = bump3 (r * 2.0, sb * -6.0); break;
        case 4: flt1 = highpass (r, 1.514 - sb * 1.064, true); flt2 = bump1 (r, -9.0 * sb, r * 4.0, 6.0 * sb); break;
        default: flt1 = highpass (r, 1.4 - sb * 1.05, true); flt2 = bump2 (r * 2.0, -2.0 * sb, 0.97); break;
    }

    // The dynamic EQ: the source scales its shelf gains by bias (in dB) / 12
    const double b12 = bias.v / 12.0;
    if (eq == 1)
    {
        static constexpr double highHz[] = { 12000.0, 16000.0, 12000.0 };
        static constexpr double highDb[] = { -18.0, -7.0, 0.0 };
        static constexpr double lowDb[] = { 7.5, 7.5, 0.0 };
        const auto s = static_cast<std::size_t> (speed);
        const double fh = highHz[s] / rate, fl = 30.0 / rate;
        dynA = combine (shelf1 (fh, highDb[s] * b12, false), shelf1 (fl, lowDb[s] * b12, true));
        dynB = combine (shelf1 (fh, 0.0, false), shelf1 (fl, 0.0, true));
    }
    else
    {
        static constexpr double highHzA[] = { 11000.0, 12000.0, 10000.0 };
        static constexpr double highDb[] = { -15.0, -10.0, 3.0 };
        static constexpr double highHzB[] = { 10000.0, 10000.0, 12000.0 };
        const auto s = static_cast<std::size_t> (speed);
        const double fa = highHzA[s] / rate, fb = highHzB[s] / rate;
        dynA = combine (shelf1 (fa, highDb[s] * b12, false), shelf1 (fa, 0.0, false));
        dynB = combine (shelf1 (fb, 0.0, false), shelf1 (fb, 0.0, false));
    }
}

void Tape2Overdrive::processCore (float* const* ch, int numCh, int n) noexcept
{
    for (int i = 0; i < n; ++i)
    {
        const double g = dbToGain (input.next (kSample)) * static_cast<double> (driveMod[i]);
        const double out = autoOn ? std::min (outGain / g, 16.0) : 1.0;
        for (int k = 0; k < numCh; ++k)
        {
            auto& c = chans[static_cast<std::size_t> (k)];
            const double x1 = c.f2.tick (flt2, c.f1.tick (flt1, static_cast<double> (ch[k][i]) * g));

            // Saturation: a level follower (attack faster on louder signal) rides the curve
            const double xLevel = std::abs (x1);
            const double ak = std::min (attackK * xLevel, 1.0);
            c.levelS += (xLevel - c.levelS) * (xLevel > c.levelS ? ak : releaseK);
            double level = c.levelS * biasLin;
            const double l2 = modern ? level * level : level;
            double gr = std::min ((l2 * 0.5 - 1.0) * (l2 * 0.5 - 1.0) + level * curveA, 1.0);
            if (level > 1.0)
                gr = 1.0 / (level + 0.00001) * (curveA + 0.25);
            const double x2 = x1 * gr;

            // Dynamic EQ: crossfade the two shelf designs by the (smoothed) level
            level = std::min (level, 1.0);
            c.levelS2 += levelK * (level - c.levelS2);
            const double m = c.levelS2, w = 1.0 - m;
            const Filter2 dyn { dynA.a0 * m + dynB.a0 * w, dynA.a1 * m + dynB.a1 * w, dynA.a2 * m + dynB.a2 * w,
                                dynA.b1 * m + dynB.b1 * w, dynA.b2 * m + dynB.b2 * w };
            ch[k][i] = static_cast<float> (c.dyn.tick (dyn, x2) * out);
        }
    }
}

} // namespace tubarig
