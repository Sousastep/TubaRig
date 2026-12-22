// SPDX-License-Identifier: GPL-2.0-or-later
#include "ModCrossfadeBlock.h"

#include "engine/dsp/TimeGlide.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

BlockInfo ModCrossfadeBlock::info() const
{
    BlockInfo b;
    b.type = "Mod Crossfade";
    b.inputs = { PortSpec::modulation ("a"), PortSpec::modulation ("b"), PortSpec::modulation ("pos"), PortSpec::modulation ("mute") };
    b.outputs = { PortSpec::modulation ("out") };
    b.params = {
        // Glided here (critically damped), so the param itself isn't smoothed
        { "position", "Position", 0.0f, 100.0f, 0.0f, Taper::linear, "%", SmoothMode::none, 20.0f, "position" },
        { "glide_ms", "Glide", minGlideMs, maxGlideMs, defaultGlideMs, Taper::logarithmic, "ms", SmoothMode::none, 20.0f,
          "glide_ms" },
        { "curve", "Curve", 1.0f, maxCurve, 1.0f, Taper::linear, "", SmoothMode::linear, 20.0f, "curve" },
    };
    b.tailPolicy = TailPolicy::crossfade;
    return b;
}

void ModCrossfadeBlock::prepare (double sampleRate, int)
{
    sr = sampleRate;
    curveSmooth.prepare (sr, 20.0f);
    reset();
}

void ModCrossfadeBlock::reset() noexcept
{
    glideA = glideB = std::clamp (static_cast<double> (getParam (position)) * 0.01, 0.0, 1.0);
    curveSmooth.reset (getParam (curve));
}

void ModCrossfadeBlock::process (AudioPorts& audio, ControlPorts&, int n) noexcept
{
    if (audio.numOutputs == 0)
        return;
    const double knob = static_cast<double> (getParam (position)) * 0.01;
    const double glide = std::clamp (static_cast<double> (getParam (glideMs)), static_cast<double> (minGlideMs),
                                     static_cast<double> (maxGlideMs));
    const double k = 1.0 - std::exp (-TimeGlide::settleTaus / (glide * 0.001 * sr));

    auto input = [&audio] (int p) -> const float*
    { return audio.numInputs > p && audio.connected[p] ? audio.inputs[p]->channel (0) : nullptr; };
    const float* a = input (0);
    const float* b = input (1);
    const float* pos = input (2);
    const float* mute = input (3);
    curveSmooth.setTarget (getParam (curve));

    float* o = audio.outputs[0]->channel (0);
    for (int i = 0; i < n; ++i)
    {
        const double target = std::clamp (knob + (pos != nullptr ? static_cast<double> (pos[i]) : 0.0), 0.0, 1.0);
        glideA += k * (target - glideA);
        glideB += k * (glideA - glideB);
        if (std::abs (target - glideA) < 1.0e-7 && std::abs (target - glideB) < 1.0e-7)
            glideA = glideB = target;  // land exactly, so 0 % and 100 % are A and B alone

        const double av = a != nullptr ? static_cast<double> (a[i]) : 0.0;
        const double bv = b != nullptr ? static_cast<double> (b[i]) : 0.0;
        const double c = static_cast<double> (curveSmooth.next());
        const double toB = c == 1.0 ? glideB : 1.0 - std::pow (1.0 - glideB, c);
        o[i] = static_cast<float> (std::clamp (av + (bv - av) * toB, 0.0, 1.0));
        if (mute != nullptr)
            o[i] *= 1.0f - std::clamp (mute[i], 0.0f, 1.0f);
    }
}

} // namespace tubarig
