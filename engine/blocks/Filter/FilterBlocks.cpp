// SPDX-License-Identifier: GPL-2.0-or-later
#include "FilterBlocks.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
double onePole (double ms, double sampleRate) { return 1.0 - std::exp (-1.0 / (ms * 0.001 * sampleRate)); }
double envNorm (double e) { return std::clamp ((20.0 * std::log10 (e + 1.0e-9) + 60.0) / 60.0, 0.0, 1.0); }

/** log(cosh(x)), overflow-safe: the antiderivative of tanh. */
double logCosh (double x) noexcept
{
    const double a = std::abs (x);
    return a + std::log1p (std::exp (-2.0 * a)) - 0.69314718055994531;
}

/** tanh with first-order antiderivative anti-aliasing (half a sample of delay). */
double tanhAdaa (double x, double& x1, double& f1) noexcept
{
    const double f = logCosh (x);
    const double d = x - x1;
    const double y = std::abs (d) > 1.0e-6 ? (f - f1) / d : std::tanh (0.5 * (x + x1));
    x1 = x;
    f1 = f;
    return y;
}

double modeOutput (int mode, double x, const SvfState::Out& o, double r) noexcept
{
    switch (mode)
    {
        case SvfFilterBlock::lowpass: return o.lp;
        case SvfFilterBlock::bandpass: return 2.0 * r * o.bp;
        case SvfFilterBlock::highpass: return o.hp;
        case SvfFilterBlock::notch: return x - 2.0 * r * o.bp;
        default: return 0.0;
    }
}
} // namespace

//==============================================================================
BlockInfo SvfFilterBlock::info() const
{
    BlockInfo b;
    b.type = "Filter";
    b.variant = "SVF";
    b.inputs = { { "in", PortSpec::autoChannels }, PortSpec::modulation ("cutoff") };
    b.outputs = { { "out", PortSpec::autoChannels } };
    const auto lin = SmoothMode::linear, mul = SmoothMode::multiplicative;
    b.params = {
        { "cutoff_hz", "Cutoff", 20.0f, 20000.0f, 800.0f, Taper::logarithmic, "Hz", mul, 20.0f, "cutoff" },
        { "resonance", "Resonance", 0.0f, 100.0f, 20.0f, Taper::linear, "%", lin, 20.0f, "resonance" },
        { "drive_db", "Drive", 0.0f, 36.0f, 0.0f, Taper::linear, "dB", lin, 20.0f, "drive" },
        { "env_amount", "Env amount", -6.0f, 6.0f, 0.0f, Taper::linear, "oct", lin, 20.0f, "env_amount" },
        { "mod_depth", "Mod depth", -6.0f, 6.0f, 3.0f, Taper::linear, "oct", lin, 20.0f, "mod_depth" },
        { "mix", "Mix", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "mix" },
        { "mode", "Mode", 0.0f, static_cast<float> (numModes - 1), 0.0f, Taper::integer, "", lin, 20.0f, "mode" },
        { "slope", "Slope", 0.0f, 1.0f, 0.0f, Taper::integer, "", lin, 20.0f, "slope" },
    };
    b.params[mode].choices = "LP|BP|HP|Notch";
    b.params[slope].choices = "12 dB|24 dB";
    b.tailPolicy = TailPolicy::crossfade;
    return b;
}

void SvfFilterBlock::prepare (double sampleRate, int)
{
    sr = sampleRate;
    cutoffCoeff = onePole (20.0, sr);
    for (auto& g : modeGain)
        g.prepare (sr, 20.0f);
    for (auto* s : { &slopeMix, &resSmooth, &driveSmooth, &envSmooth, &modSmooth, &mixSmooth })
        s->prepare (sr, 20.0f);
    reset();
}

void SvfFilterBlock::reset() noexcept
{
    for (auto& c : channels)
        c = {};
    cutoffLog = std::log (static_cast<double> (getParam (cutoffHz)));
    const int m = std::clamp (static_cast<int> (getParam (mode)), 0, numModes - 1);
    for (int k = 0; k < numModes; ++k)
        modeGain[static_cast<std::size_t> (k)].reset (k == m ? 1.0f : 0.0f);
    slopeMix.reset (getParam (slope) >= 0.5f ? 1.0f : 0.0f);
    resSmooth.reset (getParam (resonance) * 0.01f);
    driveSmooth.reset (getParam (drive));
    envSmooth.reset (getParam (envAmount));
    modSmooth.reset (getParam (modDepth));
    mixSmooth.reset (getParam (mix) * 0.01f);
    lastEnv = 0.0;
}

void SvfFilterBlock::process (AudioPorts& audio, ControlPorts& control, int n) noexcept
{
    const auto& in = *audio.inputs[0];
    auto& out = *audio.outputs[0];
    const int numCh = out.getNumChannels();
    const float* mod = audio.numInputs > 1 ? audio.inputs[1]->channel (0) : nullptr;

    const double cutoffTarget = std::log (static_cast<double> (getParam (cutoffHz)));
    const int m = std::clamp (static_cast<int> (getParam (mode)), 0, numModes - 1);
    for (int k = 0; k < numModes; ++k)
        modeGain[static_cast<std::size_t> (k)].setTarget (k == m ? 1.0f : 0.0f);
    slopeMix.setTarget (getParam (slope) >= 0.5f ? 1.0f : 0.0f);
    resSmooth.setTarget (getParam (resonance) * 0.01f);
    driveSmooth.setTarget (getParam (drive));
    envSmooth.setTarget (getParam (envAmount));
    modSmooth.setTarget (getParam (modDepth));
    mixSmooth.setTarget (getParam (mix) * 0.01f);

    // The analysis envelope is per block: glide across it
    const double env = envNorm (static_cast<double> (control.analysis->envelope));
    const double envStep = (env - lastEnv) / static_cast<double> (std::max (1, n));
    const double maxHz = 0.45 * sr;

    SvfCoeffs c12, c24a, c24b;
    for (int i = 0; i < n; ++i)
    {
        cutoffLog += (cutoffTarget - cutoffLog) * cutoffCoeff;
        const double e = lastEnv + envStep * static_cast<double> (i + 1);
        const double mv = mod != nullptr ? static_cast<double> (std::clamp (mod[i], 0.0f, 1.0f)) : 0.0;
        const double octaves = static_cast<double> (envSmooth.next()) * e + static_cast<double> (modSmooth.next()) * mv;
        const double fc = std::clamp (std::exp (cutoffLog) * std::exp2 (octaves), 10.0, maxHz);
        const double res = static_cast<double> (resSmooth.next());
        c12.set (fc, sr, damping12 (res));
        c24a = c12;
        c24a.setDamping (damping24First);
        c24b = c12;
        c24b.setDamping (damping24Second (res));

        const float driveDb = driveSmooth.next();
        const double driveAmt = std::clamp (static_cast<double> (driveDb) / 6.0, 0.0, 1.0);
        const double driveGain = std::pow (10.0, 0.05 * static_cast<double> (driveDb));
        float w[numModes];
        for (int k = 0; k < numModes; ++k)
            w[k] = modeGain[static_cast<std::size_t> (k)].next();
        const double s24 = static_cast<double> (slopeMix.next());
        const double wet = static_cast<double> (mixSmooth.next());

        for (int ch = 0; ch < numCh; ++ch)
        {
            auto& st = channels[static_cast<std::size_t> (ch)];
            const double dry = static_cast<double> (in.channel (ch)[i]);
            double x = dry;
            if (driveAmt > 0.0)
                x += driveAmt * (tanhAdaa (dry * driveGain, st.x1, st.f1) / driveGain - dry);
            else
                st.x1 = st.f1 = 0.0;

            const auto o12 = st.one.tick (x, c12);
            const auto oa = st.a.tick (x, c24a);
            double y12 = 0.0, y24 = 0.0;
            for (int k = 0; k < numModes; ++k)
                if (w[k] > 0.0f)
                {
                    y12 += static_cast<double> (w[k]) * modeOutput (k, x, o12, c12.r);
                }
            // Second 24 dB stage fed with the first stage's output in each mode (one state
            // per stage, so mode crossfades pass through it: the weights mix its input)
            double xa = 0.0;
            for (int k = 0; k < numModes; ++k)
                if (w[k] > 0.0f)
                    xa += static_cast<double> (w[k]) * modeOutput (k, x, oa, c24a.r);
            const auto ob = st.b.tick (xa, c24b);
            for (int k = 0; k < numModes; ++k)
                if (w[k] > 0.0f)
                    y24 += static_cast<double> (w[k]) * modeOutput (k, xa, ob, c24b.r);

            const double y = y12 + (y24 - y12) * s24;
            out.channel (ch)[i] = static_cast<float> (dry + (y - dry) * wet);
        }
    }
    lastEnv = env;
}

//==============================================================================
BlockInfo DjFilterBlock::info() const
{
    BlockInfo b;
    b.type = "DJ Filter";
    b.variant = "Sweep";
    b.inputs = { { "in", PortSpec::autoChannels }, PortSpec::modulation ("sweep") };
    b.outputs = { { "out", PortSpec::autoChannels } };
    const auto lin = SmoothMode::linear;
    b.params = {
        { "sweep", "Sweep", -100.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 30.0f, "sweep" },
        { "resonance", "Resonance", 0.0f, 100.0f, 30.0f, Taper::linear, "%", lin, 20.0f, "resonance" },
        { "mod_depth", "Mod depth", -100.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "mod_depth" },
    };
    b.tailPolicy = TailPolicy::crossfade;
    return b;
}

// Low-pass on the left, high-pass on the right, as on Pioneer DJM mixers (flipped 2026-12-10;
// rig schema v3 migrates older rigs, rig_v2_to_v3.cpp)
double DjFilterBlock::lowpassHz (double s) noexcept { return s < 0.0 ? 20000.0 * std::exp2 (8.0 * s) : 20000.0; }
double DjFilterBlock::highpassHz (double s) noexcept { return s > 0.0 ? 10.0 * std::exp2 (9.0 * s) : 10.0; }

void DjFilterBlock::prepare (double sampleRate, int)
{
    sr = sampleRate;
    sweepCoeff = onePole (30.0, sr);
    resSmooth.prepare (sr, 20.0f);
    modSmooth.prepare (sr, 20.0f);
    reset();
}

void DjFilterBlock::reset() noexcept
{
    for (auto& c : channels)
        c = {};
    sweepPos = static_cast<double> (getParam (sweep)) * 0.01;
    resSmooth.reset (getParam (resonance) * 0.01f);
    modSmooth.reset (getParam (modDepth) * 0.01f);
}

void DjFilterBlock::process (AudioPorts& audio, ControlPorts&, int n) noexcept
{
    const auto& in = *audio.inputs[0];
    auto& out = *audio.outputs[0];
    const int numCh = out.getNumChannels();
    const float* mod = audio.numInputs > 1 ? audio.inputs[1]->channel (0) : nullptr;
    const double target = static_cast<double> (getParam (sweep)) * 0.01;
    resSmooth.setTarget (getParam (resonance) * 0.01f);
    modSmooth.setTarget (getParam (modDepth) * 0.01f);
    const double maxHz = 0.45 * sr;

    SvfCoeffs lpc, hpc;
    for (int i = 0; i < n; ++i)
    {
        sweepPos += (target - sweepPos) * sweepCoeff;
        const double mv = mod != nullptr ? static_cast<double> (std::clamp (mod[i], 0.0f, 1.0f)) : 0.0;
        const double s = std::clamp (sweepPos + static_cast<double> (modSmooth.next()) * mv, -1.0, 1.0);
        const double r = 0.70710678 * (1.0 - 0.9 * static_cast<double> (resSmooth.next()));
        lpc.set (std::min (lowpassHz (s), maxHz), sr, r);
        hpc.set (std::min (highpassHz (s), maxHz), sr, r);
        // Dry in the dead zone, then a raised-cosine fade into the filter
        const double t = std::clamp ((std::abs (s) - deadZone) / deadZone, 0.0, 1.0);
        const double wet = 0.5 - 0.5 * std::cos (3.14159265358979323846 * t);

        for (int ch = 0; ch < numCh; ++ch)
        {
            auto& st = channels[static_cast<std::size_t> (ch)];
            const double x = static_cast<double> (in.channel (ch)[i]);
            const double y = st.hp.tick (st.lp.tick (x, lpc).lp, hpc).hp;
            out.channel (ch)[i] = static_cast<float> (x + (y - x) * wet);
        }
    }
}

} // namespace tubarig
