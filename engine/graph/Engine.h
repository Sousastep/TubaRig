// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/analysis/TubaAnalyzer.h"
#include "engine/bindings/BindingProgram.h"
#include "engine/capture/LiveReplay.h"
#include "engine/capture/TakeRecorder.h"
#include "engine/core/Realtime.h"
#include "engine/graph/RenderPlan.h"
#include "engine/graph/RigCompiler.h"
#include "engine/graph/RigDescription.h"
#include "engine/tempo/LinkBridge.h"
#include "engine/tempo/TempoClock.h"
#include "engine/visuals/VisualTap.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace tubarig
{

/** Everything the audio thread runs, published together through one atomic pointer
    (PLAN.md §3): the bindings are always resolved against this snapshot's plan. */
struct EngineSnapshot
{
    std::unique_ptr<RenderPlan> plan;
    std::unique_ptr<BindingProgram> bindings;  // may be null (no bindings, or they failed to compile)
    /** What this snapshot includes (PLAN_CAPTURE §2): the last graph action whose rig change
        it compiled, and how many manual changes (mouse, AI, loads, binding edits) so far. */
    std::uint32_t graphSeq = 0, manualEdits = 0;
    /** Unique per publish: the audio thread writes the plan's paramWrites once, when it first
        runs it. */
    std::uint64_t id = 0;
    /** Which fresh start (Engine::restartFresh) this snapshot belongs to: the first callback
        that runs a new epoch starts from silence, a reset analyser and (a take) recording. */
    std::uint32_t freshEpoch = 0;
    std::unique_ptr<VisualTap> visuals;  // null: no visuals run
};

/** Frees retired snapshots once the audio thread can no longer be using them.
    Non-audio threads only (mutex inside). */
class ReleasePool
{
public:
    /** kept: a second snapshot the audio thread may hold across callbacks (in-app replay holds
        the one it runs while a newer one waits for its recorded callback). */
    ReleasePool (const std::atomic<EngineSnapshot*>& audioAcquired, const std::atomic<EngineSnapshot*>& audioKept);
    ~ReleasePool();

    void retire (EngineSnapshot* snapshot);
    /** Deletes every retired snapshot the audio thread isn't holding. Returns how many are left. */
    int collect();

private:
    const std::atomic<EngineSnapshot*>& acquired;
    const std::atomic<EngineSnapshot*>& kept;
    std::mutex lock;
    std::vector<EngineSnapshot*> retired;
};

/** The audio engine: compiles Rigs into snapshots on a worker thread, publishes them
    atomically and runs the current one on the audio thread.

    Snapshot hand-over: the audio thread loads the current pointer, stores it in
    `acquired`, and re-checks that it is still current (retrying if not), then clears
    `acquired` at the end of the block. A retired snapshot is freed only while
    `acquired` doesn't point at it, so the audio thread never touches freed memory and
    never blocks, allocates or frees. */
class Engine
{
public:
    Engine();
    ~Engine();

    /** Audio stopped (e.g. audioDeviceAboutToStart). Recompiles the current Rig with
        fresh nodes for the new rate and block size, synchronously. */
    void prepare (double sampleRate, int maxBlockSize);

    /** Compiles on the worker thread and publishes when done. The newest request wins.
        graphActionSeq: the GraphAction (its seq) this change applies; 0 = a manual change.
        A take records which kind landed when (PLAN_CAPTURE §2). */
    void setRig (RigDescription rig, std::uint32_t graphActionSeq = 0);

    /** Compiles on the calling thread and publishes (tools, tests). Empty string = ok.
        Unlike setRig(), it doesn't wait for the previous swap's fades to finish. */
    std::string setRigNow (RigDescription rig, std::uint32_t graphActionSeq = 0);

    /** Bindings (PLAN.md §4.2): compiled with the current rig and published with it. Any
        change to either re-resolves the targets. Same queueing as setRig(). */
    void setBindings (BindingDescription bindings);
    /** Like setBindings, but compiled and published on the calling thread (offline replay,
        tools), as setRigNow. Returns the binding error ("" = ok). */
    std::string setBindingsNow (BindingDescription bindings);
    /** Blocks that failed to compile ("" = ok), and Targets whose node/param didn't resolve. */
    std::string getBindingError() const;
    std::vector<std::string> getUnresolvedTargets() const;
    /** Main thread: the live program's last values per block id (outputs; input 0 for sinks). */
    std::map<std::string, std::vector<Signal>> getBindingValues() const;
    /** Main thread: per block id and value, how many times it has gone on in the live program
        (counts from 0 on each recompile), so a pulse between two UI frames still shows. */
    std::map<std::string, std::vector<std::uint32_t>> getBindingEdges() const;

    /** One Rig parameter that the live bindings write (Perform view, Active Bindings). */
    struct BoundParam
    {
        std::string node, param, name, unit;
        float value = 0.0f, normalized = 0.0f;
        bool off = false;  // a level at -inf dB (ParamSpec::offAtMin)
        std::vector<std::string> targets;  // the ids of the Target blocks that write it
    };
    /** Main thread: every parameter a resolved Target writes, with its current value, in the
        order the Targets run. */
    std::vector<BoundParam> getBoundParams() const;

    /** Main thread: the next graph action a binding requested (bypass, variant, preset). */
    bool popGraphAction (GraphAction& action) noexcept { return graphActions.pop (action); }

    /** Where the Rumble binding block's requests go (PLAN_APPENDIX §A12): the gamepad poll
        thread pops them. Any thread; null (the default) drops them. The queue must outlive the
        audio callback (or be unset first). */
    void setRumbleQueue (RumbleQueue* queue) noexcept { rumbleQueue.store (queue, std::memory_order_release); }

    /** The MIDI devices open now (PLAN_MIDI_OSC.md), for the bindings' device settings. A change
        recompiles the bindings (a device plugged in resolves its blocks). Main thread. */
    void setIoDirectory (IoDirectory directory);
    /** Where MIDI output blocks' requests go (the app's sender thread pops them). Like
        setRumbleQueue: any thread; null (the default) drops them. */
    void setMidiOutQueue (MidiOutQueue* queue) noexcept { midiOutQueue.store (queue, std::memory_order_release); }
    /** Where OSC Send blocks' messages go (the app's OSC sender thread). Same rules. */
    void setOscOutQueue (OscOutQueue* queue) noexcept { oscOutQueue.store (queue, std::memory_order_release); }

    /** What the visuals read of the engine (PLAN_VFX §3), main thread: from the next compile on, the
        audio thread puts it into getVisualQueue(). Returns the number its snapshots carry
        (VisualSnapshot::layout). stopVisuals(): no more snapshots. */
    std::uint32_t setVisualSources (std::vector<VisualSourceRef> sources);
    void stopVisuals();
    /** One reader (the visuals thread). */
    VisualQueue& getVisualQueue() noexcept { return *visualQueue; }

    /** false: every change swaps hard, without fades or ring-out (swap-test reference). */
    void setSwapFades (bool enabled);

    /** Power button (PLAN.md §5). Off: the output fades out over powerFadeMs, then the audio
        callback outputs silence and runs nothing; setRig()/setRigNow() only store the rig (no
        compiling, swapping or crossfades); every swap and ring-out tail is dropped. On: the
        current rig is compiled once into fresh nodes (empty delay lines and reverbs) and the
        output fades in over powerFadeMs. Main thread. Returns the compile error (on only). */
    std::string setPower (bool on);
    bool isPowered() const noexcept { return powered.load (std::memory_order_relaxed); }
    /** True once a power-off fade has finished and the callback runs nothing. */
    bool isSilent() const noexcept { return silent.load (std::memory_order_acquire); }
    static constexpr double powerFadeMs = 50.0;

    /** Outgoing nodes still sounding (ring-out tails), as of the last compile. */
    int getNumGhosts() const;

    /** CPU guard (PLAN_APPENDIX §A2.6): a swap whose projected DSP load (live blocks + tails
        still ringing + new instances) exceeds this fraction of block time waits in setRig()
        for tails to retire (up to 13 s); setRigNow() only warns. Default 0.7. */
    void setCpuBudget (float fractionOfBlockTime);
    float getProjectedLoad (const RigDescription& rig) const;
    int getCpuGuardWaits() const noexcept { return cpuGuardWaits.load(); }

    /** Audio thread. Any n; split internally into chunks of at most maxBlockSize. Runs the
        bindings once (reading pad and midi, if given) before the plan. midiEvents: the MIDI
        events applied to `midi` for this callback, as drained (a take records them). */
    void process (const float* const* inputs, int numInputs, float* const* outputs, int numOutputs, int n,
                  const ControllerState* pad = nullptr, const MidiInputState* midi = nullptr,
                  const MidiInBatch* midiEvents = nullptr) noexcept TUBARIG_NONBLOCKING;

    /** Takes (PLAN_CAPTURE 12a), main thread. A take starts from a fresh engine (12b, the
        human's choice), so offline replay can reproduce it bit for bit: the output fades out
        (settings.fadeOut), the current rig and bindings are compiled into fresh nodes and fresh
        binding blocks (restartFresh), and the take's first callback is the one that runs them,
        fading in. The tempo clock, the pad and the MIDI state go on as they were (the take
        records them). Empty dry/heard channels in the settings: the channels the current rig's
        Input blocks read and its Output blocks send to. A take also ends at power off and at
        prepare() (a device or sample-rate change). Returns "" or why it couldn't start. */
    std::string startTake (capture::TakeSettings settings);
    capture::TakeSummary stopTake();
    /** Main thread, after applying a GraphAction while a take records: the rig it made, saved in
        the take (graph/<seq>.tubarig.json). Replay recomputes graph actions from the bindings,
        but one fired just before the take (by the bindings it replaced) or a preset it can't
        find comes from here. */
    void saveTakeRig (std::uint32_t seq, const std::string& rigJson) { recorder.saveFile ("graph/" + std::to_string (seq) + ".tubarig.json", rigJson); }
    bool isRecording() const noexcept { return recorder.isRecording(); }
    double getTakeSeconds() const noexcept { return recorder.getSeconds(); }
    std::uint64_t getTakeBytes() const noexcept { return recorder.getBytes(); }
    bool isTakeDamaged() const noexcept { return recorder.isDamaged(); }
    /** The last take that ended (its folder empty if none yet), e.g. one power off ended. */
    capture::TakeSummary getLastTake() const;

    /** A fresh start (PLAN_CAPTURE 12b), main thread: the current rig and bindings compiled
        into fresh nodes and binding blocks (empty delay lines, loops and latches), the analyser
        reset, and the output fading in from silence on the first callback that runs them, as at
        power on. fadeOut: fade the output out first (live; waits up to 200 ms for it). The clock
        is untouched. While it fades out the bindings don't tick; graph actions fired before it
        and not popped yet go to applyPending (main thread: apply them to the rig model and
        setRig(), so the fresh start compiles them) or are dropped. Returns the compile error
        ("" = ok). */
    std::string restartFresh (bool fadeOut, const std::function<void (const GraphAction&)>& applyPending = {});

    /** Offline replay only (no audio callback running): the clock's whole state. */
    void setClockState (const TempoClock::State& state) noexcept { tempoClock.setState (state); }
    /** Offline replay (no other callback running): one recorded callback, fed as the take
        recorded it (its size, dry inputs, pad, MIDI, UI tempo commands, Link's clock changes);
        MIDI out, OSC out and rumble are muted. outputs: hardware-numbered. */
    void processRecorded (const capture::TakeFeeder::Callback& callback, float* const* outputs, int numOutputs) noexcept TUBARIG_NONBLOCKING;

    /** In-app replay (PLAN_CAPTURE 12c), main thread. The live engine plays the take instead of
        the mic and the gamepad (both ignored; the bindings see the recorded pad, MIDI, tempo
        commands and Link changes); graph actions run as live (the app applies them; each rig
        change lands on the callback the take recorded, waiting for its compile while the lead
        lasts); MIDI out, OSC out and rumble are muted. It fades out what plays, restarts fresh
        (restartFresh) and starts on the fresh start's first callback, from the take's start or
        a region's pre-roll. The current rig and bindings play it. Refused while recording, with
        power off, or at another sample rate. Returns "" or why not. */
    std::string startReplay (std::shared_ptr<const capture::LoadedTake> take, const capture::ReplaySettings& settings,
                             const std::function<void (const GraphAction&)>& applyPending = {});
    /** Ends it (fading out when audio runs) and plays live again, from a fresh start: the take's
        loops, tails and latches are gone (restartFresh, applyPending as there). A replay that
        reached its end is silent until this is called. Main thread. */
    void stopReplay (const std::function<void (const GraphAction&)>& applyPending = {});
    bool isReplaying() const noexcept { return replayOwned != nullptr; }
    capture::ReplayStatus getReplayStatus() const;
    /** A/B: heard.wav (true) or the current rig, switching on the same sample with a crossfade. */
    void setReplayHeard (bool heard) noexcept;
    /** The pad the bindings read during replay (the gamepad view shows it). False if none. */
    bool getReplayPad (ControllerState& pad) const noexcept;
    /** The take that replays (null when none). Main thread. */
    std::shared_ptr<const capture::LoadedTake> getReplayTake() const;
    /** The graph actions the bindings have fired since this Engine was made (the last seq).
        Audio thread, or while no callback runs. */
    std::uint32_t getGraphActionsFired() const noexcept { return graphActions.getFired(); }
    /** The clock's exact beat position (offline replay: while no callback runs). */
    double getClockBeatPosition() const noexcept { return tempoClock.getBeatPosition(); }

    /** Non-audio thread: free retired snapshots (call from a UI timer). */
    void collectGarbage();

    /** Main thread view of the current plan, in signal order. */
    struct NodeView
    {
        std::string id;
        EffectNodePtr node;
        int latency = 0;
    };
    std::vector<NodeView> getNodes() const;
    /** The Plugin blocks that don't run theirs (a render says so): "Plugin block <id> (<plugin>) passes...: <why>",
        and the Script blocks that don't run as they should: "Script block <id> (<name>): <why>". */
    std::vector<std::string> getPluginProblems() const;
    /** Compiles the same rig again, in the background: what it is built from changed (the visuals'
        sources, a plugin's latency). Not a change a take has to replay. */
    void recompile();
    /** Main thread view of the rig's cords as last compiled, with their compensation delays. */
    std::vector<RigCompiler::State::CompiledCord> getCords() const;

    std::string getLastError() const;
    std::string getLastWarnings() const;

    /** Called on the compiling thread after each compile (error empty on success). */
    std::function<void (const std::string& error)> onCompiled;

    /** The latest tuba analysis (any thread; fields read one by one, onset = -1). The
        number of onsets so far tells a reader that polls whether one came since it last looked. */
    AnalysisContext getAnalysis() const noexcept;
    unsigned getOnsetCount() const noexcept { return onsetCount.load (std::memory_order_relaxed); }

    /** Tempo (PLAN_TEMPO §1.1). Main thread only (the single producer of the command queue):
        each call queues a command that the audio thread applies at the start of its next
        block. The clock survives recompiles and power off/on; prepare() resets its position
        to beat 0 and keeps the tempo. Returns false if the queue was full (command dropped). */
    bool sendTempoCommand (TempoCommand command) noexcept { return tempoCommands.push (command); }
    bool setBpm (double bpm) noexcept { return sendTempoCommand ({ TempoCommand::Type::setBpm, bpm }); }
    bool setBeatsPerBar (int beats) noexcept { return sendTempoCommand ({ TempoCommand::Type::setBeatsPerBar, static_cast<double> (beats) }); }
    bool setSwing (double amount) noexcept { return sendTempoCommand ({ TempoCommand::Type::setSwing, amount }); }
    bool tapTempo() noexcept { return sendTempoCommand ({ TempoCommand::Type::tap, 0.0 }); }
    bool setPlaying (bool play) noexcept { return sendTempoCommand ({ play ? TempoCommand::Type::play : TempoCommand::Type::stop, 0.0 }); }
    bool togglePlaying() noexcept { return sendTempoCommand ({ TempoCommand::Type::togglePlay, 0.0 }); }
    bool alignBeatOne() noexcept { return sendTempoCommand ({ TempoCommand::Type::alignBeatOne, 0.0 }); }

    /** Ableton Link (PLAN_TEMPO 8f), main thread. The first enable creates the LinkBridge (and
        Link's threads); an Engine that never enables Link (offline renders, tests) never
        opens a session. Returns false if Link isn't built in (TUBARIG_ENABLE_LINK off). */
    bool setLinkEnabled (bool enabled);
    /** Start/stop sync with the session (off by default): Play/Stop follow and lead it. */
    void setLinkStartStopSync (bool enabled);
    /** Peers in the Link session (0 while Link was never enabled; any thread). */
    int getLinkPeers() const noexcept;
    /** The device's output latency, so Link peers hear the beat together (audioDeviceAboutToStart). */
    void setOutputLatencyMicros (double micros) noexcept;
    /** The bridge, once Link was first enabled (else null). Tests. */
    LinkBridge* getLinkBridge() const noexcept { return linkForAudio.load (std::memory_order_acquire); }
    static constexpr bool isLinkAvailable() noexcept { return LinkBridge::available; }

    /** Applies a Performance's tempo defaults (main thread). While Ableton Link is enabled
        with at least one peer, the saved BPM and Link setting are skipped, so TubaRig stays on
        the band's tempo (PLAN_TEMPO §7 #6); the rest always applies. Returns whether the BPM
        was applied. */
    bool applyTempoDefaults (const TempoDefaults& defaults);

    /** The tempo as of the last audio block, in the form a Performance saves. */
    TempoDefaults captureTempoDefaults() const noexcept;

    /** The tempo as of the last audio block (any thread; fields read one by one). */
    TempoSnapshot getTempoSnapshot() const noexcept;

    double getSampleRate() const noexcept { return sampleRate; }
    int getMaxBlockSize() const noexcept { return maxBlock; }

private:
    /** What a compile includes (PLAN_CAPTURE §2). */
    struct Origin
    {
        std::uint32_t graphSeq = 0;  // the newest graph action included
        std::uint32_t manual = 0;    // manual changes included

        void merge (const Origin& o) noexcept
        {
            graphSeq = std::max (graphSeq, o.graphSeq);
            manual += o.manual;
        }
    };
    static Origin originOf (std::uint32_t graphActionSeq) noexcept { return graphActionSeq != 0 ? Origin { graphActionSeq, 0 } : Origin { 0, 1 }; }

    /** rig null: recompile the current rig (bindings changed). */
    std::string compileAndPublish (const RigDescription* rig, Origin origin);
    float projectedLoadLocked (const RigDescription& rig) const;
    void waitForCpu (RigDescription& rig, Origin& origin);
    void publish (std::unique_ptr<RenderPlan> plan, std::unique_ptr<BindingProgram> bindings);
    void waitForTransition();
    void workerLoop();
    void dropWhileOffLocked();
    bool computePowerGains (int n) noexcept;

    // Audio-thread hand-over
    std::atomic<EngineSnapshot*> current { nullptr };
    std::atomic<EngineSnapshot*> acquired { nullptr };
    std::atomic<EngineSnapshot*> kept { nullptr };  // in-app replay: the snapshot it runs while a newer one waits
    ReleasePool releasePool { acquired, kept };

    // Compile state (guarded by compileLock)
    mutable std::mutex compileLock;
    RigCompiler::State compileState;
    const RenderPlan* livePlan = nullptr;  // the plan in `current` (owned by it; replaced only under compileLock)
    RigDescription currentRig;
    BindingDescription currentBindings;
    IoDirectory ioDirectory;  // under compileLock
    BindingCompiler::State bindingState;
    std::string bindingError;
    std::vector<std::string> unresolvedTargets;
    std::optional<std::vector<VisualSourceRef>> visualSources;
    std::uint32_t visualLayout = 0;
    double sampleRate = 0.0;
    int maxBlock = 0;
    Origin included;  // everything compiled (or stored while off) so far
    std::uint64_t snapshotCounter = 0;  // ids of published snapshots
    std::uint32_t freshEpoch = 0;       // restartFresh() calls so far
    std::string lastError, lastWarnings;
    std::vector<NodeView> nodeViews;
    std::vector<RigCompiler::State::CompiledCord> cordViews;
    float cpuBudget = 0.7f;
    mutable std::map<std::string, float> typeCosts;  // "type/variant" -> last seen ns per sample
    std::atomic<int> cpuGuardWaits { 0 };

    // Worker
    std::mutex queueLock;
    std::condition_variable queueSignal;
    std::optional<RigDescription> pending;
    bool recompilePending = false;  // bindings changed: recompile whatever rig is current then
    Origin pendingOrigin;           // what the queued requests are
    std::deque<std::pair<RigDescription, Origin>> series;  // in-app replay: graph actions' rigs, compiled one by one
    bool workerBusy = false;        // the worker holds a request (restartFresh waits for it)
    std::atomic<bool> freshWanted { false };
    std::atomic<bool> bindingsHeld { false };  // restartFresh fading out: the bindings don't tick  // restartFresh is waiting: the worker stops waiting for CPU
    std::condition_variable workerIdle;
    bool quit = false;
    std::thread worker;

    GraphActionQueue graphActions;  // audio -> main
    std::atomic<RumbleQueue*> rumbleQueue { nullptr };  // audio -> gamepad poll thread
    std::atomic<MidiOutQueue*> midiOutQueue { nullptr };  // audio -> MIDI sender thread
    std::atomic<OscOutQueue*> oscOutQueue { nullptr };    // audio -> OSC sender thread
    const std::unique_ptr<VisualQueue> visualQueue = std::make_unique<VisualQueue>();  // audio -> visuals thread
    const ControllerState idlePad {};

    // Power (PLAN.md §5)
    std::atomic<bool> powered { true };
    std::atomic<bool> silent { false };  // audio thread: off and fully faded out
    double powerPhase = 1.0;             // audio thread: 0 = silent, 1 = full level
    double powerStep = 1.0;              // audio thread: phase change per sample
    std::vector<float> powerGains;       // one chunk of fade gains (sized in prepare())
    std::vector<float> powerInputs;      // faded input copies, maxDeviceChannels x maxBlock

    // Tuba analysis (PLAN_EFFECTS 7b): audio thread, published for readers
    TubaAnalyzer analyzer;
    std::atomic<float> shownPitch { 0.0f }, shownConfidence { 0.0f }, shownEnvelope { 0.0f };
    std::atomic<bool> shownPlaying { false };
    std::atomic<unsigned> onsetCount { 0 };
    AnalysisContext bindingAnalysis;  // audio thread: the last device block's analysis, as the bindings see it (8c)

    // Tempo clock (PLAN_TEMPO 8a): audio thread, published for readers
    TempoClock tempoClock;
    TempoCommandQueue tempoCommands;  // main -> audio
    TempoCommandSink bindingTempoCommands;  // audio thread: from the bindings tick, applied before the block's audio
    TempoCommandSink blockTempoCommands;    // audio thread: from blocks (Overdub looper), applied after their chunk
    std::atomic<double> shownBpm { defaultBpm }, shownSwing { 0.0 }, shownBeatPhase { 0.0 }, shownBarPhase { 0.0 };
    std::atomic<int> shownBeatsPerBar { 4 };
    std::atomic<bool> shownTransport { true }, shownLink { false };
    std::atomic<std::int64_t> shownBeatCount { 0 };
    void publishTempo() noexcept;

    // Ableton Link (8f): created on the first enable, destroyed with the Engine (audio stopped)
    std::unique_ptr<LinkBridge> linkBridge;           // main thread
    std::atomic<LinkBridge*> linkForAudio { nullptr };
    std::atomic<double> outputLatencyMicros { 0.0 };
    bool linkStartStopSync = false;                   // main thread

    /** What replaces the device for one callback (replay). */
    struct Feed
    {
        const TempoCommand* tempo = nullptr;  // applied before the bindings, as the UI's
        int numTempo = 0;
        ReplayClock* clock = nullptr;         // Link's recorded changes
        int chunkLimit = 0;                   // > 0: chunks no longer than this (the take's block size)
        bool bindings = true;                 // false: the bindings don't tick (replay fading out what played)
    };
    /** process() without replay. feed: replaying (the UI's tempo commands dropped, Link,
        MIDI out, OSC out and rumble off); replay: hold a newer snapshot until its graph action's
        recorded callback (LiveReplay). */
    void processCore (const float* const* inputs, int numInputs, float* const* outputs, int numOutputs, int n,
                      const ControllerState* pad, const MidiInputState* midi, const MidiInBatch* midiEvents,
                      const Feed* feed, capture::LiveReplay* replay) noexcept TUBARIG_NONBLOCKING;
    void processReplay (capture::LiveReplay& r, float* const* outputs, int numOutputs, int n) noexcept TUBARIG_NONBLOCKING;
    bool runReplayCallback (capture::LiveReplay& r, int numOutputs) noexcept TUBARIG_NONBLOCKING;
    void consumeReplay (capture::LiveReplay& r, float* const* outputs, int numOutputs, int n) noexcept TUBARIG_NONBLOCKING;
    std::uint32_t peekEpoch() noexcept TUBARIG_NONBLOCKING;
    void finishReplay (capture::LiveReplay& r, int state) noexcept TUBARIG_NONBLOCKING;
    void removeReplay();
    void fadeReplayOut();  // main thread: asks it to end and waits until it is silent

    // In-app replay (PLAN_CAPTURE 12c)
    std::unique_ptr<capture::LiveReplay> replayOwned;  // main thread
    std::atomic<capture::LiveReplay*> replaySlot { nullptr };   // main -> audio
    std::atomic<capture::LiveReplay*> replayInUse { nullptr };  // audio: the one this callback runs
    std::atomic<std::uint32_t> latestGraphSeq { 0 };            // the newest graph action a published snapshot includes
    std::atomic<std::uint32_t> replayLandedLive { 0 };          // the newest graph action the replay's take has landed (the engine's numbering)
    std::atomic<std::uint64_t> publishedSnapshot { 0 }, runningSnapshot { 0 };  // ids: the newest published, the one the audio thread took up last
    std::atomic<std::uint64_t> callbacksRun { 0 };              // so the main thread knows whether audio runs

    // Takes (PLAN_CAPTURE 12a)
    capture::TakeRecorder recorder;
    std::uint32_t seenGraphSeq = 0, seenManualEdits = 0;  // audio thread: of the last snapshot run
    std::uint64_t appliedSnapshot = 0;                    // audio thread: whose paramWrites were written
    std::uint32_t handledEpoch = 0;                       // audio thread: the fresh start it last began
    mutable std::mutex takeLock;                          // lastTake
    capture::TakeSummary lastTake;

    // Audio thread scratch for chunking
    static constexpr int maxDeviceChannels = 64;
    const float* inChunk[maxDeviceChannels] {};
    float* outChunk[maxDeviceChannels] {};
};

} // namespace tubarig
