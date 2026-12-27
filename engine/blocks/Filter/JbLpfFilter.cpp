// SPDX-License-Identifier: GPL-2.0-or-later
#include "JbLpfFilter.h"
#include "LowpassShaping.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
constexpr double pi = 3.14159265358979323846;
double onePole (double ms, double sampleRate) { return 1.0 - std::exp (-1.0 / (ms * 0.001 * sampleRate)); }
double envNorm (double e) { return std::clamp ((20.0 * std::log10 (e + 1.0e-9) + 60.0) / 60.0, 0.0, 1.0); }
} // namespace

double JbLpfFilter::resonanceToQ (double res) noexcept
{
    return qMin * std::pow (qMax / qMin, std::pow (std::clamp (res, 0.0, 1.0), resCurve));
}

double JbLpfFilter::effectiveQ (double fc, double q, double suck) noexcept
{
    const double qc = std::clamp (q, qMin, qMax);
    return qc - (qc - qMin) * lowpass::bassSuck (fc, suck);
}

double JbLpfFilter::mf101sCutoffHz (double norm01) noexcept
{
    const double x = std::clamp (norm01, 0.0, 1.0);
    const double ease = x == 0.0 ? 0.0 : std::pow (1.93, 10.0 * (x - 1.0));
    return std::clamp (ease * 9694.0 + 6.0, cutoffMin, cutoffMax);
}

//==============================================================================
BlockInfo JbLpfFilter::info() const
{
    BlockInfo b;
    b.type = "Filter";
    b.variant = "JB LPF";
    b.inputs = { { "in", PortSpec::autoChannels }, PortSpec::modulation ("cutoff"), PortSpec::envelopeInput(), PortSpec::pitchInput() };
    b.outputs = { { "out", PortSpec::autoChannels } };
    const auto lin = SmoothMode::linear, mul = SmoothMode::multiplicative;
    b.params = {
        { "cutoff_hz", "Cutoff", static_cast<float> (cutoffMin), static_cast<float> (cutoffMax), 800.0f, Taper::logarithmic, "Hz", mul, 20.0f, "cutoff" },
        { "resonance", "Resonance", 0.0f, 100.0f, 20.0f, Taper::linear, "%", lin, 5.0f, "resonance" },
        { "env_amount", "Env amount", -6.0f, 6.0f, 0.0f, Taper::linear, "oct", lin, 20.0f, "env_amount" },
        { "mod_depth", "Mod depth", -6.0f, 6.0f, 3.0f, Taper::linear, "oct", lin, 20.0f, "mod_depth" },
        { "mix", "Mix", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "mix" },
        { "bass_suck", "Bass suck", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "bass_suck" },
        { "res_comp", "Res comp", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "res_comp" },
        { "comp_source", "Comp source", 0.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 20.0f, "comp_source" },
    };
    lowpass::addTrackingParams (b.params);
    b.tailPolicy = TailPolicy::crossfade;
    // A 4-pole lowpass at the 9.7 kHz cap still lags ~4.5 samples at 96 kHz (group delay,
    // not latency); mix 0 and bypass are exactly the undelayed dry.
    b.latencyMeasurable = false;
    return b;
}

void JbLpfFilter::prepare (double sampleRate, int)
{
    sr = sampleRate;
    cutoffCoeff = onePole (20.0, sr);
    resCoeff = onePole (5.0, sr);
    preRound.prepare (sr, 5.0);
    source.prepare (sr);
    for (auto* s : { &envSmooth, &modSmooth, &mixSmooth, &suckSmooth, &compSmooth, &preSmooth })
        s->prepare (sr, 20.0f);
    reset();
}

void JbLpfFilter::reset() noexcept
{
    for (auto& c : channels)
        c = {};
    cutoffLog = std::log (static_cast<double> (getParam (cutoffHz)));
    resSm = static_cast<double> (getParam (resonance)) * 0.01;
    envSmooth.reset (getParam (envAmount));
    modSmooth.reset (getParam (modDepth));
    mixSmooth.reset (getParam (mix) * 0.01f);
    suckSmooth.reset (getParam (bassSuck) * 0.01f);
    compSmooth.reset (getParam (resComp) * 0.01f);
    preSmooth.reset (getParam (compSource) * 0.01f);
    preRound.reset (static_cast<double> (getParam (compSource)) * 0.01);
    source.reset (getParam (pitchTrack), getParam (trackOffset));
}

void JbLpfFilter::process (AudioPorts& audio, ControlPorts& control, int n) noexcept
{
    const auto& in = *audio.inputs[0];
    auto& out = *audio.outputs[0];
    const int numCh = out.getNumChannels();
    const float* mod = audio.numInputs > 1 ? audio.inputs[1]->channel (0) : nullptr;

    const double cutoffTarget = std::log (static_cast<double> (getParam (cutoffHz)));
    const double resTarget = static_cast<double> (getParam (resonance)) * 0.01;
    envSmooth.setTarget (getParam (envAmount));
    modSmooth.setTarget (getParam (modDepth));
    mixSmooth.setTarget (getParam (mix) * 0.01f);
    suckSmooth.setTarget (getParam (bassSuck) * 0.01f);
    compSmooth.setTarget (getParam (resComp) * 0.01f);
    preSmooth.setTarget (getParam (compSource) * 0.01f);

    // The analysis envelope is per block: glide across it
    const double env = envNorm (static_cast<double> (control.analysis->envelope));
    const float* envIn = audio.numInputs > 2 && audio.connected[2] ? audio.inputs[2]->channel (0) : nullptr;
    source.begin (getParam (pitchTrack), getParam (trackOffset), getParam (glideMs), control.analysis->pitchHz, env, envIn, n);
    const double maxHz = std::min (cutoffMax, 0.499 * sr);

    for (int i = 0; i < n; ++i)
    {
        cutoffLog += (cutoffTarget - cutoffLog) * cutoffCoeff;
        resSm += (resTarget - resSm) * resCoeff;
        const double e = source.envelopeAt (i);
        const double mv = mod != nullptr ? static_cast<double> (std::clamp (mod[i], 0.0f, 1.0f)) : 0.0;
        const double octaves = static_cast<double> (envSmooth.next()) * e + static_cast<double> (modSmooth.next()) * mv;
        const double fc = std::clamp (std::exp (source.nextLog (cutoffLog)) * std::exp2 (octaves), cutoffMin, maxHz);
        const double qUser = resonanceToQ (resSm);
        const double q = effectiveQ (fc, qUser, static_cast<double> (suckSmooth.next()));

        // Cytomic SVF coefficients (k = 1/Q), shared by both stages and every channel
        const double k = 1.0 / q;
        const double g = std::tan (pi * fc / sr);
        const double a1 = 1.0 / (1.0 + g * (g + k));
        const double a2 = g * a1;
        const double a3 = g * a2;
        // Res comp from the post-suck Q, the pre-suck Q, or a dB crossfade between (Comp source)
        const double pre = preRound.next (static_cast<double> (preSmooth.next()));
        const double logComp = (1.0 - pre) * std::log (std::min (1.0, k)) + pre * std::log (std::min (1.0, 1.0 / qUser));
        const double rc = std::exp (static_cast<double> (compSmooth.next()) * logComp);
        const double wet = static_cast<double> (mixSmooth.next());

        const auto tick = [&] (Stage& s, double x) noexcept
        {
            const double v3 = x - s.y1;
            const double v1 = a1 * s.y0 + a2 * v3;
            const double v2 = s.y1 + a2 * s.y0 + a3 * v3;
            s.y0 = 2.0 * v1 - s.y0;
            s.y1 = 2.0 * v2 - s.y1;
            return v2 * rc;
        };

        for (int ch = 0; ch < numCh; ++ch)
        {
            auto& st = channels[static_cast<std::size_t> (ch)];
            const double dry = static_cast<double> (in.channel (ch)[i]);
            const double y = tick (st.b, tick (st.a, dry));
            out.channel (ch)[i] = static_cast<float> (dry + (y - dry) * wet);
        }
    }
    source.end();
}

} // namespace tubarig
