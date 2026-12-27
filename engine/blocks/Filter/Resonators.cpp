// SPDX-License-Identifier: GPL-2.0-or-later
#include "Resonators.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
constexpr double pi = 3.14159265358979323846;
constexpr auto lin = SmoothMode::linear;
constexpr auto mul = SmoothMode::multiplicative;

double envNorm (double e) { return std::clamp ((20.0 * std::log10 (e + 1.0e-9) + 60.0) / 60.0, 0.0, 1.0); }
double fromDb (double db) { return std::pow (10.0, 0.05 * db); }
} // namespace

//==============================================================================
BlockInfo ResonatorBlock::info() const
{
    BlockInfo b;
    b.type = familyName();
    b.variant = variantName();
    b.inputs = { { "in", PortSpec::autoChannels } };
    if (modInletName() != nullptr)
        b.inputs.push_back (PortSpec::modulation (modInletName()));
    if (followsPitch())
        b.inputs.push_back (PortSpec::pitchInput());
    b.outputs = { { "out", 2 } };
    b.params = paramSpecs();
    b.tailPolicy = TailPolicy::crossfade;
    b.latencyMeasurable = latencyMeasurable();
    return b;
}

void ResonatorBlock::prepare (double sampleRate, int maxBlockSize)
{
    sr = sampleRate;
    coreRate = sr * oversampling();
    latency = 0;
    if (oversampling() > 1)
    {
        yup::HalfbandOversamplerDesign design;
        design.filterType = yup::HalfbandFilterType::polyphaseIIR;
        os.prepare (sampleRate, maxPortChannels, maxBlockSize, design);
        latency = os.getLatencyInSamples();
    }
    latency += coreLatency();
    for (auto& r : dryRing)
        r.assign (static_cast<std::size_t> (latency + 1), 0.0f);
    mixSmooth.prepare (sampleRate, 20.0f);
    prepareCore();
    reset();
}

void ResonatorBlock::reset() noexcept
{
    if (oversampling() > 1)
        os.reset();
    for (auto& r : dryRing)
        std::fill (r.begin(), r.end(), 0.0f);
    ringPos = 0;
    lastEnv = env = 0.0;
    beat = barPhase = 0.0;
    beats.reset();
    mixSmooth.reset (getParam (mixIndex()) * 0.01f);
    resetCore();
}

void ResonatorBlock::process (AudioPorts& audio, ControlPorts& control, int n) noexcept
{
    const auto& in = *audio.inputs[0];
    auto& out = *audio.outputs[0];
    const int inCh = in.getNumChannels();
    const bool mono = inCh < 2;
    const float* mod = audio.numInputs > 1 && modInletName() != nullptr ? audio.inputs[1]->channel (0) : nullptr;
    analysis = control.analysis;
    mixSmooth.setTarget (getParam (mixIndex()) * 0.01f);

    // The analysis envelope is per block: glide across it
    const double envTarget = envNorm (static_cast<double> (analysis->envelope));
    const double envStep = (envTarget - lastEnv) / static_cast<double> (std::max (1, n));
    beats.begin (*control.tempo, sr, n);
    const auto tempoAt = [this] (int i)
    {
        beat = beats.beatAt (static_cast<double> (i));
        barPhase = tempo::frac (beat / beats.beatsPerBar());
    };
    tempoAt (0);
    beginBlock (n);

    const float* inL = in.channel (0);
    const float* inR = in.channel (std::min (1, inCh - 1));
    const auto modAt = [&] (int i) { return mod != nullptr ? static_cast<double> (std::clamp (mod[i], 0.0f, 1.0f)) : 0.0; };

    if (oversampling() == 1)
    {
        float* l = out.channel (0);
        float* r = out.channel (1);
        for (int i = 0; i < n; ++i)
        {
            env = lastEnv + envStep * static_cast<double> (i + 1);
            tempoAt (i);
            const double xl = static_cast<double> (inL[i]), xr = static_cast<double> (inR[i]);
            controlTick (xl, xr, modAt (i));
            double yl = 0.0, yr = 0.0;
            tickFrame (xl, xr, mono, yl, yr);
            l[i] = static_cast<float> (yl);
            r[i] = static_cast<float> (yr);
        }
    }
    else
    {
        const float* ins[2] = { inL, inR };
        os.upsample (ins, 2, n);
        float* l = os.getOversampledChannelData (0);
        float* r = os.getOversampledChannelData (1);
        for (int i = 0; i < n; ++i)
        {
            env = lastEnv + envStep * static_cast<double> (i + 1);
            tempoAt (i);
            controlTick (static_cast<double> (inL[i]), static_cast<double> (inR[i]), modAt (i));
            for (int k = 0; k < 2; ++k)
            {
                const int j = 2 * i + k;
                double yl = 0.0, yr = 0.0;
                tickFrame (static_cast<double> (l[j]), static_cast<double> (r[j]), mono, yl, yr);
                l[j] = static_cast<float> (yl);
                r[j] = static_cast<float> (yr);
            }
        }
        float* outs[2] = { out.channel (0), out.channel (1) };
        os.downsample (outs, 2, n);
    }
    lastEnv = envTarget;

    // Mix with the dry input, delayed by the oversampler's latency (if any)
    const int ringSize = latency + 1;
    for (int i = 0; i < n; ++i)
    {
        const float m = mixSmooth.next();
        const int readPos = (ringPos + 1) % ringSize;
        for (int ch = 0; ch < 2; ++ch)
        {
            auto& ring = dryRing[static_cast<std::size_t> (ch)];
            ring[static_cast<std::size_t> (ringPos)] = (ch == 0 ? inL : inR)[i];
            const float dry = ring[static_cast<std::size_t> (latency == 0 ? ringPos : readPos)];
            float* o = out.channel (ch);
            o[i] = dry + (o[i] - dry) * m;
        }
        ringPos = latency == 0 ? 0 : readPos;
    }
}

//==============================================================================
std::vector<ParamSpec> VowelFormantBlock::paramSpecs() const
{
    std::vector<ParamSpec> p = {
        { "vowel", "Vowel (U-O-I)", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "vowel" },
        { "shift_st", "Formant shift", -12.0f, 12.0f, 0.0f, Taper::linear, "st", lin, 20.0f, "formant_shift" },
        { "resonance", "Resonance", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "resonance" },
        { "env_amount", "Envelope", -100.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 20.0f, "env_amount" },
        { "mod_depth", "Mod depth", -100.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "mod_depth" },
        { "mix", "Mix", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "mix" },
        { "width", "Width", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "width" },
    };
    for (auto& e : extraParams())
        p.push_back (e);
    return p;
}

void VowelFormantBlock::resetCore() noexcept
{
    smooth = 1.0 - std::exp (-200.0 / sr);
    vowelSm = vowelTarget = static_cast<double> (getParam (vowel)) * 0.01;
    resSm = resTarget = static_cast<double> (getParam (resonance)) * 0.01;
    for (auto* s : { &shiftSmooth, &envSmooth, &modSmooth, &widthSmooth })
        s->prepare (sr, 20.0f);
    shiftSmooth.reset (getParam (shiftSt));
    envSmooth.reset (getParam (envAmount) * 0.01f);
    modSmooth.reset (getParam (modDepth) * 0.01f);
    widthSmooth.reset (getParam (width) * 0.01f);
}

void VowelFormantBlock::beginBlock (int) noexcept
{
    vowelTarget = static_cast<double> (getParam (vowel)) * 0.01;
    resTarget = static_cast<double> (getParam (resonance)) * 0.01;
    shiftSmooth.setTarget (getParam (shiftSt));
    envSmooth.setTarget (getParam (envAmount) * 0.01f);
    modSmooth.setTarget (getParam (modDepth) * 0.01f);
    widthSmooth.setTarget (getParam (width) * 0.01f);
}

void VowelFormantBlock::controlTick (double, double, double mod) noexcept
{
    vowelSm += (vowelTarget - vowelSm) * smooth;
    resSm += (resTarget - resSm) * smooth;
    const double v = std::clamp (vowelSm + static_cast<double> (envSmooth.next()) * env + static_cast<double> (modSmooth.next()) * mod, 0.0, 1.0);

    // U -> O -> I, interpolated in log2 (Hz)
    const bool lo = v < 0.5;
    const double t = lo ? 2.0 * v : 2.0 * v - 1.0;
    const auto lerp = [t] (double a, double b) { return a + t * (b - a); };
    const double shift = static_cast<double> (shiftSmooth.next()) / 12.0;
    l[0] = shift + (lo ? lerp (8.2288, 9.1548) : lerp (9.1548, 8.0768));
    l[1] = shift + (lo ? lerp (9.7649, 9.7142) : lerp (9.7142, 11.1611));
    l[2] = shift + (lo ? lerp (11.1293, 11.2348) : lerp (11.2348, 11.5555));
    l[3] = shift + 11.6883;  // F4 3300 Hz
    l[4] = shift + 11.8727;  // F5 3750 Hz
    res = resSm;
    wd = static_cast<double> (widthSmooth.next());
    updateFormants();
}

namespace
{
/** TPT SVF on a slot (the sources' svfLp / svfBp): returns {lp, v1}; unity-peak bp = kd v1. */
struct TptOut
{
    double lp, v1;
};
TptOut tpt (double& ic1, double& ic2, double x, double g, double kd) noexcept
{
    const double a1 = 1.0 / (1.0 + g * (g + kd));
    const double a2 = g * a1;
    const double a3 = g * a2;
    const double v3 = x - ic2;
    const double v1 = a1 * ic1 + a2 * v3;
    const double v2 = ic2 + a2 * ic1 + a3 * v3;
    ic1 = 2.0 * v1 - ic1;
    ic2 = 2.0 * v2 - ic2;
    return { v2, v1 };
}

double tptG (double log2Hz, double rate) noexcept { return std::tan (pi * std::clamp (std::exp2 (log2Hz), 20.0, rate * 0.45) / rate); }
} // namespace

//==============================================================================
void CascadeFormant::resetCore() noexcept
{
    VowelFormantBlock::resetCore();
    ic1.fill (0.0);
    ic2.fill (0.0);
}

void CascadeFormant::updateFormants() noexcept
{
    for (std::size_t k = 0; k < 5; ++k)
    {
        g[k] = tptG (l[k], coreRate);
        gSide[k] = tptG (l[k] + wd, coreRate);
    }
    const double q = 2.0 * std::pow (15.0, res);
    kd = 1.0 / q;
    makeup = 0.7 * std::pow (q * 0.5, -0.4);
}

double CascadeFormant::run (int slot, double x, const std::array<double, 5>& gs) noexcept
{
    double y = x;
    for (std::size_t k = 0; k < 5; ++k)
    {
        const auto i = static_cast<std::size_t> (slot * 5) + k;
        y = tpt (ic1[i], ic2[i], y, gs[k], kd).lp;
    }
    return y;
}

void CascadeFormant::tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept
{
    const double a = run (0, xl, g);
    const double b = mono ? a : run (1, xr, g);
    const double side = wd * (run (2, 0.5 * (xl + xr), gSide) - 0.5 * (a + b));
    yl = (a + side) * makeup;
    yr = (b - side) * makeup;
}

//==============================================================================
void ParallelFormant::resetCore() noexcept
{
    VowelFormantBlock::resetCore();
    ic1.fill (0.0);
    ic2.fill (0.0);
}

void ParallelFormant::updateFormants() noexcept
{
    for (std::size_t k = 0; k < 3; ++k)
    {
        g[k] = tptG (l[k], coreRate);
        gSide[k] = tptG (l[k] + wd, coreRate);
    }
    const double q = 2.0 * std::pow (15.0, res);
    kd = 1.0 / q;
    makeup = 2.0 * std::sqrt (q * 0.5);
}

double ParallelFormant::run (int slot, double x, const std::array<double, 3>& gs) noexcept
{
    const auto b = static_cast<std::size_t> (slot * 3);
    return kd * (tpt (ic1[b], ic2[b], x, gs[0], kd).v1 + 0.5 * tpt (ic1[b + 1], ic2[b + 1], x, gs[1], kd).v1
                 + 0.25 * tpt (ic1[b + 2], ic2[b + 2], x, gs[2], kd).v1);
}

void ParallelFormant::tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept
{
    const double a = run (0, xl, g);
    const double b = mono ? a : run (1, xr, g);
    const double side = wd * (run (2, 0.5 * (xl + xr), gSide) - 0.5 * (a + b));
    yl = (a + side) * makeup;
    yr = (b - side) * makeup;
}

//==============================================================================
std::vector<ParamSpec> PeakingFormant::extraParams() const
{
    return { { "max_boost_db", "Max boost", 6.0f, 24.0f, 15.0f, Taper::linear, "dB", lin, 20.0f, "max_boost" } };
}

void PeakingFormant::resetCore() noexcept
{
    VowelFormantBlock::resetCore();
    z1.fill (0.0);
    z2.fill (0.0);
}

void PeakingFormant::design (std::array<Bell, 3>& bells, double extraOct, double amp, double q) noexcept
{
    for (std::size_t k = 0; k < 3; ++k)
    {
        const double w0 = 2.0 * pi * std::clamp (std::exp2 (l[k] + extraOct), 20.0, coreRate * 0.45) / coreRate;
        const double cw = std::cos (w0), al = std::sin (w0) / (2.0 * q);
        const double ia0 = 1.0 / (1.0 + al / amp);
        bells[k] = { (1.0 + al * amp) * ia0, -2.0 * cw * ia0, (1.0 - al * amp) * ia0, (1.0 - al / amp) * ia0 };
    }
}

void PeakingFormant::updateFormants() noexcept
{
    const double boostDb = res * std::clamp (static_cast<double> (getParam (maxBoostDb)), 6.0, 24.0);
    const double amp = std::pow (10.0, boostDb / 40.0);
    const double q = 1.0 + 7.0 * res;
    makeup = fromDb (-0.2 * boostDb);
    design (bell, 0.0, amp, q);
    design (bellSide, wd, amp, q);
}

double PeakingFormant::run (int slot, double x, const std::array<Bell, 3>& bells) noexcept
{
    double y = x;
    for (std::size_t k = 0; k < 3; ++k)
    {
        const auto i = static_cast<std::size_t> (slot * 3) + k;
        const auto& c = bells[k];
        const double in = y;
        y = c.b0 * in + z1[i];
        z1[i] = c.b1 * in - c.b1 * y + z2[i];
        z2[i] = c.b2 * in - c.a2 * y;
    }
    return y;
}

void PeakingFormant::tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept
{
    const double a = run (0, xl, bell);
    const double b = mono ? a : run (1, xr, bell);
    const double side = wd * (run (2, 0.5 * (xl + xr), bellSide) - 0.5 * (a + b));
    yl = (a + side) * makeup;
    yr = (b - side) * makeup;
}

//==============================================================================
std::vector<ParamSpec> WahFormant::paramSpecs() const
{
    return {
        { "pedal", "Pedal", 0.0f, 100.0f, 40.0f, Taper::linear, "%", lin, 20.0f, "vowel" },
        { "core_sat", "Inductor saturation", 0.0f, 100.0f, 65.0f, Taper::linear, "%", lin, 20.0f, "core_sat" },
        { "q_trim", "Q trim", 0.5f, 2.5f, 1.15f, Taper::linear, "x", lin, 20.0f, "q_trim" },
        { "env_sens", "Auto-wah", -2.0f, 2.0f, 0.75f, Taper::linear, "", lin, 20.0f, "wah_env" },
        { "drive_db", "Q1 drive", 0.0f, 24.0f, 8.0f, Taper::linear, "dB", lin, 20.0f, "drive" },
        { "pitch_track", "Pitch track", 0.0f, 3.0f, 1.0f, Taper::linear, "x", lin, 20.0f, "pitch_track" },
        { "mod_depth", "Mod depth", -100.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "mod_depth" },
        { "mix", "Mix", 0.0f, 100.0f, 95.0f, Taper::linear, "%", lin, 20.0f, "mix" },
    };
}

void WahFormant::resetCore() noexcept
{
    side = {};
    envState = lpTrack = prevSig = zcCount = 0.0;
    zcHz = smoothF0 = 58.27;
    smoothPedal = static_cast<double> (getParam (pedal)) * 0.01;
    hpC.set (55.0, coreRate, 0.70710678);
    lpA = 1.0 - std::exp (-2.0 * pi * 190.0 / sr);
    driveSmooth.prepare (sr, 20.0f);
    driveSmooth.reset (getParam (driveDb));
}

void WahFormant::beginBlock (int) noexcept
{
    pedalTarget = static_cast<double> (getParam (pedal)) * 0.01;
    depth = static_cast<double> (getParam (modDepth)) * 0.01;
    sens = static_cast<double> (getParam (envSens));
    track = static_cast<double> (getParam (pitchTrack));
    satTarget = static_cast<double> (getParam (coreSat)) * 0.01;
    qt = std::clamp (static_cast<double> (getParam (qTrim)), 0.5, 2.5);
    driveSmooth.setTarget (getParam (driveDb));
    const double hz = static_cast<double> (analysis->pitchHz);
    pitchNow = analysis->isPlaying && hz > 20.0 && hz < 1200.0 ? hz : 0.0;
}

void WahFormant::controlTick (double inL, double inR, double mod) noexcept
{
    // Pitch: the 7b tracker while the tuba plays, else the source's zero-crossing fallback
    const double monoLow = (lpTrack += lpA * (0.5 * (inL + inR) - lpTrack));
    zcCount += 1.0;
    if (prevSig <= 0.0 && monoLow > 0.0)
    {
        if (zcCount > sr / 500.0 && zcCount < sr / 22.0)
            zcHz = sr / zcCount;
        zcCount = 0.0;
    }
    prevSig = monoLow;
    const double slew = 1.0 - std::exp (-1.0 / (0.004 * sr));
    smoothF0 += ((pitchNow > 0.0 ? pitchNow : zcHz) - smoothF0) * slew;
    smoothPedal += (std::clamp (pedalTarget + depth * mod, 0.0, 1.0) - smoothPedal) * slew;

    // Envelope follower (auto-wah), 3 / 85 ms
    const double pk = std::max (std::abs (inL), std::abs (inR));
    const double att = 1.0 - std::exp (-1.0 / (0.003 * sr)), rel = 1.0 - std::exp (-1.0 / (0.085 * sr));
    envState += (pk > envState ? att : rel) * (pk - envState);

    // Crybaby pot law (320 Hz heel .. ~2.3 kHz toe), pitch and envelope in Hz
    const double pedCurve = std::pow (smoothPedal, 1.6);
    const double base = 320.0 * std::pow (7.2, pedCurve);
    const double pHz = std::clamp (track, 0.0, 3.0) * (smoothF0 - 65.0);
    const double envHz = std::clamp (sens, -2.0, 2.0) * envState * 1600.0;
    nomL = std::clamp (base + pHz + envHz, 120.0, 5500.0);
    nomR = std::clamp (base * 1.03 + pHz + envHz, 120.0, 5500.0);
    qNom = std::clamp ((9.5 - 5.2 * pedCurve) * qt, 1.8, 22.0);
    gainBoost = (2.2 + 2.4 * pedCurve) / std::sqrt (std::max (qt, 0.7));
    drive = fromDb (std::clamp (static_cast<double> (driveSmooth.next()), 0.0, 24.0));
    bSat = std::clamp (satTarget, 0.0, 1.0) * 1.85;
}

double WahFormant::step (Side& s, double x, double nomHz, double q) noexcept
{
    // Emitter-follower high-pass, Q1's asymmetric soft saturation
    const double u = std::tanh (s.hp.tick (x, hpC).hp * drive + 0.14) - std::tanh (0.14);
    // Fasel inductor: permeability falls with the current, the resonance rises
    const double mag = std::clamp (std::abs (s.i), 0.0, 2.5);
    const double perm = 1.0 / ((1.0 + bSat * mag) * (1.0 + 0.35 * bSat * mag));
    const double fInst = std::clamp (nomHz / std::sqrt (std::max (perm, 0.18)), 100.0, coreRate * 0.42);
    const double g = std::tan (pi * fInst / coreRate);
    const double damp = 1.0 / q;
    const double vNode = (u - (damp + g) * s.i - s.v) / (1.0 + g * (damp + g));
    const double vBp = g * vNode + s.i;
    s.i = g * vNode + vBp;
    const double vLp = g * vBp + s.v;
    s.v = g * vBp + vLp;
    return std::tanh ((vBp * gainBoost + 0.28 * vLp + 0.12 * u) * 0.9);
}

void WahFormant::tickFrame (double xl, double xr, bool, double& yl, double& yr) noexcept
{
    yl = step (side[0], xl, nomL, qNom);
    yr = step (side[1], xr, nomR, qNom);
}

//==============================================================================
std::vector<ParamSpec> TunedCombBlock::paramSpecs() const
{
    std::vector<ParamSpec> p = {
        { "tune_hz", "Tune", 20.0f, 2000.0f, 600.0f, Taper::logarithmic, "Hz", mul, 20.0f, "tune" },
        { "feedback", "Feedback", 0.0f, 100.0f, 70.0f, Taper::linear, "%", lin, 20.0f, "feedback" },
        { "mod_depth", "Mod depth", -4.0f, 4.0f, 2.0f, Taper::linear, "oct", lin, 20.0f, "mod_depth" },
        { "mix", "Mix", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "mix" },
        { "width", "Width", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "width" },
    };
    for (auto& e : extraParams())
        p.push_back (e);
    return p;
}

void TunedCombBlock::resetCore() noexcept
{
    smooth = 1.0 - std::exp (-200.0 / sr);
    fSm = fTarget = static_cast<double> (getParam (tuneHz));
    fbSm = fbTarget = static_cast<double> (getParam (feedback)) * 0.01;
    modSmooth.prepare (sr, 20.0f);
    widthSmooth.prepare (sr, 20.0f);
    modSmooth.reset (getParam (modDepth));
    widthSmooth.reset (getParam (width) * 0.01f);
    resetComb();
}

void TunedCombBlock::beginBlock (int) noexcept
{
    fTarget = static_cast<double> (getParam (tuneHz));
    fbTarget = static_cast<double> (getParam (feedback)) * 0.01;
    modSmooth.setTarget (getParam (modDepth));
    widthSmooth.setTarget (getParam (width) * 0.01f);
}

void TunedCombBlock::controlTick (double, double, double mod) noexcept
{
    fSm += (fTarget - fSm) * smooth;
    fbSm += (fbTarget - fbSm) * smooth;
    f = fSm * std::exp2 (static_cast<double> (modSmooth.next()) * mod);
    fb = fbSm;
    wd = static_cast<double> (widthSmooth.next());
    updateComb();
}

void CombLines::allocate (int maxDelay)
{
    size = std::max (16, maxDelay + 8);
    for (auto& b : buf)
        b.assign (static_cast<std::size_t> (size), 0.0f);
    pos = 0;
}

void CombLines::clear() noexcept
{
    for (auto& b : buf)
        std::fill (b.begin(), b.end(), 0.0f);
    pos = 0;
}

double CombLines::read (int slot, double d) const noexcept
{
    const double readPos = static_cast<double> (pos) - d + size;
    const auto i0 = static_cast<int> (std::floor (readPos));
    const double fr = readPos - i0;
    const auto& b = buf[static_cast<std::size_t> (slot)];
    const auto at = [&] (int k) { return static_cast<double> (b[static_cast<std::size_t> ((i0 + k + size) % size)]); };
    const double ym1 = at (-1), y0 = at (0), y1 = at (1), y2 = at (2);
    const double c1 = 0.5 * (y1 - ym1), c2 = ym1 - 2.5 * y0 + 2.0 * y1 - 0.5 * y2, c3 = 0.5 * (y2 - ym1) + 1.5 * (y0 - y1);
    return ((c3 * fr + c2) * fr + c1) * fr + y0;
}

namespace
{

double phaseDelay (double p, double w) noexcept { return std::atan2 (p * std::sin (w), 1.0 - p * std::cos (w)) / w; }
} // namespace

//==============================================================================
std::vector<ParamSpec> ScreamComb::extraParams() const
{
    return {
        { "polarity", "Polarity", -100.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "polarity" },
        { "drive_db", "Loop drive", 0.0f, 24.0f, 12.0f, Taper::linear, "dB", lin, 20.0f, "drive" },
    };
}

void ScreamComb::prepareCore()
{
    lines.allocate (static_cast<int> (coreRate / 10.0));  // down to ~10 Hz
    p = std::exp (-2.0 * pi * std::min (6000.0, coreRate * 0.45) / coreRate);
}

void ScreamComb::resetComb() noexcept
{
    lines.clear();
    lpS.fill (0.0);
}

void ScreamComb::updateComb() noexcept
{
    const int maxTap = lines.size - 10;
    const double fMin = coreRate / maxTap;
    const double fc = std::clamp (f, fMin, coreRate * 0.125);
    const double pol = std::clamp (static_cast<double> (getParam (polarity)) * 0.01, -1.0, 1.0);
    c = 1.08 * fb * pol;
    const double cm = std::min (std::abs (c), 0.95);
    makeup = std::pow (1.0 - cm, 0.3) * std::pow (1.0 + cm, 0.25);
    drv = fromDb (std::clamp (static_cast<double> (getParam (driveDb)), 0.0, 24.0));
    const double half = pol < 0.0 ? 0.5 : 1.0;
    const double w = 2.0 * pi * fc / coreRate;
    dMain = std::clamp (half * coreRate / fc - phaseDelay (p, w), 3.0, static_cast<double> (maxTap));
    const double fD = std::min (fc * std::exp2 (wd), coreRate * 0.125);
    const double wD = 2.0 * pi * fD / coreRate;
    dSide = std::clamp (half * coreRate / fD - phaseDelay (p, wD), 3.0, static_cast<double> (maxTap));
}

double ScreamComb::run (int slot, double x, double d) noexcept
{
    const auto s = static_cast<std::size_t> (slot);
    lpS[s] = (1.0 - p) * lines.read (slot, d) + p * lpS[s];
    const double v = x + std::tanh (drv * c * lpS[s]) / drv;
    lines.write (slot, v);
    return v;
}

void ScreamComb::tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept
{
    const double a = run (0, xl, dMain);
    const double b = mono ? a : run (1, xr, dMain);
    const double side = wd * (run (2, 0.5 * (xl + xr), dSide) - 0.5 * (a + b));
    lines.advance();
    yl = (a + side) * makeup;
    yr = (b - side) * makeup;
}

//==============================================================================
std::vector<ParamSpec> LowpassComb::extraParams() const
{
    return { { "damping", "Damping", 0.0f, 100.0f, 30.0f, Taper::linear, "%", lin, 20.0f, "damping" } };
}

void LowpassComb::prepareCore() { lines.allocate (static_cast<int> (coreRate / 10.0)); }

void LowpassComb::resetComb() noexcept
{
    lines.clear();
    lpS.fill (0.0);
}

void LowpassComb::updateComb() noexcept
{
    const int maxTap = lines.size - 10;
    const double fc = std::clamp (f, coreRate / maxTap, coreRate * 0.25);
    g = 0.98 * fb;
    const double dmp = std::clamp (static_cast<double> (getParam (damping)) * 0.01, 0.0, 1.0);
    const double fcLp = std::min (fc * std::exp2 (9.0 * (1.0 - dmp)), coreRate * 0.49);
    p = std::exp (-2.0 * pi * fcLp / coreRate);
    const double w = 2.0 * pi * fc / coreRate;
    dMain = std::clamp (coreRate / fc - phaseDelay (p, w), 3.0, static_cast<double> (maxTap));
    const double lpMag = (1.0 - p) / std::sqrt (1.0 - 2.0 * p * std::cos (w) + p * p);
    const double gEff = g * lpMag;
    makeup = std::pow (1.0 - gEff, 0.7) * std::sqrt (1.0 + gEff);
    const double fD = std::min (fc * std::exp2 (wd), coreRate * 0.25);
    const double wD = 2.0 * pi * fD / coreRate;
    dSide = std::clamp (coreRate / fD - phaseDelay (p, wD), 3.0, static_cast<double> (maxTap));
}

double LowpassComb::run (int slot, double x, double d) noexcept
{
    const auto s = static_cast<std::size_t> (slot);
    lpS[s] = (1.0 - p) * lines.read (slot, d) + p * lpS[s];
    const double y = x + g * lpS[s];
    lines.write (slot, y);
    return y;
}

void LowpassComb::tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept
{
    const double a = run (0, xl, dMain);
    const double b = mono ? a : run (1, xr, dMain);
    const double side = wd * (run (2, 0.5 * (xl + xr), dSide) - 0.5 * (a + b));
    lines.advance();
    yl = (a + side) * makeup;
    yr = (b - side) * makeup;
}

//==============================================================================
std::vector<ParamSpec> AllpassComb::extraParams() const
{
    return { { "stages", "Stages", 2.0f, 16.0f, 8.0f, Taper::integer, "", lin, 20.0f, "stages" } };
}

void AllpassComb::resetComb() noexcept
{
    apX1.fill (0.0);
    apY1.fill (0.0);
    yPrev.fill (0.0);
}

void AllpassComb::updateComb() noexcept
{
    const double fc = std::clamp (f, 20.0, coreRate * 0.45);
    ns = std::clamp (static_cast<int> (std::lround (getParam (stages))), 2, 16);
    g = 0.97 * fb;
    makeup = std::pow (1.0 - g, 0.6) * std::sqrt (1.0 + g);
    const double t = std::tan (pi * fc / coreRate);
    cMain = (t - 1.0) / (t + 1.0);
    const double tD = std::tan (pi * std::min (fc * std::exp2 (wd), coreRate * 0.45) / coreRate);
    cSide = (tD - 1.0) / (tD + 1.0);
}

double AllpassComb::run (int slot, double x, double coeff) noexcept
{
    const auto s = static_cast<std::size_t> (slot);
    const double v = x + g * yPrev[s];
    double z = v;
    for (int i = 0; i < ns; ++i)
    {
        const auto k = s * 16 + static_cast<std::size_t> (i);
        const double ap = coeff * z + apX1[k] - coeff * apY1[k];
        apX1[k] = z;
        apY1[k] = ap;
        z = ap;
    }
    yPrev[s] = z;
    return v;
}

void AllpassComb::tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept
{
    const double a = run (0, xl, cMain);
    const double b = mono ? a : run (1, xr, cMain);
    const double side = wd * (run (2, 0.5 * (xl + xr), cSide) - 0.5 * (a + b));
    yl = (a + side) * makeup;
    yr = (b - side) * makeup;
}

//==============================================================================
std::vector<ParamSpec> PitchTrackedComb::paramSpecs() const
{
    return {
        { "ratio", "Ratio", 0.5f, 16.0f, 2.0f, Taper::logarithmic, "x", mul, 20.0f, "tune_ratio" },
        { "feedback", "Feedback", -98.0f, 98.0f, 82.0f, Taper::linear, "%", lin, 20.0f, "feedback" },
        { "damping", "Damping", 0.0f, 100.0f, 30.0f, Taper::linear, "%", lin, 20.0f, "damping" },
        { "detune", "Stereo detune", 0.0f, 100.0f, 25.0f, Taper::linear, "%", lin, 20.0f, "detune" },
        { "mod_depth", "Mod depth", -2.0f, 2.0f, 1.0f, Taper::linear, "oct", lin, 20.0f, "mod_depth" },
        { "mix", "Mix", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "mix" },
    };
}

void PitchTrackedComb::prepareCore()
{
    lines.allocate (static_cast<int> (coreRate / 10.0));
    slew = 1.0 - std::exp (-1.0 / (0.012 * coreRate));
    dcCoeff = 1.0 - 2.0 * pi * 15.0 / coreRate;
    lpA = 1.0 - std::exp (-2.0 * pi * 180.0 / sr);
    for (auto* s : { &ratioSmooth, &fbSmooth, &dampSmooth, &detuneSmooth, &modSmooth })
        s->prepare (sr, 20.0f);
}

void PitchTrackedComb::resetCore() noexcept
{
    lines.clear();
    damp = dcX = dcY = {};
    lpTrack = prevSig = zcCount = 0.0;
    zcHz = 55.0;
    ratioSmooth.reset (getParam (ratio));
    fbSmooth.reset (getParam (feedback) * 0.01f);
    dampSmooth.reset (getParam (damping) * 0.01f);
    detuneSmooth.reset (getParam (detune) * 0.01f);
    modSmooth.reset (getParam (modDepth));
    controlTick (0.0, 0.0, 0.0);
    delay = target;
}

void PitchTrackedComb::beginBlock (int) noexcept
{
    ratioSmooth.setTarget (getParam (ratio));
    fbSmooth.setTarget (getParam (feedback) * 0.01f);
    dampSmooth.setTarget (getParam (damping) * 0.01f);
    detuneSmooth.setTarget (getParam (detune) * 0.01f);
    modSmooth.setTarget (getParam (modDepth));
    const double hz = static_cast<double> (analysis->pitchHz);
    pitchNow = analysis->isPlaying && hz > 20.0 && hz < 1000.0 ? hz : 0.0;
}

void PitchTrackedComb::controlTick (double inL, double inR, double mod) noexcept
{
    const double monoLow = (lpTrack += lpA * (0.5 * (inL + inR) - lpTrack));
    zcCount += 1.0;
    if (prevSig <= 0.0 && monoLow > 0.0)
    {
        if (zcCount > sr / 500.0 && zcCount < sr / 22.0)
            zcHz = sr / zcCount;
        zcCount = 0.0;
    }
    prevSig = monoLow;

    const double f0 = pitchNow > 0.0 ? pitchNow : zcHz;
    const double baseHz = std::clamp (f0 * static_cast<double> (ratioSmooth.next()) * std::exp2 (static_cast<double> (modSmooth.next()) * mod), 18.0, 4000.0);
    const double detSemis = std::pow (std::clamp (static_cast<double> (detuneSmooth.next()), 0.0, 1.0), 1.8) * 7.0;
    const double detFactor = std::exp2 (detSemis / 12.0);
    const double bright = 1.0 - std::clamp (static_cast<double> (dampSmooth.next()), 0.0, 1.0);
    const double dampHz = 400.0 * std::pow (45.0, bright);  // 400 Hz dark .. 18 kHz
    dampB1 = 1.0 - std::clamp (1.0 - std::exp (-2.0 * pi * std::min (dampHz, 0.45 * coreRate) / coreRate), 0.00001, 0.99999);
    const double fbv = std::clamp (static_cast<double> (fbSmooth.next()), -0.98, 0.98);
    const double sign = fbv >= 0.0 ? 1.0 : -1.0;
    fbGain = sign * std::clamp (1.0 - std::pow (1.0 - std::abs (fbv), 1.4), 0.0, 0.985);
    outGain = 1.0 / (1.0 + 0.5 * std::abs (fbGain));

    // The lowest resonance: the comb frequency (positive feedback) or half of it (negative);
    // the delay is corrected by the loop's lowpass and DC-blocker phase there
    const double cycle = sign > 0.0 ? 2.0 * pi : pi;
    const auto loopPhase = [this] (double w) {
        const double lp = -std::atan2 (dampB1 * std::sin (w), 1.0 - dampB1 * std::cos (w));
        const double hp = std::atan2 (std::sin (w), 1.0 - std::cos (w)) - std::atan2 (dcCoeff * std::sin (w), 1.0 - dcCoeff * std::cos (w));
        return lp + hp;
    };
    const double maxDelay = std::max (4.0, lines.size - 6.0);
    const double wl = cycle * (baseHz / detFactor) / coreRate, wr = cycle * (baseHz * detFactor) / coreRate;
    target[0] = std::clamp ((cycle + loopPhase (wl)) / wl, 4.0, maxDelay);
    target[1] = std::clamp ((cycle + loopPhase (wr)) / wr, 4.0, maxDelay);
}

double PitchTrackedComb::run (int slot, double x, double d) noexcept
{
    const double delOut = lines.read (slot, d);
    const auto s = static_cast<std::size_t> (slot);
    damp[s] += (1.0 - dampB1) * (delOut - damp[s]);
    const double loopIn = std::tanh (x + fbGain * damp[s]);
    const double clean = loopIn - dcX[s] + dcCoeff * dcY[s];
    dcX[s] = loopIn;
    dcY[s] = clean;
    lines.write (slot, clean);
    return (x + fbGain * delOut) * outGain;
}

void PitchTrackedComb::tickFrame (double xl, double xr, bool, double& yl, double& yr) noexcept
{
    for (std::size_t ch = 0; ch < 2; ++ch)
        delay[ch] += (target[ch] - delay[ch]) * slew;
    yl = run (0, xl, delay[0]);
    yr = run (1, xr, delay[1]);
    lines.advance();
}

} // namespace tubarig
