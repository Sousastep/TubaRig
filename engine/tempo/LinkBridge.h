// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/Realtime.h"
#include "engine/core/Tempo.h"
#include "engine/io/SpscQueue.h"
#include "engine/tempo/TempoClock.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <thread>

namespace tubarig
{

/** Ableton Link for the Engine's TempoClock (PLAN_TEMPO 8f, §1.6). Built on `ableton::Link`
    when TUBARIG_ENABLE_LINK is on; otherwise every call is a no-op and `available` is false.

    Created by the Engine only when Link is first enabled, so offline renders and the
    deterministic tests never open a Link session.

    Threads:
    - Non-audio threads: construction, setEnabled(), setStartStopSync(), getNumPeers(),
      setOutputLatencyMicros(), prepare() (audio stopped), the session helpers.
    - Audio thread (TUBARIG_NONBLOCKING): beginBlock() and lead(), each block.

    Bidirectional sync, per device block:
    1. Capture Link's session state (`captureAudioSessionState()`, realtime-safe) at the host
       time the block's first sample reaches the speakers: a sample-clock host time, slowly
       pulled to Link's clock, plus the device's output latency.
    2. Local changes this block (the UI's or the bindings' tap, BPM, phase, Play/Stop: `Leads`)
       are applied to that state, so the clock and Link agree from sample 0 of the same block.
    3. The clock follows the state: tempo, beat (Link's beat minus a whole number of bars,
       fixed when Link locks, so beat 1 stays where the session's bar starts) and, with
       start/stop sync, the transport. A local Play under Link waits (stopped) for the
       session's next bar line, then beat 1 starts on its own sample.

    Committing: `commitAudioSessionState()` wakes a Link thread with a condition variable
    (`pthread_cond_signal`), which RealtimeSanitizer reports. So the audio thread sends what
    it changed (a small `Intent`) through a lock-free queue to the bridge's commit thread,
    which replays it on `captureAppSessionState()` and commits with `commitAppSessionState()`
    within ~1 ms. Until that commit lands, the audio thread keeps using its own modified state,
    so the clock never flips back. */
class LinkBridge
{
public:
#if TUBARIG_ENABLE_LINK
    static constexpr bool available = true;
#else
    static constexpr bool available = false;
#endif
    static constexpr int lockDelayMs = 100;

    /** What a block changed locally (and should send to the session). */
    struct Leads
    {
        bool tempo = false;      // setBpm, tap
        bool phase = false;      // tap, setBeatPosition, alignBeatOne
        bool transport = false;  // play, stop, togglePlay

        void note (TempoCommand::Type type) noexcept;
        bool any() const noexcept { return tempo || phase || transport; }
    };

    explicit LinkBridge (double initialBpm = defaultBpm);
    ~LinkBridge();

    LinkBridge (const LinkBridge&) = delete;
    LinkBridge& operator= (const LinkBridge&) = delete;

    // ==== Non-audio threads
    void setEnabled (bool enabled);
    bool isEnabled() const noexcept { return enabled.load (std::memory_order_relaxed); }
    void setStartStopSync (bool enabled);
    bool isStartStopSyncEnabled() const noexcept { return startStopSync.load (std::memory_order_relaxed); }
    /** Peers in the session (Link's peer callback; any thread). */
    int getNumPeers() const noexcept;
    /** The device's output latency (input to speaker of the block's first sample), from
        AudioEngine::audioDeviceAboutToStart(). */
    void setOutputLatencyMicros (double micros) noexcept;
    /** Audio stopped: the sample rate, and a fresh lock on the next block. */
    void prepare (double sampleRate) noexcept;

    /** Host time from the sample clock alone (true: tests that run faster than real time),
        instead of following Link's clock. */
    void setFreeRunningHostTime (bool freeRunning) noexcept { freeRunningHostTime.store (freeRunning, std::memory_order_relaxed); }

    /** The session as an app thread sees it, and edits to it as another peer would make them
        (tests; a future UI), at a host time in microseconds (< 0: Link's clock now). */
    double getSessionTempo() const;
    bool isSessionPlaying() const;
    void requestSessionTempo (double bpm, double atHostMicros = -1.0);
    /** Starting also requests beat 0 at the start time on a bar of `quantum` beats, as Link
        apps do (requestBeatAtStartPlayingTime). */
    void requestSessionPlaying (bool playing, double atHostMicros = -1.0, double quantum = 4.0);
    /** Tests only: report this many peers (< 0: Link's real count). */
    void setPeerCountOverride (int peers) noexcept { peerOverride.store (peers, std::memory_order_relaxed); }

    // ==== Audio thread
    /** Captures the session for this block (n samples), sends `leads` (and, on the block Link
        locks while alone, the clock's whole state), and makes the clock follow. Returns false
        (doing nothing to the clock but clearing its link flag) while Link is disabled, and for
        lockDelayMs after an enable (Link resets its session on another thread first; a
        commit before that would be lost). */
    bool beginBlock (TempoClock& clock, int n, Leads leads) noexcept TUBARIG_NONBLOCKING;
    /** Later in the same block (after the bindings' tempo commands): sends `leads` and
        follows again. No-op unless beginBlock() returned true this block. */
    void lead (TempoClock& clock, Leads leads) noexcept TUBARIG_NONBLOCKING;
    /** The host time (µs, at the speakers) of the last block's first sample, and of the sample
        after it. Audio thread (or a test driving the bridge). */
    double getBlockHostMicros() const noexcept { return hostMicros; }
    double getNextBlockHostMicros() const noexcept { return hostMicros + static_cast<double> (blockSamples) * microsPerSample; }
    /** A local change sent but not yet committed to the session (audio thread, or a test). */
    bool hasPendingCommit() const noexcept { return pendingSeq > committedSeq.load (std::memory_order_acquire); }

private:
    /** A local change, replayed on the commit thread (trivially copyable). */
    struct Intent
    {
        std::int64_t hostMicros = 0;
        double quantum = 4.0;
        double bpm = defaultBpm, beat = 0.0;
        bool tempo = false, beatRequest = false, transport = false, playing = false;
        std::uint64_t seq = 0;
    };

    struct Impl;  // ableton::Link and the audio thread's session state
    std::unique_ptr<Impl> impl;

    void commitLoop();
    double blockHostMicros() noexcept;
    void applyLeads (TempoClock& clock, Leads leads) noexcept;
    void follow (TempoClock& clock) noexcept;

    std::atomic<bool> enabled { false }, startStopSync { false }, freeRunningHostTime { false };
    std::atomic<int> numPeers { 0 }, peerOverride { -1 };
    std::atomic<double> outputLatencyMicros { 0.0 };
    std::atomic<std::int64_t> enabledAt { 0 };  // Link clock (µs) of the last enable

    // Commit thread
    SpscQueue<Intent, 32> intents;  // audio -> commit thread
    std::atomic<std::uint64_t> committedSeq { 0 };
    std::atomic<bool> running { true };
    std::thread committer;

    // Audio thread
    double sampleRate = 48000.0, microsPerSample = 1.0e6 / 48000.0;
    std::int64_t samples = 0;       // since prepare()
    double baseMicros = 0.0;        // host time of sample 0 (sample-clock host time)
    bool baseValid = false;
    double hostMicros = 0.0;        // this block's first sample, at the speakers
    int blockSamples = 0;
    bool active = false;            // locked this block (beginBlock returned true)
    bool ledThisBlock = false;      // sent a local change this block
    bool locked = false;            // locked since prepare()/enable
    double offset = 0.0;            // Link beat - clock beat (a whole number of bars)
    double lockedQuantum = 4.0;
    bool lastLinkPlaying = false;
    bool wantPlaying = true;        // the local transport, without start/stop sync
    std::uint64_t nextSeq = 0, pendingSeq = 0;
    std::int64_t holdUntil = 0;     // Link clock (µs): stop holding the local state after this
};

} // namespace tubarig
