// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/Realtime.h"
#include "engine/core/Tempo.h"

#include <array>
#include <cstdint>

namespace tubarig
{

/** The sample-accurate tempo clock (PLAN_TEMPO §1.1), owned by the Engine beside the tuba
    analyser and handed out per chunk as a TempoContext.

    Position: the beat at a sample s is `anchorBeat + (s - anchorSample) * beatsPerSample`,
    computed from the integer sample counter each chunk (re-anchored only when the tempo or
    phase changes). Nothing is accumulated, so the clock never drifts from `t * bpm / 60`
    however long it runs and whatever the block size; every block that derives its phase from
    the context's `beatAtBlockStart + i * beatsPerSample` stays locked to it.

    Beat and bar starts: beat k starts at the first sample whose position is >= k (within
    1e-9 beats, so exact ties land on their sample; bar = k a
    multiple of beatsPerBar). The transport start and every phase jump onto a beat count as
    one, so beat 1 fires on sample 0 after play().

    Threading: prepare() with audio stopped; everything else on the audio thread (or on
    whichever single thread owns a clock outside the engine). No allocation, locks or clocks. */
class TempoClock
{
public:
    static constexpr int maxTaps = 4;  // rolling average over the last 2..4 taps (1..3 intervals)

    /** Resets the position to beat 0 (bar 1) and clears the taps; keeps tempo, metre and swing. */
    void prepare (double sampleRate) noexcept;

    void apply (const TempoCommand& command) noexcept;

    void setBpm (double bpm) noexcept;
    void setBeatsPerBar (int beats) noexcept;
    void setSwing (double amount) noexcept;
    /** A tap at the next sample. Two or more taps within the timeout set the tempo from their
        average interval (the last maxTaps), and the phase so that the first tap of the run was
        beat 1 of a bar and each tap since falls on the following beat. */
    void tap() noexcept;
    void setTapTimeout (double seconds) noexcept;
    void play() noexcept;
    void stop() noexcept;
    void togglePlay() noexcept { playing ? stop() : play(); }
    /** The next sample becomes beat 1 of a bar (the next bar line, so the count never goes back). */
    void alignBeatOne() noexcept;
    void setLinkEnabled (bool enabled) noexcept { linkEnabled = enabled; }
    /** Locked to an active Ableton Link session (LinkBridge, 8f): shown in the contexts. */
    void setLinkActive (bool active) noexcept;
    bool isLinkActive() const noexcept { return linkActive; }
    /** The next sample is at this beat position (>= 0): a phase jump (bumps the generation). A
        whole-number position starts that beat on the next sample. */
    void setBeatPosition (double beat) noexcept;

    /** Follows an external timeline (Ableton Link, through LinkBridge): from the next sample the
        position is `beat` at the tempo `bpm` (clamped, shown), moving at `rateBpm` (the
        timeline's actual rate: Link counts whole microseconds per beat), and the transport runs
        if `run`.
        - Running and within jumpBeats of where the clock would have been: a silent correction
          (no generation bump, no beat start fires twice).
        - Running and further away: a phase jump (generation bump; a whole-number `beat` starts
          that beat on the next sample).
        - Starting: like play(), but at `beat` (which may be a little below 0: a count-in whose
          beat 0 then starts on its own sample).
        - Not running: stops (the position freezes) and only the tempo follows. */
    void follow (double beat, double bpm, double rateBpm, bool run, double jumpBeats) noexcept;

    /** The context for the next n samples (n >= 1), then moves on by n. */
    TempoContext advance (int n) noexcept;

    /** The context advance (n) would return, without moving on (the bindings' view of a device
        block, before its chunks run). */
    TempoContext peek (int n) const noexcept;

    double getBpm() const noexcept { return bpm; }
    int getBeatsPerBar() const noexcept { return beatsPerBar; }
    double getSwing() const noexcept { return swing; }
    bool isPlaying() const noexcept { return playing; }
    double getBeatsPerSample() const noexcept { return beatsPerSample; }
    std::uint64_t getGeneration() const noexcept { return generation; }
    std::int64_t getSampleCount() const noexcept { return sampleCount; }
    /** The beat position at the next sample. */
    double getBeatPosition() const noexcept { return positionAt (sampleCount); }

    /** For the UI, as of the next sample. */
    TempoSnapshot snapshot() const noexcept;

    /** Everything the clock holds, so a take (PLAN_CAPTURE §2) can put a clock back exactly
        where it was: restoring a state and running the same commands gives the same contexts,
        sample for sample. Trivially copyable. */
    struct State
    {
        double sampleRate = 48000.0, bpm = defaultBpm;
        std::int32_t beatsPerBar = 4;
        double swing = 0.0;
        bool playing = true, linkEnabled = false, linkActive = false;
        double beatsPerSample = 0.0;
        std::int64_t sampleCount = 0, anchorSample = 0;
        double anchorBeat = 0.0, lastPosition = 0.0;
        std::uint64_t generation = 0;
        std::array<std::int64_t, maxTaps> taps {};
        std::int32_t numTaps = 0, runTaps = 0;
        double runFirstBeat = 0.0;
        std::int64_t tapTimeoutSamples = 96000;
        double tapTimeoutSeconds = 2.0;

        bool operator== (const State&) const noexcept = default;
    };
    State getState() const noexcept;
    void setState (const State& state) noexcept;

private:
    double positionAt (std::int64_t s) const noexcept
    {
        return playing ? anchorBeat + static_cast<double> (s - anchorSample) * beatsPerSample : anchorBeat;
    }
    void reanchor() noexcept;
    void jumpTo (double beat) noexcept;
    void updateRate() noexcept;
    /** Offset in [0, n) of the first sample where a multiple of `unit` starts, else -1. */
    int findStart (double unit, std::int64_t s0, int n, double lastSamplePos) const noexcept;

    double sampleRate = 48000.0;
    double bpm = defaultBpm;
    int beatsPerBar = 4;
    double swing = 0.0;
    bool playing = true;
    bool linkEnabled = false;
    bool linkActive = false;
    double beatsPerSample = defaultBpm / (60.0 * 48000.0);

    std::int64_t sampleCount = 0;   // samples since prepare()
    std::int64_t anchorSample = 0;  // position = anchorBeat at this sample
    double anchorBeat = 0.0;
    double lastPosition = 0.0;      // position at the sample before sampleCount (beat starts are > this)
    std::uint64_t generation = 0;

    // Tap tempo
    std::array<std::int64_t, maxTaps> taps {};  // oldest first
    int numTaps = 0;              // in `taps`
    int runTaps = 0;              // taps in this run (since the timeout last reset it)
    double runFirstBeat = 0.0;    // the bar line the run's first tap became
    std::int64_t tapTimeoutSamples = 96000;
    double tapTimeoutSeconds = 2.0;
};

} // namespace tubarig
