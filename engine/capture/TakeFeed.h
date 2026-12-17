// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/capture/TakeFormat.h"
#include "engine/core/Realtime.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

/** Feeding a take to an Engine, callback by callback (PLAN_CAPTURE §3): what offline replay
    (TakeReplay, 12b) and in-app replay (LiveReplay, 12c) share. A LoadedTake holds everything
    in memory (control.bin, dry.wav, heard.wav); a TakeFeeder walks it, giving each recorded
    callback's size, dry inputs, pad, MIDI (state and events), UI tempo commands and Ableton
    Link's clock changes, and checks the output against the take's per-callback hash. */
namespace tubarig::capture
{

struct LoadedTake
{
    std::string folder;
    TakeInfo info;
    ControlFile control;
    WavData dry;
    std::optional<WavData> heard;  // heard.wav, when recorded and asked for
    std::string rigJson, bindingsJson;  // what it started with
    /** The rig after each graph action the app applied while it recorded (graph/<seq>), by seq. */
    std::vector<std::pair<std::uint32_t, std::string>> graphRigs;

    // Hardware channels as the take's device had them: the recorded dry ones, nothing on the rest
    int numIns = 1, numOuts = 2;
    std::vector<int> dryOf;              // hardware input -> dry.wav channel (-1 = none)
    std::vector<std::uint64_t> startOf;  // per callback: the take sample it starts on
    std::uint64_t samples = 0;
    int maxN = 0;                        // the largest callback

    /** Why a replay of it may not null, the engine being deterministic (manual edits, damage,
        another build, a warm take). Doesn't include a replay's own reasons (another rig). */
    std::vector<std::string> warnings;

    double seconds() const noexcept { return control.sampleRate > 0.0 ? static_cast<double> (samples) / control.sampleRate : 0.0; }
    /** The callback that holds take sample s (the last one if past the end). */
    std::size_t callbackAt (std::uint64_t s) const noexcept;
};

/** Reads a take folder into memory (main thread; a few seconds for a long take). Null and
    `error` when it can't be replayed at all. */
std::shared_ptr<LoadedTake> loadTake (const std::string& folder, std::string& error, bool withHeard = true);

/** Walks a LoadedTake. Built and seek()ed on the main thread (it allocates); next() and
    verify() are real-time safe. */
class TakeFeeder
{
public:
    explicit TakeFeeder (std::shared_ptr<const LoadedTake> take);

    /** Main thread, before handing it to the audio thread: start at callback k, with the pad
        and the MIDI state as they were when it began (k = 0: the take's start). */
    void seek (std::size_t k);

    /** One recorded callback, ready for the engine. Valid until the next call to next(). */
    struct Callback
    {
        std::size_t index = 0;
        std::uint64_t at = 0;  // its first take sample
        int n = 0;
        const CallbackRecord* record = nullptr;
        const float* const* inputs = nullptr;
        int numInputs = 0;
        const ControllerState* pad = nullptr;
        const MidiInputState* midi = nullptr;
        const MidiInBatch* midiEvents = nullptr;
        const TempoCommand* tempo = nullptr;  // the UI's tempo commands, applied before the bindings
        int numTempo = 0;
        ReplayClock* clock = nullptr;  // Link's changes to the clock
    };

    bool done() const noexcept { return k >= take->control.callbacks.size(); }
    std::size_t position() const noexcept { return k; }
    /** The take sample the next callback starts on. */
    std::uint64_t samplePosition() const noexcept { return done() ? take->samples : take->startOf[k]; }
    const CallbackRecord* peek() const noexcept { return done() ? nullptr : &take->control.callbacks[k]; }

    /** Applies the next callback's pad and MIDI and points at its dry audio. Not when done(). */
    const Callback& next() noexcept TUBARIG_NONBLOCKING;

    /** The output of the callback next() gave, against the take's hash of its heard channels
        (outputs: hardware-numbered, at least the take's numOuts). True if it matches. */
    bool verify (const Callback& c, const float* const* outputs, int numOutputs) noexcept TUBARIG_NONBLOCKING;

    /** The graph actions the take's bindings had fired before callback k began (its start's
        count for k = 0): replay numbers the actions it fires from here. */
    std::uint32_t firedBefore (std::size_t callback) const noexcept;
    /** The clock as it was when callback k began, rebuilt from the start state, the UI's tempo
        commands and Link's changes, its beat put where the take's was (the bindings' and
        blocks' tempo commands weren't recorded: close, not exact). k = 0: exact. */
    TempoClock::State clockAt (std::size_t callback) const;

    // What verify() found
    std::uint64_t verified = 0, diverged = 0;
    long firstDivergent = -1;  // callback index

    const LoadedTake& getTake() const noexcept { return *take; }

private:
    class RecordedLink final : public ReplayClock
    {
    public:
        void beginCallback (const std::vector<LinkChange>* changes) noexcept
        {
            list = changes;
            next = 0;
        }
        void apply (std::int32_t at, TempoClock& clock) noexcept TUBARIG_NONBLOCKING override
        {
            while (list != nullptr && next < list->size() && (*list)[next].at == at)
                clock.setState ((*list)[next++].clock);
        }

    private:
        const std::vector<LinkChange>* list = nullptr;
        std::size_t next = 0;
    };

    std::shared_ptr<const LoadedTake> take;
    std::size_t k = 0;
    ControllerState pad;
    std::unique_ptr<MidiInputState> midi = std::make_unique<MidiInputState>();
    MidiInBatch batch;
    RecordedLink link;
    std::vector<const float*> ins;
    std::vector<float> silence;
    Callback current;
};

} // namespace tubarig::capture
