// SPDX-License-Identifier: GPL-2.0-or-later
// Shared by the Filter family's lowpasses (JB LPF, Dual-SVF, OTA, Sallen-Key): Bass suck and
// Res comp (the human's design, 2026-12-08; from jb.lpf.gendsp).
#pragma once

#include "engine/core/Params.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <vector>

namespace tubarig::lowpass
{

/** 7th-degree (C3) smoothstep. */
inline double smootheststep (double x) noexcept
{
    x = std::clamp (x, 0.0, 1.0);
    return x * x * x * x * (x * (x * (-20.0 * x + 70.0) - 84.0) + 35.0);
}

/** Bass suck's share of the resonance to remove at cutoff fc: 0 at >= 400 Hz, 1 at <= 100 Hz,
    smootheststep between, times suck (0..1). */
inline double bassSuck (double fc, double suck) noexcept
{
    const double t = (400.0 - std::clamp (fc, 100.0, 400.0)) / 300.0;
    return smootheststep (t) * std::clamp (suck, 0.0, 1.0);
}

/** A one-pole after a linear smoother, rounding its corners: a big level change driven by
    Comp source then starts and ends without a slope corner (a click on low notes). */
struct CornerRounder
{
    double y = 0.0, coeff = 1.0;

    void prepare (double sampleRate, double ms) noexcept { coeff = 1.0 - std::exp (-1.0 / (ms * 0.001 * sampleRate)); }
    void reset (double value) noexcept { y = value; }
    double next (double x) noexcept
    {
        y += (x - y) * coeff;
        if (std::abs (x - y) < 1.0e-9)
            y = x;  // land exactly, so "at rest" tests (== 0, == 1) hold
        return y;
    }
};

/** Res comp as an output gain in dB, for a filter whose (raw, linear) passband is
    passbandLossDb down and whose highest point is peakDb: comp 0 puts the passband back at
    unity, comp 1 puts the peak at 0 dB, a straight dB blend between. */
inline double resCompDb (double passbandLossDb, double peakDb, double comp) noexcept
{
    return (1.0 - comp) * passbandLossDb - comp * peakDb;
}

/** Where a lowpass's cutoff starts from, before Env amount and Mod depth move it (the human's
    design, 2026-12-27), and the envelope Env amount reads.
    - Pitch track 0..1 blends, in octaves, from the Cutoff knob to the note plus Track offset:
      at 1 the cutoff is note x 2^offset, at 0.5 it moves half an octave per octave played.
      At 0 it is exactly the knob.
    - The note (EffectNode: the pitch inlet's, else the engine's) glides in log frequency with
      time constant Glide. Before the first note there is only the knob.
    - The envelope is the env inlet while it is wired, else the engine's playing level. */
class CutoffSource
{
public:
    void prepare (double sampleRate) noexcept
    {
        sr = sampleRate;
        for (auto* s : { &track, &offset, &present, &wired })
            s->prepare (sr, 20.0f);
    }

    void reset (float trackPct, float offsetOct) noexcept
    {
        track.reset (trackPct * 0.01f);
        offset.reset (offsetOct);
        started = haveNote = false;
        lastEnv = noteLog = 0.0;
    }

    /** engineEnv: the playing level, 0..1. envIn: the env inlet's samples, or null if unwired. */
    void begin (float trackPct, float offsetOct, float glideMs, float pitchHz, double engineEnv, const float* envIn, int n) noexcept
    {
        track.setTarget (trackPct * 0.01f);
        offset.setTarget (offsetOct);
        glide = 1.0 - std::exp (-1.0 / (std::max (static_cast<double> (glideMs), minGlideMs) * 0.001 * sr));
        if (pitchHz > 0.0f)
        {
            noteTarget = std::log (static_cast<double> (pitchHz));
            if (! haveNote)
                noteLog = noteTarget;
            haveNote = true;
        }
        const float p = haveNote ? 1.0f : 0.0f, w = envIn != nullptr ? 1.0f : 0.0f;
        if (! started)
        {
            present.reset (p);
            wired.reset (w);
            started = true;
        }
        present.setTarget (p);
        wired.setTarget (w);  // a cord added or removed while playing: a short fade
        inlet = envIn;
        env = engineEnv;
        envStep = (engineEnv - lastEnv) / static_cast<double> (std::max (1, n));  // per block: glide across it
    }

    /** Once per sample: log of the cutoff to start from, given the (smoothed) log of the knob. */
    double nextLog (double knobLog) noexcept
    {
        noteLog += (noteTarget - noteLog) * glide;
        const double amount = static_cast<double> (track.next()) * static_cast<double> (present.next());
        const double octaves = static_cast<double> (offset.next());
        return amount > 0.0 ? knobLog + amount * (noteLog + octaves * 0.69314718055994531 - knobLog) : knobLog;
    }

    /** Once per sample: the envelope, 0..1. */
    double envelopeAt (int i) noexcept
    {
        const double e = lastEnv + envStep * static_cast<double> (i + 1);
        const double w = static_cast<double> (wired.next());
        const double x = inlet != nullptr ? static_cast<double> (std::clamp (inlet[i], 0.0f, 1.0f)) : 0.0;
        return w > 0.0 ? e + (x - e) * w : e;
    }

    void end() noexcept { lastEnv = env; }

private:
    static constexpr double minGlideMs = 5.0;  // the pitch moves in block steps: 0 ms must not click

    double sr = 48000.0, glide = 1.0, noteLog = 0.0, noteTarget = 0.0, env = 0.0, lastEnv = 0.0, envStep = 0.0;
    const float* inlet = nullptr;
    bool haveNote = false, started = false;
    LinearSmoother track, offset, present, wired;
};

/** The three params CutoffSource reads, listed after Cutoff in every Filter variant. */
inline void addTrackingParams (std::vector<ParamSpec>& params)
{
    const ParamSpec specs[] = {
        { "pitch_track", "Pitch track", 0.0f, 100.0f, 0.0f, Taper::linear, "%", SmoothMode::linear, 20.0f, "pitch_track" },
        { "track_offset", "Track offset", -2.0f, 6.0f, 1.0f, Taper::linear, "oct", SmoothMode::linear, 20.0f, "track_offset" },
        { "glide_ms", "Glide", 0.0f, 500.0f, 20.0f, Taper::linear, "ms", SmoothMode::linear, 20.0f, "glide" },
    };
    params.insert (params.begin() + 1, std::begin (specs), std::end (specs));
}

} // namespace tubarig::lowpass
