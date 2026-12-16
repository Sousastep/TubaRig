// SPDX-License-Identifier: GPL-2.0-or-later
#include "EnvWindowBlock.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
/** The tuba envelope as 0..1 over -60..0 dBFS (as Crossfade A/B and Env Follower read it). */
double envNorm (double e) { return std::clamp ((20.0 * std::log10 (e + 1.0e-9) + 60.0) / 60.0, 0.0, 1.0); }

/** The patch's map from the window to its position (1 = dry), floored at 1 - ceiling. */
double windowY (double x, double lo, double hi, double ceilingValue) noexcept
{
    const double den = hi - lo;
    const double y = den != 0.0 ? (x - lo) / den : 0.0;  // RNBO scale's safediv
    return std::max (1.0 - ceilingValue, std::min (y, 1.0));
}
} // namespace

BlockInfo EnvWindowBlock::info() const
{
    BlockInfo b;
    b.type = "Env Window";
    b.inputs = { PortSpec::modulation ("env"), PortSpec::modulation ("gating") };
    b.outputs = { PortSpec::modulation ("out") };
    const auto lin = SmoothMode::linear, mul = SmoothMode::multiplicative;
    b.params = {
        { "position", "Position", -100.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 50.0f, "position" },
        { "env_sens", "Env sens", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "env_sens" },
        { "bottom", "Bottom", 0.0f, 100.0f, 2.0f, Taper::linear, "%", lin, 50.0f, "bottom" },
        { "top", "Top", 0.0f, 100.0f, 98.0f, Taper::linear, "%", lin, 50.0f, "top" },
        { "helper", "Transient helper", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "helper" },
        { "helper_ms", "Helper release", 10.0f, 2000.0f, 250.0f, Taper::logarithmic, "ms", mul, 20.0f, "helper_ms" },
        { "smooth_ms", "Smooth", 1.0f, 1000.0f, 125.0f, Taper::logarithmic, "ms", mul, 20.0f, "smooth_ms" },
        { "ceiling", "Ceiling", 50.0f, 100.0f, 93.7f, Taper::linear, "%", lin, 20.0f, "ceiling" },
    };
    b.tailPolicy = TailPolicy::crossfade;
    return b;
}

void EnvWindowBlock::windowTargets (double& lo, double& hi) const noexcept
{
    const double p = static_cast<double> (getParam (position)) * 0.01;
    const double bottomValue = static_cast<double> (getParam (bottom)) * 0.01;
    const double topValue = std::max (static_cast<double> (getParam (top)) * 0.01, bottomValue + 0.01);  // Top stays above Bottom
    const double pp = std::clamp (p, 0.0, 1.0), pn = std::clamp (p, -1.0, 0.0);
    // The patch: + slides the window up by up to (1 - bottom), - down by up to top
    lo = bottomValue + (1.0 - bottomValue) * pp + topValue * pn;
    hi = topValue + (1.0 - bottomValue) * pp + topValue * pn;
}

void EnvWindowBlock::prepare (double sampleRate, int)
{
    sr = sampleRate;
    loSlide.setSamples (windowGlideMs * 0.001 * sr);
    hiSlide.setSamples (windowGlideMs * 0.001 * sr);
    sensSmooth.prepare (sr, 20.0f);
    helperSmooth.prepare (sr, 20.0f);
    reset();
}

void EnvWindowBlock::reset() noexcept
{
    double lo = 0.0, hi = 0.0;
    windowTargets (lo, hi);
    loSlide.reset (lo);
    hiSlide.reset (hi);
    sensSmooth.reset (getParam (envSens) * 0.01f);
    helperSmooth.reset (getParam (helper) * 0.01f);
    helperState = 0.0;
    lastEnv = 0.0;
    // Start on what silence with no helper gives (the patch's smoothers started from 0)
    ramp.reset (windowY (0.0, lo, hi, static_cast<double> (getParam (ceiling)) * 0.01));
}

void EnvWindowBlock::process (AudioPorts& audio, ControlPorts& control, int n) noexcept
{
    if (audio.numOutputs == 0)
        return;
    double loTarget = 0.0, hiTarget = 0.0;
    windowTargets (loTarget, hiTarget);
    sensSmooth.setTarget (getParam (envSens) * 0.01f);
    helperSmooth.setTarget (getParam (helper) * 0.01f);
    const double ceilingValue = static_cast<double> (getParam (ceiling)) * 0.01;
    const double helperDown = 1.0 / std::max (1.0, static_cast<double> (getParam (helperMs)) * 0.001 * sr);
    const double rampSamples = static_cast<double> (getParam (smoothMs)) * 0.001 * sr;
    ramp.setTimes (rampSamples, rampSamples);

    const float* envIn = audio.numInputs > 0 && audio.connected[0] ? audio.inputs[0]->channel (0) : nullptr;
    const float* gateIn = audio.numInputs > 1 && audio.connected[1] ? audio.inputs[1]->channel (0) : nullptr;

    // The analysis envelope is per block: glide across it from the last block's value
    const double tuba = envNorm (static_cast<double> (control.analysis->envelope));
    const double tubaStep = (tuba - lastEnv) / static_cast<double> (std::max (1, n));

    float* o = audio.outputs[0]->channel (0);
    for (int i = 0; i < n; ++i)
    {
        const double lo = loSlide.process (loTarget);
        const double hi = hiSlide.process (hiTarget);

        // Transient helper: up at once, down with a time constant of Helper release
        const double g = gateIn != nullptr ? static_cast<double> (gateIn[i]) : 0.0;
        const double helperTarget = std::clamp (g * static_cast<double> (helperSmooth.next()), 0.0, 1.0) * hi;
        helperState += (helperTarget > helperState ? 1.0 : helperDown) * (helperTarget - helperState);

        const double e = envIn != nullptr ? std::clamp (static_cast<double> (envIn[i]), 0.0, 1.0)
                                          : lastEnv + tubaStep * static_cast<double> (i + 1);
        const double x = std::max (0.0, std::min (helperState + 2.0 * static_cast<double> (sensSmooth.next()) * e, hi));
        o[i] = static_cast<float> (std::clamp (1.0 - ramp.process (windowY (x, lo, hi, ceilingValue)), 0.0, 1.0));
    }
    lastEnv = tuba;
}

} // namespace tubarig
