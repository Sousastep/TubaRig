// SPDX-License-Identifier: GPL-2.0-or-later
#include "ModulatorBlocks.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace tubarig
{

namespace
{
constexpr double twoPi = 6.283185307179586;
double onePole (double ms, double sampleRate) { return 1.0 - std::exp (-1.0 / (std::max (1.0e-3, ms) * 0.001 * sampleRate)); }

/** The tuba envelope as 0..1 over -60..0 dBFS. */
double envNorm (double e) { return std::clamp ((20.0 * std::log10 (e + 1.0e-9) + 60.0) / 60.0, 0.0, 1.0); }
} // namespace

//==============================================================================
BlockInfo LfoBlock::info() const
{
    BlockInfo b;
    b.type = "LFO";
    b.variant = "Classic";
    b.outputs = { PortSpec::modulation ("out") };
    const auto lin = SmoothMode::linear, mul = SmoothMode::multiplicative;
    b.params = {
        { "rate_hz", "Rate", 0.05f, 40.0f, 2.0f, Taper::logarithmic, "Hz", mul, 20.0f, "rate" },
        { "shape", "Shape", 0.0f, static_cast<float> (numShapes - 1), 0.0f, Taper::integer, "", lin, 20.0f, "shape" },
        { "skew", "Skew", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "skew" },
        { "phase", "Phase", 0.0f, 360.0f, 0.0f, Taper::linear, "deg", lin, 20.0f, "phase" },
        { "retrigger", "Retrigger", 0.0f, 4.0f, 0.0f, Taper::integer, "", lin, 20.0f, "retrigger" },
        tempo::retrigGridParam(),
        tempo::syncParam(),
        tempo::subdivParam(),
        tempo::syncModeParam(),
        { "smooth", "Smooth", 0.0f, 100.0f, 25.0f, Taper::linear, "%", SmoothMode::none, 20.0f, "smooth" },
    };
    b.params[shape].choices = "Sine|Tri|Saw Down|Saw Up|Square|S&H";
    b.params[retrigger].choices = "Off|Every|Once|Onset|Play start";
    b.tailPolicy = TailPolicy::crossfade;
    return b;
}

void LfoBlock::prepare (double sampleRate, int)
{
    sr = sampleRate;
    rateCoeff = onePole (20.0, sr);
    output.prepare (sr);
    for (auto* s : { &phaseSmooth, &skewSmooth })
        s->prepare (sr, 20.0f);
    reset();
}

void LfoBlock::reset() noexcept
{
    cycle = 0.0;
    rate = static_cast<double> (getParam (rateHz));
    phaseSmooth.reset (getParam (phase) / 360.0f);
    skewSmooth.reset (getParam (skew) * 0.01f);
    held = 0.5f;
    lastShape = lastSubdiv = lastSync = lastSyncMode = -1;
    wasPlaying = wasSynced = false;
    lastWhole = 0.0;
    beats.reset();
    phaser.reset();
    retrigLines.reset (gridMode (static_cast<int> (getParam (retrigger))));
    rng = 0x9e3779b9u;
    output.setSmooth (static_cast<double> (getParam (smooth)));
    output.reset (std::clamp (static_cast<double> (wave (static_cast<int> (getParam (shape)), phaseSmooth.getCurrent(), skewSmooth.getCurrent(), held)),
                              0.0, 1.0));
}

float LfoBlock::nextRandom() noexcept
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return static_cast<float> (rng >> 8) / 16777216.0f;
}

float LfoBlock::wave (int s, float p, float sk, float h) noexcept
{
    // Skew: the first half of the cycle takes `sk` of it (0.5 = symmetric)
    sk = std::clamp (sk, 0.01f, 0.99f);
    const float q = p < sk ? 0.5f * p / sk : 0.5f + 0.5f * (p - sk) / (1.0f - sk);
    switch (s)
    {
        case sine: return 0.5f - 0.5f * std::cos (static_cast<float> (twoPi) * q);
        case triangle: return q < 0.5f ? 2.0f * q : 2.0f - 2.0f * q;
        case sawDown: return 1.0f - q;
        case sawUp: return q;
        case square: return q < 0.5f ? 1.0f : 0.0f;
        case sampleHold: return h;
        default: return 0.0f;
    }
}

void LfoBlock::process (AudioPorts& audio, ControlPorts& control, int n) noexcept
{
    if (audio.numOutputs == 0)
        return;
    const auto& a = *control.analysis;
    const double targetRate = static_cast<double> (getParam (rateHz));
    const int sh = std::clamp (static_cast<int> (getParam (shape)), 0, numShapes - 1);
    const int retrig = static_cast<int> (getParam (retrigger));
    phaseSmooth.setTarget (getParam (phase) / 360.0f);
    skewSmooth.setTarget (getParam (skew) * 0.01f);
    output.setSmooth (static_cast<double> (getParam (smooth)));

    // A change that can move the phase or the wave at once: de-click it (the first block after
    // reset() only records the settings)
    const int sub = static_cast<int> (getParam (subdiv)), syn = getParam (sync) >= 0.5f ? 1 : 0;
    const int mode = static_cast<int> (getParam (syncMode));
    if (lastShape >= 0 && (sh != lastShape || sub != lastSubdiv || syn != lastSync || mode != lastSyncMode))
        output.trigger();
    lastShape = sh;
    lastSubdiv = sub;
    lastSync = syn;
    lastSyncMode = mode;

    const auto& t = *control.tempo;
    beats.begin (t, sr, n);
    double lineBeat = 0.0;
    const int lineAt = retrigLines.find (beats, gridMode (retrig), std::clamp (static_cast<int> (getParam (retrigGrid)), 0, 2), n, lineBeat);
    int restartAt = lineAt;
    if (retrig == retriggerOnset)
        restartAt = a.onset;
    else if (retrig == retriggerPlay && a.isPlaying && ! wasPlaying)
        restartAt = 0;
    const bool onLine = restartAt >= 0 && restartAt == lineAt;
    wasPlaying = a.isPlaying;

    // Synced: in phase with the grid from beat 0 when sync turns on (or the first block)
    const bool synced = getParam (sync) >= 0.5f;
    if (synced)
    {
        const double L = subdivisionBeats (static_cast<int> (getParam (subdiv)), beats.beatsPerBar());
        phaser.begin (beats.beatAt (0.0), L, static_cast<int> (getParam (syncMode)), t.barSample, t.generation, ! wasSynced, 0.0);
        if (! wasSynced)
            lastWhole = std::floor (phaser.position (beats.beatAt (0.0)));
    }
    wasSynced = synced;

    float* o = audio.outputs[0]->channel (0);
    for (int i = 0; i < n; ++i)
    {
        double pos = cycle;
        if (synced)
        {
            const double beat = beats.beatAt (static_cast<double> (i));
            phaser.advance (i);
            if (i == restartAt)
            {
                phaser.restart (onLine ? lineBeat : beat);
                lastWhole = 0.0;
                held = nextRandom();
                output.trigger();
            }
            pos = phaser.position (beat);
            const double whole = std::floor (pos);
            if (whole != lastWhole)
            {
                lastWhole = whole;
                held = nextRandom();
                if (sh == sampleHold)
                    output.trigger();
            }
            pos -= whole;
        }
        else if (i == restartAt)
        {
            // On a grid line, the part of a sample since the line
            const double bps = beats.beatsPerSample();
            cycle = pos = onLine && bps > 0.0 ? std::clamp ((beats.beatAt (static_cast<double> (i)) - lineBeat) / bps, 0.0, 1.0) * rate / sr : 0.0;
            held = nextRandom();
            output.trigger();
        }
        rate += (targetRate - rate) * rateCoeff;

        double p = pos + static_cast<double> (phaseSmooth.next());
        p -= std::floor (p);
        const float w = wave (sh, static_cast<float> (p), skewSmooth.next(), held);
        o[i] = static_cast<float> (output.process (std::clamp (static_cast<double> (w), 0.0, 1.0)));

        if (synced)
            continue;
        cycle += rate / sr;
        if (cycle >= 1.0)
        {
            cycle -= std::floor (cycle);
            held = nextRandom();
            if (sh == sampleHold)
                output.trigger();
        }
    }
}

//==============================================================================
BlockInfo EnvelopeFollowerBlock::info() const
{
    BlockInfo b;
    b.type = "Env Follower";
    b.inputs = { { "side", PortSpec::autoChannels } };
    b.outputs = { PortSpec::modulation ("out") };
    const auto lin = SmoothMode::linear, mul = SmoothMode::multiplicative;
    b.params = {
        { "attack_ms", "Attack", 0.1f, 500.0f, 10.0f, Taper::logarithmic, "ms", mul, 20.0f, "attack" },
        { "release_ms", "Release", 1.0f, 5000.0f, 150.0f, Taper::logarithmic, "ms", mul, 20.0f, "release" },
        { "gain_db", "Gain", -24.0f, 36.0f, 0.0f, Taper::decibels, "dB", lin, 20.0f, "gain" },
        { "curve", "Curve", 0.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 20.0f, "curve" },
        { "invert", "Invert", 0.0f, 1.0f, 0.0f, Taper::toggle, "", lin, 20.0f, "invert" },
    };
    b.tailPolicy = TailPolicy::crossfade;
    return b;
}

void EnvelopeFollowerBlock::prepare (double sampleRate, int)
{
    sr = sampleRate;
    for (auto* s : { &gainSmooth, &curveSmooth, &invertSmooth, &sourceSmooth })
        s->prepare (sr, 20.0f);
    reset();
}

void EnvelopeFollowerBlock::reset() noexcept
{
    env = lastTuba = 0.0;
    gainSmooth.reset (dbToGain (getParam (gainDb)));
    curveSmooth.reset (getParam (curve) * 0.01f);
    invertSmooth.reset (getParam (invert) >= 0.5f ? 1.0f : 0.0f);
    started = false;
}

void EnvelopeFollowerBlock::process (AudioPorts& audio, ControlPorts& control, int n) noexcept
{
    if (audio.numOutputs == 0)
        return;
    const double attack = onePole (static_cast<double> (getParam (attackMs)), sr);
    const double release = onePole (static_cast<double> (getParam (releaseMs)), sr);
    gainSmooth.setTarget (dbToGain (getParam (gainDb)));
    curveSmooth.setTarget (getParam (curve) * 0.01f);
    invertSmooth.setTarget (getParam (invert) >= 0.5f ? 1.0f : 0.0f);
    const float followsSide = audio.numInputs > 0 && audio.connected[0] ? 1.0f : 0.0f;
    if (! std::exchange (started, true))
        sourceSmooth.reset (followsSide);
    sourceSmooth.setTarget (followsSide);  // a cord added or removed while playing: a short fade

    // The analysis envelope is per block: glide across it from the last block's value
    const double tuba = static_cast<double> (control.analysis->envelope);
    const double tubaStep = (tuba - lastTuba) / static_cast<double> (std::max (1, n));
    const ChannelBuffer* side = audio.numInputs > 0 ? audio.inputs[0] : nullptr;
    const int sideChannels = side != nullptr ? side->getNumChannels() : 0;

    float* o = audio.outputs[0]->channel (0);
    for (int i = 0; i < n; ++i)
    {
        double sc = 0.0;
        for (int ch = 0; ch < sideChannels; ++ch)
            sc = std::max (sc, static_cast<double> (std::abs (side->channel (ch)[i])));
        const double tubaNow = lastTuba + tubaStep * static_cast<double> (i + 1);
        const double s = static_cast<double> (sourceSmooth.next());
        const double x = tubaNow + (sc - tubaNow) * s;
        env += (x - env) * (x > env ? attack : release);

        const double e = env * static_cast<double> (gainSmooth.next());
        const double linear = std::min (e, 1.0);
        const double c = static_cast<double> (curveSmooth.next());
        const double v = linear + (envNorm (e) - linear) * c;
        const double inv = static_cast<double> (invertSmooth.next());
        o[i] = static_cast<float> (std::clamp (v + (1.0 - 2.0 * v) * inv, 0.0, 1.0));
    }
    lastTuba = tuba;
}

} // namespace tubarig
