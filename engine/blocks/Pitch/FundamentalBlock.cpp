// SPDX-License-Identifier: GPL-2.0-or-later
#include "FundamentalBlock.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

BlockInfo FundamentalBlock::info() const
{
    BlockInfo b;
    b.type = "Fundamental";
    b.inputs = { { "in", PortSpec::autoChannels }, PortSpec::pitchInput() };
    b.outputs = { { "out", PortSpec::autoChannels } };
    const auto lin = SmoothMode::linear;
    b.params = {
        { "target_db", "Target", -48.0f, 0.0f, -20.0f, Taper::decibels, "dB", lin, 20.0f, "" },
        { "max_boost_db", "Max boost", 0.0f, 40.0f, 24.0f, Taper::linear, "dB", lin, 20.0f, "" },
        { "follow", "Follow", 0.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 20.0f, "" },
        { "speed_ms", "Speed", 5.0f, 2000.0f, 60.0f, Taper::logarithmic, "ms", SmoothMode::none, 0.0f, "" },
        { "lowest_hz", "Lowest note", 20.0f, 100.0f, 30.0f, Taper::logarithmic, "Hz", SmoothMode::none, 0.0f, "" },
    };
    b.tailPolicy = TailPolicy::crossfade;
    return b;
}

void FundamentalBlock::prepare (double sampleRate, int)
{
    sr = sampleRate;
    lock.prepare (sr);
    target.prepare (sr, 20.0f);
    boost.prepare (sr, 20.0f);
    attack = 1.0 - std::exp (-1.0 / (0.005 * sr));
    release = 1.0 - std::exp (-1.0 / (0.06 * sr));
    fall = 1.0 - std::exp (-1.0 / (0.01 * sr));
    gateStep = 1.0 / (0.02 * sr);
    reset();
}

void FundamentalBlock::reset() noexcept
{
    lock.reset();
    target.reset (0.0f);
    boost.reset (dbToGain (getParam (maxBoostDb)) - 1.0f);
    level = env = gain = gate = 0.0;
}

void FundamentalBlock::process (AudioPorts& audio, ControlPorts& control, int n) noexcept
{
    const auto& in = *audio.inputs[0];
    auto& out = *audio.outputs[0];
    const int numCh = out.getNumChannels();
    const int inCh = in.getNumChannels();
    const auto& tuba = *control.analysis;
    const double hz = static_cast<double> (tuba.pitchHz);

    // The level wanted: Target, less for soft playing (Follow), none under Lowest note
    double wantedDb = static_cast<double> (getParam (targetDb));
    const double playingDb = 20.0 * std::log10 (std::max (1.0e-5, static_cast<double> (tuba.envelope)));
    wantedDb += static_cast<double> (getParam (follow)) * 0.01 * std::min (0.0, playingDb - fullPlayingDb);
    const double below = hz > 0.0 ? 12.0 * std::log2 (static_cast<double> (getParam (lowestHz)) / hz) : 3.0;
    const double x = std::clamp (1.0 - below / 3.0, 0.0, 1.0);
    const double inRange = x * x * (3.0 - 2.0 * x);
    target.setTarget (static_cast<float> (inRange) * dbToGain (static_cast<float> (wantedDb)));
    boost.setTarget (dbToGain (getParam (maxBoostDb)) - 1.0f);

    if (hz > 0.0)
        lock.setFrequency (hz);
    const double trust = hz > 0.0 ? std::clamp (static_cast<double> (tuba.confidence), 0.0, 1.0) : 0.0;
    const double speed = 1.0 - std::exp (-1.0 / (static_cast<double> (getParam (speedMs)) * 0.001 * sr));

    for (int i = 0; i < n; ++i)
    {
        double mono = 0.0;
        for (int ch = 0; ch < inCh; ++ch)
            mono += static_cast<double> (in.channel (ch)[i]);
        mono /= static_cast<double> (inCh);

        const double wanted = static_cast<double> (target.next());
        const double most = static_cast<double> (boost.next());
        double add = 0.0;
        if (hz > 0.0)
        {
            lock.tick (mono, trust);
            const double peak = std::abs (mono);
            env += (peak > env ? attack : release) * (peak - env);
            gate = tuba.isPlaying ? std::min (1.0, gate + gateStep) : std::max (0.0, gate - gateStep);
            // From silence it rises from nothing (at Speed), so a note that has enough of its own
            // gets no bump while the filters are still measuring it
            const double amplitude = lock.getAmplitude();
            const double missing = std::min (std::max (0.0, wanted - amplitude), most * amplitude);
            level += (missing - level) * (missing > level ? speed : std::max (speed, fall));
            gain += (std::min (level, env) - gain) * attack;  // rounds the corners where the cap takes over
            add = gate * gain * lock.wave();
        }
        for (int ch = 0; ch < numCh; ++ch)
            out.channel (ch)[i] = static_cast<float> (static_cast<double> (in.channel (std::min (ch, inCh - 1))[i]) + add);
    }
}

} // namespace tubarig
