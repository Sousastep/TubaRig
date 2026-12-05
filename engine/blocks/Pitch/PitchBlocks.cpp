// SPDX-License-Identifier: GPL-2.0-or-later
#include "PitchBlocks.h"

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

double fromDb (double db) { return std::pow (10.0, 0.05 * db); }
double levelGain (double db) { return db <= -59.95 ? 0.0 : fromDb (db); }
double wrap01 (double x) { return x - std::floor (x); }
} // namespace

//==============================================================================
void HilbertPair::process (double x, double& re, double& im) noexcept
{
    static constexpr double cRe[4] = { 0.4794008656, 0.8762184935, 0.9765975895, 0.9974992559 };
    static constexpr double cIm[4] = { 0.1617584983, 0.7330289323, 0.9453497003, 0.9905991567 };
    double s = x;
    for (std::size_t i = 0; i < 4; ++i)
    {
        const double y = cRe[i] * (s + reY[i]) - reX[i];
        reX[i] = s;
        reY[i] = y;
        s = y;
    }
    re = reDelay;
    reDelay = s;
    s = x;
    for (std::size_t i = 0; i < 4; ++i)
    {
        const double y = cIm[i] * (s + imY[i]) - imX[i];
        imX[i] = s;
        imY[i] = y;
        s = y;
    }
    im = -s;
}

//==============================================================================
BlockInfo PitchFxBlock::info() const
{
    BlockInfo b;
    b.type = familyName();
    b.variant = variantName();
    b.inputs = { { "in", PortSpec::autoChannels } };
    if (modInletName() != nullptr)
        b.inputs.push_back (PortSpec::modulation (modInletName()));
    b.outputs = { { "out", 2 } };
    b.params = paramSpecs();
    b.tailPolicy = TailPolicy::crossfade;
    b.latencyMeasurable = false;
    return b;
}

void PitchFxBlock::prepare (double sampleRate, int)
{
    sr = sampleRate;
    for (auto& s : smooth)
        s.prepare (sr, 20.0f);
    prepareCore();
    reset();
}

void PitchFxBlock::reset() noexcept
{
    const int count = std::min (numBlockParams(), static_cast<int> (smooth.size()));
    for (int i = 0; i < count; ++i)
        smooth[static_cast<std::size_t> (i)].reset (getParam (i));
    pitchHz = 0.0;
    playing = false;
    resetCore();
}

void PitchFxBlock::process (AudioPorts& audio, ControlPorts& control, int n) noexcept
{
    const auto& in = *audio.inputs[0];
    auto& out = *audio.outputs[0];
    const int inCh = in.getNumChannels();
    const float* l = in.channel (0);
    const float* r = in.channel (std::min (1, inCh - 1));
    const float* mod = audio.numInputs > 1 ? audio.inputs[1]->channel (0) : nullptr;
    const int count = std::min (numBlockParams(), static_cast<int> (smooth.size()));
    for (int i = 0; i < count; ++i)
        smooth[static_cast<std::size_t> (i)].setTarget (getParam (i));
    pitchHz = static_cast<double> (control.analysis->pitchHz);
    playing = control.analysis->isPlaying;
    beginBlock();

    float* ol = out.channel (0);
    float* orr = out.channel (1);
    for (int i = 0; i < n; ++i)
    {
        double yl = 0.0, yr = 0.0;
        const double m = mod != nullptr ? static_cast<double> (std::clamp (mod[i], 0.0f, 1.0f)) : 0.0;
        tick (static_cast<double> (l[i]), static_cast<double> (r[i]), m, yl, yr);
        ol[i] = static_cast<float> (yl);
        orr[i] = static_cast<float> (yr);
    }
}

//==============================================================================
std::vector<ParamSpec> SubOctaver::paramSpecs() const
{
    return {
        { "sub1_db", "-1 octave", -60.0f, 6.0f, 0.0f, Taper::decibels, "dB", lin, 20.0f, "sub1" },
        { "sub2_db", "-2 octaves", -60.0f, 6.0f, -60.0f, Taper::decibels, "dB", lin, 20.0f, "sub2" },
        { "twelfth_db", "12th up", -60.0f, 6.0f, -60.0f, Taper::decibels, "dB", lin, 20.0f, "twelfth" },
        { "shape", "Sine / square", 0.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 20.0f, "shape" },
        { "tone_hz", "Tone", 60.0f, 4000.0f, 500.0f, Taper::logarithmic, "Hz", mul, 20.0f, "tone" },
        { "glide_ms", "Glide", 0.0f, 200.0f, 15.0f, Taper::linear, "ms", lin, 20.0f, "glide" },
        { "dry_db", "Dry", -60.0f, 6.0f, 0.0f, Taper::decibels, "dB", lin, 20.0f, "dry" },
    };
}

void SubOctaver::resetCore() noexcept
{
    phase = env = gate = 0.0;
    logF = logTarget = std::log (55.0);
    atk = 1.0 - std::exp (-1.0 / (0.005 * sr));
    rel = 1.0 - std::exp (-1.0 / (0.06 * sr));
    gateStep = 1.0 / (0.02 * sr);
    tone.reset();
}

void SubOctaver::beginBlock() noexcept
{
    if (pitchHz > 0.0)
        logTarget = std::log (std::clamp (pitchHz, 20.0, 1200.0));
    const double ms = static_cast<double> (getParam (glideMs));
    glide = ms <= 0.0 ? 1.0 : 1.0 - std::exp (-1.0 / (ms * 0.001 * sr));
}

void SubOctaver::tick (double xl, double xr, double, double& yl, double& yr) noexcept
{
    logF += (logTarget - logF) * glide;
    phase = wrap01 (phase + std::exp (logF) * 0.25 / sr);  // one phase at f0 / 4 drives all three
    const double s = static_cast<double> (next (shape)) * 0.01;
    const auto wave = [s] (double p) {
        const double x = std::sin (twoPi * p);
        return x + s * (std::tanh (6.0 * x) / std::tanh (6.0) - x);
    };
    const double synth = levelGain (static_cast<double> (next (sub1Db))) * wave (wrap01 (2.0 * phase))
                         + levelGain (static_cast<double> (next (sub2Db))) * wave (phase)
                         + levelGain (static_cast<double> (next (twelfthDb))) * wave (wrap01 (12.0 * phase));
    toneC.set (std::min (static_cast<double> (next (toneHz)), 0.45 * sr), sr, 0.70710678);
    const double level = std::max (std::abs (xl), std::abs (xr));
    env += (level > env ? atk : rel) * (level - env);
    gate = playing ? std::min (1.0, gate + gateStep) : std::max (0.0, gate - gateStep);
    const double sub = tone.tick (synth, toneC).lp * env * gate;
    next (glideMs);
    const double d = levelGain (static_cast<double> (next (dryDb)));
    yl = d * xl + sub;
    yr = d * xr + sub;
}

//==============================================================================
std::vector<ParamSpec> SidebandGrowl::paramSpecs() const
{
    std::vector<ParamSpec> p = {
        { "cm_ratio", "C:M ratio", 0.5f, 4.0f, 2.0f, Taper::linear, "", lin, 20.0f, "cm_ratio" },
        { "index", "Index", 0.0f, 6.0f, 2.0f, Taper::linear, "", lin, 20.0f, "index" },
        { "low_high", "Lower / upper", -100.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "low_high" },
        { "odd_even", "Odd / even", -100.0f, 100.0f, -100.0f, Taper::linear, "%", lin, 20.0f, "odd_even" },
        { "bar_morph", "Bar morph", 0.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 20.0f, "bar_morph" },
        { "morph_div", "Morphs per bar", 1.0f, 16.0f, 2.0f, Taper::integer, "", lin, 20.0f, "morph_div" },
        { "blend", "Blend", 0.0f, 100.0f, 80.0f, Taper::linear, "%", lin, 20.0f, "blend" },
        { "out_gain_db", "Output", -24.0f, 12.0f, 0.0f, Taper::linear, "dB", lin, 20.0f, "output" },
    };
    return p;
}

void SidebandGrowl::resetCore() noexcept
{
    for (auto& h : hilbert)
        h.reset();
    bessel (0.0);
    dcL = {};
    f0Smooth = 55.0;
    freeBar = envInt = modPh = oeSm = 0.0;
    lhSm = -0.6;
    ctlCount = 0;
    dcA = 1.0 - std::exp (-twoPi * 10.0 / sr);
}

void SidebandGrowl::bessel (double x) noexcept
{
    // J_0..J_10 by Miller's backward recurrence, normalised by J_0 + 2 sum J_2k = 1
    if (x < 0.000001)
    {
        jn.fill (0.0);
        jn[0] = 1.0;
        return;
    }
    double jp1 = 0.0, jc = 1.0e-30, sum = 0.0;
    for (int k = 40; k > 0; --k)
    {
        const double jm1 = (2.0 * k / x) * jc - jp1;
        jp1 = jc;
        jc = jm1;
        if (std::abs (jc) > 1.0e10)
        {
            jc *= 1.0e-10;
            jp1 *= 1.0e-10;
            sum *= 1.0e-10;
            for (auto& v : jn)
                v *= 1.0e-10;
        }
        const int n = k - 1;
        if (n < 11)
            jn[static_cast<std::size_t> (n)] = jc;
        if (n > 0 && n % 2 == 0)
            sum += 2.0 * jc;
    }
    sum += jc;
    for (auto& v : jn)
        v /= sum;
}

double SidebandGrowl::splitPm (double re, double im, double th, double wU, double wL, double wO, double wE) const noexcept
{
    double mRe = jn[0], mIm = 0.0;
    const double c1 = std::cos (th), s1 = std::sin (th);
    double pc = 1.0, ps = 0.0;
    for (std::size_t n = 1; n < 11; ++n)
    {
        const double t = pc * c1 - ps * s1;
        ps = pc * s1 + ps * c1;
        pc = t;
        const bool odd = n % 2 == 1;
        const double wp = odd ? wO : wE;
        const double u = wU * wp * jn[n];
        const double l = wL * wp * jn[n] * (odd ? -1.0 : 1.0);
        mRe += (u + l) * pc;
        mIm += (u - l) * ps;
    }
    return re * mRe - im * mIm;
}

void SidebandGrowl::tick (double xl, double xr, double, double& yl, double& yr) noexcept
{
    const double f0Target = pitchHz > 0.0 ? std::clamp (pitchHz, 20.0, 1000.0) : 55.0;
    f0Smooth += (f0Target - f0Smooth) * (1.0 - std::exp (-1.0 / (0.004 * sr)));
    const double f0 = std::clamp (f0Smooth, 20.0, 1000.0);

    // Bar: the internal 2 s bar (120 BPM 4/4) until the tempo milestone
    freeBar = wrap01 (freeBar + 0.5 / sr);

    // The source's own envelope follower (5 / 120 ms) opens the index
    const double absMono = 0.5 * (std::abs (xl) + std::abs (xr));
    const double atk = 1.0 - std::exp (-1.0 / (0.005 * sr)), rel = 1.0 - std::exp (-1.0 / (0.120 * sr));
    envInt += (absMono - envInt) * (absMono > envInt ? atk : rel);
    const double env = std::clamp (std::sqrt (std::max (envInt, 0.0)) * 1.6, 0.0, 1.0);

    const double idx = std::clamp (static_cast<double> (next (index)), 0.0, 6.0);
    if (ctlCount <= 0)
    {
        bessel (idx * (0.4 + 0.6 * env));
        ctlCount = 32;
    }
    --ctlCount;

    const double div = std::round (std::clamp (static_cast<double> (next (morphDiv)), 1.0, 16.0));
    const double lhT = std::clamp (static_cast<double> (next (lowHigh)) * 0.01
                                       + static_cast<double> (next (barMorph)) * 0.01 * std::sin (twoPi * wrap01 (freeBar * div)),
                                   -1.0, 1.0);
    const double ctl = 1.0 - std::exp (-1.0 / (0.01 * sr));
    lhSm += (lhT - lhSm) * ctl;
    oeSm += (static_cast<double> (next (oddEven)) * 0.01 - oeSm) * ctl;
    const double wU = std::min (1.0, 1.0 + lhSm), wL = std::min (1.0, 1.0 - lhSm);
    const double wE = std::min (1.0, 1.0 + oeSm), wO = std::min (1.0, 1.0 - oeSm);

    const double fm = std::clamp (f0 / std::clamp (static_cast<double> (next (cmRatio)), 0.5, 4.0), 5.0, sr * 0.1);
    modPh = wrap01 (modPh + fm / sr);
    const double thL = twoPi * modPh, thR = twoPi * wrap01 (modPh + 0.06);

    double reL = 0.0, imL = 0.0, reR = 0.0, imR = 0.0;
    hilbert[0].process (xl, reL, imL);
    hilbert[1].process (xr, reR, imR);
    const double spL = splitPm (reL, imL, thL, wU, wL, wO, wE);
    const double spR = splitPm (reR, imR, thR, wU, wL, wO, wE);
    double kept = jn[0] * jn[0];  // sum of J_n^2 over all n is 1: the kept power is known
    for (std::size_t n = 1; n < 11; ++n)
    {
        const double wp = n % 2 == 1 ? wO : wE;
        kept += (wU * wU + wL * wL) * wp * wp * jn[n] * jn[n];
    }
    const double makeup = 1.0 / std::sqrt (std::max (kept, 0.1));
    // Lower sidebands of the fundamental can reach 0 Hz: block DC
    dcL[0] += dcA * (spL - dcL[0]);
    dcL[1] += dcA * (spR - dcL[1]);
    const double wetL = (spL - dcL[0]) * makeup, wetR = (spR - dcL[1]) * makeup;

    const double b = static_cast<double> (next (blend)) * 0.01;
    const double gain = fromDb (static_cast<double> (next (outGainDb)));
    yl = (reL + b * (wetL - reL)) * gain;
    yr = (reR + b * (wetR - reR)) * gain;
}

//==============================================================================
std::vector<ParamSpec> OctaveFuzz::paramSpecs() const
{
    return {
        { "octave_pct", "Half / full wave", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "octave" },
        { "track_ratio", "Track ratio", 1.0f, 4.0f, 1.5f, Taper::linear, "x", lin, 20.0f, "track_ratio" },
        { "fixed_hz", "Fixed (no pitch)", 40.0f, 400.0f, 120.0f, Taper::logarithmic, "Hz", mul, 20.0f, "fixed_hz" },
        { "fuzz_db", "Fuzz", 0.0f, 40.0f, 18.0f, Taper::linear, "dB", lin, 20.0f, "drive" },
        { "mix", "Mix", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "mix" },
        { "output_db", "Output", -36.0f, 12.0f, 0.0f, Taper::linear, "dB", lin, 20.0f, "output" },
    };
}

void OctaveFuzz::resetCore() noexcept
{
    ic1 = ic2 = prevU = {};
    zs = {};
    f0Sm = 0.0;
    const double g20 = std::tan (pi * 20.0 / sr), g10 = std::tan (pi * 10.0 / sr);
    gg20 = g20 / (1.0 + g20);
    gg10 = g10 / (1.0 + g10);
    f0Slew = 1.0 - std::exp (-1.0 / (0.010 * sr));
}

double OctaveFuzz::channel (int ch, double x, double g, double o, double gain) noexcept
{
    const auto c = static_cast<std::size_t> (ch);
    // Isolating TPT SVF lowpass (Q 0.707), x4
    constexpr double k = 1.4142135623730951;
    const double a1 = 1.0 / (1.0 + g * (g + k)), a2 = g * a1, a3 = g * a2;
    const double v3 = x - ic2[c];
    const double v1 = a1 * ic1[c] + a2 * v3;
    const double v2 = ic2[c] + a2 * ic1[c] + a3 * v3;
    ic1[c] = 2.0 * v1 - ic1[c];
    ic2[c] = 2.0 * v2 - ic2[c];
    const double iso = 4.0 * v2;

    const auto lp1 = [this] (std::size_t idx, double in, double gg) {
        const double v = (in - zs[idx]) * gg;
        const double y = v + zs[idx];
        zs[idx] = y + v;
        return y;
    };
    // Rectifier: half-wave (0) .. full-wave (1), its DC removed at 20 Hz
    double rect = 0.5 * (1.0 + o) * std::abs (iso) + 0.5 * (1.0 - o) * iso;
    rect -= lp1 (c, rect, gg20);

    // Fuzz: first-order ADAA tanh, then a 10 Hz DC blocker
    const auto logCosh = [] (double u) {
        const double a = std::abs (u);
        return a + std::log1p (std::exp (-2.0 * a)) - 0.6931471805599453;
    };
    const double u = gain * rect, u1 = prevU[c];
    prevU[c] = u;
    const double du = u - u1;
    const double f = 0.5 * (std::abs (du) < 0.00001 ? std::tanh (0.5 * (u + u1)) : (logCosh (u) - logCosh (u1)) / du);
    return f - lp1 (2 + c, f, gg10);
}

void OctaveFuzz::tick (double xl, double xr, double, double& yl, double& yr) noexcept
{
    const double fcT = pitchHz > 0.0 ? std::clamp (pitchHz, 20.0, 1000.0) * std::clamp (static_cast<double> (next (trackRatio)), 1.0, 4.0)
                                     : std::clamp (static_cast<double> (next (fixedHz)), 40.0, 400.0);
    if (pitchHz > 0.0)
        next (fixedHz);
    else
        next (trackRatio);
    if (f0Sm <= 0.0)
        f0Sm = fcT;
    f0Sm += (fcT - f0Sm) * f0Slew;
    const double g = std::tan (pi * std::clamp (f0Sm, 30.0, std::min (2000.0, sr * 0.45)) / sr);
    const double o = std::clamp (static_cast<double> (next (octavePct)), 0.0, 100.0) * 0.01;
    const double gain = fromDb (std::clamp (static_cast<double> (next (fuzzDb)), 0.0, 40.0));
    const double wetL = channel (0, xl, g, o, gain), wetR = channel (1, xr, g, o, gain);
    const double w = static_cast<double> (next (mix)) * 0.01;
    const double out = fromDb (static_cast<double> (next (outputDb)));
    yl = (xl + w * (wetL - xl)) * out;
    yr = (xr + w * (wetR - xr)) * out;
}

//==============================================================================
void PsolaEngine::Stream::reset() noexcept
{
    start.fill (0);
    age.fill (100000);
    len.fill (0);
    slot = 0;
    syn = 0.0;
}

void PsolaEngine::Stream::maybeStart (double hop, int length, int from) noexcept
{
    syn += 1.0;
    if (syn >= hop)
    {
        syn -= hop;
        const auto s = static_cast<std::size_t> (slot);
        start[s] = from & mask;
        age[s] = 0;
        len[s] = length;
        slot = (slot + 1) % grains;
    }
}

double PsolaEngine::Stream::read (const std::vector<float>& b, const std::array<float, 1025>& w) noexcept
{
    double acc = 0.0, wsum = 0.0;
    for (std::size_t g = 0; g < grains; ++g)
    {
        const int a = age[g], l = len[g];
        if (a < l)
        {
            const int xi = std::min (1024, static_cast<int> (std::floor (a * 1024.0 / l)));
            const double wv = static_cast<double> (w[static_cast<std::size_t> (xi)]);
            acc += wv * static_cast<double> (b[static_cast<std::size_t> ((start[g] + a) & mask)]);
            wsum += wv;
            age[g] = a + 1;
        }
    }
    // Normalise only where grains overlap by more than unity (upward shifts); going down the
    // gaps between grains are what lengthen the period, so they must stay (TD-PSOLA)
    return acc / std::max (wsum, 1.0);
}

void PsolaEngine::prepare()
{
    for (auto& b : buf)
        b.assign (static_cast<std::size_t> (size), 0.0f);
    for (std::size_t i = 0; i < win.size(); ++i)
        win[i] = static_cast<float> (0.5 - 0.5 * std::cos (twoPi * static_cast<double> (i) / 1024.0));
}

void PsolaEngine::reset() noexcept
{
    for (auto& b : buf)
        std::fill (b.begin(), b.end(), 0.0f);
    wi = markIdx = 0;
    markAcc = 0.0;
}

void PsolaEngine::push (double l, double r, double period) noexcept
{
    buf[0][static_cast<std::size_t> (wi)] = static_cast<float> (l);
    buf[1][static_cast<std::size_t> (wi)] = static_cast<float> (r);
    markAcc += 1.0;
    if (markAcc >= period)
    {
        markAcc -= period;
        markIdx = wi;
    }
}

//==============================================================================
std::vector<ParamSpec> MicroshiftPitch::paramSpecs() const
{
    return {
        { "detune_cents", "Detune", 0.0f, 40.0f, 12.0f, Taper::linear, "ct", lin, 20.0f, "detune" },
        { "pre_delay_ms", "Pre-delay", 0.0f, 30.0f, 12.0f, Taper::linear, "ms", lin, 20.0f, "pre_delay" },
        { "width", "Width", 0.0f, 100.0f, 70.0f, Taper::linear, "%", lin, 20.0f, "width" },
        { "mix", "Mix", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "mix" },
        { "motion", "Motion", 0.0f, 100.0f, 20.0f, Taper::linear, "%", lin, 20.0f, "motion" },
        { "fallback_hz", "Fallback pitch", 40.0f, 300.0f, 82.0f, Taper::logarithmic, "Hz", mul, 20.0f, "fallback_hz" },
    };
}

void MicroshiftPitch::resetCore() noexcept
{
    engine.reset();
    a.reset();
    b.reset();
    ratioA = ratioB = 1.0;
    freePh = 0.0;
    ratioK = 1.0 - std::exp (-1.0 / (0.03 * sr));
}

void MicroshiftPitch::tick (double xl, double xr, double, double& yl, double& yr) noexcept
{
    const double fallback = std::clamp (static_cast<double> (next (fallbackHz)), 40.0, 300.0);
    const double f0 = pitchHz > 20.0 && pitchHz < 1200.0 ? pitchHz : fallback;
    const double period = sr / std::clamp (f0, 40.0, 1200.0);

    // Opposite detunes; motion breathes the spread on the internal 0.13 Hz drift
    freePh = wrap01 (freePh + 0.13 / sr);
    const double det = std::clamp (static_cast<double> (next (detuneCents)), 0.0, 40.0);
    const double spread = det + 0.01 * std::clamp (static_cast<double> (next (motion)), 0.0, 100.0) * det * std::sin (twoPi * freePh);
    ratioA += (std::exp2 (spread / 1200.0) - ratioA) * ratioK;
    ratioB += (std::exp2 (-spread / 1200.0) - ratioB) * ratioK;
    const double hopA = std::max (period / std::max (ratioA, 0.25), 8.0);
    const double hopB = std::max (period / std::max (ratioB, 0.25), 8.0);
    const auto len = static_cast<int> (std::floor (std::clamp (2.0 * std::max ({ period, hopA, hopB }) + 0.05 * period, 64.0, 10000.0)));
    const auto pre = static_cast<int> (std::floor (std::clamp (static_cast<double> (next (preDelayMs)), 0.0, 30.0) * 0.001 * sr));

    engine.push (xl, xr, period);
    a.maybeStart (hopA, len, engine.markIdx - pre + PsolaEngine::size);
    b.maybeStart (hopB, len, engine.markIdx - pre + PsolaEngine::size);
    const double vA = a.read (engine.buf[0], engine.win), vB = b.read (engine.buf[1], engine.win);
    engine.advance();

    const double mid = 0.5 * (vA + vB), side = 0.5 * (vA - vB);
    const double wide = std::clamp (static_cast<double> (next (width)) * 0.01, 0.0, 1.0);
    const double w = std::clamp (static_cast<double> (next (mix)) * 0.01, 0.0, 1.0);
    yl = xl + w * (mid + wide * side - xl);
    yr = xr + w * (mid - wide * side - xr);
}

//==============================================================================
std::vector<ParamSpec> IntervalPitch::paramSpecs() const
{
    return {
        { "interval", "Interval", -12.0f, 12.0f, 7.0f, Taper::linear, "st", lin, 20.0f, "interval" },
        { "mix", "Mix", 0.0f, 100.0f, 40.0f, Taper::linear, "%", lin, 20.0f, "mix" },
        { "grain_smooth", "Grain smooth", 5.0f, 60.0f, 5.0f, Taper::linear, "%", lin, 20.0f, "grain_smooth" },
        { "width", "Width", 0.0f, 100.0f, 70.0f, Taper::linear, "%", lin, 20.0f, "width" },
        { "drift_cents", "Drift", 0.0f, 25.0f, 4.0f, Taper::linear, "ct", lin, 20.0f, "drift" },
        { "fallback_hz", "Fallback pitch", 40.0f, 300.0f, 82.0f, Taper::logarithmic, "Hz", mul, 20.0f, "fallback_hz" },
    };
}

void IntervalPitch::resetCore() noexcept
{
    engine.reset();
    l.reset();
    r.reset();
    ratioL = ratioR = std::exp2 (static_cast<double> (getParam (interval)) / 12.0);
    freePh = 0.0;
    ratioK = 1.0 - std::exp (-1.0 / (0.03 * sr));
}

void IntervalPitch::tick (double xl, double xr, double, double& yl, double& yr) noexcept
{
    const double fallback = std::clamp (static_cast<double> (next (fallbackHz)), 40.0, 300.0);
    const double f0 = pitchHz > 20.0 && pitchHz < 1200.0 ? pitchHz : fallback;
    const double period = sr / std::clamp (f0, 40.0, 1200.0);

    const double semis = std::clamp (static_cast<double> (next (interval)), -12.0, 12.0);
    freePh = wrap01 (freePh + 0.13 / sr);
    const double drift = 0.01 * std::clamp (static_cast<double> (next (driftCents)), 0.0, 25.0) * std::sin (twoPi * freePh);
    ratioL += (std::exp2 ((semis + drift) / 12.0) - ratioL) * ratioK;
    ratioR += (std::exp2 ((semis - drift) / 12.0) - ratioR) * ratioK;

    const double smoothP = 0.01 * std::clamp (static_cast<double> (next (grainSmooth)), 5.0, 60.0) * period;
    const double hopL = std::max (period / std::max (ratioL, 0.25), 8.0);
    const double hopR = std::max (period / std::max (ratioR, 0.25), 8.0);
    // Grains of two periods (TD-PSOLA); the source lengthened them with the hop, which kept a
    // downward interval at the input's pitch
    const auto lenL = static_cast<int> (std::floor (std::clamp (2.0 * period + smoothP, 64.0, 10000.0)));
    const auto lenR = lenL;

    engine.push (xl, xr, period);
    l.maybeStart (hopL, lenL, engine.markIdx);
    r.maybeStart (hopR, lenR, engine.markIdx);
    const double gL = l.read (engine.buf[0], engine.win), gR = r.read (engine.buf[1], engine.win);
    engine.advance();

    const double gm = 0.5 * (gL + gR), gs = 0.5 * (gL - gR);
    const double sideGain = std::clamp (static_cast<double> (next (width)) * 0.01, 0.0, 1.0);
    // The voice fades out under half a semitone, where it would only beat with the dry
    const double w = std::clamp (static_cast<double> (next (mix)) * 0.01, 0.0, 1.0) * std::clamp (std::abs (semis) / 0.5, 0.0, 1.0);
    yl = xl + w * (gm + sideGain * gs - xl);
    yr = xr + w * (gm - sideGain * gs - xr);
}

//==============================================================================
namespace
{
constexpr int scaleTab[5][7] = {
    { 0, 2, 4, 5, 7, 9, 11 },   // major
    { 0, 2, 3, 5, 7, 8, 10 },   // natural minor
    { 0, 2, 3, 5, 7, 9, 10 },   // dorian
    { 0, 2, 4, 5, 7, 9, 10 },   // mixolydian
    { 0, 2, 3, 5, 7, 8, 11 },   // harmonic minor
};
// 5-limit just ratios by interval class: unison, m2, M2, m3, M3, P4, tritone, P5, m6, M6, m7, M7, octave
constexpr double jiTab[13] = { 1.0, 1.0666666667, 1.125, 1.2, 1.25, 1.3333333333, 1.40625, 1.5, 1.6, 1.6666666667, 1.8, 1.875, 2.0 };
} // namespace

std::vector<ParamSpec> ScalePitch::paramSpecs() const
{
    std::vector<ParamSpec> p = {
        { "key", "Key", 0.0f, 11.0f, 0.0f, Taper::integer, "", lin, 20.0f, "key" },
        { "mode", "Mode", 0.0f, 4.0f, 0.0f, Taper::integer, "", lin, 20.0f, "mode" },
        { "degree", "Voice 1 (steps up)", 1.0f, 7.0f, 2.0f, Taper::integer, "", lin, 20.0f, "degree" },
        { "degree2", "Voice 2 (steps up)", 0.0f, 7.0f, 4.0f, Taper::integer, "", lin, 20.0f, "degree2" },
        { "mix", "Mix", 0.0f, 100.0f, 40.0f, Taper::linear, "%", lin, 20.0f, "mix" },
        { "glide_ms", "Glide", 5.0f, 200.0f, 40.0f, Taper::logarithmic, "ms", mul, 20.0f, "glide" },
        { "drift_cents", "Drift", 0.0f, 25.0f, 0.0f, Taper::linear, "ct", lin, 20.0f, "drift" },
        { "tuning", "Tuning", 0.0f, 1.0f, 1.0f, Taper::integer, "", lin, 20.0f, "tuning" },
    };
    p[key].choices = "C|C#|D|Eb|E|F|F#|G|Ab|A|Bb|B";
    p[mode].choices = "Major|Minor|Dorian|Mixolydian|Harmonic minor";
    p[degree2].choices = "Off|2nd|3rd|4th|5th|6th|7th|Octave";
    p[degree].choices = "2nd|3rd|4th|5th|6th|7th|Octave";
    p[tuning].choices = "Equal|Just";
    return p;
}

void ScalePitch::resetCore() noexcept
{
    engine.reset();
    a.reset();
    b.reset();
    ratioA = ratioB = 1.0;
    v2mix = getParam (degree2) >= 0.5f ? 1.0 : 0.0;
    freePh = 0.0;
    f0Hold = 82.0;
    v2K = 1.0 - std::exp (-1.0 / (0.02 * sr));
}

void ScalePitch::tick (double xl, double xr, double, double& yl, double& yr) noexcept
{
    if (pitchHz > 20.0 && pitchHz < 1200.0)
        f0Hold = pitchHz;
    const double f0 = std::clamp (f0Hold, 20.0, 1200.0);
    const double period = sr / f0;

    // f0 -> its scale degree in the key -> each voice's interval in semitones
    const int noteNum = static_cast<int> (std::floor (69.0 + 12.0 * std::log2 (f0 / 440.0) + 0.5));
    const int keyI = std::clamp (static_cast<int> (std::lround (getParam (key))), 0, 11);
    const int rel = ((noteNum - keyI) % 12 + 12) % 12;
    const int mi = std::clamp (static_cast<int> (std::lround (getParam (mode))), 0, 4);
    const auto& scale = scaleTab[mi];
    int bestI = 0, bestD = 99;
    for (int k = 0; k < 7; ++k)
    {
        int d = std::abs (rel - scale[k]);
        if (d > 6)
            d = 12 - d;
        if (d < bestD)
        {
            bestD = d;
            bestI = k;
        }
    }
    const auto stepsUp = [&] (int steps) {
        const int total = bestI + steps;
        const int octUp = total / 7;
        return scale[total - 7 * octUp] - scale[bestI] + 12 * octUp;
    };
    const int deg1 = std::clamp (static_cast<int> (std::lround (getParam (degree))), 1, 7);
    const int deg2 = std::clamp (static_cast<int> (std::lround (getParam (degree2))), 0, 7);
    const int i1 = stepsUp (deg1), i2 = stepsUp (deg2);
    const bool v2on = deg2 > 0;
    v2mix += ((v2on ? 1.0 : 0.0) - v2mix) * v2K;

    freePh = wrap01 (freePh + 0.13 / sr);
    const double drift = 0.01 * std::clamp (static_cast<double> (next (driftCents)), 0.0, 25.0) * std::sin (twoPi * freePh);
    const bool ji = getParam (tuning) >= 0.5f;
    const double r1 = (ji ? jiTab[std::clamp (i1, 0, 12)] : std::exp2 (i1 / 12.0)) * std::exp2 (drift / 12.0);
    const double r2 = (ji ? jiTab[std::clamp (i2, 0, 12)] : std::exp2 (i2 / 12.0)) * std::exp2 (-drift / 12.0);
    const double k = 1.0 - std::exp (-1.0 / (0.001 * std::clamp (static_cast<double> (next (glideMs)), 5.0, 200.0) * sr));
    ratioA += (r1 - ratioA) * k;
    ratioB += (r2 - ratioB) * k;

    const double hopA = std::max (period / std::max (ratioA, 0.25), 8.0);
    const double hopB = std::max (period / std::max (ratioB, 0.25), 8.0);
    const auto lenA = static_cast<int> (std::floor (std::clamp (2.05 * period, 64.0, 10000.0)));  // two periods (see Interval)
    const auto lenB = lenA;

    engine.push (0.5 * (xl + xr), 0.0, period);
    a.maybeStart (hopA, lenA, engine.markIdx);
    if (v2on)
        b.maybeStart (hopB, lenB, engine.markIdx);
    const double v1 = a.read (engine.buf[0], engine.win);
    const double v2 = b.read (engine.buf[0], engine.win) * v2mix;
    engine.advance();

    // Equal-power sum: two different intervals keep one voice's level; spread a little apart
    const double nv = 1.0 + 0.41421356 * v2mix;
    const double sum = v1 + v2, dif = v1 - v2, sp = 0.6 * v2mix;
    const double w = std::clamp (static_cast<double> (next (mix)) * 0.01, 0.0, 1.0);
    yl = xl + w * ((sum + sp * dif) / nv - xl);
    yr = xr + w * ((sum - sp * dif) / nv - xr);
}

//==============================================================================
std::vector<ParamSpec> DelayPitchShifter::paramSpecs() const
{
    return {
        { "semitones", "Shift", -24.0f, 24.0f, 12.0f, Taper::linear, "st", lin, 20.0f, "semitones" },
        { "fine_cents", "Fine", -100.0f, 100.0f, 0.0f, Taper::linear, "ct", lin, 20.0f, "fine" },
        { "window_ms", "Window", 10.0f, 100.0f, 40.0f, Taper::linear, "ms", lin, 20.0f, "window" },
        { "mix", "Mix", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "mix" },
    };
}

void DelayPitchShifter::prepareCore()
{
    size = 16;
    while (size < static_cast<int> (0.11 * sr) + 8)
        size <<= 1;
    for (auto& b : buf)
        b.assign (static_cast<std::size_t> (size), 0.0f);
}

void DelayPitchShifter::resetCore() noexcept
{
    for (auto& b : buf)
        std::fill (b.begin(), b.end(), 0.0f);
    pos = 0;
    phase = 0.0;
    windowGlide = 1.0 - std::exp (-1.0 / (0.05 * sr));
    beginBlock();
    window = windowTarget;
}

void DelayPitchShifter::beginBlock() noexcept
{
    windowTarget = static_cast<double> (getParam (windowMs)) * 0.001 * sr;
    if (pitchHz > 20.0)
    {
        const double period = sr / pitchHz;
        windowTarget = 2.0 * period * std::max (1.0, std::round (windowTarget / (2.0 * period)));
        windowTarget = std::min (windowTarget, 0.1 * sr);
    }
}

double DelayPitchShifter::read (int ch, double delay) const noexcept
{
    const double readPos = static_cast<double> (pos) - delay;
    const double whole = std::floor (readPos);
    const double fr = readPos - whole;
    const auto i0 = static_cast<int> (whole);
    const auto& b = buf[static_cast<std::size_t> (ch)];
    const int mask = size - 1;
    const auto at = [&] (int k) { return static_cast<double> (b[static_cast<std::size_t> ((i0 + k) & mask)]); };
    const double ym1 = at (-1), y0 = at (0), y1 = at (1), y2 = at (2);
    const double c1 = 0.5 * (y1 - ym1), c2 = ym1 - 2.5 * y0 + 2.0 * y1 - 0.5 * y2, c3 = 0.5 * (y2 - ym1) + 1.5 * (y0 - y1);
    return ((c3 * fr + c2) * fr + c1) * fr + y0;
}

void DelayPitchShifter::tick (double xl, double xr, double, double& yl, double& yr) noexcept
{
    buf[0][static_cast<std::size_t> (pos)] = static_cast<float> (xl);
    buf[1][static_cast<std::size_t> (pos)] = static_cast<float> (xr);
    const double ratio = std::exp2 ((static_cast<double> (next (semitones)) + 0.01 * static_cast<double> (next (fineCents))) / 12.0);
    window += (windowTarget - window) * windowGlide;
    phase = wrap01 (phase + (1.0 - ratio) / window);
    double l = 0.0, r = 0.0;
    for (int k = 0; k < 2; ++k)
    {
        const double fr = wrap01 (phase + 0.5 * k);
        const double s = std::sin (pi * fr);
        const double d = 2.0 + fr * window;
        l += s * s * read (0, d);
        r += s * s * read (1, d);
    }
    pos = (pos + 1) & (size - 1);
    const double w = static_cast<double> (next (mix)) * 0.01;
    yl = xl + w * (l - xl);
    yr = xr + w * (r - xr);
}

//==============================================================================
std::vector<ParamSpec> BodeShifter::paramSpecs() const
{
    return {
        { "shift_hz", "Shift", -500.0f, 500.0f, -28.0f, Taper::linear, "Hz", lin, 20.0f, "shift" },
        { "f0_track", "Pitch scaling", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "f0_track" },
        { "up_down", "Down / split / up", -100.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 20.0f, "up_down" },
        { "mix", "Mix", 0.0f, 100.0f, 65.0f, Taper::linear, "%", lin, 20.0f, "mix" },
        { "mod_depth", "Mod depth", -500.0f, 500.0f, 100.0f, Taper::linear, "Hz", lin, 20.0f, "mod_depth" },
    };
}

void BodeShifter::resetCore() noexcept
{
    for (auto& h : hilbert)
        h.reset();
    dcX = dcY = {};
    phase = 0.0;
    smoothF0 = 55.0;
    trackK = 1.0 - std::exp (-1.0 / (0.008 * sr));
    dcCoeff = 1.0 - twoPi * 12.0 / sr;
}

void BodeShifter::tick (double xl, double xr, double mod, double& yl, double& yr) noexcept
{
    if (pitchHz > 20.0 && pitchHz < 1000.0)
        smoothF0 += (pitchHz - smoothF0) * trackK;
    // Cubic taper near 0 Hz (slow barber-pole shifts are easy to set), up to ±500 Hz
    const double s = static_cast<double> (next (shiftHz)) + mod * static_cast<double> (next (modDepth));
    const double norm = std::clamp (s / 500.0, -1.0, 1.0);
    const double tapered = 500.0 * (0.25 * norm + 0.75 * norm * norm * norm);
    const double track = std::clamp (static_cast<double> (next (f0Track)) * 0.01, 0.0, 1.0);
    const double shift = std::clamp (tapered * (1.0 + track * (smoothF0 / 55.0 - 1.0)), -2000.0, 2000.0);
    phase = wrap01 (phase + shift / sr);
    const double c = std::cos (twoPi * phase), sn = std::sin (twoPi * phase);

    double reL = 0.0, imL = 0.0, reR = 0.0, imR = 0.0;
    hilbert[0].process (xl, reL, imL);
    hilbert[1].process (xr, reR, imR);
    const double upL = reL * c - imL * sn, dnL = reL * c + imL * sn;
    const double upR = reR * c - imR * sn, dnR = reR * c + imR * sn;
    // -100 both down, 0 L up / R down (barber-pole width), +100 both up
    const double uds = std::clamp (static_cast<double> (next (upDownStereo)) * 0.01, -1.0, 1.0);
    const double wetL = uds < 0.0 ? dnL + (uds + 1.0) * (upL - dnL) : upL;
    const double wetR = uds < 0.0 ? dnR : dnR + uds * (upR - dnR);
    const double cleanL = wetL - dcX[0] + dcCoeff * dcY[0];
    dcX[0] = wetL;
    dcY[0] = cleanL;
    const double cleanR = wetR - dcX[1] + dcCoeff * dcY[1];
    dcX[1] = wetR;
    dcY[1] = cleanR;
    const double w = std::clamp (static_cast<double> (next (mix)) * 0.01, 0.0, 1.0);
    yl = xl + w * (cleanL - xl);
    yr = xr + w * (cleanR - xr);
}

//==============================================================================
std::vector<ParamSpec> SpaceShifter::paramSpecs() const
{
    std::vector<ParamSpec> p = {
        { "interval", "Shift", 0.0f, 4.0f, 0.0f, Taper::integer, "", lin, 20.0f, "interval" },
        { "direction", "Direction", 0.0f, 1.0f, 1.0f, Taper::integer, "", lin, 20.0f, "direction" },
        { "glide", "Glide", 0.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 20.0f, "glide" },
        { "feedback", "Feedback", 0.0f, 70.0f, 55.5f, Taper::linear, "%", lin, 20.0f, "feedback" },
        { "mix", "Mix", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "mix" },
        { "out_gain_db", "Output", -24.0f, 12.0f, 0.0f, Taper::linear, "dB", lin, 20.0f, "output" },
        { "mod_depth", "Mod depth", -500.0f, 500.0f, 50.0f, Taper::linear, "Hz", lin, 20.0f, "mod_depth" },
    };
    p[interval].choices = "f0/4|f0/3|f0/2|2f0/3|3f0/4";
    p[direction].choices = "Down|Up";
    return p;
}

void SpaceShifter::resetCore() noexcept
{
    for (auto& h : hilbert)
        h.reset();
    dcX = dcY = fb = {};
    phase = 0.0;
    f0Hold = 55.0;
    shiftSmooth = 27.5;
    dcCoeff = 1.0 - twoPi * 12.0 / sr;
}

void SpaceShifter::tick (double xl, double xr, double mod, double& yl, double& yr) noexcept
{
    if (pitchHz > 15.0 && pitchHz < 1200.0)
        f0Hold = pitchHz;
    const double f0 = std::clamp (f0Hold, 15.0, 900.0);
    static constexpr double ratios[5] = { 1.0 / 4.0, 1.0 / 3.0, 1.0 / 2.0, 2.0 / 3.0, 3.0 / 4.0 };
    const double ratio = ratios[std::clamp (static_cast<int> (std::lround (getParam (interval))), 0, 4)];
    const bool up = getParam (direction) >= 0.5f;
    const double target = f0 * ratio * (up ? 2.0 : 1.0);
    // Glide 3 .. 500 ms
    const double glideS = 0.003 + std::clamp (static_cast<double> (next (glide)) * 0.01, 0.0, 1.0) * 0.497;
    shiftSmooth += (target - shiftSmooth) * (1.0 - std::exp (-1.0 / (glideS * sr)));
    const double shift = std::clamp (shiftSmooth + mod * static_cast<double> (next (modDepth)), -2000.0, 2000.0);
    phase = wrap01 (phase + shift / sr);
    const double c = std::cos (twoPi * phase), sn = std::sin (twoPi * phase);
    const double fbAmt = std::clamp (static_cast<double> (next (feedback)) * 0.01, 0.0, 0.7);
    const double w = std::clamp (static_cast<double> (next (mix)) * 0.01, 0.0, 1.0);
    const double gain = fromDb (static_cast<double> (next (outGainDb)));
    next (interval);
    next (direction);

    const double x[2] = { xl, xr };
    double y[2] = { 0.0, 0.0 };
    for (std::size_t ch = 0; ch < 2; ++ch)
    {
        double re = 0.0, im = 0.0;
        hilbert[ch].process (x[ch] + fbAmt * std::tanh (fb[ch]) * 0.8, re, im);
        const double shifted = up ? re * c - im * sn : re * c + im * sn;
        const double clean = shifted - dcX[ch] + dcCoeff * dcY[ch];
        dcX[ch] = shifted;
        dcY[ch] = clean;
        fb[ch] = clean;
        y[ch] = (x[ch] + w * (clean - x[ch])) * gain;
    }
    yl = y[0];
    yr = y[1];
}

} // namespace tubarig
