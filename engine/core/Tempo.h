// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/io/SpscQueue.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace tubarig
{

/** The engine-wide tempo for one chunk (PLAN_TEMPO §1.2), handed to every block in
    ControlPorts::tempo like the 7b AnalysisContext. Computed by the Engine's TempoClock.

    A synced block derives its phase from `beatAtBlockStart + i * beatsPerSample` in double,
    never by accumulating its own increments, so every synced block stays locked to the clock
    (and to each other) indefinitely. */
struct TempoContext
{
    double bpm = 120.0;             // current tempo (20..300 BPM)
    double beatsPerBar = 4.0;       // time signature numerator (1..16)
    double beatAtBlockStart = 0.0;  // continuous beat position (since transport start) at sample 0 of this chunk
    double beatsPerSample = 0.0;    // bpm / (60 * sampleRate); 0 while stopped (and in noTempo: see beatsPerSampleAt())
    double swing = 0.0;             // 0..1 (0 = straight, 0.5 = triplet swing); applied by the blocks that swing
    bool playing = true;            // transport running
    bool linkActive = false;        // locked to an active Ableton Link session (8f)
    int beatSample = -1;            // sample offset [0, chunk) where a beat starts, else -1
    int barSample = -1;             // sample offset [0, chunk) where a bar (beat 1) starts, else -1
    std::uint64_t generation = 0;   // bumped on phase jumps (tap/align, transport restart)

    /** beatsPerSample, or (outside the engine, where it is 0 while playing) the tempo's rate at
        this sample rate. */
    double beatsPerSampleAt (double sampleRate) const noexcept
    {
        if (beatsPerSample > 0.0 || ! playing || sampleRate <= 0.0)
            return beatsPerSample;
        return bpm / (60.0 * sampleRate);
    }
};

/** No engine (a node run outside it): 120 BPM, 4/4, playing, at beat 0 — the 2 s bar the
    Milestone-7 ports ran on internally. */
inline constexpr TempoContext noTempo {};

/** Tempo range and defaults. */
inline constexpr double minBpm = 20.0, maxBpm = 300.0, defaultBpm = 120.0;
inline constexpr int minBeatsPerBar = 1, maxBeatsPerBar = 16;

/** A change to the clock, from the UI, presets or the app (→ audio thread). */
struct TempoCommand
{
    enum class Type : std::uint8_t
    {
        setBpm,          // value = BPM (clamped 20..300)
        setBeatsPerBar,  // value = numerator (1..16)
        setSwing,        // value = 0..1
        tap,             // a tap at the start of the next audio block
        play,            // start from beat 0 (bar 1) if stopped
        stop,            // freeze the beat position
        togglePlay,
        setLinkEnabled,  // value = 0/1; the snapshot flag (Engine::setLinkEnabled drives the LinkBridge)
        alignBeatOne,    // the next sample becomes beat 1 of a bar
        setBeatPosition  // value = beat position (>= 0) at the next sample (a phase jump; Tap Tempo binding)
    };

    Type type = Type::setBpm;
    double value = 0.0;
};

using TempoCommandQueue = SpscQueue<TempoCommand, 64>;

/** Tempo commands from the bindings (Tap Tempo, Transport): collected on the audio thread
    during a bindings tick, then applied by the Engine to its clock before the block's audio
    runs, so they take effect on sample 0 of the same block (PLAN_TEMPO §1.1). Fixed capacity;
    a command past it is dropped. */
struct TempoCommandSink
{
    static constexpr int capacity = 32;

    bool push (TempoCommand command) noexcept
    {
        if (count >= capacity)
            return false;
        commands[static_cast<std::size_t> (count++)] = command;
        return true;
    }

    void clear() noexcept { count = 0; }

    std::array<TempoCommand, capacity> commands {};
    int count = 0;
};

/** The tempo as the UI sees it (Engine::getTempoSnapshot()), as of the last audio block. */
struct TempoSnapshot
{
    double bpm = defaultBpm;
    int beatsPerBar = 4;
    double swing = 0.0;
    double beatPhase = 0.0;  // 0..1 within the current beat
    double barPhase = 0.0;   // 0..1 within the current bar
    bool playing = true;
    bool linkEnabled = false;
    int linkPeers = 0;
    std::int64_t beatCount = 0;  // whole beats since transport start
};

/** The tempo a Performance preset saves and applies when it loads (PLAN_TEMPO §1.8). */
struct TempoDefaults
{
    double bpm = 120.0;
    int beatsPerBar = 4;
    double swing = 0.0;
    bool linkEnabled = false;

    bool operator== (const TempoDefaults&) const = default;
};

} // namespace tubarig
