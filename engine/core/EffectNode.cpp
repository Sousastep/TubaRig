// SPDX-License-Identifier: GPL-2.0-or-later
#include "EffectNode.h"

#include "engine/dsp/PitchSignal.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace tubarig
{

namespace
{
const ParamSpec commonSpecs[EffectNode::numCommonParams] = {
    { "trim_in", "In trim", -24.0f, 24.0f, 0.0f, Taper::decibels, "dB", SmoothMode::linear, 20.0f, "trim_in", nullptr,
      "Turns the signal down or up as it enters this block, in dB. More in drives effects harder." },
    { "trim_out", "Out trim", -24.0f, 24.0f, 0.0f, Taper::decibels, "dB", SmoothMode::linear, 20.0f, "trim_out", nullptr,
      "Turns this block's output down or up, in dB. Use it to match the level with the effect off." },
    { "bypass", "Bypass", 0.0f, 1.0f, 0.0f, Taper::toggle, "", SmoothMode::linear, 30.0f, "bypass", nullptr,
      "Turns the effect off: you hear the signal as it came in. Echoes and reverb tails ring out." },
};
} // namespace

void EffectNode::initialise()
{
    cachedInfo = info();
    pitchInlet = -1;
    for (std::size_t p = 0; p < cachedInfo.inputs.size(); ++p)
        if (cachedInfo.inputs[p].pitch)
            pitchInlet = static_cast<int> (p);
    specs = cachedInfo.params;
    specs.insert (specs.end(), std::begin (commonSpecs), std::end (commonSpecs));

    params = std::make_unique<ParamState[]> (specs.size());
    for (std::size_t i = 0; i < specs.size(); ++i)
        params[i].target.store (specs[i].def, std::memory_order_relaxed);
}

FileValues EffectNode::normaliseFiles (const BlockInfo& info, const FileValues& given)
{
    FileValues out;
    for (const auto& slot : info.files)
    {
        std::string path = slot.def;
        for (const auto& [id, value] : given)
            if (id == slot.id)
                path = value;
        out.emplace_back (slot.id, std::move (path));
    }
    return out;
}

std::string EffectNode::filePath (const char* slotId) const
{
    for (const auto& [id, value] : files)
        if (id == slotId)
            return value;
    for (const auto& slot : cachedInfo.files)
        if (std::strcmp (slot.id, slotId) == 0)
            return slot.def;
    return {};
}

int EffectNode::findParam (const char* paramId) const noexcept
{
    for (std::size_t i = 0; i < specs.size(); ++i)
        if (std::strcmp (specs[i].id, paramId) == 0)
            return static_cast<int> (i);
    return -1;
}

void EffectNode::setParam (int index, float value) noexcept
{
    if (index < 0 || index >= getNumParams())
        return;
    const auto& s = specs[static_cast<std::size_t> (index)];
    params[static_cast<std::size_t> (index)].target.store (std::clamp (value, s.min, s.max), std::memory_order_relaxed);
}

float EffectNode::getParam (int index) const noexcept
{
    if (index < 0 || index >= getNumParams())
        return 0.0f;
    return params[static_cast<std::size_t> (index)].target.load (std::memory_order_relaxed);
}

void EffectNode::prepareNode (double newSampleRate, int maxBlockSize)
{
    sampleRate = newSampleRate;

    const int base = numBlockParams();
    trimInGain.prepare (sampleRate, 20.0f);
    trimOutGain.prepare (sampleRate, 20.0f);
    const bool ringOut = cachedInfo.tailPolicy == TailPolicy::ringOut;
    bypassMix.prepare (sampleRate, ringOut ? 20.0f : 30.0f);
    trimInGain.reset (dbToGain (getParam (base + trimIn)));
    trimOutGain.reset (dbToGain (getParam (base + trimOut)));
    bypassMix.reset (cachedInfo.hasBypass && getParam (base + bypass) >= 0.5f ? 1.0f : 0.0f);

    dryBuffer.allocate (maxPortChannels, maxBlockSize);
    bypassGains.assign (static_cast<std::size_t> (std::max (1, maxBlockSize)), 0.0f);
    dryMod.assign (cachedInfo.modLane ? bypassGains.size() : 0u, 0.0f);
    idle = false;
    wiredAnalysis = {};
    bypassSilent = 0;
    silenceHold = std::max (1, static_cast<int> (0.1 * sampleRate));
    quietFade = std::max (1, static_cast<int> (0.02 * sampleRate));

    prepare (sampleRate, maxBlockSize);

    // Bypass must stay time-aligned with the processed path (latency known after prepare;
    // the ring holds the largest latency, the read follows the current one)
    const int maxLatency = std::max ({ 0, latencySamples(), maxLatencySamples() });
    for (auto& ring : dryDelay)
        ring.assign (maxLatency > 0 ? static_cast<std::size_t> (maxLatency + 1) : 0u, 0.0f);
    dryDelayPos = 0;
}

void EffectNode::processNode (AudioPorts& audio, ControlPorts& control, int n) noexcept
{
    const int base = numBlockParams();
    trimInGain.setTarget (dbToGain (getParam (base + trimIn)));
    trimOutGain.setTarget (dbToGain (getParam (base + trimOut)));
    bypassMix.setTarget (cachedInfo.hasBypass && getParam (base + bypass) >= 0.5f ? 1.0f : 0.0f);

    // Input trim, applied in place to the (engine-owned, per-node) input mix buffer. Trims,
    // meters and the bypass dry use port 0, and only an audio port 0 counts as the input;
    // a block whose output 0 is modulation has no dry (bypassed, it fades to 0)
    const bool modOut = ! cachedInfo.outputs.empty() && cachedInfo.outputs[0].kind == PortKind::mod;
    const bool audioIn = ! cachedInfo.inputs.empty() && cachedInfo.inputs[0].kind == PortKind::audio && ! modOut;
    auto* in = audio.numInputs > 0 && audioIn ? const_cast<ChannelBuffer*> (audio.inputs[0]) : nullptr;
    const int inChannels = in != nullptr ? in->getNumChannels() : 0;

    // Effects that come in beside the input (BlockInfo::fxInlets)
    const bool fxIn = cachedInfo.fxInlets && in != nullptr && audio.numInputs > 2 && audio.connected[2];
    auto* fx = fxIn ? const_cast<ChannelBuffer*> (audio.inputs[2]) : nullptr;
    const int dryChannels = fxIn ? std::max (inChannels, fx->getNumChannels()) : inChannels;

    if (in != nullptr)
    {
        if (trimInGain.isSmoothing() || trimInGain.getCurrent() != 1.0f)
        {
            for (int i = 0; i < n; ++i)
            {
                const float g = trimInGain.next();
                for (int ch = 0; ch < inChannels; ++ch)
                    in->channel (ch)[i] *= g;
                for (int ch = 0; fxIn && ch < fx->getNumChannels(); ++ch)
                    fx->channel (ch)[i] *= g;
            }
        }
        if (fxIn)
            for (int ch = 0; ch < dryChannels; ++ch)
            {
                const float* a = in->channel (std::min (ch, inChannels - 1));
                const float* b = fx->channel (std::min (ch, fx->getNumChannels() - 1));
                for (int i = 0; i < n; ++i)
                    dryBuffer.channel (ch)[i] = a[i] + b[i];
            }
        inMeter.add (fxIn ? dryBuffer.channels() : in->channels(), dryChannels, n);
    }

    const bool ringOut = cachedInfo.tailPolicy == TailPolicy::ringOut;
    const bool bypassActive = bypassMix.isSmoothing() || bypassMix.getCurrent() > 0.0f;
    const bool fullyBypassed = ! bypassMix.isSmoothing() && bypassMix.getCurrent() >= 1.0f;
    float* bg = bypassGains.data();
    if (bypassActive)
        for (int i = 0; i < n; ++i)
            bg[i] = 0.5f - 0.5f * std::cos (3.14159265f * bypassMix.next());

    if (in != nullptr && ! dryDelay[0].empty())
    {
        // Latent block: keep the dry delay line running so bypass is always aligned
        const int size = static_cast<int> (dryDelay[0].size());
        const int latency = std::clamp (latencySamples(), 0, size - 1);
        int pos = dryDelayPos;
        for (int i = 0; i < n; ++i)
        {
            const int readPos = (pos - latency + size) % size;
            for (int ch = 0; ch < inChannels; ++ch)
            {
                auto& ring = dryDelay[ch];
                ring[static_cast<std::size_t> (pos)] = in->channel (ch)[i];
                dryBuffer.channel (ch)[i] = ring[static_cast<std::size_t> (readPos)];
            }
            pos = (pos + 1) % size;
        }
        dryDelayPos = pos;
    }
    else if (bypassActive && in != nullptr && ! fxIn)
    {
        for (int ch = 0; ch < inChannels; ++ch)
            std::memcpy (dryBuffer.channel (ch), in->channel (ch), sizeof (float) * static_cast<std::size_t> (n));
    }

    // Ring-out bypass: the block hears less and less, but keeps sounding
    if (ringOut && bypassActive)
        for (auto* heard : { in, fx })
            for (int ch = 0; heard != nullptr && ch < heard->getNumChannels(); ++ch)
            {
                float* x = heard->channel (ch);
                for (int i = 0; i < n; ++i)
                    x[i] *= 1.0f - bg[i];
            }

    // ... and records less and less of its modulation (BlockInfo::modLane)
    const bool laneBypass = bypassActive && cachedInfo.modLane && audio.numInputs > 1 && audio.numOutputs > 3;
    if (laneBypass)
    {
        float* m = const_cast<ChannelBuffer*> (audio.inputs[1])->channel (0);
        float* mfx = cachedInfo.fxInlets && audio.numInputs > 3 && audio.connected[3] ? const_cast<ChannelBuffer*> (audio.inputs[3])->channel (0) : nullptr;
        for (int i = 0; i < n; ++i)
        {
            dryMod[static_cast<std::size_t> (i)] = mfx != nullptr ? m[i] + mfx[i] : m[i];
            m[i] *= 1.0f - bg[i];
            if (mfx != nullptr)
                mfx[i] *= 1.0f - bg[i];
        }
    }

    if (! fullyBypassed)
        bypassSilent = 0;
    const bool run = ringOut ? ! (fullyBypassed && bypassSilent >= silenceHold + quietFade) : ! fullyBypassed;
    if (run && idle && ! ringOut)
        reset();  // coming back from bypass: start clean (it fades in from silence)
    idle = ! run;

    // A wired pitch inlet replaces the engine's pitch. No note on the cord (a tracker that just
    // started, a delay line filling up): the last one holds, first the engine's
    const auto* engineAnalysis = control.analysis;
    if (pitchInlet >= 0)
    {
        const float held = wiredAnalysis.pitchHz;
        wiredAnalysis = *engineAnalysis;
        if (pitchInlet < audio.numInputs && audio.connected[pitchInlet])
        {
            const float hz = pitchsignal::toHz (audio.inputs[pitchInlet]->channel (0)[n - 1]);
            wiredAnalysis.pitchHz = hz > 0.0f ? hz : held;
            control.analysis = &wiredAnalysis;
        }
    }

    if (run)
        process (audio, control, n);
    control.analysis = engineAnalysis;

    if (audio.numOutputs == 0)
        return;

    if (! run)
        for (int p = 0; p < audio.numOutputs; ++p)
            audio.outputs[p]->clear (n);

    // A dry/wet block (BlockInfo::dryWetOutputs): port 0 is its dry, port 1 its wet. Trim,
    // the ring-out tail and the meter follow the wet; the dry outlet is what bypass restores
    const bool dryWet = cachedInfo.dryWetOutputs && audio.numOutputs > 1;
    auto* out = audio.outputs[0];
    auto* wetOut = audio.outputs[dryWet ? 1 : 0];
    const int outChannels = out->getNumChannels();
    const int wetChannels = wetOut->getNumChannels();
    const auto dryAt = [&] (int ch, int i) { return in != nullptr ? dryBuffer.channel (std::min (ch, dryChannels - 1))[i] : 0.0f; };

    if (laneBypass)  // the lane's outlets, as the audio ones below: the dry comes back, the wet rings out
    {
        float* modDry = audio.outputs[2]->channel (0);
        float* modWet = audio.outputs[3]->channel (0);
        for (int i = 0; i < n; ++i)
        {
            modDry[i] = std::clamp (modDry[i] + dryMod[static_cast<std::size_t> (i)] * bg[i], 0.0f, 1.0f);
            if (fullyBypassed && bypassSilent >= silenceHold)
                modWet[i] *= std::max (0.0f, 1.0f - static_cast<float> (bypassSilent - silenceHold + i) / static_cast<float> (quietFade));
        }
    }

    const bool pitchOut = modOut && cachedInfo.outputs[0].pitch;  // a trim would transpose it
    double tailEnergy = 0.0;
    for (int i = 0; i < n; ++i)
    {
        const float g = pitchOut ? 1.0f : trimOutGain.next();
        const float b = bypassActive ? bg[i] : 0.0f;

        for (int ch = 0; ch < wetChannels; ++ch)
        {
            float wet = wetOut->channel (ch)[i] * g;
            if (bypassActive)
            {
                if (ringOut)
                {
                    tailEnergy += static_cast<double> (wet) * static_cast<double> (wet);
                    if (fullyBypassed && bypassSilent >= silenceHold)  // quiet: fade the last of the tail
                        wet *= std::max (0.0f, 1.0f - static_cast<float> (bypassSilent - silenceHold + i) / static_cast<float> (quietFade));
                    if (! dryWet)
                        wet += dryAt (ch, i) * b;
                }
                else
                {
                    wet = dryWet ? wet * (1.0f - b) : wet + (dryAt (ch, i) - wet) * b;
                }
            }
            wetOut->channel (ch)[i] = wet;
        }

        // The dry outlet: a ring-out block already hears its input fading, so the aligned dry
        // is added; otherwise it crossfades to it
        if (dryWet && bypassActive)
            for (int ch = 0; ch < outChannels; ++ch)
            {
                float& d = out->channel (ch)[i];
                d = ringOut ? d + dryAt (ch, i) * b : d + (dryAt (ch, i) - d) * b;
            }
    }

    // Further audio outputs (a crossover's upper bands) have no dry: bypassed, they fade out
    if (bypassActive && run)
        for (int p = dryWet ? 2 : 1; p < audio.numOutputs; ++p)
        {
            if (static_cast<std::size_t> (p) >= cachedInfo.outputs.size() || cachedInfo.outputs[static_cast<std::size_t> (p)].kind != PortKind::audio)
                continue;
            auto* extra = audio.outputs[p];
            for (int ch = 0; ch < extra->getNumChannels(); ++ch)
            {
                float* x = extra->channel (ch);
                for (int i = 0; i < n; ++i)
                    x[i] *= 1.0f - bg[i];
            }
        }

    if (ringOut && fullyBypassed && run)
    {
        const bool quiet = tailEnergy / static_cast<double> (n * wetChannels) < 1.0e-8;
        bypassSilent = quiet || bypassSilent >= silenceHold ? bypassSilent + n : 0;  // once fading, finish
    }

    if (modOut)  // modulation stays in 0..1 whatever the trim
        for (int ch = 0; ch < outChannels; ++ch)
        {
            float* x = out->channel (ch);
            for (int i = 0; i < n; ++i)
                x[i] = std::clamp (x[i], 0.0f, 1.0f);
        }

    outMeter.add (wetOut->channels(), wetChannels, n);
}

} // namespace tubarig
