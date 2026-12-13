// SPDX-License-Identifier: GPL-2.0-or-later
#include "RissetDropBlock.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace tubarig
{

namespace
{
ParamSpec choiceParam (const char* id, const char* name, float max, float def, const char* role, const char* choices)
{
    ParamSpec p { id, name, 0.0f, max, def, Taper::integer, "", SmoothMode::none, 20.0f, role };
    p.choices = choices;
    return p;
}
} // namespace

double RissetDropBlock::loopBeatsFor (int choice, double beatsPerBar) noexcept
{
    const int c = std::clamp (choice, 0, numLoopChoices - 1);
    const double beats = loopChoices[c];
    return c >= firstBarChoice ? beats * std::max (1.0, beatsPerBar) : beats;
}

BlockInfo RissetDropBlock::info() const
{
    BlockInfo b;
    b.type = "RissetDrop";
    b.variant = "";
    b.inputs = { { "in", PortSpec::autoChannels } };
    b.outputs = { { "dry", PortSpec::autoChannels }, { "wet", 2 } };
    b.dryWetOutputs = true;
    // The engine smooths what needs it itself: Rate (two 40 ms one-poles), Focus and Mode
    // (20 ms); Ramp, Loop, Voices and Return are read at a drop or a release
    b.params = {
        { "drop", "Drop", 0.0f, 1.0f, 0.0f, Taper::toggle, "", SmoothMode::none, 20.0f, "drop" },
        { "rate", "Rate", -4.0f, 4.0f, 0.1f, Taper::linear, "oct/bar", SmoothMode::none, 20.0f, "risset_rate" },
        { "ramp_beats", "Ramp", 0.25f, 32.0f, 4.0f, Taper::logarithmic, "beats", SmoothMode::none, 20.0f, "ramp" },
        choiceParam ("loop", "Loop", 6.0f, 5.0f, "loop_length", "1/4 beat|1/2 beat|1 beat|2 beats|1 bar|2 bars|4 bars"),
        { "voices", "Voices", 3.0f, 8.0f, 4.0f, Taper::integer, "", SmoothMode::none, 20.0f, "voices" },
        { "focus", "Focus", 0.0f, 100.0f, 16.0f, Taper::linear, "%", SmoothMode::none, 20.0f, "focus" },
        choiceParam ("return_mode", "Return", 1.0f, 0.0f, "return_mode", "On grid|Free"),
        choiceParam ("mode", "Mode", 1.0f, 0.0f, "pitch_mode", "Varispeed|Pitch lock"),
        choiceParam ("capture", "Capture", 1.0f, 1.0f, "capture", "Freeze|Live"),
        choiceParam ("dry_mode", "Dry mode", 1.0f, 1.0f, "dry_mode", "Thru|Gated"),
    };
    b.tailPolicy = TailPolicy::ringOut;
    b.latencyMeasurable = false;
    return b;
}

void RissetDropBlock::prepare (double sampleRate, int maxBlockSize)
{
    const auto size = static_cast<std::size_t> (std::max (1, maxBlockSize));
    wetL.assign (size, 0.0f);
    wetR.assign (size, 0.0f);
    amount.assign (size, 0.0f);
    gate.prepare (sampleRate, 20.0f);
    engine.prepare (sampleRate, maxBlockSize);  // allocates and zeroes the history (~32 MB at 48 kHz)
    reset();
}

void RissetDropBlock::reset() noexcept
{
    engine.reset();
    gate.reset (getParam (dryMode) >= 0.5f ? 1.0f : 0.0f);
    beats.reset();
    phaseNow.store (static_cast<int> (risset::Phase::idle), std::memory_order_relaxed);
    tailSeconds.store (0.05f, std::memory_order_relaxed);
}

float RissetDropBlock::tailEstimateSeconds() const
{
    return tailSeconds.load (std::memory_order_relaxed);
}

void RissetDropBlock::process (AudioPorts& audio, ControlPorts& control, int n) noexcept
{
    const auto& t = *control.tempo;
    beats.begin (t, getSampleRate(), n);

    risset::Transport transport;
    transport.bpm = t.bpm;
    transport.beatsPerBar = std::max (1, static_cast<int> (std::lround (beats.beatsPerBar())));
    transport.hasPosition = true;  // the engine's beat grid (it runs on at the tempo while stopped)
    transport.ppq = std::max (0.0, beats.beatAt (0.0));

    risset::EngineParams p;
    const bool bypassed = getParam (numBlockParams() + bypass) >= 0.5f;
    p.drop = getParam (drop) >= 0.5f && ! bypassed;  // bypass releases the drop
    p.rateOctavesPerBar = static_cast<double> (getParam (rate));
    p.rampBeats = static_cast<double> (getParam (ramp));
    p.loopBeats = loopBeatsFor (static_cast<int> (std::lround (getParam (loop))), static_cast<double> (transport.beatsPerBar));
    p.voices = static_cast<int> (std::lround (getParam (voices)));
    p.focus = static_cast<double> (getParam (focus)) * 0.01;
    p.landOnGrid = getParam (returnMode) < 0.5f;
    p.pitchLock = getParam (mode) >= 0.5f;
    p.liveLoop = getParam (capture) >= 0.5f;
    gate.setTarget (getParam (dryMode) >= 0.5f ? 1.0f : 0.0f);

    const ChannelBuffer* in = audio.numInputs > 0 ? audio.inputs[0] : nullptr;
    auto* dryOut = audio.outputs[0];
    auto* wetOut = audio.numOutputs > 1 ? audio.outputs[1] : nullptr;
    const int inChannels = in != nullptr ? in->getNumChannels() : 0;

    if (inChannels == 0)
    {
        // Nothing wired in: the engine still runs (a drop plays its loop) on silence
        std::fill_n (wetL.data(), n, 0.0f);
        engine.process (wetL.data(), wetL.data(), wetL.data(), wetR.data(), amount.data(), n, p, transport);
    }
    else
    {
        const float* inL = in->channel (0);
        const float* inR = in->channel (std::min (1, inChannels - 1));
        engine.process (inL, inR, wetL.data(), wetR.data(), amount.data(), n, p, transport);
    }

    // Dry: the input (Thru), or faded out under the wet (Gated)
    for (int ch = 0; ch < dryOut->getNumChannels(); ++ch)
    {
        float* d = dryOut->channel (ch);
        if (inChannels == 0)
            std::fill_n (d, n, 0.0f);
        else
            std::memcpy (d, in->channel (std::min (ch, inChannels - 1)), sizeof (float) * static_cast<std::size_t> (n));
    }
    if (gate.isSmoothing() || gate.getCurrent() > 0.0f)
        for (int i = 0; i < n; ++i)
        {
            const float g = 1.0f - gate.next() * amount[static_cast<std::size_t> (i)];
            for (int ch = 0; ch < dryOut->getNumChannels(); ++ch)
                dryOut->channel (ch)[i] *= g;
        }

    // Wet: the voices, faded in and out with the drop
    if (wetOut != nullptr)
    {
        const int wetChannels = wetOut->getNumChannels();
        for (int ch = 0; ch < wetChannels; ++ch)
        {
            const float* src = (ch == 0 || wetChannels == 1) ? wetL.data() : wetR.data();
            float* w = wetOut->channel (ch);
            for (int i = 0; i < n; ++i)
                w[i] = wetChannels == 1 ? 0.5f * (wetL[static_cast<std::size_t> (i)] + wetR[static_cast<std::size_t> (i)]) * amount[static_cast<std::size_t> (i)]
                                        : src[i] * amount[static_cast<std::size_t> (i)];
        }
    }

    phaseNow.store (static_cast<int> (engine.getPhase()), std::memory_order_relaxed);
    const double tail = std::min (12.0, engine.remainingSeconds() + 0.05);
    tailSeconds.store (static_cast<float> (tail), std::memory_order_relaxed);
}

} // namespace tubarig
