// SPDX-License-Identifier: GPL-2.0-or-later
#include "FlangerPhaserBlocks.h"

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
int rounded (float v) { return static_cast<int> (std::lround (v)); }
} // namespace

//==============================================================================
std::vector<ParamSpec> ThroughZeroFlanger::paramSpecs() const
{
    return {
        { "sweep_ms", "Sweep", 0.05f, 12.0f, 10.1f, Taper::logarithmic, "ms", mul, 20.0f, "sweep" },
        { "rate_hz", "Rate", 0.02f, 2.0f, 0.1f, Taper::logarithmic, "Hz", mul, 20.0f, "rate" },
        { "feedback", "Feedback", -95.0f, 95.0f, -90.0f, Taper::linear, "%", lin, 20.0f, "feedback" },
        { "width", "Stereo offset", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "width" },
        { "tone_hz", "Loop tone", 800.0f, 14000.0f, 8000.0f, Taper::logarithmic, "Hz", mul, 20.0f, "tone" },
    };
}

void ThroughZeroFlanger::prepareCore()
{
    for (auto& r : ring)
        r.prepare (static_cast<int> (0.03 * sr) + 16);
}

void ThroughZeroFlanger::resetCore() noexcept
{
    for (auto& r : ring)
        r.reset();
    damp = {};
    phase = 0.0;
}

void ThroughZeroFlanger::tick (double xl, double xr, double, double& yl, double& yr) noexcept
{
    const double base = std::clamp (static_cast<double> (next (sweepMs)) * 0.001 * sr, 2.0, 0.0125 * sr);
    phase = wrap01 (phase + static_cast<double> (next (rateHz)) / sr);
    const double fb = pct (next (feedback));
    const double ph[2] = { phase, wrap01 (phase + 0.5 * pct (next (width))) };
    const double dampC = onePoleCoeff (std::clamp (static_cast<double> (next (toneHz)), 200.0, sr * 0.45), sr);

    // Centre dmin + base; the taps spread ± base sin (π p) from it and meet at the sweep's ends
    const double centre = std::max (0.00015 * sr, 1.0) + base;
    const double x[2] = { xl, xr };
    double y[2] {};
    for (std::size_t c = 0; c < 2; ++c)
    {
        const double spread = base * std::sin (pi * ph[c]);
        ring[c].write (x[c] + fb * damp[c]);
        y[c] = 0.5 * (ring[c].read (centre - spread) + ring[c].read (centre + spread));
        ring[c].advance();
        damp[c] += dampC * (y[c] - damp[c]);
    }
    yl = y[0];
    yr = y[1];
}

//==============================================================================
std::vector<ParamSpec> SsbFlanger::paramSpecs() const
{
    std::vector<ParamSpec> p {
        { "shift_hz", "Shift", 0.1f, 80.0f, 6.0f, Taper::logarithmic, "Hz", mul, 20.0f, "rate" },
        { "direction", "Direction", 0.0f, 1.0f, 1.0f, Taper::integer, "", lin, 20.0f, "direction" },
        { "delay_ms", "Notch spacing", 1.0f, 40.0f, 8.0f, Taper::logarithmic, "ms", mul, 20.0f, "delay" },
        { "feedback", "Feedback", 0.0f, 85.0f, 30.0f, Taper::linear, "%", lin, 20.0f, "feedback" },
        { "tone_hz", "Loop tone", 600.0f, 12000.0f, 4500.0f, Taper::logarithmic, "Hz", mul, 20.0f, "tone" },
    };
    p[direction].choices = "Down|Up";
    return p;
}

void SsbFlanger::prepareCore()
{
    for (auto& r : ring)
        r.prepare (static_cast<int> (0.042 * sr) + 16);
}

void SsbFlanger::resetCore() noexcept
{
    for (auto& r : ring)
        r.reset();
    for (auto& h : shifter)
        h.reset();
    for (auto& h : reference)
        h.reset();
    damp = {};
    theta = 0.0;
}

void SsbFlanger::tick (double xl, double xr, double, double& yl, double& yr) noexcept
{
    const double sh = static_cast<double> (next (shiftHz));
    const double dir = next (direction) > 0.5f ? 1.0 : -1.0;
    const double tau = std::clamp (static_cast<double> (next (delayMs)) * 0.001 * sr, 8.0, static_cast<double> (ring[0].mask - 4));
    const double fb = pct (next (feedback));
    const double dampC = onePoleCoeff (std::clamp (static_cast<double> (next (toneHz)), 600.0, sr * 0.45), sr);
    theta = wrap01 (theta + dir * sh / sr);
    const double ct = std::cos (twoPi * theta), st = std::sin (twoPi * theta);

    const double x[2] = { xl, xr };
    double y[2] {};
    for (std::size_t c = 0; c < 2; ++c)
    {
        // Feedback recirculates the shifted copy only
        ring[c].write (x[c] + fb * damp[c]);
        const double tap = ring[c].read (tau);
        ring[c].advance();
        double re = 0.0, im = 0.0, unused = 0.0;
        shifter[c].process (tap, re, im);
        re = shifter[c].reDelay;  // this source uses the real branch without the one-sample alignment
        const double shifted = re * ct - im * st;
        // The unshifted, undelayed reference with the same real-branch dispersion
        reference[c].process (x[c], unused, im);
        y[c] = 0.5 * (reference[c].reDelay + shifted);
        damp[c] += dampC * (shifted - damp[c]);
    }
    yl = y[0];
    yr = y[1];
}

//==============================================================================
std::vector<ParamSpec> BarberpoleFlanger::paramSpecs() const
{
    return {
        { "rate_hz", "Rate", -16.0f, 16.0f, 3.0f, Taper::linear, "Hz", lin, 20.0f, "rate" },
        { "center_ms", "Centre", 0.4f, 12.0f, 2.2f, Taper::logarithmic, "ms", mul, 20.0f, "delay" },
        { "feedback", "Feedback", -92.0f, 92.0f, 72.0f, Taper::linear, "%", lin, 20.0f, "feedback" },
        { "mode", "Dual / SSB", 0.0f, 100.0f, 40.0f, Taper::linear, "%", lin, 20.0f, "mode" },
        { "warp", "Notch warp", -80.0f, 80.0f, -50.0f, Taper::linear, "%", lin, 20.0f, "warp" },
        { "width", "Stereo counter", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "width" },
    };
}

void BarberpoleFlanger::prepareCore()
{
    for (auto& r : ring)
        r.prepare (static_cast<int> (0.045 * sr) + 16);
}

void BarberpoleFlanger::resetCore() noexcept
{
    for (auto& r : ring)
        r.reset();
    for (auto& h : hilbert)
        h.reset();
    warpAp = {};
    sat = {};
    fbState = {};
    centerMsSm = static_cast<double> (getParam (centerMs));
    delaySm = centerMsSm * 0.001 * sr;
    phase = 0.0;
    rate = static_cast<double> (getParam (rateHz));
}

void BarberpoleFlanger::tick (double xl, double xr, double, double& yl, double& yr) noexcept
{
    const double k = slew (0.006, sr), scale = sr / 48000.0;
    centerMsSm += (static_cast<double> (next (centerMs)) - centerMsSm) * k;
    // With a pitch, the centre leans half way to the tuba's half period (6 ms glide)
    double target = centerMsSm * 0.001 * sr;
    if (pitchHz > 25.0 && pitchHz < 1000.0)
        target = 0.5 * (target + std::clamp (sr / (2.0 * pitchHz), 15.0 * scale, 1200.0 * scale));
    delaySm += (target - delaySm) * k;
    // D_min > D_max / 2 hides the resets (DAFx-15 §3)
    const double dMin = std::clamp (delaySm * 0.68, 4.0, 1200.0 * scale);
    const double dMax = std::clamp (delaySm * 1.32, 8.0, 1800.0 * scale);

    // Signed rate: the phase slows, stops and reverses smoothly
    rate += (static_cast<double> (next (rateHz)) - rate) * slew (0.02, sr);
    phase = wrap01 (phase + rate / sr);
    const double counter = pct (next (width));
    const double ph[2] = { phase, counter > 0.5 ? 1.0 - phase : wrap01 (phase + 0.25 * counter) };
    const double fb = pct (next (feedback));
    const double m = pct (next (mode));
    const double a1 = pct (next (warp));
    const double hi = static_cast<double> (ring[0].mask - 6);

    const double x[2] = { xl, xr };
    double out[2] {};
    for (std::size_t c = 0; c < 2; ++c)
    {
        const double u = sat[c].tick (x[c] + fb * fbState[c]);
        ring[c].write (u);
        // Engine A: two sawtooth delays half a cycle apart, crossfaded so each reset is silent
        const double p1 = ph[c], p2 = wrap01 (p1 + 0.5);
        const double g1 = modfx::triangle01 (p1);
        const double c1 = ring[c].read (std::clamp (dMin + (dMax - dMin) * p1, 2.0, hi));
        const double c2 = ring[c].read (std::clamp (dMin + (dMax - dMin) * p2, 2.0, hi));
        const double dual = 0.5 * (u + g1 * c1 + (1.0 - g1) * c2);
        // Engine B: SSB shift of the input against a spectrally warped half-centre copy
        double re = 0.0, im = 0.0;
        hilbert[c].process (u, re, im);
        const double ssb = re * std::cos (twoPi * ph[c]) - im * std::sin (twoPi * ph[c]);
        double disp = ring[c].read (std::clamp (delaySm * 0.5, 2.0, hi));
        for (auto& ap : warpAp[c])
            disp = ap.tick (disp, a1);
        ring[c].advance();
        out[c] = lerp (m, dual, 0.5 * (ssb + disp));
        fbState[c] = out[c];
    }
    yl = out[0];
    yr = out[1];
}

//==============================================================================
std::vector<ParamSpec> AllpassPhaser::paramSpecs() const
{
    return {
        { "notches", "Notches", 2.0f, 8.0f, 4.0f, Taper::integer, "", lin, 20.0f, "notches" },
        { "center_hz", "Centre", 100.0f, 3000.0f, 520.0f, Taper::logarithmic, "Hz", mul, 20.0f, "center" },
        { "depth_oct", "Depth", 0.0f, 4.0f, 2.0f, Taper::linear, "oct", lin, 20.0f, "depth_oct" },
        { "rate_hz", "Rate", 0.02f, 3.0f, 0.22f, Taper::logarithmic, "Hz", mul, 20.0f, "rate" },
        { "feedback", "Feedback", 0.0f, 90.0f, 35.0f, Taper::linear, "%", lin, 20.0f, "feedback" },
        { "width", "Stereo phase", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "width" },
    };
}

void AllpassPhaser::resetCore() noexcept
{
    ap = {};
    prevChain = {};
    phase = 0.0;
}

void AllpassPhaser::tick (double xl, double xr, double, double& yl, double& yr) noexcept
{
    const int stages = 2 * std::clamp (rounded (next (notches)), 2, 8);
    const double centre = static_cast<double> (next (centerHz));
    const double oct = 0.5 * static_cast<double> (next (depthOct));
    phase = wrap01 (phase + static_cast<double> (next (rateHz)) / sr);
    const double fb = pct (next (feedback));
    // Stereo 100 % = half a cycle (opposite sweeps)
    const double ph[2] = { phase, wrap01 (phase + 0.5 * pct (next (width))) };

    const double x[2] = { xl, xr };
    double y[2] {};
    for (std::size_t c = 0; c < 2; ++c)
    {
        const double f = std::clamp (centre * std::exp2 (oct * std::sin (twoPi * ph[c])), 40.0, sr * 0.45);
        const double t = std::tan (pi * f / sr);
        const double a = (t - 1.0) / (t + 1.0);
        double s = x[c] + fb * prevChain[c];
        for (int i = 0; i < stages; ++i)
            s = ap[c][static_cast<std::size_t> (i)].tick (s, a);
        prevChain[c] = s;
        y[c] = 0.5 * (x[c] + s);  // equal dry and chain: the deepest notches
    }
    yl = y[0];
    yr = y[1];
}

//==============================================================================
std::vector<ParamSpec> HarmonicPhaser::paramSpecs() const
{
    return {
        { "lowest_partial", "Lowest partial", 1.0f, 16.0f, 2.0f, Taper::integer, "", lin, 20.0f, "lowest_partial" },
        { "partial_step", "Partial step", 1.0f, 8.0f, 1.0f, Taper::integer, "", lin, 20.0f, "partial_step" },
        { "notches", "Notches", 1.0f, 6.0f, 3.0f, Taper::integer, "", lin, 20.0f, "notches" },
        { "notch_width", "Width", 0.05f, 1.0f, 0.5f, Taper::linear, "x f0", lin, 20.0f, "notch_width" },
        { "glide_ms", "Glide", 5.0f, 500.0f, 40.0f, Taper::logarithmic, "ms", mul, 20.0f, "glide" },
        { "depth_oct", "Wobble", 0.0f, 1.0f, 0.1f, Taper::linear, "oct", lin, 20.0f, "depth_oct" },
        { "rate_hz", "Rate", 0.02f, 2.0f, 0.15f, Taper::logarithmic, "Hz", mul, 20.0f, "rate" },
    };
}

void HarmonicPhaser::resetCore() noexcept
{
    cells = {};
    f0Target = f0 = 55.0;
    phase = 0.0;
}

void HarmonicPhaser::tick (double xl, double xr, double, double& yl, double& yr) noexcept
{
    const double h0 = std::clamp (rounded (next (lowestPartial)), 1, 16);
    const double hStep = std::clamp (rounded (next (partialStep)), 1, 8);
    const int count = std::clamp (rounded (next (notches)), 1, 6);
    const double width = static_cast<double> (next (notchWidth));
    const double glide = slew (static_cast<double> (next (glideMs)) * 0.001, sr);
    const double wob = 0.5 * static_cast<double> (next (depthOct));
    phase = wrap01 (phase + static_cast<double> (next (rateHz)) / sr);

    if (pitchHz > 20.0 && pitchHz < 1200.0)
        f0Target = pitchHz;
    f0 += (f0Target - f0) * glide;
    const double w[2] = { std::exp2 (wob * std::sin (twoPi * phase)), std::exp2 (wob * std::sin (twoPi * wrap01 (phase + 0.25))) };
    const double fTop = sr * 0.45, fFade = sr * 0.05;

    double sig[2] = { xl, xr };
    for (int m = 0; m < count; ++m)
    {
        const double h = h0 + m * hStep;
        const double kq = std::max (width / h, 0.005);
        for (std::size_t c = 0; c < 2; ++c)
        {
            // Notch cell x − k bp = (x + AP2) / 2; faded out as it nears the top of the band
            const double fRaw = h * f0 * w[c];
            const double fade = std::clamp ((fTop - fRaw) / fFade, 0.0, 1.0);
            SvfCoeffs coeffs;
            coeffs.set (std::clamp (fRaw, 10.0, fTop), sr, 0.5 * kq);
            sig[c] -= fade * kq * cells[c][static_cast<std::size_t> (m)].tick (sig[c], coeffs).bp;
        }
    }
    yl = sig[0];
    yr = sig[1];
}

//==============================================================================
namespace
{
constexpr double hilbertRe[4] = { 0.4794008656, 0.8762184935, 0.9765975895, 0.9974992559 };

/** Phase at w of (z^-1 − c) / (1 − c z^-1), continuous from 0 to −π (a Hilbert stage up to sign). */
double apPhase (double c, double w)
{
    return std::atan2 (-std::sin (w), std::cos (w) - c) - std::atan2 (c * std::sin (w), 1.0 - c * std::cos (w));
}

/** Phase at w of (a + z^-1) / (1 + a z^-1), continuous from 0 to −π. */
double warpPhase (double a, double w)
{
    return std::atan2 (-std::sin (w), a + std::cos (w)) - std::atan2 (-a * std::sin (w), 1.0 + a * std::cos (w));
}
} // namespace

std::vector<ParamSpec> BarberpolePhaser::paramSpecs() const
{
    return {
        { "rate_hz", "Rate", -4.0f, 4.0f, 1.0f, Taper::linear, "Hz", lin, 20.0f, "rate" },
        { "comb_ratio", "Comb ratio", 0.5f, 4.0f, 3.414f, Taper::linear, "periods", lin, 20.0f, "comb_ratio" },
        { "feedback", "Feedback", 0.0f, 95.0f, 88.7f, Taper::linear, "%", lin, 20.0f, "feedback" },
        { "warp", "Notch warp", 0.0f, 90.0f, 40.0f, Taper::linear, "%", lin, 20.0f, "warp" },
        { "width", "Width", 0.0f, 100.0f, 2.0f, Taper::linear, "%", lin, 20.0f, "width" },
        { "mix", "Mix", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "mix" },
        { "output_db", "Output", -24.0f, 12.0f, -4.5f, Taper::decibels, "dB", lin, 20.0f, "output" },
        tempo::syncParam(),
        tempo::subdivParam (3),  // 1/2: 1 Hz at 120 BPM, the free default (the source's 2 cycles per bar)
    };
}

float BarberpolePhaser::tailEstimateSeconds() const
{
    // Loop time over the loss per pass (the tanh and the loop's band limits only shorten it)
    const double loop = delaySm / sr, fb = pct (getParam (feedback));
    if (fb < 0.01)
        return static_cast<float> (loop + 0.1);
    return static_cast<float> (std::min (12.0, loop * 80.0 / (-20.0 * std::log10 (fb)) + 0.2));
}

void BarberpolePhaser::prepareCore()
{
    for (auto& r : ring)
        r.prepare (static_cast<int> (0.42 * sr) + 16);
}

void BarberpolePhaser::resetCore() noexcept
{
    for (auto& r : ring)
        r.reset();
    for (auto& h : hilbert)
        h.reset();
    warpAp = {};
    hp = lp = {};
    f0Held = f0 = 55.0;
    delaySm = 872.0 * sr / 48000.0;
    thL = thR = 0.0;
}

void BarberpolePhaser::tick (double xl, double xr, double, double& yl, double& yr) noexcept
{
    // Synced: one cycle per subdivision at the engine tempo, in Rate's direction (8d)
    const double freeShift = static_cast<double> (next (rateHz));
    const double shift = getParam (sync) >= 0.5f
                             ? (freeShift < 0.0 ? -1.0 : 1.0) * tempo::rateHz (true, 0.0, static_cast<int> (getParam (subdiv)), beats.tempo())
                             : freeShift;
    const double ratio = static_cast<double> (next (combRatio));
    const double fb = pct (next (feedback));
    const double a = -0.9 * pct (next (warp));
    const double wd = pct (next (width));
    const double b = pct (next (mix));
    const double outGain = std::pow (10.0, 0.05 * static_cast<double> (next (outputDb)));

    // Tuning holds while the horn is silent, so the tail rings on the last note
    if (playing)
        f0Held = pitchHz > 0.0 ? std::clamp (pitchHz, 20.0, 1000.0) : 55.0;
    f0 += (f0Held - f0) * slew (0.004, sr);
    thL = wrap01 (thL + shift / sr);
    thR = wrap01 (thR + shift * (1.0 - 2.0 * wd) / sr);

    // The comb is ratio periods minus the loop's own phase delay at f0, so it rings on the note
    const double w0 = twoPi * f0 / sr;
    double phLoop = -w0 + 2.0 * warpPhase (a, w0);
    for (const double c : hilbertRe)
        phLoop += apPhase (c, w0);
    const double period = sr / f0;
    double t = ratio * period + phLoop / w0;
    if (t < 2.0)
        t += period * std::ceil ((2.0 - t) / period);
    delaySm += (std::clamp (t, 2.0, static_cast<double> (ring[0].mask - 4)) - delaySm) * slew (0.02, sr);

    const double hpA = onePoleCoeff (20.0, sr), lpA = onePoleCoeff (std::min (7000.0, 0.45 * sr), sr);
    const double x[2] = { xl, xr }, th[2] = { thL, thR };
    double y[2] {};
    for (std::size_t c = 0; c < 2; ++c)
    {
        double d = ring[c].read (delaySm);
        for (auto& ap : warpAp[c])
            d = ap.tick (d, a);
        double re = 0.0, im = 0.0;
        hilbert[c].process (d, re, im);
        const double ssb = re * std::cos (twoPi * th[c]) - im * std::sin (twoPi * th[c]);
        // Band-limited inside the loop (the Hilbert pair loses quadrature at the edges)
        const double wet = lp[c].tick (ssb - hp[c].tick (ssb, hpA), lpA);
        // Soft feedback: linear when small, can't run away. Not ADAA'd: its half-sample
        // delay would detune the analytically tuned loop; the 7 kHz lowpass precedes it.
        ring[c].write (x[c] + 1.5 * std::tanh (fb * wet / 1.5));
        ring[c].advance();
        y[c] = lerp (b, x[c], wet * outGain);  // the source's output gain, on the wet only (mix 0 = dry)
    }
    yl = y[0];
    yr = y[1];
}

} // namespace tubarig
