// SPDX-License-Identifier: GPL-2.0-or-later
#include "SynthBlocks.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
constexpr auto lin = SmoothMode::linear;
constexpr auto mul = SmoothMode::multiplicative;
constexpr double pi = 3.141592653589793;
constexpr double twoPi = 2.0 * pi;

// The sources' voices sit well over the dry tuba (Reese +8.9 dB, VPS +12.6 dB RMS on the
// fixture): trimmed so a voice at mix 100 is about as loud as the horn it replaces
constexpr double reeseTrim = 0.35481338923357547;  // -9 dB
constexpr double vpsTrim = 0.23713737056616552;    // -12.5 dB
// Quadrature Chebyshev's wet sits ~3.8 dB under its input on the fixtures: +3.5 dB after its tanh
constexpr double shaperTrim = 1.4962356560944334;

double wrap01 (double x) { return x - std::floor (x); }
double follow (double sr, double seconds) { return 1.0 - std::exp (-1.0 / (seconds * sr)); }
double onePole (double sr, double hz) { return 1.0 - std::exp (-twoPi * hz / sr); }

// Band-limited saw: the naive ramp minus the polyBLEP correction at its jump
double saw (double t, double dt)
{
    double blep = 0.0;
    if (t < dt)
    {
        const double x = t / dt;
        blep = x + x - x * x - 1.0;
    }
    else if (t > 1.0 - dt)
    {
        const double x = (t - 1.0) / dt;
        blep = x * x + x + x + 1.0;
    }
    return 2.0 * t - 1.0 - blep;
}

/** The input's own peak follower (3 ms / 80 ms), for the synth voices' gates. */
void followEnv (double& env, double x, double atk, double rel)
{
    env += (x - env) * (x > env ? atk : rel);
}
} // namespace

//==============================================================================
// Reese
std::vector<ParamSpec> ReeseSynth::paramSpecs() const
{
    return {
        { "detune", "Detune", 0.0f, 100.0f, 20.0f, Taper::linear, "ct", lin, 20.0f, "detune" },
        { "motion", "Motion", 0.0f, 100.0f, 35.0f, Taper::linear, "%", lin, 20.0f, "" },
        { "motion_hz", "Motion rate", 0.02f, 2.0f, 0.12f, Taper::logarithmic, "Hz", mul, 20.0f, "" },
        { "tone_hz", "Tone", 200.0f, 12000.0f, 7000.0f, Taper::logarithmic, "Hz", mul, 20.0f, "tone" },
        { "glide_ms", "Glide", 0.0f, 200.0f, 9.0f, Taper::linear, "ms", lin, 20.0f, "glide" },
        { "stereo", "Stereo", 0.0f, 100.0f, 40.0f, Taper::linear, "%", lin, 20.0f, "width" },
        { "mix", "Mix", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "mix" },
        tempo::syncParam(),
        tempo::subdivParam (0),  // 4 bar: 0.125 Hz at 120 BPM, near the free 0.12 Hz
    };
}

void ReeseSynth::resetCore() noexcept
{
    motionPhase.reset();
    ph1 = ph2 = ph3 = lfoPh = env = 0.0;
    lp1L = lp2L = lp1R = lp2R = 0.0;
    f0 = f0Hold = 55.0;
    atk = follow (sr, 0.003);
    rel = follow (sr, 0.080);
}

void ReeseSynth::beginBlock() noexcept
{
    if (pitchHz > 15.0 && pitchHz < 1200.0)
        f0Hold = pitchHz;  // the last valid pitch is held
    synced = getParam (sync) >= 0.5f;
    if (synced)
        motionPhase.begin (beat, subdivisionBeats (static_cast<int> (getParam (subdiv)), beats.beatsPerBar()),
                           tempo::SyncedPhase::off, beats.tempo().barSample, beats.tempo().generation);
}

void ReeseSynth::tick (double xl, double xr, double, double& yl, double& yr) noexcept
{
    const double det = static_cast<double> (next (detune)), mot = static_cast<double> (next (motion)) * 0.01;
    const double rate = static_cast<double> (next (motionHz)), tone = static_cast<double> (next (toneHz));
    const double glide = static_cast<double> (next (glideMs)), sp = static_cast<double> (next (stereo)) * 0.01;
    const double w = static_cast<double> (next (mix)) * 0.01;

    f0 += (std::clamp (f0Hold, 15.0, 1200.0) - f0) * follow (sr, std::max (glide * 0.001, 0.001));
    const double inc = std::clamp (f0, 15.0, 900.0) / sr;

    // The nearest 5-limit comma, never an equal-tempered detune
    double r = 1.0;
    if (det >= 91.2)
        r = 16.0 / 15.0;  // just diatonic semitone, 111.7 cents
    else if (det >= 55.9)
        r = 25.0 / 24.0;  // just chromatic semitone, 70.7 cents
    else if (det >= 31.3)
        r = 128.0 / 125.0;  // lesser diesis, 41.1 cents
    else if (det >= 10.75)
        r = 81.0 / 80.0;  // syntonic comma, 21.5 cents
    const double r2 = r * r;

    ph1 = wrap01 (ph1 + inc);
    ph2 = wrap01 (ph2 + inc * r);
    ph3 = wrap01 (ph3 + inc * r2);
    const double v1 = saw (ph1, inc), v2 = saw (ph2, inc * r), v3 = saw (ph3, inc * r2);
    const double stackL = 0.34 * (v1 + (0.5 + 0.4 * sp) * v2 + (0.5 - 0.4 * sp) * v3);
    const double stackR = 0.34 * (v1 + (0.5 - 0.4 * sp) * v2 + (0.5 + 0.4 * sp) * v3);

    // Liquid motion: the tone filter dips with a slow sine
    // (synced: one cycle per subdivision, locked to the beat; a subdiv change never jumps)
    lfoPh = synced ? wrap01 (motionPhase.position (beat)) : wrap01 (lfoPh + rate / sr);
    const double lfo = 0.5 + 0.5 * std::sin (twoPi * lfoPh);
    const double cut = std::clamp (tone * (1.0 - 0.55 * mot * (1.0 - lfo)), 80.0, sr * 0.42);
    const double a = onePole (sr, cut);
    lp1L += a * (stackL - lp1L);
    lp2L += a * (lp1L - lp2L);
    lp1R += a * (stackR - lp1R);
    lp2R += a * (lp1R - lp2R);

    // The voice breathes with the horn
    followEnv (env, std::abs (0.5 * (xl + xr)), atk, rel);
    const double gate = std::clamp (std::sqrt (std::max (env, 0.0)) * 1.7, 0.0, 1.0);

    yl = (1.0 - w) * xl + w * lp2L * gate * reeseTrim;
    yr = (1.0 - w) * xr + w * lp2R * gate * reeseTrim;
}

//==============================================================================
// VPS orbit
namespace
{
constexpr double orbitRates[6] = { 0.25, 0.5, 1.0, 2.0, 3.0, 4.0 };

// The VPS phaseshaper (DAFx-11 eq. 6): -cos (2 pi P (x)), P bent at (d, v)
double vps (double x, double d, double v)
{
    const double p = x < d ? v * x / d : (1.0 - v) * (x - d) / (1.0 - d) + v;
    return -std::cos (twoPi * p);
}
} // namespace

std::vector<ParamSpec> VpsSynth::paramSpecs() const
{
    ParamSpec rate { "orbit_rate", "Orbit rate", 0.0f, 5.0f, 2.0f, Taper::integer, "/bar", lin, 20.0f, "" };
    rate.choices = "1/4|1/2|1|2|3|4";
    return {
        { "inflect_x", "Inflection x", 0.05f, 0.95f, 0.653f, Taper::linear, "", lin, 20.0f, "" },
        { "inflect_y", "Inflection y", 0.5f, 4.0f, 3.121f, Taper::linear, "", lin, 20.0f, "" },
        { "orbit", "Orbit", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "" },
        rate,
        { "lissajous", "Lissajous ratio", 1.0f, 4.0f, 2.0f, Taper::integer, "", lin, 20.0f, "" },
        { "tone_hz", "Tone", 200.0f, 12000.0f, 7000.0f, Taper::logarithmic, "Hz", mul, 20.0f, "tone" },
        { "mix", "Mix", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "mix" },
    };
}

void VpsSynth::resetCore() noexcept
{
    f0 = f0Target = 55.0;
    ph = env = lp1 = lp2 = 0.0;
    conf = confTarget = 1.0;
    atk = follow (sr, 0.003);
    rel = follow (sr, 0.080);
    f0Glide = follow (sr, 0.004);
    confGlide = follow (sr, 0.005);
}

void VpsSynth::beginBlock() noexcept
{
    f0Target = pitchHz > 0.0 ? std::clamp (pitchHz, 20.0, 1000.0) : 55.0;
    confTarget = std::clamp (confidence, 0.0, 1.0);
}

void VpsSynth::tick (double xl, double xr, double, double& yl, double& yr) noexcept
{
    const double d = static_cast<double> (next (inflectX)), v = static_cast<double> (next (inflectY));
    const double od = static_cast<double> (next (orbit)) * 0.01;
    const auto rateIdx = static_cast<std::size_t> (std::clamp (static_cast<int> (std::lround (next (orbitRate))), 0, 5));
    const double lr = std::round (std::clamp (static_cast<double> (next (lissajous)), 1.0, 4.0));
    const double tone = std::clamp (static_cast<double> (next (toneHz)), 200.0, std::min (12000.0, sr * 0.45));
    const double w = static_cast<double> (next (mix)) * 0.01;

    f0 += (f0Target - f0) * f0Glide;
    ph = wrap01 (ph + std::clamp (f0, 20.0, 1000.0) / sr);
    conf += (confTarget - conf) * confGlide;

    // Orbit rate cycles per bar of the engine tempo (8d), from the continuous beat position,
    // so every rate lands on the bar line and a tempo change never jumps
    const double theta = wrap01 (beat / beats.beatsPerBar() * orbitRates[rateIdx]);

    followEnv (env, 0.5 * (std::abs (xl) + std::abs (xr)), atk, rel);
    const double gate = std::clamp (std::sqrt (std::max (env, 0.0)) * 1.6, 0.0, 1.0);

    // The Lissajous orbit of p = (d, v) (§4.3), then the two-oscillator crossfade on the
    // half-integer v grid (eqs. 9-10); the quarter-cycle offset makes (0.5, 0.5) sin (2 pi ph)
    const double dNow = std::clamp (d + od * 0.35 * std::cos (twoPi * theta), 0.02, 0.98);
    const double vNow = std::clamp (v + od * 1.5 * std::sin (twoPi * wrap01 (lr * theta)), 0.5, 4.5);
    const double twoV = 2.0 * vNow, vLo = std::floor (twoV) * 0.5, aMix = twoV - std::floor (twoV);
    const double shPh = wrap01 (ph + 0.25);
    const double shaped = (1.0 - aMix) * vps (shPh, dNow, vLo) + aMix * vps (shPh, dNow, vLo + 0.5);

    // Low confidence fades back to the bare fundamental
    const double fund = std::sin (twoPi * ph);
    const double voice = fund + conf * (shaped - fund);
    const double a = onePole (sr, tone);
    lp1 += a * (voice - lp1);
    lp2 += a * (lp1 - lp2);
    const double out = lp2 * gate * 0.7 * vpsTrim;

    yl = (1.0 - w) * xl + w * out;
    yr = (1.0 - w) * xr + w * out;
}

//==============================================================================
// Quadrature Chebyshev
std::vector<ParamSpec> QuadratureChebyshev::paramSpecs() const
{
    return {
        { "drive_db", "Drive", 0.0f, 18.0f, 6.0f, Taper::linear, "dB", lin, 20.0f, "drive" },
        { "even", "Even", 0.0f, 100.0f, 55.0f, Taper::linear, "%", lin, 20.0f, "" },
        { "odd", "Odd", 0.0f, 100.0f, 75.0f, Taper::linear, "%", lin, 20.0f, "" },
        { "tilt", "High-order tilt", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "" },
        { "angle_deg", "Angle", -180.0f, 180.0f, 45.0f, Taper::linear, "deg", lin, 20.0f, "" },
        { "spin", "Spin", 0.0f, 100.0f, 35.0f, Taper::linear, "%", lin, 20.0f, "" },
        { "spread", "Spread", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "width" },
        { "mod_depth", "Mod depth", -2.0f, 2.0f, 1.0f, Taper::linear, "pi", lin, 20.0f, "mod_depth" },
        { "mix", "Mix", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "mix" },
    };
}

void QuadratureChebyshev::resetCore() noexcept
{
    for (auto& c : ch)
    {
        c.hilbert.reset();
        c.preLp = c.env = c.dcX = c.dcY = 0.0;
    }
    modSm = spin = 0.0;
    aPre = onePole (sr, 450.0);
    atk = follow (sr, 0.002);
    rel = follow (sr, 0.080);
    aMod = follow (sr, 0.005);
    dcPole = 1.0 - twoPi * 10.0 / sr;
}

double QuadratureChebyshev::shape (Chan& c, double x, double baseAngle, double spinAngle, double spinSign, const double (&a)[5], double drive) noexcept
{
    // Warm pre-conditioning, then the analytic pair on the unit circle (x_I = cos, x_Q = sin)
    c.preLp += aPre * (x - c.preLp);
    double re = 0.0, im = 0.0;
    c.hilbert.process (0.75 * c.preLp + 0.25 * x, re, im);
    const double mag = std::sqrt (re * re + im * im + 1.0e-8);
    const double xi = re / mag, xq = im / mag;
    followEnv (c.env, mag, atk, rel);

    // Harmonic k is weighted by r^(k-1): drive on the envelope-normalised magnitude
    const double rS = std::tanh (drive * mag / std::max (c.env, 0.0001));

    // T_k (cos) = cos k theta and sin U_{k-1} (cos) = sin k theta (eq. 11-15)
    double tPrev = 1.0, t = xi, uPrev = 1.0, u = 2.0 * xi;  // T0, T1; U0, U1
    double sum = xi, rk = 1.0;
    for (int k = 2; k <= 6; ++k)
    {
        const double tk = 2.0 * xi * t - tPrev;
        tPrev = t;
        t = tk;
        // u holds U_{k-1}
        rk *= rS;
        const double phi = k * baseAngle + spinSign * (k - 1) * spinAngle;
        sum += a[k - 2] * rk * (std::cos (phi) * tk + std::sin (phi) * xq * u);
        const double uk = 2.0 * xi * u - uPrev;
        uPrev = u;
        u = uk;
    }
    const double norm = 1.0 / (1.0 + 0.5 * (a[0] + a[1] + a[2] + a[3] + a[4]));
    const double y = sum * norm * mag;
    const double out = y - c.dcX + dcPole * c.dcY;
    c.dcX = y;
    c.dcY = out;
    return std::tanh (out * 1.15) * shaperTrim;
}

void QuadratureChebyshev::tick (double xl, double xr, double mod, double& yl, double& yr) noexcept
{
    const double drive = std::pow (10.0, 0.05 * std::clamp (static_cast<double> (next (driveDb)), 0.0, 18.0));
    const double ev = std::pow (std::clamp (static_cast<double> (next (evenPct)) * 0.01, 0.0, 1.0), 1.2);
    const double od = std::pow (std::clamp (static_cast<double> (next (oddPct)) * 0.01, 0.0, 1.0), 1.2);
    const double hi = std::clamp (static_cast<double> (next (tiltPct)) * 0.01, 0.0, 1.0);
    const double angle = static_cast<double> (next (angleDeg)) * pi / 180.0;
    const double spinAmt = std::clamp (static_cast<double> (next (spinPct)) * 0.01, 0.0, 1.0);
    const double stOffset = std::clamp (static_cast<double> (next (spreadPct)) * 0.01, 0.0, 1.0) * 0.5 * pi;
    const double depth = static_cast<double> (next (modDepth));
    const double w = static_cast<double> (next (mix)) * 0.01;

    // The mod inlet rotates the angle (smoothed 5 ms, as the source's in3)
    modSm += (mod * depth - modSm) * aMod;

    // Spin: Spin turns per half bar of the engine tempo (8d), integrated (never jumps)
    spin = wrap01 (spin + spinAmt * 2.0 * beats.beatsPerSample() / beats.beatsPerBar());
    const double spinAngle = twoPi * spin;
    const double base = angle + modSm * pi;

    const double a[5] = { ev * (0.75 - 0.25 * hi), od * (0.75 - 0.25 * hi), ev * (0.25 + 0.55 * hi), od * (0.25 + 0.55 * hi), ev * (0.15 + 0.50 * hi) };
    const double wl = shape (ch[0], xl, base, spinAngle, 1.0, a, drive);
    const double wr = shape (ch[1], xr, base + stOffset, spinAngle, -1.0, a, drive);
    yl = (1.0 - w) * xl + w * wl;
    yr = (1.0 - w) * xr + w * wr;
}

} // namespace tubarig
