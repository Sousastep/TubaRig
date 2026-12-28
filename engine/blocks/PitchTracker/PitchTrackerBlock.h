// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/analysis/TubaAnalyzer.h"
#include "engine/core/EffectNode.h"
#include "engine/dsp/PitchSignal.h"

#include <atomic>
#include <cmath>

namespace tubarig
{

/** Pitch Tracker: a note as a signal. Its pitch outlet (PortSpec::pitchOutput, the scale in
    engine/dsp/PitchSignal.h) feeds the pitch inlet of every block that follows the note.
    - Wired (`in`), it tracks that sound with an analyser of its own.
    - Unwired, it passes on the engine-wide analysis (PLAN_EFFECTS 7b) of the first Input
      block's channel, which runs whether this block exists or not.
    The Inspector shows what it hears (pitch, confidence, envelope, playing); its box flashes
    on onsets. The pitch is held between notes, 0 before the first one. */
class PitchTrackerBlock final : public EffectNode
{
public:
    BlockInfo info() const override
    {
        BlockInfo b;
        b.type = "Pitch Tracker";
        b.inputs = { { "in", PortSpec::autoChannels } };
        b.outputs = { PortSpec::pitchOutput() };
        b.tailPolicy = TailPolicy::instant;
        b.hasBypass = false;  // a pitch has no dry; unwire it to go back to the engine's
        return b;
    }

    void prepare (double sampleRate, int) override
    {
        analyzer.prepare (sampleRate);
        glide = 1.0f - static_cast<float> (std::exp (-1.0 / (0.002 * sampleRate)));
        reset();
    }

    void reset() noexcept override
    {
        analyzer.reset();
        signal = 0.0f;
        wired = false;
        shownWired.store (false, std::memory_order_relaxed);
    }

    void process (AudioPorts& audio, ControlPorts& control, int n) noexcept override
    {
        const bool nowWired = audio.numInputs > 0 && audio.connected[0];
        if (nowWired && ! wired)
            analyzer.reset();
        wired = nowWired;

        float target = pitchsignal::fromHz (control.analysis->pitchHz);
        const ChannelBuffer* in = wired ? audio.inputs[0] : nullptr;
        float* out = audio.numOutputs > 0 ? audio.outputs[0]->channel (0) : nullptr;
        for (int i = 0; i < n; ++i)
        {
            if (in != nullptr)
            {
                const float x = 0.5f * (in->channel (0)[i] + in->channel (1)[i]);  // a mono buffer maps 1 -> 0
                analyzer.process (&x, 1);
                target = pitchsignal::fromHz (analyzer.getContext().pitchHz);
                if (analyzer.getContext().onset >= 0)
                    onsetCount.fetch_add (1, std::memory_order_relaxed);
            }
            // 2 ms rounds the steps for an ordinary mod inlet; the first note starts on its pitch
            if (target > 0.0f)
                signal = signal > 0.0f ? signal + (target - signal) * glide : target;
            if (out != nullptr)
                out[i] = signal;
        }

        const auto& a = analyzer.getContext();
        shownPitch.store (a.pitchHz, std::memory_order_relaxed);
        shownConfidence.store (a.confidence, std::memory_order_relaxed);
        shownEnvelope.store (a.envelope, std::memory_order_relaxed);
        shownPlaying.store (a.isPlaying, std::memory_order_relaxed);
        shownWired.store (wired, std::memory_order_relaxed);
    }

    bool readAnalysis (AnalysisContext& shown, unsigned& onsets) const noexcept override
    {
        if (! shownWired.load (std::memory_order_relaxed))
            return false;
        shown.pitchHz = shownPitch.load (std::memory_order_relaxed);
        shown.confidence = shownConfidence.load (std::memory_order_relaxed);
        shown.envelope = shownEnvelope.load (std::memory_order_relaxed);
        shown.isPlaying = shownPlaying.load (std::memory_order_relaxed);
        onsets = onsetCount.load (std::memory_order_relaxed);
        return true;
    }

private:
    TubaAnalyzer analyzer;
    float signal = 0.0f, glide = 1.0f;
    bool wired = false;
    std::atomic<float> shownPitch { 0.0f }, shownConfidence { 0.0f }, shownEnvelope { 0.0f };
    std::atomic<bool> shownPlaying { false }, shownWired { false };
    std::atomic<unsigned> onsetCount { 0 };
};

} // namespace tubarig
