// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/capture/TakeFeed.h"
#include "engine/core/Realtime.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace tubarig
{
class RigModel;
}

/** In-app replay (PLAN_CAPTURE §3, 12c): a take played back through the live Engine in real
    time. The Engine owns one while it runs (Engine::startReplay) and drives it from its audio
    callback: the take's callbacks, each with its recorded size, run ahead of the device into a
    FIFO (the lead), so the rig change of a graph action the bindings fire can land on the
    callback the take recorded even when its compile is slow; the device reads the FIFO. */
namespace tubarig::capture
{

struct ReplaySettings
{
    std::uint64_t from = 0;      // where it's heard from (take samples)
    std::uint64_t to = 0;        // where it ends (0 = the take's end)
    double preRollSeconds = 4.0; // runs muted before `from` (from > 0), so tails and envelopes settle
    bool loop = false;           // at `to`, start again (the app restarts it: LiveReplay::looping)
    bool heard = false;          // start on B (heard.wav)
    double leadSeconds = 0.08;   // how far the take runs ahead of the device
    double fadeSeconds = 0.02;   // A/B, region edges, stop
};

/** What the app shows (Engine::getReplayStatus). */
struct ReplayStatus
{
    bool active = false;    // a replay is in the engine
    bool playing = false;   // the take is running (after the fresh start)
    bool finished = false;  // it ended (or was stopped), silent: Engine::stopReplay plays live again
    bool looping = false;   // it reached the loop's end and waits for the app to restart it
    bool heard = false;     // B (heard.wav) asked for
    bool hasHeard = false;  // the take has heard.wav (A/B possible)
    double seconds = 0.0;   // where the speakers are in the take
    std::uint64_t position = 0;  // the same, in take samples
    std::uint64_t from = 0, to = 0, start = 0;  // the region and where it started (take samples)
    /** The per-callback check against the take (only meaningful from the take's start). */
    std::uint64_t verified = 0, diverged = 0;
    long firstDivergent = -1;
    double divergentSeconds = 0.0;
    std::uint32_t underruns = 0;     // device callbacks the FIFO couldn't fill
    std::uint32_t lateLandings = 0;  // graph-action rig changes that landed late (gave up waiting)
    /** From the take's start, and nothing known to keep it from nulling (the take's own
        warnings, a block size other than the take's). */
    bool exactPossible = false;
    std::vector<std::string> notes;  // why not exact
};

/** One replay. Built on the main thread (it allocates and seeks); then only the Engine's audio
    callback touches its run state, and the main thread only its atomics. */
class LiveReplay
{
public:
    LiveReplay (std::shared_ptr<const LoadedTake> take, const ReplaySettings& settings, double sampleRate, int maxDeviceBlock);

    enum State : int
    {
        arming,        // fading out what plays now
        waitingFresh,  // silent until the fresh start's first callback
        running,
        ending,        // stop asked: fading out
        looping,       // at the loop's end, silent: the app starts the next pass
        finished,      // done, silent: Engine::stopReplay makes the engine live again
    };

    const LoadedTake& getTake() const noexcept { return *take; }
    const ReplaySettings& getSettings() const noexcept { return settings; }

    // ==== Main -> audio
    std::atomic<bool> stopRequested { false };
    std::atomic<bool> wantHeard { false };
    std::uint32_t armedEpoch = 0;  // set before it is handed over

    // ==== Audio -> main
    std::atomic<int> state { arming };
    std::atomic<std::uint64_t> shownPosition { 0 }, shownVerified { 0 }, shownDiverged { 0 };
    std::atomic<long> shownFirstDivergent { -1 };
    std::atomic<std::uint32_t> shownUnderruns { 0 }, shownLate { 0 };
    std::atomic<bool> shownPlaying { false };

    /** The pad the bindings read now (for the gamepad view), published lock-free. */
    bool readPad (ControllerState& pad) const noexcept;

    std::vector<std::string> notes;  // why it can't be exact (main thread, set before handing over)
    bool exactPossible = false;

    // ==== Audio thread (Engine)
    std::shared_ptr<const LoadedTake> take;
    ReplaySettings settings;
    TakeFeeder feeder;
    TempoClock::State startClock;
    std::uint64_t startSample = 0, from = 0, end = 0;
    std::uint32_t takeBase = 0;  // graph actions the take had fired before the replay's start
    std::uint32_t liveBase = 0;  // the engine's own count at the replay's first callback
    std::uint32_t landed = 0;    // the newest graph action (take numbering) the take landed so far
    std::size_t landingAt = static_cast<std::size_t> (-1);  // the callback it lands on
    int chunkLimit = 0;          // the take's block size (the engine chunks at it)
    int lead = 0, fade = 0, maxWait = 0, waited = 0;
    bool primed = false, begun = false;

    // FIFO of the device's outputs, hardware-numbered
    static constexpr int maxChannels = 64;
    int capacity = 0;
    std::vector<float> fifo;      // maxChannels x capacity
    int readIndex = 0, fill = 0;
    std::uint64_t readPosition = 0;  // the take sample at the FIFO's head
    std::vector<float> scratch;   // maxChannels x maxN: one take callback's outputs
    std::array<float*, maxChannels> scratchOut {};
    std::array<int, maxChannels> heardOf {};  // hardware output -> heard.wav channel (-1)

    // Gains (per output sample)
    double fadePhase = 1.0;  // arming / ending: 1 -> 0
    double abPhase = 0.0;    // 0 = A (the rig), 1 = B (heard.wav)
    std::vector<float> gainRig, gainHeard;  // one device block

    void publishPad (const ControllerState& pad) noexcept TUBARIG_NONBLOCKING;

    /** The engine's graph-action number in the take's numbering (0: fired before the replay). */
    std::uint32_t toTake (std::uint32_t liveSeq) const noexcept { return liveSeq <= liveBase ? 0 : takeBase + (liveSeq - liveBase); }

private:
    std::atomic<std::uint32_t> padSeq { 0 };
    ControllerState padCopy;
};

/** Sets the bypass and variant of every block the take's graph actions switch (during the take)
    to what they were when callback `k` began: from the rig the app saved after the newest action
    that landed before it, else the take's starting rig. Other blocks and every other param of
    `model` are left alone (mix edits stay). Returns whether it changed anything. Main thread. */
bool foldTakeGraphState (RigModel& model, const LoadedTake& take, std::size_t callback);

/** One line for the app's status ("replay: exact so far", "diverges at 12.345 s", ...). */
std::string describeStatus (const ReplayStatus& status);

} // namespace tubarig::capture
