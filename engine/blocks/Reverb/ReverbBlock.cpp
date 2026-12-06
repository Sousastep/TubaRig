// SPDX-License-Identifier: GPL-2.0-or-later
#include "ReverbBlock.h"

#include <cmath>

namespace tubarig
{

namespace
{
constexpr auto lin = SmoothMode::linear;
constexpr auto mul = SmoothMode::multiplicative;
constexpr double pi = 3.141592653589793;
} // namespace

BlockInfo ReverbBlock::info() const
{
    BlockInfo b;
    b.type = "Reverb";
    b.variant = variantName();
    b.inputs = { { "in", PortSpec::autoChannels } };
    b.outputs = { { "out", 2 } };
    b.params = {
        { "mix", "Mix", 0.0f, 100.0f, 30.0f, Taper::linear, "%", lin, 20.0f, "mix" },
        decaySpec(),
        { "predelay_ms", "Predelay", 0.0f, static_cast<float> (maxPredelayMs), 20.0f, Taper::logarithmic, "ms", lin, 20.0f, "predelay" },
        { "damp_hz", "Damping", 500.0f, 16000.0f, 6000.0f, Taper::logarithmic, "Hz", mul, 20.0f, "tone" },
        { "width", "Width", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "width" },
    };
    adjustCommon (b.params);
    for (auto& p : variantParams())
        b.params.push_back (p);
    b.tailPolicy = TailPolicy::ringOut;
    return b;
}

void ReverbBlock::prepare (double sampleRate, int maxBlockSize)
{
    predelay.allocate (static_cast<int> (std::ceil (maxPredelayMs * 0.001 * sampleRate)) + 8);
    predelaySamples = std::max (2.0, static_cast<double> (getParam (predelayMs)) * 0.001 * sampleRate);
    delayed.allocate (2, maxBlockSize);
    wet.allocate (2, maxBlockSize);
    mixAmount.prepare (sampleRate, 20.0f);
    mixAmount.reset (getParam (mix) * 0.01f);
    prepareCore (sampleRate);
    updateCore();
    reset();
}

void ReverbBlock::reset() noexcept
{
    predelay.clear();
    resetCore();
}

void ReverbBlock::process (AudioPorts& audio, ControlPorts&, int n) noexcept
{
    const auto& in = *audio.inputs[0];  // mono: channel 1 reads channel 0
    auto& out = *audio.outputs[0];

    updateCore();
    mixAmount.setTarget (getParam (mix) * 0.01f);
    const double target = std::clamp (static_cast<double> (getParam (predelayMs)), 0.0, maxPredelayMs) * 0.001 * getSampleRate();

    // Predelay: the time glides at most 0.15 samples per sample, so moving it never clicks
    for (int i = 0; i < n; ++i)
    {
        predelaySamples = std::max (2.0, predelaySamples + std::clamp (target - predelaySamples, -0.15, 0.15));
        for (int ch = 0; ch < 2; ++ch)
            predelay.write (ch, 0, in.channel (ch)[i]);
        for (int ch = 0; ch < 2; ++ch)
            delayed.channel (ch)[i] = predelay.read (ch, 0, predelaySamples);
        predelay.advance (1);
    }

    processCore (delayed.channel (0), delayed.channel (1), wet.channel (0), wet.channel (1), n);

    for (int i = 0; i < n; ++i)
    {
        const float m = mixAmount.next();
        const float dryG = dryGainFor (m), wetG = wetGainFor (m);
        for (int ch = 0; ch < 2; ++ch)
            out.channel (ch)[i] = in.channel (ch)[i] * dryG + wet.channel (ch)[i] * wetG;
    }
}

//==============================================================================
ParamSpec FreeverbReverb::decaySpec() const
{
    return { "decay_s", "Decay", 0.6f, 10.0f, 2.5f, Taper::logarithmic, "s", lin, 20.0f, "decay" };
}

void FreeverbReverb::prepareCore (double sampleRate)
{
    sr = sampleRate;
    reverb.setSampleRate (sampleRate);
}

void FreeverbReverb::updateCore() noexcept
{
    // Comb feedback = 0.7 + 0.28 * roomSize; RT60 = 3 * d / -log10 (feedback), d = mean comb
    // length (1378 samples at 44.1 kHz = 31.2 ms, scaled with the rate by yup::Reverb).
    constexpr double meanComb = 1378.0 / 44100.0;
    const double decay = std::clamp (static_cast<double> (getParam (decayS)), 0.6, 10.0);
    const double fb = std::pow (10.0, -3.0 * meanComb / decay);

    // Damping one-pole: y = x (1 - d) + y d with d = 0.4 * damping; d = exp (-2 pi fc / sr)
    const double d = std::exp (-2.0 * pi * static_cast<double> (getParam (dampHz)) / sr);

    yup::Reverb::Parameters p;
    p.roomSize = static_cast<float> (std::clamp ((fb - 0.7) / 0.28, 0.0, 1.0));
    p.damping = static_cast<float> (std::clamp (d / 0.4, 0.0, 1.0));
    p.wetLevel = 1.0f / 3.0f;  // yup::Reverb scales wet by 3
    p.dryLevel = 0.0f;
    p.width = getParam (width) * 0.01f;
    p.freezeMode = 0.0f;
    reverb.setParameters (p);
}

void FreeverbReverb::processCore (const float* inL, const float* inR, float* outL, float* outR, int n) noexcept
{
    std::copy (inL, inL + n, outL);
    std::copy (inR, inR + n, outR);
    reverb.processStereo (outL, outR, n);
}

//==============================================================================
ParamSpec PlateReverb::decaySpec() const
{
    return { "decay_s", "Decay", 0.8f, 20.0f, 2.5f, Taper::logarithmic, "s", lin, 20.0f, "decay" };
}

std::vector<ParamSpec> PlateReverb::variantParams() const
{
    return {
        { "diffuse", "Diffusion", 0.0f, 1.0f, 0.65f, Taper::linear, "", lin, 20.0f, "" },
        { "wobble_ms", "Wobble", 0.0f, 3.0f, 0.8f, Taper::linear, "ms", lin, 20.0f, "" },
        { "wobble_hz", "Wobble rate", 0.05f, 2.0f, 0.35f, Taper::logarithmic, "Hz", mul, 20.0f, "" },
    };
}

void PlateReverb::updateCore() noexcept
{
    PlateCore::Params p;
    p.decayS = static_cast<double> (getParam (decayS));
    p.dampHz = static_cast<double> (getParam (dampHz));
    p.width = static_cast<double> (getParam (width)) * 0.01;
    p.diffuse = static_cast<double> (getParam (diffuse));
    p.wobbleMs = static_cast<double> (getParam (wobbleMs));
    p.wobbleHz = static_cast<double> (getParam (wobbleHz));
    core.setParams (p);
}

} // namespace tubarig
