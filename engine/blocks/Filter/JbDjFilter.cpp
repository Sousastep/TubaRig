// SPDX-License-Identifier: GPL-2.0-or-later
#include "JbDjFilter.h"
#include "LowpassShaping.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
double onePole (double ms, double sampleRate) { return 1.0 - std::exp (-1.0 / (ms * 0.001 * sampleRate)); }
double mtof (double m) { return 440.0 * std::exp2 ((m - 69.0) / 12.0); }
double curveHz (double norm)
{
    const double n = std::clamp (norm, 0.0, 1.0);
    return mtof (JbDjFilterBlock::midiMin + (JbDjFilterBlock::midiMax - JbDjFilterBlock::midiMin) * std::pow (n, JbDjFilterBlock::curveExp));
}
} // namespace

double JbDjFilterBlock::lowpassHz (double s) noexcept { return curveHz (s + 1.0); }
double JbDjFilterBlock::highpassHz (double s) noexcept { return curveHz (s); }

double JbDjFilterBlock::svfQ (double res) noexcept
{
    const double d = (1.0 - res) * 1.2;
    return 1.0 / std::clamp (d * d, 0.001, 0.99);
}

double JbDjFilterBlock::patchQ (double s) noexcept
{
    const double a = std::clamp (std::abs (s), 0.0, 1.0);
    return svfQ (s < 0.0 ? 0.10 + 0.24 * a : 0.10 + 0.40 * a);
}

double JbDjFilterBlock::effectiveQ (double s, double res, double suckShare) noexcept
{
    const double e = 2.0 * std::clamp (res, 0.0, 1.0) * (1.0 - std::clamp (suckShare, 0.0, 1.0));
    return std::min (butterworthQ * std::pow (patchQ (s) / butterworthQ, e), maxQ);
}

double JbDjFilterBlock::wetGain (double s) noexcept
{
    return lowpass::smootheststep ((std::abs (s) - deadZone) / (fadeEnd - deadZone));
}

//==============================================================================
BlockInfo JbDjFilterBlock::info() const
{
    BlockInfo b;
    b.type = "DJ Filter";
    b.variant = "JB";
    b.inputs = { { "in", PortSpec::autoChannels }, PortSpec::modulation ("sweep") };
    b.outputs = { { "out", PortSpec::autoChannels } };
    const auto lin = SmoothMode::linear;
    b.params = {
        { "sweep", "Sweep", -100.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 20.0f, "sweep" },
        { "resonance", "Resonance", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "resonance" },
        { "mod_depth", "Mod depth", -100.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "mod_depth" },
        { "bass_suck", "Bass suck", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "bass_suck" },
    };
    b.tailPolicy = TailPolicy::crossfade;
    return b;
}

void JbDjFilterBlock::prepare (double sampleRate, int)
{
    sr = sampleRate;
    sweepCoeff = onePole (20.0, sr);
    for (auto* s : { &resSmooth, &modSmooth, &suckSmooth })
        s->prepare (sr, 20.0f);
    reset();
}

void JbDjFilterBlock::reset() noexcept
{
    for (auto& c : channels)
        c = {};
    lpActive = hpActive = false;
    sweepPos = static_cast<double> (getParam (sweep)) * 0.01;
    resSmooth.reset (getParam (resonance) * 0.01f);
    modSmooth.reset (getParam (modDepth) * 0.01f);
    suckSmooth.reset (getParam (bassSuck) * 0.01f);
}

void JbDjFilterBlock::process (AudioPorts& audio, ControlPorts&, int n) noexcept
{
    const auto& in = *audio.inputs[0];
    auto& out = *audio.outputs[0];
    const int numCh = out.getNumChannels();
    const float* mod = audio.numInputs > 1 ? audio.inputs[1]->channel (0) : nullptr;
    const double target = static_cast<double> (getParam (sweep)) * 0.01;
    resSmooth.setTarget (getParam (resonance) * 0.01f);
    modSmooth.setTarget (getParam (modDepth) * 0.01f);
    suckSmooth.setTarget (getParam (bassSuck) * 0.01f);
    const double maxHz = 0.45 * sr;

    SvfCoeffs c;
    for (int i = 0; i < n; ++i)
    {
        sweepPos += (target - sweepPos) * sweepCoeff;
        if (std::abs (target - sweepPos) < 1.0e-9)
            sweepPos = target;  // settle exactly, so returning to 0 reaches the dry bypass
        const double mv = mod != nullptr ? static_cast<double> (std::clamp (mod[i], 0.0f, 1.0f)) : 0.0;
        const double s = std::clamp (sweepPos + static_cast<double> (modSmooth.next()) * mv, -1.0, 1.0);
        const double res = static_cast<double> (resSmooth.next());
        const double suck = static_cast<double> (suckSmooth.next());

        if (std::abs (s) <= deadZone)
        {
            if (lpActive || hpActive)
            {
                for (auto& ch : channels)
                    ch.lp.reset(), ch.hp.reset();
                lpActive = hpActive = false;
            }
            for (int ch = 0; ch < numCh; ++ch)
                out.channel (ch)[i] = in.channel (ch)[i];
            continue;
        }

        const bool low = s < 0.0;
        if (low && hpActive)
        {
            for (auto& ch : channels)
                ch.hp.reset();
            hpActive = false;
        }
        else if (! low && lpActive)
        {
            for (auto& ch : channels)
                ch.lp.reset();
            lpActive = false;
        }
        (low ? lpActive : hpActive) = true;

        const double fc = std::min (low ? lowpassHz (s) : highpassHz (s), maxHz);
        const double share = low ? lowpass::bassSuck (fc, suck) : 0.0;
        c.set (fc, sr, 0.5 / effectiveQ (s, res, share));
        const double wet = wetGain (s);

        for (int ch = 0; ch < numCh; ++ch)
        {
            auto& st = channels[static_cast<std::size_t> (ch)];
            const double x = static_cast<double> (in.channel (ch)[i]);
            const double y = low ? st.lp.tick (x, c).lp : st.hp.tick (x, c).hp;
            out.channel (ch)[i] = static_cast<float> (x + (y - x) * wet);
        }
    }
}

} // namespace tubarig
