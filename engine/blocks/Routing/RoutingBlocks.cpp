// SPDX-License-Identifier: GPL-2.0-or-later
#include "RoutingBlocks.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace tubarig
{

namespace
{
constexpr double pi = 3.14159265358979323846;
constexpr auto lin = SmoothMode::linear;
constexpr auto mul = SmoothMode::multiplicative;

double envNorm (double e) { return std::clamp ((20.0 * std::log10 (e + 1.0e-9) + 60.0) / 60.0, 0.0, 1.0); }
} // namespace

//==============================================================================
void LrSplit::Coeffs::set (double hz, double sampleRate) noexcept
{
    q05.set (hz, sampleRate, 1.0);
    q07 = q05;
    q07.setDamping (0.70710678118654752);
    q4a = q05;
    q4a.setDamping (0.92387953251128676);  // Butterworth 4: cos (pi / 8)
    q4b = q05;
    q4b.setDamping (0.38268343236508977);  // cos (3 pi / 8)
}

void LrSplit::tick (int slope, double x, const Coeffs& c, double& low, double& high) noexcept
{
    if (slope == lr2)
    {
        const auto a = s[0].tick (x, c.q05);
        low = a.lp;
        high = -a.hp;
    }
    else if (slope == lr4)
    {
        const auto a = s[0].tick (x, c.q07);
        low = s[1].tick (a.lp, c.q07).lp;
        high = s[2].tick (a.hp, c.q07).hp;
    }
    else
    {
        const auto a = s[0].tick (x, c.q4a);
        const double bwLow = s[1].tick (a.lp, c.q4b).lp, bwHigh = s[2].tick (a.hp, c.q4b).hp;
        low = s[4].tick (s[3].tick (bwLow, c.q4a).lp, c.q4b).lp;
        high = s[6].tick (s[5].tick (bwHigh, c.q4a).hp, c.q4b).hp;
    }
}

//==============================================================================
BlockInfo CrossoverBlock::info() const
{
    BlockInfo b;
    b.type = "Crossover";
    b.variant = bands == 2 ? "2-band" : "3-band";
    b.inputs = { { "in", PortSpec::autoChannels } };
    if (bands == 2)
    {
        b.outputs = { { "low", PortSpec::autoChannels }, { "high", PortSpec::autoChannels } };
        b.params = {
            { "freq_hz", "Frequency", 20.0f, 5000.0f, 80.0f, Taper::logarithmic, "Hz", mul, 20.0f, "crossover" },
        };
    }
    else
    {
        b.outputs = { { "low", PortSpec::autoChannels }, { "mid", PortSpec::autoChannels }, { "high", PortSpec::autoChannels } };
        b.params = {
            { "freq_hz", "Low / mid", 20.0f, 2000.0f, 80.0f, Taper::logarithmic, "Hz", mul, 20.0f, "crossover" },
            { "high_hz", "Mid / high", 100.0f, 10000.0f, 800.0f, Taper::logarithmic, "Hz", mul, 20.0f, "crossover_high" },
        };
    }
    b.params.push_back ({ "slope", "Slope", 0.0f, 2.0f, 1.0f, Taper::integer, "", lin, 20.0f, "slope" });
    b.params.back().choices = "12 dB|24 dB|48 dB";
    b.tailPolicy = TailPolicy::crossfade;
    return b;
}

void CrossoverBlock::prepare (double sampleRate, int)
{
    sr = sampleRate;
    glide = 1.0 - std::exp (-1.0 / (0.02 * sr / 3.0));  // ~20 ms to settle
    for (auto& w : slopeWeight)
        w.prepare (sr, 20.0f);
    reset();
}

void CrossoverBlock::reset() noexcept
{
    for (auto* group : { &splitLow, &splitHigh, &allpass })
        for (auto& channel : *group)
            for (auto& split : channel)
                split.reset();
    lowLog = std::log (static_cast<double> (getParam (0)));
    highLog = bands == 3 ? std::log (static_cast<double> (getParam (1))) : 0.0;
    const int slope = static_cast<int> (getParam (bands == 2 ? 1 : 2));
    for (int k = 0; k < 3; ++k)
        slopeWeight[static_cast<std::size_t> (k)].reset (k == slope ? 1.0f : 0.0f);
}

void CrossoverBlock::process (AudioPorts& audio, ControlPorts&, int n) noexcept
{
    const auto& in = *audio.inputs[0];
    const int inCh = in.getNumChannels();
    const int numOut = std::min (audio.numOutputs, bands);
    const int numCh = audio.outputs[0]->getNumChannels();

    const double lowTarget = std::log (static_cast<double> (getParam (0)));
    const double highTarget = bands == 3 ? std::log (static_cast<double> (getParam (1))) : 0.0;
    const int slope = std::clamp (static_cast<int> (getParam (bands == 2 ? 1 : 2)), 0, 2);
    for (int k = 0; k < 3; ++k)
        slopeWeight[static_cast<std::size_t> (k)].setTarget (k == slope ? 1.0f : 0.0f);
    const double maxHz = 0.45 * sr;

    LrSplit::Coeffs lowC, highC;
    for (int i = 0; i < n; ++i)
    {
        lowLog += (lowTarget - lowLog) * glide;
        const double f1 = std::min (std::exp (lowLog), maxHz);
        lowC.set (f1, sr);
        if (bands == 3)
        {
            highLog += (highTarget - highLog) * glide;
            highC.set (std::clamp (std::exp (highLog), f1, maxHz), sr);
        }
        double w[3];
        for (int k = 0; k < 3; ++k)
            w[k] = static_cast<double> (slopeWeight[static_cast<std::size_t> (k)].next());

        for (int ch = 0; ch < numCh; ++ch)
        {
            const double x = static_cast<double> (in.channel (std::min (ch, inCh - 1))[i]);
            double band[3] = { 0.0, 0.0, 0.0 };
            for (int k = 0; k < 3; ++k)
            {
                if (w[k] == 0.0)
                {
                    // A silent slope rests, so it fades back in from rest
                    splitLow[static_cast<std::size_t> (ch)][static_cast<std::size_t> (k)].reset();
                    splitHigh[static_cast<std::size_t> (ch)][static_cast<std::size_t> (k)].reset();
                    allpass[static_cast<std::size_t> (ch)][static_cast<std::size_t> (k)].reset();
                    continue;
                }
                auto& lo = splitLow[static_cast<std::size_t> (ch)][static_cast<std::size_t> (k)];
                double low = 0.0, rest = 0.0;
                lo.tick (k, x, lowC, low, rest);
                if (bands == 2)
                {
                    band[0] += w[k] * low;
                    band[1] += w[k] * rest;
                }
                else
                {
                    double mid = 0.0, high = 0.0, a = 0.0, b = 0.0;
                    splitHigh[static_cast<std::size_t> (ch)][static_cast<std::size_t> (k)].tick (k, rest, highC, mid, high);
                    allpass[static_cast<std::size_t> (ch)][static_cast<std::size_t> (k)].tick (k, low, highC, a, b);
                    band[0] += w[k] * (a + b);
                    band[1] += w[k] * mid;
                    band[2] += w[k] * high;
                }
            }
            for (int p = 0; p < numOut; ++p)
                if (ch < audio.outputs[p]->getNumChannels())
                    audio.outputs[p]->channel (ch)[i] = static_cast<float> (band[p]);
        }
    }
}

//==============================================================================
BlockInfo MixerBlock::info() const
{
    BlockInfo b;
    b.type = "Mixer";
    b.variant = "";
    b.inputs = { { "in 1", PortSpec::autoChannels }, { "in 2", PortSpec::autoChannels }, { "in 3", PortSpec::autoChannels }, { "in 4", PortSpec::autoChannels } };
    b.outputs = { { "out", 2 } };
    b.params = {
        { "level_1", "In 1 level", -60.0f, 12.0f, 0.0f, Taper::decibels, "dB", lin, 20.0f, "level_1" },
        { "pan_1", "In 1 pan", -100.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 20.0f, "pan_1" },
        { "level_2", "In 2 level", -60.0f, 12.0f, 0.0f, Taper::decibels, "dB", lin, 20.0f, "level_2" },
        { "pan_2", "In 2 pan", -100.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 20.0f, "pan_2" },
        { "level_3", "In 3 level", -60.0f, 12.0f, 0.0f, Taper::decibels, "dB", lin, 20.0f, "level_3" },
        { "pan_3", "In 3 pan", -100.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 20.0f, "pan_3" },
        { "level_4", "In 4 level", -60.0f, 12.0f, 0.0f, Taper::decibels, "dB", lin, 20.0f, "level_4" },
        { "pan_4", "In 4 pan", -100.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 20.0f, "pan_4" },
    };
    b.tailPolicy = TailPolicy::crossfade;
    return b;
}

namespace
{
float levelGain (float db) noexcept { return db <= -59.95f ? 0.0f : std::pow (10.0f, 0.05f * db); }
} // namespace

void MixerBlock::prepare (double sampleRate, int)
{
    for (int k = 0; k < numInputs; ++k)
    {
        level[static_cast<std::size_t> (k)].prepare (sampleRate, 20.0f);
        pan[static_cast<std::size_t> (k)].prepare (sampleRate, 20.0f);
    }
    reset();
}

void MixerBlock::reset() noexcept
{
    for (int k = 0; k < numInputs; ++k)
    {
        level[static_cast<std::size_t> (k)].reset (levelGain (getParam (2 * k)));
        pan[static_cast<std::size_t> (k)].reset (getParam (2 * k + 1) * 0.01f);
    }
}

void MixerBlock::process (AudioPorts& audio, ControlPorts&, int n) noexcept
{
    auto& out = *audio.outputs[0];
    const int outCh = out.getNumChannels();
    for (int ch = 0; ch < outCh; ++ch)
        std::memset (out.channel (ch), 0, sizeof (float) * static_cast<std::size_t> (n));

    for (int k = 0; k < std::min (numInputs, audio.numInputs); ++k)
    {
        const auto& in = *audio.inputs[k];
        const int inCh = in.getNumChannels();
        auto& lv = level[static_cast<std::size_t> (k)];
        auto& pn = pan[static_cast<std::size_t> (k)];
        lv.setTarget (levelGain (getParam (2 * k)));
        pn.setTarget (getParam (2 * k + 1) * 0.01f);
        if (! lv.isSmoothing() && lv.getCurrent() == 0.0f)
        {
            pn.reset (getParam (2 * k + 1) * 0.01f);
            continue;  // off
        }
        for (int i = 0; i < n; ++i)
        {
            const float g = lv.next(), p = pn.next();
            float gl = 0.0f, gr = 0.0f;
            if (inCh < 2)  // equal power, unity in the centre
            {
                const float angle = (p + 1.0f) * 0.78539816f;
                gl = 1.41421356f * std::cos (angle);
                gr = 1.41421356f * std::sin (angle);
            }
            else  // balance
            {
                gl = std::min (1.0f, 1.0f - p);
                gr = std::min (1.0f, 1.0f + p);
            }
            const float l = in.channel (0)[i], r = in.channel (std::min (1, inCh - 1))[i];
            out.channel (0)[i] += g * gl * l;
            if (outCh > 1)
                out.channel (1)[i] += g * gr * r;
        }
    }
}

//==============================================================================
BlockInfo CrossfadeBlock::info() const
{
    BlockInfo b;
    b.type = "Crossfade";
    b.variant = "A/B";
    b.inputs = { { "a", PortSpec::autoChannels }, { "b", PortSpec::autoChannels }, PortSpec::modulation ("mix") };
    b.outputs = { { "out", 2 } };
    b.params = {
        { "position", "A / B", 0.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 20.0f, "mix" },
        { "env_amount", "Envelope", -100.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 20.0f, "env_amount" },
        { "mod_depth", "Mod depth", -100.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "mod_depth" },
        { "fade_mode", "Fade mode", 0.0f, static_cast<float> (numFadeModes - 1), 0.0f, Taper::integer, "", lin, 20.0f, "fade_mode" },
    };
    b.params[fadeMode].choices = "Equal power|Linear|JB";
    b.tailPolicy = TailPolicy::crossfade;
    return b;
}

void CrossfadeBlock::gains (int mode, double p, double& ga, double& gb) noexcept
{
    switch (mode)
    {
        case linear:
            ga = 1.0 - p;
            gb = p;
            return;
        case jb:
            ga = 1.0 - p;
            gb = std::sqrt (p);
            return;
        default:
            ga = std::cos (0.5 * pi * p);
            gb = std::sin (0.5 * pi * p);
            return;
    }
}

int CrossfadeBlock::modeNow() const noexcept
{
    return std::clamp (static_cast<int> (std::lround (getParam (fadeMode))), 0, numFadeModes - 1);
}

void CrossfadeBlock::prepare (double sampleRate, int)
{
    for (auto* s : { &positionSmooth, &envSmooth, &modSmooth })
        s->prepare (sampleRate, 20.0f);
    blendStep = 1.0 / std::max (1.0, 0.02 * sampleRate);
    reset();
}

void CrossfadeBlock::reset() noexcept
{
    positionSmooth.reset (getParam (position) * 0.01f);
    envSmooth.reset (getParam (envAmount) * 0.01f);
    modSmooth.reset (getParam (modDepth) * 0.01f);
    targetMode = modeNow();
    weightFrom.fill (0.0);
    weightFrom[static_cast<std::size_t> (targetMode)] = 1.0;
    weightTo = weightFrom;
    blend = 1.0;
    lastEnv = 0.0;
}

void CrossfadeBlock::process (AudioPorts& audio, ControlPorts& control, int n) noexcept
{
    auto& out = *audio.outputs[0];
    const int outCh = out.getNumChannels();
    const ChannelBuffer* a = audio.numInputs > 0 ? audio.inputs[0] : nullptr;
    const ChannelBuffer* b = audio.numInputs > 1 ? audio.inputs[1] : nullptr;
    const float* mod = audio.numInputs > 2 ? audio.inputs[2]->channel (0) : nullptr;
    positionSmooth.setTarget (getParam (position) * 0.01f);
    envSmooth.setTarget (getParam (envAmount) * 0.01f);
    modSmooth.setTarget (getParam (modDepth) * 0.01f);

    // A new fade mode: blend from wherever the laws' weights are now (mid-blend too)
    if (const int m = modeNow(); m != targetMode)
    {
        const double shaped = 0.5 - 0.5 * std::cos (pi * blend);
        for (std::size_t k = 0; k < weightFrom.size(); ++k)
            weightFrom[k] += (weightTo[k] - weightFrom[k]) * shaped;
        weightTo.fill (0.0);
        weightTo[static_cast<std::size_t> (m)] = 1.0;
        targetMode = m;
        blend = 0.0;
    }

    // The analysis envelope is per block: glide across it
    const double env = envNorm (static_cast<double> (control.analysis->envelope));
    const double envStep = (env - lastEnv) / static_cast<double> (std::max (1, n));

    for (int i = 0; i < n; ++i)
    {
        const double e = lastEnv + envStep * static_cast<double> (i + 1);
        const double m = mod != nullptr ? static_cast<double> (std::clamp (mod[i], 0.0f, 1.0f)) : 0.0;
        const double p = std::clamp (static_cast<double> (positionSmooth.next()) + static_cast<double> (envSmooth.next()) * e
                                         + static_cast<double> (modSmooth.next()) * m,
                                     0.0, 1.0);
        double ga = 0.0, gb = 0.0;
        if (blend >= 1.0)
            gains (targetMode, p, ga, gb);
        else
        {
            blend = std::min (1.0, blend + blendStep);
            const double shaped = 0.5 - 0.5 * std::cos (pi * blend);  // raised cosine: no slope corners
            for (int k = 0; k < numFadeModes; ++k)
            {
                const auto ku = static_cast<std::size_t> (k);
                const double w = weightFrom[ku] + (weightTo[ku] - weightFrom[ku]) * shaped;
                if (w == 0.0)
                    continue;
                double ka = 0.0, kb = 0.0;
                gains (k, p, ka, kb);
                ga += w * ka;
                gb += w * kb;
            }
        }
        const auto fa = static_cast<float> (ga), fb = static_cast<float> (gb);
        for (int ch = 0; ch < outCh; ++ch)
        {
            const float xa = a != nullptr ? a->channel (std::min (ch, a->getNumChannels() - 1))[i] : 0.0f;
            const float xb = b != nullptr ? b->channel (std::min (ch, b->getNumChannels() - 1))[i] : 0.0f;
            out.channel (ch)[i] = fa * xa + fb * xb;
        }
    }
    lastEnv = env;
}

} // namespace tubarig
