// SPDX-License-Identifier: GPL-2.0-or-later
#include "SamplerBlock.h"

#include <yup_core/yup_core.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

namespace tubarig
{

namespace
{
constexpr double twoPi = 6.283185307179586;
constexpr double envAttack = 0.001, envRelease = 0.060;  // the env outlet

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

SamplerBlock::Builtin SamplerBlock::builtinOf (const std::string& path)
{
    const auto name = path.substr (std::min (path.size(), std::strlen ("builtin:")));
    return name == "snare" ? snare : name == "clap" ? clap : name == "tom" ? tom : kick;
}

SampleBuffer SamplerBlock::builtinSample (Builtin sound, double rate)
{
    // Simple 808-style sounds, synthesized at the block's rate
    const double seconds[] = { 0.55, 0.30, 0.40, 0.70 };
    SampleBuffer b;
    b.rate = rate;
    const auto n = static_cast<std::size_t> (seconds[sound] * rate);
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
        switch (sound)
        {
            case kick:  // a sine falling 150 -> 50 Hz
                phase += twoPi * (50.0 + 100.0 * std::exp (-t / 0.035)) / rate;
                y = std::sin (phase) * std::exp (-t / 0.22);
                break;
            case snare:  // a 185 Hz body and high-passed noise
            {
                phase += twoPi * 185.0 / rate;
                const float hp = 0.5f * (white - prevWhite);
                y = 0.5 * std::sin (phase) * std::exp (-t / 0.05) + 0.9 * static_cast<double> (hp) * std::exp (-t / 0.09);
                break;
            }
            case clap:  // band-passed noise, three bursts then a tail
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
            case tom:
            default:  // a sine falling 170 -> 110 Hz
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

BlockInfo SamplerBlock::info() const
{
    BlockInfo b;
    b.type = "Sampler";
    b.outputs = { { "out", 2 }, PortSpec::modulation ("env") };
    ParamSpec rolls { "roll", "Roll", 0.0f, static_cast<float> (rollOff), static_cast<float> (rollOff), Taper::integer, "", SmoothMode::none, 0.0f, "roll" };
    static const std::string rollChoices = std::string (subdivisionChoices) + "|Off";
    rolls.choices = rollChoices.c_str();
    ParamSpec modes { "mode", "Mode", 0.0f, 1.0f, 0.0f, Taper::integer, "", SmoothMode::none, 0.0f, "mode" };
    modes.choices = "Retrigger|Overlap";
    b.params = {
        { "pad", "Pad", 0.0f, 1.0f, 0.0f, Taper::toggle, "", SmoothMode::none, 0.0f, "pad" },
        silentAtMin ({ "level_db", "Level", offLevelDb, 6.0f, 0.0f, Taper::decibels, "dB", SmoothMode::linear, 20.0f, "level_db" }),
        { "pan", "Pan", -100.0f, 100.0f, 0.0f, Taper::linear, "%", SmoothMode::none, 0.0f, "pan" },
        { "tune", "Tune", -12.0f, 12.0f, 0.0f, Taper::linear, "st", SmoothMode::none, 0.0f, "tune" },
        rolls,
        modes,
        { "randomize", "Randomize", 0.0f, 1.0f, 0.0f, Taper::toggle, "", SmoothMode::none, 0.0f, "randomize" },
    };
    b.files = { { "sample", "Sample", "builtin:kick", "", "kick|snare|clap|tom", true } };
    b.tailPolicy = TailPolicy::ringOut;
    b.latencyMeasurable = false;
    return b;
}

void SamplerBlock::load (const std::string& path)
{
    loaded.clear();
    warning.clear();
    folder = missing = false;
    if (! path.empty() && ! samples::isBuiltin (path))
    {
        const yup::String asString (path);
        folder = yup::File::isAbsolutePath (asString) && yup::File (asString).isDirectory();
        const auto files = folder ? samples::listFolder (path) : std::vector<std::string> { path };
        std::size_t bytes = 0;
        int unreadable = 0, seen = 0;
        for (const auto& f : files)
        {
            Loaded l;
            std::string error;
            if (seen == samples::maxFolderFiles)
                break;
            const bool ok = samples::load (f, l.sample, error);
            const auto size = (l.sample.left.size() * 2 + l.sample.right.size()) * sizeof (float);  // with its envelope
            if (folder && bytes + size > samples::maxFolderBytes)
                break;
            ++seen;
            if (! ok)
            {
                ++unreadable;
                continue;
            }
            bytes += size;
            l.name = samples::displayName (f);
            loaded.push_back (std::move (l));
        }
        if (folder && seen < static_cast<int> (files.size()))
            warning = "only the first " + std::to_string (seen) + " of " + std::to_string (files.size()) + " loaded";
        if (folder && unreadable > 0)
            warning += (warning.empty() ? "" : ", ") + std::to_string (unreadable) + " unreadable";
        missing = loaded.empty();
    }
    if (loaded.empty())
    {
        loaded.emplace_back();
        loaded.back().sample = builtinSample (builtinOf (samples::isBuiltin (path) ? path : std::string()), sr);
    }

    for (auto& l : loaded)  // the env outlet: a peak follower on the sample, peak 1
    {
        const auto& s = l.sample;
        l.envelope.resize (static_cast<std::size_t> (s.length()));
        const auto a = static_cast<float> (1.0 - std::exp (-1.0 / (envAttack * s.rate)));
        const auto r = static_cast<float> (1.0 - std::exp (-1.0 / (envRelease * s.rate)));
        float e = 0.0f, peak = 0.0f;
        for (int i = 0; i < s.length(); ++i)
        {
            const auto k = static_cast<std::size_t> (i);
            const float x = std::max (std::abs (s.left[k]), s.isStereo() ? std::abs (s.right[k]) : 0.0f);
            e += (x - e) * (x > e ? a : r);
            l.envelope[k] = e;
            peak = std::max (peak, e);
        }
        if (peak > 0.0f)
            for (auto& v : l.envelope)
                v /= peak;
    }
    urn.setSize (static_cast<int> (loaded.size()));
    current.store (0, std::memory_order_relaxed);
}

std::string SamplerBlock::currentFile (int slot) const
{
    return slot == 0 && folder && ! missing ? loaded[static_cast<std::size_t> (getCurrent())].name : std::string();
}

void SamplerBlock::prepare (double sampleRate, int maxBlockSize)
{
    sr = sampleRate;
    load (filePath ("sample"));
    level.prepare (sampleRate, 20.0f);
    const auto m = static_cast<std::size_t> (std::max (1, maxBlockSize));
    sumL.assign (m, 0.0f);
    sumR.assign (m, 0.0f);
    sumEnv.assign (m, 0.0f);
    stealStep = static_cast<float> (1.0 / std::max (1.0, stealSeconds * sampleRate));
    chokeStep = static_cast<float> (1.0 / std::max (1.0, chokeSeconds * sampleRate));
    reset();
}

void SamplerBlock::reset() noexcept
{
    for (auto& v : voices)
        v = {};
    level.reset (dbToGainOrOff (getParam (levelDb)));
    pressed = randomizePressed = false;
    lastHit = 0.0;
    tracker.reset();
    // The sample drawn and the urn stay: coming back from bypass doesn't change the sound
}

float SamplerBlock::tailEstimateSeconds() const
{
    double longest = 0.0;
    for (const auto& l : loaded)
        longest = std::max (longest, static_cast<double> (l.sample.length()) / l.sample.rate);
    return static_cast<float> (std::clamp (longest * 2.0 + 0.05, 0.1, 12.0));  // tuned down an octave: twice as long
}

void SamplerBlock::trigger (double offset) noexcept
{
    // Retrigger: the sounding hits fade out (3 ms) from the new hit's first sample
    if (static_cast<int> (std::lround (getParam (mode))) == retrigger)
        for (auto& v : voices)
            if (v.on && ! v.releasing)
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

    Voice& v = *slot;
    v.sample = getCurrent();
    const auto& sample = loaded[static_cast<std::size_t> (v.sample)].sample;
    const float panAmount = std::clamp (getParam (pan) * 0.01f, -1.0f, 1.0f);
    v.on = true;
    v.releasing = false;
    v.fade = 1.0f;
    v.start = offset + lead;  // the interpolator's lead-in fits before the sample's first frame
    v.inc = sample.rate / sr * std::exp2 (static_cast<double> (getParam (tune)) / 12.0);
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

void SamplerBlock::renderVoice (Voice& v, float* l, float* r, float* env, int n) noexcept
{
    const auto& from = loaded[static_cast<std::size_t> (v.sample)];
    const auto& s = from.sample;
    const int len = s.length();
    const float* xl = s.left.data();
    const float* xr = s.isStereo() ? s.right.data() : xl;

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
        const auto k = static_cast<int> (std::max (0.0, pos));
        env[i] += (k < len ? from.envelope[static_cast<std::size_t> (k)] : 0.0f) * g;
    }
    v.start -= static_cast<double> (n);
    v.releaseStart -= static_cast<double> (n);
}

void SamplerBlock::process (AudioPorts& audio, ControlPorts& control, int n) noexcept
{
    tracker.begin (*control.tempo, sr, n);
    const double start = tracker.beatAt (0.0);
    const double bps = tracker.beatsPerSample();
    const double end = start + static_cast<double> (n) * bps;
    const bool bypassed = getParam (numBlockParams() + EffectNode::bypass) >= 0.5f;

    // The draw comes before the hits: one button on both plays a new sample each press
    const bool draw = getParam (randomize) >= 0.5f;
    if (draw && ! randomizePressed)
    {
        urn.stir (std::bit_cast<std::uint64_t> (start));  // when it was pressed: unpredictable live, the same on replay
        current.store (std::max (0, urn.draw()), std::memory_order_relaxed);
    }
    randomizePressed = draw;

    // Hits: a press at once; while held, every roll line at least half a step after the last hit
    const bool down = getParam (pad) >= 0.5f;
    if (down && ! pressed && ! bypassed)
    {
        trigger (0.0);
        lastHit = start;
    }
    pressed = down;
    const int length = static_cast<int> (std::lround (getParam (roll)));
    const double step = length >= rollOff ? 0.0 : subdivisionBeats (length, tracker.beatsPerBar());
    if (down && ! bypassed && step > 0.0 && bps > 0.0)
        for (auto k = static_cast<std::int64_t> (std::ceil ((start - 1.0e-9) / step));; ++k)
        {
            const double line = static_cast<double> (k) * step;
            if (line >= end)
                break;
            if (line - lastHit >= 0.5 * step || line < lastHit - 1.0e-9)  // (a jump back: hit)
            {
                trigger (std::max (0.0, (line - start) / bps));
                lastHit = line;
            }
        }

    if (audio.numOutputs < 1)
        return;
    auto& out = *audio.outputs[0];
    float* outL = out.channel (0);
    float* outR = out.getNumChannels() > 1 ? out.channel (1) : nullptr;
    float* envOut = audio.numOutputs > 1 ? audio.outputs[1]->channel (0) : nullptr;

    std::fill_n (sumL.data(), n, 0.0f);
    std::fill_n (sumR.data(), n, 0.0f);
    std::fill_n (sumEnv.data(), n, 0.0f);
    for (auto& v : voices)
        if (v.on)
            renderVoice (v, sumL.data(), sumR.data(), sumEnv.data(), n);

    level.setTarget (dbToGainOrOff (getParam (levelDb)));
    for (int i = 0; i < n; ++i)
    {
        const float g = level.next();
        const auto k = static_cast<std::size_t> (i);
        outL[i] = (outR != nullptr ? sumL[k] : 0.5f * (sumL[k] + sumR[k])) * g;
        if (outR != nullptr)
            outR[i] = sumR[k] * g;
        if (envOut != nullptr)
            envOut[i] = std::clamp (sumEnv[k] * std::min (1.0f, g), 0.0f, 1.0f);
    }
}

} // namespace tubarig
