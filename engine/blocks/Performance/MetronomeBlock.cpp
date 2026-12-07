// SPDX-License-Identifier: GPL-2.0-or-later
#include "MetronomeBlock.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
constexpr double twoPi = 6.283185307179586;
constexpr double attackSeconds = 0.0003;  // raised-cosine attack
constexpr double partialRatio = 2.76;     // the woodblock's inharmonic partial
constexpr double noiseTau = 0.001;        // noise burst decay
constexpr float noiseLevel = 0.25f;
constexpr float clickScale = 0.75f;       // the click's peak is about its amplitude
constexpr double taperShare = 0.25;       // the last quarter of a click fades to zero
} // namespace

BlockInfo MetronomeBlock::info() const
{
    BlockInfo b;
    b.type = "Metronome";
    b.params = {
        { "active", "Active", 0.0f, 1.0f, 1.0f, Taper::toggle, "", SmoothMode::none, 0.0f, "active" },
        { "level_db", "Level", -60.0f, 0.0f, -6.0f, Taper::decibels, "dB", SmoothMode::linear, 20.0f, "level" },
        { "subdiv_click", "Subdivision", 0.0f, 3.0f, 0.0f, Taper::integer, "", SmoothMode::none, 0.0f, "subdiv_click" },
        { "accent_db", "Accent", 0.0f, 12.0f, 6.0f, Taper::linear, "dB", SmoothMode::none, 0.0f, "accent" },
        { "tone_hz", "Tone", 600.0f, 2400.0f, 1200.0f, Taper::logarithmic, "Hz", SmoothMode::none, 0.0f, "tone" },
    };
    b.params[subdivClick].choices = "Off|1/8|1/8T|1/16";
    b.tailPolicy = TailPolicy::instant;
    b.latencyMeasurable = false;
    return b;
}

void MetronomeBlock::prepare (double sampleRate, int maxBlockSize)
{
    sr = sampleRate;
    work.assign (static_cast<std::size_t> (std::max (1, maxBlockSize)), 0.0f);
    level.prepare (sampleRate, 20.0f);
    reset();
}

void MetronomeBlock::reset() noexcept
{
    for (auto& v : voices)
        v.on = false;
    tracker.reset();
    haveNext = false;
    const int base = numBlockParams();
    const bool bypassed = getParam (base + EffectNode::bypass) >= 0.5f;
    level.reset (bypassed ? 0.0f : dbToGain (getParam (levelDb) + getParam (base + EffectNode::trimOut)));
}

void MetronomeBlock::trigger (Kind kind, double offset) noexcept
{
    // A free voice, else the oldest one
    Voice* v = &voices[0];
    for (auto& candidate : voices)
    {
        if (! candidate.on)
        {
            v = &candidate;
            break;
        }
        if (candidate.age < v->age)
            v = &candidate;
    }

    const double tone = static_cast<double> (getParam (toneHz));
    v->on = true;
    v->start = offset;
    v->age = triggers++;
    v->noise = 0x9e3779b9u;
    v->noisePrev = 0.0f;
    switch (kind)
    {
        case Kind::accent:
            v->freq = tone * 1.5;
            v->tau = 0.012;
            v->amp = dbToGain (getParam (accentDb));
            break;
        case Kind::beat:
            v->freq = tone;
            v->tau = 0.012;
            v->amp = 1.0f;
            break;
        case Kind::sub:
            v->freq = tone * 2.0;
            v->tau = 0.006;
            v->amp = dbToGain (subLevelDb);
            break;
    }
    v->length = v->tau * 7.0;
}

void MetronomeBlock::renderVoice (Voice& v, float* out, int n) noexcept
{
    const int first = std::max (0, static_cast<int> (std::ceil (v.start)));
    const double taperStart = v.length * (1.0 - taperShare);
    for (int i = first; i < n; ++i)
    {
        const double t = (static_cast<double> (i) - v.start) / sr;  // seconds since the click's exact start
        if (t >= v.length)
        {
            v.on = false;
            break;
        }

        double env = std::exp (-t / v.tau);
        if (t < attackSeconds)
            env *= 0.5 - 0.5 * std::cos (3.141592653589793 * t / attackSeconds);
        if (t > taperStart)
            env *= 0.5 + 0.5 * std::cos (3.141592653589793 * (t - taperStart) / (v.length - taperStart));

        const double body = std::sin (twoPi * v.freq * t) + 0.35 * std::sin (twoPi * partialRatio * v.freq * t) * std::exp (-2.0 * t / v.tau);

        // High-passed white noise (first difference), decaying fast: the same burst every click
        v.noise = v.noise * 1664525u + 1013904223u;
        const float white = static_cast<float> (v.noise >> 8) * (2.0f / 16777216.0f) - 1.0f;
        const float hp = 0.5f * (white - v.noisePrev);
        v.noisePrev = white;
        const double burst = static_cast<double> (hp * noiseLevel) * std::exp (-t / noiseTau) * std::min (1.0, t / attackSeconds);

        out[i] += clickScale * v.amp * static_cast<float> (env * body + burst);
    }
    v.start -= static_cast<double> (n);
}

void MetronomeBlock::process (AudioPorts& audio, ControlPorts& control, int n) noexcept
{
    const auto& t = *control.tempo;
    const int base = numBlockParams();
    const bool bypassed = getParam (base + EffectNode::bypass) >= 0.5f;
    level.setTarget (bypassed ? 0.0f : dbToGain (getParam (levelDb) + getParam (base + EffectNode::trimOut)));

    // New clicks: every grid line of 1/divisions beat in [start, end) of this block
    tracker.begin (t, sr, n);
    const int d = divisionsFor[std::clamp (static_cast<int> (std::lround (getParam (subdivClick))), 0, 3)];
    const double bps = tracker.beatsPerSample();
    const double start = tracker.beatAt (0.0);
    const bool running = t.playing && bps > 0.0;
    if (running)
    {
        // Re-find the next line after a jump (transport restart, tap, align) or a grid change
        if (! haveNext || t.generation != generation || d != divisions || std::abs (start - expectedStart) > 1.0e-6)
            nextK = static_cast<std::int64_t> (std::ceil ((start - 1.0e-9) * static_cast<double> (d)));
        haveNext = true;
        divisions = d;
        generation = t.generation;
        expectedStart = start + static_cast<double> (n) * bps;

        const bool on = getParam (active) >= 0.5f && ! bypassed;
        const auto beatsPerBar = std::max<std::int64_t> (1, std::llround (tracker.beatsPerBar()));
        for (;;)
        {
            const double line = static_cast<double> (nextK) / static_cast<double> (d);
            if (line >= expectedStart)
                break;
            if (on)
            {
                const double offset = std::max (0.0, (line - start) / bps);
                if (nextK % d != 0)
                {
                    if (d > 1)
                        trigger (Kind::sub, offset);
                }
                else
                {
                    const std::int64_t beat = nextK / d;
                    const bool accent = ((beat % beatsPerBar) + beatsPerBar) % beatsPerBar == 0;
                    trigger (accent ? Kind::accent : Kind::beat, offset);
                }
            }
            ++nextK;
        }
    }
    else
    {
        haveNext = false;  // stopped: the next start re-finds its line
    }

    float* w = work.data();
    if (static_cast<int> (work.size()) < n)
        return;
    std::fill_n (w, n, 0.0f);
    bool any = false;
    for (auto& v : voices)
        if (v.on)
        {
            renderVoice (v, w, n);
            any = true;
        }

    if (! any && ! level.isSmoothing())
    {
        float* silent[] = { w, w };
        getOutputMeter().add (silent, 1, n);
        return;
    }

    for (int i = 0; i < n; ++i)
        w[i] *= level.next();

    float* channels[] = { w, w };
    getOutputMeter().add (channels, 1, n);

    if (audio.device == nullptr || audio.device->monitor == nullptr)
        return;
    auto& monitor = *audio.device->monitor;
    for (int ch = 0; ch < monitor.getNumChannels(); ++ch)
    {
        float* m = monitor.channel (ch);
        for (int i = 0; i < n; ++i)
            m[i] += w[i];
    }
}

} // namespace tubarig
