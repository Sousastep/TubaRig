// SPDX-License-Identifier: GPL-2.0-or-later
// Tempo sync for effects and bindings (PLAN_TEMPO §1.4, §1.4.1): a block's beat position per
// sample, synced LFO phase with Max/MSP rate~'s sync modes, and synced rates.
#pragma once

#include "engine/core/Params.h"
#include "engine/core/Subdivision.h"
#include "engine/core/Tempo.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace tubarig::tempo
{

inline double frac (double x) noexcept { return x - std::floor (x); }

/** A block's beat position, per sample. While the engine clock runs it is the clock's
    position (`beatAtBlockStart + i * beatsPerSample`, never accumulated, so it stays locked
    indefinitely). While the transport is stopped (or outside the engine, where
    beatsPerSample is 0) it runs on at the current tempo from where it was, so tempo-locked
    motion never freezes; when the clock runs again its position takes over. */
class BeatTracker
{
public:
    void reset() noexcept
    {
        start = end = bps = 0.0;
        started = false;
    }

    /** Once per block, before the samples. */
    void begin (const TempoContext& t, double sampleRate, int numSamples) noexcept
    {
        context = &t;
        if (t.beatsPerSample > 0.0)
        {
            start = t.beatAtBlockStart;
            bps = t.beatsPerSample;
        }
        else
        {
            start = started ? end : t.beatAtBlockStart;
            bps = sampleRate > 0.0 ? t.bpm / (60.0 * sampleRate) : 0.0;
        }
        end = start + static_cast<double> (numSamples) * bps;
        started = true;
    }

    double beatAt (double i) const noexcept { return start + i * bps; }
    double barPhaseAt (double i) const noexcept { return frac (beatAt (i) / beatsPerBar()); }
    double beatsPerSample() const noexcept { return bps; }
    double beatsPerBar() const noexcept { return context->beatsPerBar > 0.0 ? context->beatsPerBar : 4.0; }
    const TempoContext& tempo() const noexcept { return *context; }

private:
    const TempoContext* context = &noTempo;
    double start = 0.0, end = 0.0, bps = 0.0;
    bool started = false;
};

/** The params a synced block adds (role-tagged, so variant swaps keep them): `sync` Free|Sync
    (default Free: the block runs exactly as before), `subdiv` over the whole table (default
    1/4), and for LFOs `sync_mode` Off|Lock|Cycle (default Off). */
inline ParamSpec syncParam()
{
    ParamSpec p { "sync", "Sync", 0.0f, 1.0f, 0.0f, Taper::integer, "", SmoothMode::none, 20.0f, "sync" };
    p.choices = "Free|Sync";
    return p;
}

inline ParamSpec subdivParam (int def = subdivQuarter)
{
    ParamSpec p { "subdiv", "Subdivision", 0.0f, static_cast<float> (numSubdivisions - 1), static_cast<float> (def),
                  Taper::integer, "", SmoothMode::none, 20.0f, "subdiv" };
    p.choices = subdivisionChoices;
    return p;
}

inline ParamSpec syncModeParam()
{
    ParamSpec p { "sync_mode", "Sync mode", 0.0f, 2.0f, 0.0f, Taper::integer, "", SmoothMode::none, 20.0f, "sync_mode" };
    p.choices = "Off|Lock|Cycle";
    return p;
}

/** Synced rates: the free rate, or one cycle per subdivision at the context's tempo. */
inline double rateHz (bool sync, double freeHz, int subdiv, const TempoContext& t) noexcept
{
    return sync ? subdivisionHz (subdiv, t.bpm, t.beatsPerBar) : freeHz;
}

/** A synced time (8e): the free value, or the subdivision's length at the context's tempo,
    clamped to the block's range (ms). */
inline double syncedMs (bool sync, double freeMs, int subdiv, const TempoContext& t, double lo, double hi) noexcept
{
    return std::clamp (sync ? subdivisionMs (subdiv, t.bpm, t.beatsPerBar) : freeMs, lo, hi);
}

/** The tempo a synced block last ran at (audio thread), for tailEstimateSeconds() on the
    compile thread. Relaxed atomics; 120 BPM 4/4 until the first block. */
class TempoMemo
{
public:
    void store (const TempoContext& t) noexcept
    {
        bpm.store (t.bpm, std::memory_order_relaxed);
        bpb.store (t.beatsPerBar > 0.0 ? t.beatsPerBar : 4.0, std::memory_order_relaxed);
    }

    /** The context it last saw (bpm and beatsPerBar only). */
    TempoContext context() const noexcept
    {
        TempoContext t;
        t.bpm = bpm.load (std::memory_order_relaxed);
        t.beatsPerBar = bpb.load (std::memory_order_relaxed);
        return t;
    }

private:
    std::atomic<double> bpm { 120.0 }, bpb { 4.0 };
};

/** Synced phase with Max/MSP rate~'s sync modes (PLAN_TEMPO §1.4.1). The cycle position is
    (beat - origin) / L + delta, where L is the subdivision in beats; delta is 0 while in
    phase. A change of L (a live subdiv or metre change):
    - off: the phase carries on at the new rate (no jump), out of phase from then on;
    - lock: jumps to the in-phase position at once;
    - cycle: like off, then back in phase at the next bar line.
    Tempo changes never jump (the beat position is continuous). A (re)start (the first block,
    a transport jump (generation), or restart()) puts beat `origin` at phase 0.

    Call begin() once per block (or binding tick), then advance (i) before reading
    position() at sample i (a cycle resync lands on the bar line's sample). A block-rate
    reader that only reads sample 0 gets the resync on the next block. */
class SyncedPhase
{
public:
    enum Mode { off = 0, lock = 1, cycle = 2 };

    void reset() noexcept
    {
        started = snapPending = false;
        snapSample = -1;
        origin = delta = 0.0;
        lastL = 1.0;
    }

    /** `restart`: in phase from `restartBeat` (a retrigger at the block start); otherwise from
        beat 0 on the first block and after a transport jump. */
    void begin (double beatAtStart, double L, int mode, int barSample, std::uint64_t generation,
                bool restart = false, double restartBeat = 0.0) noexcept
    {
        if (L <= 0.0)
            L = 1.0;
        if (restart || ! started || generation != gen)
        {
            origin = restart ? restartBeat : 0.0;
            delta = 0.0;
            snapPending = false;
            snapSample = -1;
        }
        else if (L != lastL)
        {
            if (mode == lock)
                delta = 0.0;
            else
            {
                // The phase stays where it is, at the new rate
                const double rel = beatAtStart - origin;
                delta = frac (rel / lastL + delta - rel / L);
                snapPending = mode == cycle;
                snapSample = -1;
            }
        }
        if (mode != cycle)
        {
            if (mode == lock)
                delta = 0.0;
            snapPending = false;
            snapSample = -1;
        }
        // A bar line inside the previous block that wasn't read up to: in phase from here
        if (snapSample >= 0)
        {
            delta = 0.0;
            snapSample = -1;
        }
        if (snapPending && barSample >= 0)
        {
            snapSample = barSample;
            snapPending = false;
        }
        lastL = L;
        gen = generation;
        started = true;
    }

    /** Before reading sample i of the block. */
    void advance (int i) noexcept
    {
        if (snapSample >= 0 && i >= snapSample)
        {
            delta = 0.0;
            snapSample = -1;
        }
    }

    /** In phase from this beat on (a retrigger inside the block). */
    void restart (double beat) noexcept
    {
        origin = beat;
        delta = 0.0;
        snapPending = false;
        snapSample = -1;
    }

    /** The cycle position (not wrapped) at this beat. */
    double position (double beat) const noexcept { return (beat - origin) / lastL + delta; }

    bool inPhase() const noexcept { return delta == 0.0 && ! snapPending && snapSample < 0; }

private:
    double origin = 0.0, delta = 0.0, lastL = 1.0;
    std::uint64_t gen = 0;
    int snapSample = -1;
    bool started = false, snapPending = false;
};

} // namespace tubarig::tempo
