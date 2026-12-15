// SPDX-License-Identifier: GPL-2.0-or-later
#include "MeterBank.h"

#include <yup_core/yup_core.h>

#include <algorithm>

namespace tubarig
{

void MeterBank::update()
{
    if (! engine.isPowered())
        return;  // frozen

    const double now = yup::Time::getMillisecondCounterHiRes() * 0.001;
    std::map<std::string, Meter> next;
    order.clear();
    for (const auto& v : engine.getNodes())
    {
        const auto it = meters.find (v.id);
        auto m = it != meters.end() && it->second.node == v.node ? it->second : Meter { v.node };
        m.latency = v.latency;
        const auto in = v.node->getInputMeter().take();
        const auto out = v.node->getOutputMeter().take();
        const auto& outs = v.node->getInfo().outputs;
        m.modulator = ! outs.empty() && outs[0].kind == PortKind::mod;
        // A modulator's meter shows exactly what it outputs: no decay, no smoothing, no latch
        const float decay = m.modulator ? 0.0f : 0.85f;
        m.inPeak = std::max (in.peak, m.inPeak * decay);
        // A modulator's bar is its current value (the last sample), held if no audio block
        // arrived since the last frame; a peak over the frame lagged a fast falling wave
        if (m.modulator)
            m.outPeak = out.fresh ? out.last : m.outPeak;
        else
            m.outPeak = std::max (out.peak, m.outPeak * decay);
        // Gain reduction: the most since the last frame, unsmoothed (it follows the gain both
        // ways); held if no audio block arrived since. As a share of the meter's range
        const float gr = v.node->takeGainReductionDb();
        if (gr == -1.0f)
            m.grShare = -1.0f;
        else if (gr >= 0.0f)
            m.grShare = std::clamp (gr / v.node->gainReductionMeterRangeDb(), 0.0f, 1.0f);
        else if (m.grShare < 0.0f)
            m.grShare = 0.0f;
        const auto& level = v.node->getInfo().outputs.empty() ? in : out;
        m.levelRms = level.rms > m.levelRms || m.modulator ? level.rms : m.levelRms + (level.rms - m.levelRms) * 0.15f;
        if (m.modulator)
            m.levelHold = 0.0f;
        else if (level.peak >= m.levelHold || now > m.holdUntil)
        {
            m.levelHold = level.peak;
            m.holdUntil = now + 1.5;
        }
        m.clipped = ! m.modulator && (in.clipped || out.clipped);
        m.hot = ! m.modulator && (m.hot || out.peak > 0.891f || in.peak > 0.891f);  // -1 dBFS
        order.push_back (v.id);
        next[v.id] = m;
    }
    meters = std::move (next);
}

const MeterBank::Meter* MeterBank::find (const std::string& id) const
{
    const auto it = meters.find (id);
    return it != meters.end() ? &it->second : nullptr;
}

void MeterBank::clearLatches()
{
    for (auto& [id, m] : meters)
    {
        m.hot = m.clipped = false;
        m.node->getInputMeter().clearClip();
        m.node->getOutputMeter().clearClip();
    }
}

} // namespace tubarig
