// SPDX-License-Identifier: GPL-2.0-or-later
#include "StereoFxBlock.h"

#include <algorithm>

namespace tubarig
{

BlockInfo StereoFxBlock::info() const
{
    BlockInfo b;
    b.type = familyName();
    b.variant = variantName();
    b.inputs = { { "in", PortSpec::autoChannels } };
    if (modInletName() != nullptr)
        b.inputs.push_back (PortSpec::modulation (modInletName()));
    if (followsPitch())
        b.inputs.push_back (PortSpec::pitchInput());
    if (dryWetOutputs())
        b.outputs = { { "dry", PortSpec::autoChannels }, { "wet", 2 } };
    else
        b.outputs = { { "out", 2 } };
    b.dryWetOutputs = dryWetOutputs();
    b.params = paramSpecs();
    b.tailPolicy = tailPolicy();
    b.latencyMeasurable = latencyMeasurable();
    return b;
}

void StereoFxBlock::prepare (double sampleRate, int)
{
    sr = sampleRate;
    for (auto& s : smooth)
        s.prepare (sr, 20.0f);
    prepareCore();
    reset();
}

void StereoFxBlock::reset() noexcept
{
    const int count = std::min (numBlockParams(), static_cast<int> (smooth.size()));
    for (int i = 0; i < count; ++i)
        smooth[static_cast<std::size_t> (i)].reset (getParam (i));
    pitchHz = envelope = confidence = 0.0;
    playing = false;
    beat = barPhase = 0.0;
    sampleIndex = 0;
    beats.reset();
    resetCore();
}

void StereoFxBlock::process (AudioPorts& audio, ControlPorts& control, int n) noexcept
{
    const auto& in = *audio.inputs[0];
    const bool dryWet = dryWetOutputs() && audio.numOutputs > 1;
    auto& out = *audio.outputs[dryWet ? 1 : 0];
    float* dl = dryWet ? audio.outputs[0]->channel (0) : nullptr;
    float* dr = dryWet && audio.outputs[0]->getNumChannels() > 1 ? audio.outputs[0]->channel (1) : nullptr;
    const int inCh = in.getNumChannels();
    const float* l = in.channel (0);
    const float* r = in.channel (std::min (1, inCh - 1));
    const float* mod = audio.numInputs > 1 && modInletName() != nullptr ? audio.inputs[1]->channel (0) : nullptr;
    const int count = std::min (numBlockParams(), static_cast<int> (smooth.size()));
    for (int i = 0; i < count; ++i)
        smooth[static_cast<std::size_t> (i)].setTarget (getParam (i));
    pitchHz = static_cast<double> (control.analysis->pitchHz);
    playing = control.analysis->isPlaying;
    envelope = static_cast<double> (control.analysis->envelope);
    confidence = static_cast<double> (control.analysis->confidence);
    beats.begin (*control.tempo, sr, n);
    beat = beats.beatAt (0.0);
    barPhase = beats.barPhaseAt (0.0);
    sampleIndex = 0;
    beginBlock();

    float* ol = out.channel (0);
    float* orr = out.channel (1);
    for (int i = 0; i < n; ++i)
    {
        sampleIndex = i;
        beat = beats.beatAt (static_cast<double> (i));
        barPhase = tempo::frac (beat / beats.beatsPerBar());
        double yl = 0.0, yr = 0.0;
        const double m = mod != nullptr ? static_cast<double> (std::clamp (mod[i], 0.0f, 1.0f)) : 0.0;
        tick (static_cast<double> (l[i]), static_cast<double> (r[i]), m, yl, yr);
        ol[i] = static_cast<float> (yl);
        orr[i] = static_cast<float> (yr);
        if (dryWet)
        {
            double xdl = 0.0, xdr = 0.0;
            dryTick (static_cast<double> (l[i]), static_cast<double> (r[i]), xdl, xdr);
            dl[i] = static_cast<float> (xdl);
            if (dr != nullptr)
                dr[i] = static_cast<float> (xdr);
        }
    }
}

} // namespace tubarig
