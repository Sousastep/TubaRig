// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/capture/ByteRing.h"
#include "engine/capture/TakeFormat.h"
#include "engine/core/Realtime.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace tubarig
{
struct GraphAction;
}

namespace tubarig::capture
{

/** "Debug" or "Release": float results differ between builds, so a take says which made it. */
const char* buildConfig() noexcept;
/** The git hash this build was configured from. */
const char* gitHash() noexcept;

/** What a take records and where (PLAN_CAPTURE §2). Channels are hardware-numbered, as the
    engine addresses them. */
struct TakeSettings
{
    std::string folder;  // created by start(); must not exist yet
    std::string name, notes;
    std::string rigJson, bindingsJson;  // the rig and bindings at the start ("" = not written)
    std::vector<int> dryChannels, heardChannels;  // empty: from the rig (Engine::startTake)
    int deviceInputs = 0, deviceOutputs = 0;      // the channel counts process() is called with
    int linkPeers = 0;
    bool recordHeard = true;
    bool fadeOut = true;                          // Engine::startTake: fade out before the fresh start (tests: false)
    int maxBlock = 0;                             // filled by Engine::startTake (the plan's chunk size)
    IoDirectory ioDirectory;                      // filled by Engine::startTake (the MIDI devices the bindings resolve)
    /** Main thread, during Engine::startTake's fresh start: a graph action fired before the take
        and not applied yet. Apply it to the rig and setRig() (it is compiled into the fresh
        start, so none lands during the take). Unset: such actions are dropped. */
    std::function<void (const GraphAction&)> applyGraphAction;
    /** Then, if set: the rig as the app has it now (after those), for rig.tubarig.json. */
    std::function<std::string()> currentRigJson;
    double ringSeconds = 4.0;                     // audio the rings hold if the writer stalls
    std::size_t controlRingBytes = 4u << 20;
    int writerIntervalMs = 10;
};

/** A take that ended (or failed to start: error). */
struct TakeSummary
{
    std::string folder, error, damage;
    double seconds = 0.0;
    std::uint64_t samples = 0, callbacks = 0, bytes = 0;
    std::uint32_t dropped = 0, manualEdits = 0, graphActions = 0;
    bool damaged = false, heard = false;
};

/** Records a take (PLAN_CAPTURE 12a). The Engine owns one and drives its audio-thread side
    from process(); everything else is the main thread's.

    Audio thread: begin() at the start of a callback (true while recording), the note*()
    calls as the callback runs, finish() at its end. It only copies into preallocated
    buffers and lock-free rings; a writer thread drains them to the take's files every
    writerIntervalMs. Anything that doesn't fit is dropped, counted, and marks the take
    damaged.

    Starting and stopping: start() prepares everything, then flips the state; the next
    callback is the take's first. stop() flips it back, waits for a callback in progress to
    finish (never for audio that isn't running), then lets the writer drain and close the
    files and writes take.json. */
class TakeRecorder
{
public:
    TakeRecorder() = default;
    ~TakeRecorder();

    TakeRecorder (const TakeRecorder&) = delete;
    TakeRecorder& operator= (const TakeRecorder&) = delete;

    // ==== Main thread
    /** "" = armed: recording from the first callback whose snapshot belongs to fresh start
        `epoch` (Engine::restartFresh). */
    std::string start (const TakeSettings& settings, double sampleRate, int maxBlock, std::uint32_t epoch);
    /** Ends the take (nothing if none runs: the last summary). */
    TakeSummary stop();
    /** Writes a text file into the take's folder (a path inside it, folders made), while one
        records. False if none does or it couldn't. */
    bool saveFile (const std::string& relativePath, const std::string& text);

    // ==== Any thread
    bool isRecording() const noexcept
    {
        const int s = state.load (std::memory_order_acquire);
        return s == recording || s == armed;
    }
    double getSeconds() const noexcept;
    std::uint64_t getBytes() const noexcept { return bytesWritten.load (std::memory_order_relaxed); }
    bool isDamaged() const noexcept { return damage.load (std::memory_order_relaxed) != 0; }

    // ==== Audio thread
    /** epoch: the fresh start of the snapshot this callback runs. */
    bool begin (int n, std::uint32_t epoch) noexcept TUBARIG_NONBLOCKING;
    bool needsStart() const noexcept { return first; }
    void noteStart (const StartState& s) noexcept TUBARIG_NONBLOCKING;
    /** The MIDI input state at the take's first callback (after its events were applied). */
    void noteMidiState (const MidiInputState& state) noexcept TUBARIG_NONBLOCKING;
    void notePad (const ControllerState& pad) noexcept TUBARIG_NONBLOCKING;
    void noteMidi (const MidiInBatch& batch) noexcept TUBARIG_NONBLOCKING;
    void noteTempo (const TempoCommand& command) noexcept TUBARIG_NONBLOCKING;
    void noteLink (std::int32_t at, const TempoClock::State& clock) noexcept TUBARIG_NONBLOCKING;
    void noteFired (std::uint32_t fired) noexcept TUBARIG_NONBLOCKING;
    void noteGraphLanded (std::uint32_t seq) noexcept TUBARIG_NONBLOCKING;
    void noteManualLanded (std::uint32_t count) noexcept TUBARIG_NONBLOCKING;
    /** Writes the callback: its record, the dry inputs and the heard outputs. */
    void finish (const float* const* inputs, int numInputs, const float* const* outputs, int numOutputs, double beat) noexcept TUBARIG_NONBLOCKING;

    /** Why a take is damaged (bits, for the summary). */
    enum Damage : std::uint32_t
    {
        controlFull = 1u << 0,
        dryFull = 1u << 1,
        heardFull = 1u << 2,
        midiDropped = 1u << 3,
        listFull = 1u << 4,
        recordTooBig = 1u << 5,
        writeFailed = 1u << 6,
    };
    static std::string describeDamage (std::uint32_t bits);

    static constexpr int maxMidiPerCallback = 1024;
    static constexpr int maxTempoPerCallback = 64;
    static constexpr int maxLinkPerCallback = 32;

private:
    enum State : int { idle, armed, recording, stopping };

    void writerLoop();
    void drain();
    bool writeTakeJson (bool complete, const TakeSummary* summary);
    void markDamaged (std::uint32_t bit) noexcept TUBARIG_NONBLOCKING;
    void pushAudio (ByteRing& ring, const std::vector<int>& channels, const float* const* buffers, int numBuffers, int n,
                    std::uint32_t damageBit) noexcept TUBARIG_NONBLOCKING;

    TakeSettings settings;
    double sampleRate = 48000.0;
    std::string started;

    std::atomic<int> state { idle };
    std::uint32_t armedEpoch = 0;  // set before state goes to armed
    std::atomic<bool> inCallback { false };
    std::atomic<bool> finishing { false };
    std::atomic<std::uint32_t> damage { 0 };
    std::atomic<std::uint32_t> dropped { 0 };
    std::atomic<std::uint64_t> samplesRecorded { 0 }, callbacksRecorded { 0 }, bytesWritten { 0 };

    ByteRing controlRing, dryRing, heardRing;
    std::thread writer;
    std::FILE* controlFile = nullptr;
    WavWriter dryWav, heardWav;
    std::vector<std::uint8_t> drainBuffer;  // writer thread

    // Audio thread: this callback's record
    bool first = true;
    int callbackN = 0;
    std::uint16_t flags = 0;
    StartState start_;
    std::atomic<bool> startCaptured { false };
    ControllerState pad, lastPad;
    std::array<MidiInRecord, maxMidiPerCallback> midi {};
    int midiCount = 0;
    std::array<TempoCommand, maxTempoPerCallback> tempo {};
    int tempoCount = 0;
    std::array<LinkChange, maxLinkPerCallback> link {};
    int linkCount = 0;
    std::uint32_t fired = 0, graphLanded = 0, manualLanded = 0;
    std::uint32_t lastFired = 0, lastManual = 0;  // as of the last callback (summary)
    const MidiInputState* midiState = nullptr;     // the first record's, written in finish()
    std::vector<std::uint8_t> record;  // serialised record
    std::vector<float> interleave;     // audio scratch
    static constexpr int interleaveFrames = 1024;
};

} // namespace tubarig::capture
