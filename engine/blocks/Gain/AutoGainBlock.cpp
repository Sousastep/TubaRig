// SPDX-License-Identifier: GPL-2.0-or-later
#include "AutoGainBlock.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

BlockInfo AutoGainBlock::info() const
{
    BlockInfo b;
    b.type = "Auto Gain";
    b.inputs = { { "in", PortSpec::autoChannels } };
    b.outputs = { { "out", PortSpec::autoChannels } };
    b.params = {
        { "gain_db", "Gain", minGainDb, maxGainDb, 0.0f, Taper::decibels, "dB", SmoothMode::linear, 50.0f, "gain" },
        { "calibrate", "Calibrate", 0.0f, 1.0f, 0.0f, Taper::toggle, "", SmoothMode::none, 0.0f, "calibrate" },
        { "listen_s", "Listen", 2.0f, 30.0f, 8.0f, Taper::linear, "s", SmoothMode::none, 0.0f, "listen" },
        { "target_db", "Target", -36.0f, -3.0f, -12.0f, Taper::linear, "dBFS", SmoothMode::none, 0.0f, "target" },
    };
    b.tailPolicy = TailPolicy::instant;
    return b;
}

float AutoGainBlock::gainFor (float loudestDb, float targetDb) noexcept
{
    return std::clamp (targetDb - loudestDb, minGainDb, maxGainDb);
}

void AutoGainBlock::prepare (double sampleRate, int)
{
    sr = sampleRate;
    gain.prepare (sampleRate, 50.0f);
    powerCoeff = 1.0 - std::exp (-1.0 / (0.1 * sampleRate));  // 100 ms
    reset();
}

void AutoGainBlock::reset() noexcept
{
    gain.reset (dbToGain (getParam (gainDb)));
    power = 0.0;
    // A calibration under way ends without a result; one left on waits for its next note
    const auto s = getState();
    if (s == State::waiting || s == State::listening)
        state.store (static_cast<int> (State::waiting), std::memory_order_relaxed);
    loudestPower = 0.0;
    heardSamples = 0;
    listened.store (0.0f, std::memory_order_relaxed);
}

void AutoGainBlock::finish (bool calibrateStillOn) noexcept
{
    const double db = loudestPower > 0.0 ? 10.0 * std::log10 (loudestPower) : -300.0;
    resultDb.store (static_cast<float> (db), std::memory_order_relaxed);
    resultSeq.fetch_add (1, std::memory_order_release);
    state.store (static_cast<int> (calibrateStillOn ? State::done : State::idle), std::memory_order_relaxed);
}

bool AutoGainBlock::takeResult (float& loudestDb) noexcept
{
    const auto seq = resultSeq.load (std::memory_order_acquire);
    if (seq == takenSeq)
        return false;
    takenSeq = seq;
    loudestDb = resultDb.load (std::memory_order_relaxed);
    return true;
}

void AutoGainBlock::process (AudioPorts& audio, ControlPorts&, int n) noexcept
{
    gain.setTarget (dbToGain (getParam (gainDb)));
    const auto& in = *audio.inputs[0];
    auto& out = *audio.outputs[0];
    const int channels = out.getNumChannels();
    const int inChannels = std::max (1, in.getNumChannels());

    // The calibration: off -> on arms it; it listens from the first note
    const bool on = getParam (calibrate) >= 0.5f;
    auto s = getState();
    if (on && s == State::idle)
    {
        s = State::waiting;
        power = 0.0;  // only what is played from now counts (not the tail of a note before)
        loudestPower = 0.0;
        heardSamples = 0;
        listened.store (0.0f, std::memory_order_relaxed);
    }
    else if (! on && (s == State::waiting || s == State::listening))
    {
        finish (false);  // ended early: what it heard (nothing heard: nothing to set)
        s = State::idle;
    }
    else if (! on && s == State::done)
        s = State::idle;
    const auto listenSamples = static_cast<std::int64_t> (std::lround (static_cast<double> (getParam (listenSeconds)) * sr));
    const double noteOnPower = std::pow (10.0, static_cast<double> (noteOnDb) / 10.0);

    for (int i = 0; i < n; ++i)
    {
        // The input's power (mean over its channels), 100 ms
        double x2 = 0.0;
        for (int ch = 0; ch < inChannels; ++ch)
        {
            const double x = static_cast<double> (in.channel (std::min (ch, in.getNumChannels() - 1))[i]);
            x2 += x * x;
        }
        power += powerCoeff * (x2 / static_cast<double> (inChannels) - power);

        if (s == State::waiting && power > noteOnPower)
            s = State::listening;
        if (s == State::listening)
        {
            loudestPower = std::max (loudestPower, power);
            if (++heardSamples >= listenSamples)
            {
                state.store (static_cast<int> (s), std::memory_order_relaxed);
                finish (true);
                s = State::done;
            }
        }

        const float g = gain.next();
        for (int ch = 0; ch < channels; ++ch)
            out.channel (ch)[i] = in.channel (std::min (ch, in.getNumChannels() - 1))[i] * g;
    }
    if (power < 1.0e-30)
        power = 0.0;  // no denormals
    state.store (static_cast<int> (s), std::memory_order_relaxed);
    listened.store (static_cast<float> (static_cast<double> (heardSamples) / sr), std::memory_order_relaxed);
}

} // namespace tubarig
