// SPDX-License-Identifier: GPL-2.0-or-later
#include "PhaseRotatorBlock.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
constexpr double pi = 3.14159265358979323846;
}

BlockInfo PhaseRotatorBlock::info() const
{
    BlockInfo b;
    b.type = "Phase Rotator";
    b.inputs = { { "in", PortSpec::autoChannels } };
    b.outputs = { { "out", PortSpec::autoChannels } };
    const auto mul = SmoothMode::multiplicative;
    b.params = {
        { "freq_hz", "Freq", static_cast<float> (freqMin), static_cast<float> (freqMax), 220.0f, Taper::logarithmic, "Hz", mul, 20.0f, "cutoff" },
        { "q", "Q", static_cast<float> (qMin), static_cast<float> (qMax), 3.7f, Taper::logarithmic, "", mul, 20.0f, "" },
    };
    b.tailPolicy = TailPolicy::crossfade;
    // An allpass turns phase (group delay across the tuba band) without buffer latency;
    // bypass is exactly the undelayed dry.
    b.latencyMeasurable = false;
    return b;
}

void PhaseRotatorBlock::prepare (double sampleRate, int)
{
    sr = sampleRate;
    coeff = 1.0 - std::exp (-1.0 / (20.0 * 0.001 * sr));
    reset();
}

void PhaseRotatorBlock::reset() noexcept
{
    for (auto& c : channels)
        c = {};
    freqLog = std::log (std::clamp (static_cast<double> (getParam (freqHz)), freqMin, freqMax));
    qLog = std::log (std::clamp (static_cast<double> (getParam (q)), qMin, qMax));
}

void PhaseRotatorBlock::process (AudioPorts& audio, ControlPorts&, int n) noexcept
{
    const auto& in = *audio.inputs[0];
    auto& out = *audio.outputs[0];
    const int numCh = out.getNumChannels();

    const double maxHz = std::min (freqMax, 0.49 * sr);
    const double freqTarget = std::log (std::clamp (static_cast<double> (getParam (freqHz)), freqMin, maxHz));
    const double qTarget = std::log (std::clamp (static_cast<double> (getParam (q)), qMin, qMax));

    for (int i = 0; i < n; ++i)
    {
        freqLog += (freqTarget - freqLog) * coeff;
        qLog += (qTarget - qLog) * coeff;

        // Cytomic SVF coefficients (r = 1/Q), shared by every channel
        const double r = std::exp (-qLog);
        const double g = std::tan (pi * std::exp (freqLog) / sr);
        const double a1 = 1.0 / (1.0 + g * (g + r));
        const double a2 = g * a1;
        const double a3 = g * a2;

        for (int ch = 0; ch < numCh; ++ch)
        {
            auto& s = channels[static_cast<std::size_t> (ch)];
            const double x = static_cast<double> (in.channel (ch)[i]);
            const double v3 = x - s.y1;
            const double v1 = a1 * s.y0 + a2 * v3;
            const double v2 = s.y1 + a2 * s.y0 + a3 * v3;
            s.y0 = 2.0 * v1 - s.y0;
            s.y1 = 2.0 * v2 - s.y1;
            out.channel (ch)[i] = static_cast<float> (x - 2.0 * r * v1);  // = lp + hp - r bp
        }
    }
}

} // namespace tubarig
