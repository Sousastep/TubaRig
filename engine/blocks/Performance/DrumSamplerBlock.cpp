// SPDX-License-Identifier: GPL-2.0-or-later
#include "DrumSamplerBlock.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
constexpr double twoPi = 6.283185307179586;
constexpr float offDb = -60.0f;  // padN_level_db at its minimum is silence
constexpr double envAttack = 0.001, envRelease = 0.060;  // the kick outlet's envelope

ParamSpec padSpec (int pad, DrumSamplerBlock::PadParam p)
{
    // String literals: ParamSpec keeps pointers
    static const char* const ids[4][6] = {
        { "pad1", "pad1_level_db", "pad1_pan", "pad1_tune", "pad1_roll", "pad1_mode" },
        { "pad2", "pad2_level_db", "pad2_pan", "pad2_tune", "pad2_roll", "pad2_mode" },
        { "pad3", "pad3_level_db", "pad3_pan", "pad3_tune", "pad3_roll", "pad3_mode" },
        { "pad4", "pad4_level_db", "pad4_pan", "pad4_tune", "pad4_roll", "pad4_mode" },
    };
    static const char* const names[4][6] = {
        { "Kick", "Kick level", "Kick pan", "Kick tune", "Kick roll", "Kick mode" },
        { "Snare", "Snare level", "Snare pan", "Snare tune", "Snare roll", "Snare mode" },
        { "Clap", "Clap level", "Clap pan", "Clap tune", "Clap roll", "Clap mode" },
        { "Tom", "Tom level", "Tom pan", "Tom tune", "Tom roll", "Tom mode" },
    };
    const char* id = ids[pad][p];
    const char* name = names[pad][p];
    switch (p)
    {
        case DrumSamplerBlock::gate:
            return { id, name, 0.0f, 1.0f, 0.0f, Taper::toggle, "", SmoothMode::none, 0.0f, id };
        case DrumSamplerBlock::levelDb:
            return { id, name, offDb, 6.0f, 0.0f, Taper::decibels, "dB", SmoothMode::linear, 20.0f, id };
        case DrumSamplerBlock::pan:
            return { id, name, -100.0f, 100.0f, 0.0f, Taper::linear, "%", SmoothMode::none, 0.0f, id };
        case DrumSamplerBlock::tune:
            return { id, name, -12.0f, 12.0f, 0.0f, Taper::linear, "st", SmoothMode::none, 0.0f, id };
        case DrumSamplerBlock::roll:
        {
            ParamSpec s { id, name, 0.0f, 6.0f, 0.0f, Taper::integer, "", SmoothMode::none, 0.0f, id };
            s.choices = "Off|1/4|1/8|1/16|1/32|1/8T|1/16T";
            return s;
        }
        case DrumSamplerBlock::mode:
        {
            // The clap rings on by default (layered claps); the others choke their last hit
            const float def = pad == 2 ? static_cast<float> (DrumSamplerBlock::overlap) : static_cast<float> (DrumSamplerBlock::retrigger);
            ParamSpec s { id, name, 0.0f, 1.0f, def, Taper::integer, "", SmoothMode::none, 0.0f, id };
            s.choices = "Retrigger|Overlap";
            return s;
        }
    }
    return {};
}

float levelGain (float db) noexcept { return db <= offDb ? 0.0f : dbToGain (db); }

/** Four-point Hermite on a buffer that is zero outside [0, n). */
inline float hermite (const float* x, int n, double pos) noexcept
{
    const auto i = static_cast<int> (std::floor (pos));
    const auto f = static_cast<float> (pos - static_cast<double> (i));
    const auto at = [x, n] (int k) noexcept { return k >= 0 && k < n ? x[k] : 0.0f; };
    const float xm1 = at (i - 1), x0 = at (i), x1 = at (i + 1), x2 = at (i + 2);
    const float c1 = 0.5f * (x1 - xm1);
    const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
    const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
    return ((c3 * f + c2) * f + c1) * f + x0;
}

/** Deterministic noise for the built-in sounds. */
struct Noise
{
    std::uint32_t state = 0x2545f491u;
    float next() noexcept
    {
        state = state * 1664525u + 1013904223u;
        return static_cast<float> (state >> 8) * (2.0f / 16777216.0f) - 1.0f;
    }
};
} // namespace

SampleBuffer DrumSamplerBlock::builtinSample (int pad, double rate)
{
    // Simple 808-style sounds, synthesized at the block's rate
    const double seconds[] = { 0.55, 0.30, 0.40, 0.70 };
    SampleBuffer b;
    b.rate = rate;
    const auto n = static_cast<std::size_t> (seconds[pad] * rate);
    b.left.assign (n, 0.0f);
    Noise noise;
    double phase = 0.0;
    float prevWhite = 0.0f, bp1 = 0.0f, bp2 = 0.0f;
    for (std::size_t i = 0; i < n; ++i)
    {
        const double t = static_cast<double> (i) / rate;
        const double attack = std::min (1.0, t / 0.001);
        const double end = std::min (1.0, static_cast<double> (n - 1 - i) / (0.01 * rate));  // a short fade to exactly 0
        const float white = noise.next();
        double y = 0.0;
        switch (pad)
        {
            case 0:  // kick: a sine falling 150 -> 50 Hz
                phase += twoPi * (50.0 + 100.0 * std::exp (-t / 0.035)) / rate;
                y = std::sin (phase) * std::exp (-t / 0.22);
                break;
            case 1:  // snare: a 185 Hz body and high-passed noise
            {
                phase += twoPi * 185.0 / rate;
                const float hp = 0.5f * (white - prevWhite);
                y = 0.5 * std::sin (phase) * std::exp (-t / 0.05) + 0.9 * static_cast<double> (hp) * std::exp (-t / 0.09);
                break;
            }
            case 2:  // clap: band-passed noise, three bursts then a tail
            {
                // a two-pole resonator around 1.1 kHz
                const double w = twoPi * 1100.0 / rate, r = 0.97;
                const float out = static_cast<float> (2.0 * r * std::cos (w)) * bp1 - static_cast<float> (r * r) * bp2 + white * 0.15f;
                bp2 = bp1;
                bp1 = out;
                double env = std::exp (-t / 0.12) * 0.6;
                for (const double burst : { 0.0, 0.011, 0.022 })
                    if (t >= burst)
                        env = std::max (env, std::exp (-(t - burst) / 0.006));
                y = static_cast<double> (out) * env;
                break;
            }
            default:  // tom: a sine falling 170 -> 110 Hz
                phase += twoPi * (110.0 + 60.0 * std::exp (-t / 0.08)) / rate;
                y = std::sin (phase) * std::exp (-t / 0.28);
                break;
        }
        prevWhite = white;
        b.left[i] = static_cast<float> (y * attack * std::max (0.0, end));
    }

    float peak = 0.0f;
    for (const float v : b.left)
        peak = std::max (peak, std::abs (v));
    if (peak > 0.0f)
        for (auto& v : b.left)
            v *= 0.8f / peak;
    return b;
}

BlockInfo DrumSamplerBlock::info() const
{
    BlockInfo b;
    b.type = "Drum Sampler";
    b.outputs = { { "out", 2 }, PortSpec::modulation ("kick") };
    for (int pad = 0; pad < numPads; ++pad)
        for (int p = 0; p < paramsPerPad; ++p)
            b.params.push_back (padSpec (pad, static_cast<PadParam> (p)));
    b.files = {
        { "pad1", "Kick sample", "factory:beat_thang/kick1.wav" },
        { "pad2", "Snare sample", "factory:beat_thang/snare6.wav" },
        { "pad3", "Clap sample", "factory:beat_thang/clap5.wav" },
        { "pad4", "Tom sample", "factory:beat_thang/tom5.wav" },
    };
    b.tailPolicy = TailPolicy::ringOut;
    b.latencyMeasurable = false;
    return b;
}

void DrumSamplerBlock::prepare (double sampleRate, int maxBlockSize)
{
    sr = sampleRate;
    for (int p = 0; p < numPads; ++p)
    {
        auto& pad = pads[static_cast<std::size_t> (p)];
        std::string error;
        const auto path = filePath (getInfo().files[static_cast<std::size_t> (p)].id);
        pad.fallback = ! samples::load (path, pad.sample, error);
        pad.missing = pad.fallback && ! path.empty() && path.rfind ("builtin:", 0) != 0;
        if (pad.fallback)
            pad.sample = builtinSample (p, sampleRate);
        pad.level.prepare (sampleRate, 20.0f);

        pad.envelope.clear();
        if (p == 0)  // the kick outlet's envelope: peak follower on the sample, peak 1
        {
            const auto& s = pad.sample;
            pad.envelope.resize (static_cast<std::size_t> (s.length()));
            const auto a = static_cast<float> (1.0 - std::exp (-1.0 / (envAttack * s.rate)));
            const auto r = static_cast<float> (1.0 - std::exp (-1.0 / (envRelease * s.rate)));
            float e = 0.0f, peak = 0.0f;
            for (int i = 0; i < s.length(); ++i)
            {
                const auto k = static_cast<std::size_t> (i);
                const float x = std::max (std::abs (s.left[k]), s.isStereo() ? std::abs (s.right[k]) : 0.0f);
                e += (x - e) * (x > e ? a : r);
                pad.envelope[k] = e;
                peak = std::max (peak, e);
            }
            if (peak > 0.0f)
                for (auto& v : pad.envelope)
                    v /= peak;
        }
    }

    const auto m = static_cast<std::size_t> (std::max (1, maxBlockSize));
    padL.assign (m, 0.0f);
    padR.assign (m, 0.0f);
    kickScratch.assign (m, 0.0f);
    stealStep = static_cast<float> (1.0 / std::max (1.0, stealSeconds * sampleRate));
    chokeStep = static_cast<float> (1.0 / std::max (1.0, chokeSeconds * sampleRate));
    reset();
}

void DrumSamplerBlock::reset() noexcept
{
    for (auto& v : voices)
        v = {};
    for (int p = 0; p < numPads; ++p)
    {
        auto& pad = pads[static_cast<std::size_t> (p)];
        pad.level.reset (levelGain (getParam (paramIndex (p, levelDb))));
        pad.pressed = false;
        pad.lastHit = 0.0;
    }
    tracker.reset();
}

float DrumSamplerBlock::tailEstimateSeconds() const
{
    double longest = 0.0;
    for (const auto& pad : pads)
        longest = std::max (longest, static_cast<double> (pad.sample.length()) / pad.sample.rate);
    return static_cast<float> (std::clamp (longest * 2.0 + 0.05, 0.1, 12.0));  // tuned down an octave: twice as long
}

void DrumSamplerBlock::trigger (int pad, double offset) noexcept
{
    // Retrigger: the pad's sounding hits fade out (3 ms) from the new hit's first sample
    if (static_cast<int> (std::lround (getParam (paramIndex (pad, mode)))) == retrigger)
        for (auto& v : voices)
            if (v.on && ! v.releasing && v.pad == pad)
            {
                v.releasing = true;
                v.fadeStep = chokeStep;
                v.releaseStart = offset + lead;
            }

    // At most maxVoices sound: the oldest of them fades out (2 ms)
    int sounding = 0;
    Voice* oldest = nullptr;
    for (auto& v : voices)
        if (v.on && ! v.releasing)
        {
            ++sounding;
            if (oldest == nullptr || v.age < oldest->age)
                oldest = &v;
        }
    if (sounding >= maxVoices && oldest != nullptr)
    {
        oldest->releasing = true;
        oldest->fadeStep = stealStep;
        oldest->releaseStart = 0.0;
    }

    // A free slot, else the oldest fading one
    Voice* slot = nullptr;
    for (auto& v : voices)
        if (! v.on)
        {
            slot = &v;
            break;
        }
    if (slot == nullptr)
        for (auto& v : voices)
            if (v.releasing && (slot == nullptr || v.age < slot->age))
                slot = &v;
    if (slot == nullptr)
        slot = oldest;
    if (slot == nullptr)
        return;

    const auto& sample = pads[static_cast<std::size_t> (pad)].sample;
    const double tuneSt = static_cast<double> (getParam (paramIndex (pad, tune)));
    const float panAmount = std::clamp (getParam (paramIndex (pad, DrumSamplerBlock::pan)) * 0.01f, -1.0f, 1.0f);

    Voice& v = *slot;
    v.on = true;
    v.releasing = false;
    v.fade = 1.0f;
    v.pad = pad;
    v.start = offset + lead;  // the interpolator's lead-in fits before the sample's first frame
    v.inc = sample.rate / sr * std::exp2 (tuneSt / 12.0);
    v.age = triggers++;
    if (sample.isStereo())
    {
        v.gainL = std::min (1.0f, 1.0f - panAmount);  // balance
        v.gainR = std::min (1.0f, 1.0f + panAmount);
    }
    else
    {
        const double theta = (static_cast<double> (panAmount) + 1.0) * 0.25 * 3.141592653589793;  // equal power, unity in the centre
        v.gainL = static_cast<float> (std::sqrt (2.0) * std::cos (theta));
        v.gainR = static_cast<float> (std::sqrt (2.0) * std::sin (theta));
    }
}

void DrumSamplerBlock::renderVoice (Voice& v, float* l, float* r, float* kick, int n) noexcept
{
    const auto& pad = pads[static_cast<std::size_t> (v.pad)];
    const auto& s = pad.sample;
    const int len = s.length();
    const float* xl = s.left.data();
    const float* xr = s.isStereo() ? s.right.data() : xl;
    const float* env = pad.envelope.empty() ? nullptr : pad.envelope.data();

    const int first = std::max (0, static_cast<int> (std::ceil (v.start - lead)));
    for (int i = first; i < n; ++i)
    {
        const double pos = (static_cast<double> (i) - v.start) * v.inc;
        if (pos >= static_cast<double> (len + 1) || v.fade <= 0.0f)
        {
            v.on = false;
            break;
        }
        float g = v.fade;
        if (v.releasing && static_cast<double> (i) >= v.releaseStart)
        {
            const float x = v.fade;  // raised-cosine of the linear fade
            g = 0.5f - 0.5f * std::cos (3.14159265f * x);
            v.fade = std::max (0.0f, v.fade - v.fadeStep);
        }
        l[i] += hermite (xl, len, pos) * v.gainL * g;
        r[i] += hermite (xr, len, pos) * v.gainR * g;
        if (kick != nullptr && env != nullptr)
        {
            const auto k = static_cast<int> (std::max (0.0, pos));
            kick[i] += (k < len ? env[k] : 0.0f) * g;
        }
    }
    v.start -= static_cast<double> (n);
    v.releaseStart -= static_cast<double> (n);
}

void DrumSamplerBlock::process (AudioPorts& audio, ControlPorts& control, int n) noexcept
{
    tracker.begin (*control.tempo, sr, n);
    const double start = tracker.beatAt (0.0);
    const double bps = tracker.beatsPerSample();
    const double end = start + static_cast<double> (n) * bps;
    const bool bypassed = getParam (numBlockParams() + EffectNode::bypass) >= 0.5f;

    // Hits: a press at once; while held, every roll line at least half a step after the last hit
    for (int p = 0; p < numPads; ++p)
    {
        auto& pad = pads[static_cast<std::size_t> (p)];
        const bool down = getParam (paramIndex (p, gate)) >= 0.5f;
        if (down && ! pad.pressed && ! bypassed)
        {
            trigger (p, 0.0);
            pad.lastHit = start;
        }
        pad.pressed = down;

        const int choice = std::clamp (static_cast<int> (std::lround (getParam (paramIndex (p, roll)))), 0, 6);
        const double step = rollBeats[choice];
        if (! down || bypassed || step <= 0.0 || bps <= 0.0)
            continue;
        auto k = static_cast<std::int64_t> (std::ceil ((start - 1.0e-9) / step));
        for (;; ++k)
        {
            const double line = static_cast<double> (k) * step;
            if (line >= end)
                break;
            if (line - pad.lastHit >= 0.5 * step || line < pad.lastHit - 1.0e-9)  // (a jump back: hit)
            {
                trigger (p, std::max (0.0, (line - start) / bps));
                pad.lastHit = line;
            }
        }
    }

    if (audio.numOutputs < 1)
        return;
    auto& out = *audio.outputs[0];
    float* outL = out.channel (0);
    float* outR = out.getNumChannels() > 1 ? out.channel (1) : nullptr;
    std::fill_n (outL, n, 0.0f);
    if (outR != nullptr)
        std::fill_n (outR, n, 0.0f);
    float* kickOut = audio.numOutputs > 1 ? audio.outputs[1]->channel (0) : nullptr;
    if (kickOut != nullptr)
        std::fill_n (kickOut, n, 0.0f);

    for (int p = 0; p < numPads; ++p)
    {
        auto& pad = pads[static_cast<std::size_t> (p)];
        pad.level.setTarget (levelGain (getParam (paramIndex (p, levelDb))));

        bool any = false;
        for (auto& v : voices)
            if (v.on && v.pad == p)
            {
                if (! any)
                {
                    std::fill_n (padL.data(), n, 0.0f);
                    std::fill_n (padR.data(), n, 0.0f);
                    if (p == 0)
                        std::fill_n (kickScratch.data(), n, 0.0f);
                    any = true;
                }
                renderVoice (v, padL.data(), padR.data(), p == 0 ? kickScratch.data() : nullptr, n);
            }

        if (! any)
        {
            for (int i = 0; i < n && pad.level.isSmoothing(); ++i)
                pad.level.next();
            continue;
        }
        for (int i = 0; i < n; ++i)
        {
            const float g = pad.level.next();
            const auto k = static_cast<std::size_t> (i);
            if (outR != nullptr)
            {
                outL[i] += padL[k] * g;
                outR[i] += padR[k] * g;
            }
            else
            {
                outL[i] += 0.5f * (padL[k] + padR[k]) * g;
            }
            if (p == 0 && kickOut != nullptr)
                kickOut[i] = std::clamp (kickScratch[k] * std::min (1.0f, g), 0.0f, 1.0f);
        }
    }
}

} // namespace tubarig
