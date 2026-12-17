// SPDX-License-Identifier: GPL-2.0-or-later
#include "Engine.h"

#include <yup_audio_basics/yup_audio_basics.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace tubarig
{

//==============================================================================
ReleasePool::ReleasePool (const std::atomic<EngineSnapshot*>& audioAcquired)
    : acquired (audioAcquired)
{
}

ReleasePool::~ReleasePool()
{
    for (auto* s : retired)
        delete s;
}

void ReleasePool::retire (EngineSnapshot* snapshot)
{
    if (snapshot == nullptr)
        return;
    const std::lock_guard<std::mutex> guard (lock);
    retired.push_back (snapshot);
}

int ReleasePool::collect()
{
    std::vector<EngineSnapshot*> toDelete;
    {
        const std::lock_guard<std::mutex> guard (lock);
        const auto* inUse = acquired.load (std::memory_order_seq_cst);
        for (auto it = retired.begin(); it != retired.end();)
        {
            if (*it != inUse)
            {
                toDelete.push_back (*it);
                it = retired.erase (it);
            }
            else
            {
                ++it;
            }
        }
    }

    for (auto* s : toDelete)
        delete s;  // node destructors run here, off the audio thread

    const std::lock_guard<std::mutex> guard (lock);
    return static_cast<int> (retired.size());
}

//==============================================================================
Engine::Engine()
{
    worker = std::thread ([this] { workerLoop(); });
}

Engine::~Engine()
{
    {
        const std::lock_guard<std::mutex> guard (queueLock);
        quit = true;
    }
    queueSignal.notify_all();
    worker.join();

    // The audio device must be stopped before the engine is destroyed
    releasePool.retire (current.exchange (nullptr));
    releasePool.collect();
}

void Engine::prepare (double newSampleRate, int maxBlockSize)
{
    stopTake();  // a device or sample-rate change ends a take (audio is stopped)
    {
        const std::lock_guard<std::mutex> guard (compileLock);
        sampleRate = newSampleRate;
        maxBlock = std::max (1, maxBlockSize);
        compileState.clear();  // fresh nodes: prepare() runs again at the new rate and size
        // Audio is stopped here
        powerStep = 1.0 / std::max (1.0, powerFadeMs * 0.001 * newSampleRate);
        powerGains.assign (static_cast<std::size_t> (maxBlock), 1.0f);
        powerInputs.assign (static_cast<std::size_t> (maxDeviceChannels * maxBlock), 0.0f);
        analyzer.prepare (newSampleRate);
        tempoClock.prepare (newSampleRate);
        if (auto* link = linkForAudio.load (std::memory_order_acquire))
            link->prepare (newSampleRate);
        bindingAnalysis = {};
    }
    compileAndPublish (nullptr, {});
}

void Engine::setRig (RigDescription rig, std::uint32_t graphActionSeq)
{
    if (! powered.load (std::memory_order_acquire))
    {
        const std::lock_guard<std::mutex> guard (compileLock);
        currentRig = std::move (rig);  // compiled at power on
        included.merge (originOf (graphActionSeq));
        return;
    }
    {
        const std::lock_guard<std::mutex> guard (queueLock);
        pending = std::move (rig);
        pendingOrigin.merge (originOf (graphActionSeq));
    }
    queueSignal.notify_one();
}

std::string Engine::setRigNow (RigDescription rig, std::uint32_t graphActionSeq)
{
    return compileAndPublish (&rig, originOf (graphActionSeq));
}

std::string Engine::setPower (bool on)
{
    if (! on)
    {
        stopTake();  // power off ends a take
        {
            const std::lock_guard<std::mutex> guard (queueLock);
            pending.reset();
            pendingOrigin = {};
        }
        powered.store (false, std::memory_order_release);
        return {};  // the callback fades out; collectGarbage() or setPower (true) drops the plan
    }

    if (powered.load (std::memory_order_acquire))
        return {};

    // Let a power-off fade finish first (it is 50 ms; give up after 200 ms if audio isn't running)
    for (int i = 0; i < 200 && ! silent.load (std::memory_order_acquire); ++i)
        std::this_thread::sleep_for (std::chrono::milliseconds (1));

    {
        const std::lock_guard<std::mutex> guard (compileLock);
        dropWhileOffLocked();
        // compileAndPublish checks it. The callback keeps the output at zero until the
        // fresh plan is published, then fades it in.
        powered.store (true, std::memory_order_release);
    }
    return compileAndPublish (nullptr, {});
}

void Engine::dropWhileOffLocked()
{
    // Off and silent: nothing runs, so drop the plan with its ghosts, and forget every
    // node so the next compile builds fresh, reset() ones
    releasePool.retire (current.exchange (nullptr, std::memory_order_seq_cst));
    livePlan = nullptr;
    compileState.clear();
}

void Engine::setBindings (BindingDescription bindings)
{
    bool queue = false;
    {
        const std::lock_guard<std::mutex> guard (compileLock);
        currentBindings = std::move (bindings);
        queue = powered.load (std::memory_order_acquire);
        if (! queue)
            included.merge ({ 0, 1 });
    }
    if (! queue)
        return;  // compiled at power on
    {
        const std::lock_guard<std::mutex> guard (queueLock);
        recompilePending = true;  // the current rig, read when it compiles (nodes are reused)
        pendingOrigin.merge ({ 0, 1 });
    }
    queueSignal.notify_one();
}

std::string Engine::setBindingsNow (BindingDescription bindings)
{
    {
        const std::lock_guard<std::mutex> guard (compileLock);
        currentBindings = std::move (bindings);
    }
    compileAndPublish (nullptr, { 0, 1 });
    return getBindingError();
}

void Engine::setIoDirectory (IoDirectory directory)
{
    bool queue = false;
    {
        const std::lock_guard<std::mutex> guard (compileLock);
        ioDirectory = std::move (directory);
        queue = powered.load (std::memory_order_acquire) && ! currentBindings.blocks.empty();
    }
    if (! queue)
        return;
    {
        const std::lock_guard<std::mutex> guard (queueLock);
        recompilePending = true;
        pendingOrigin.merge ({ 0, 1 });  // a device came or went: a manual change (a take doesn't replay it)
    }
    queueSignal.notify_one();
}

std::string Engine::restartFresh (bool fadeOut)
{
    if (! powered.load (std::memory_order_acquire))
        return "power is off";
    // The fresh start compiles the newest rig asked for: let a compile in progress finish,
    // then take what is queued, so nothing older lands after it
    Origin queued;
    std::optional<RigDescription> newest;
    freshWanted.store (true, std::memory_order_release);
    {
        std::unique_lock<std::mutex> guard (queueLock);
        workerIdle.wait (guard, [this] { return ! workerBusy; });
        newest = std::move (pending);
        pending.reset();
        recompilePending = false;
        queued = pendingOrigin;
        pendingOrigin = {};
    }
    freshWanted.store (false, std::memory_order_release);
    if (fadeOut)
    {
        // As power off: the callback fades the output (and the input) out over powerFadeMs
        powered.store (false, std::memory_order_release);
        for (int i = 0; i < 200 && ! silent.load (std::memory_order_acquire); ++i)
            std::this_thread::sleep_for (std::chrono::milliseconds (1));
    }
    {
        const std::lock_guard<std::mutex> guard (compileLock);
        if (newest.has_value())
            currentRig = std::move (*newest);
        included.merge (queued);
        dropWhileOffLocked();  // fresh nodes at the next compile
        bindingState = {};     // fresh binding blocks
        ++freshEpoch;
        powered.store (true, std::memory_order_release);
    }
    return compileAndPublish (nullptr, {});
}

std::string Engine::getBindingError() const
{
    const std::lock_guard<std::mutex> guard (compileLock);
    return bindingError;
}

std::vector<std::string> Engine::getUnresolvedTargets() const
{
    const std::lock_guard<std::mutex> guard (compileLock);
    return unresolvedTargets;
}

std::map<std::string, std::vector<Signal>> Engine::getBindingValues() const
{
    // The current snapshot can't be retired while compileLock is held (publish takes it)
    std::map<std::string, std::vector<Signal>> values;
    const std::lock_guard<std::mutex> guard (compileLock);
    const auto* snapshot = current.load (std::memory_order_acquire);
    if (snapshot == nullptr || snapshot->bindings == nullptr)
        return values;
    const auto& p = *snapshot->bindings;
    for (std::size_t i = 0; i < p.steps.size(); ++i)
    {
        auto& v = values[p.ids[i]];
        for (int k = 0; k < p.monitorCount[i]; ++k)
            v.push_back ({ p.monitor[static_cast<std::size_t> ((p.monitorFirst[i] + k) * 2)].load (std::memory_order_relaxed),
                           p.monitor[static_cast<std::size_t> ((p.monitorFirst[i] + k) * 2 + 1)].load (std::memory_order_relaxed) });
    }
    return values;
}

std::map<std::string, std::vector<std::uint32_t>> Engine::getBindingEdges() const
{
    std::map<std::string, std::vector<std::uint32_t>> edges;
    const std::lock_guard<std::mutex> guard (compileLock);
    const auto* snapshot = current.load (std::memory_order_acquire);
    if (snapshot == nullptr || snapshot->bindings == nullptr)
        return edges;
    const auto& p = *snapshot->bindings;
    for (std::size_t i = 0; i < p.steps.size(); ++i)
    {
        auto& e = edges[p.ids[i]];
        for (int k = 0; k < p.monitorCount[i]; ++k)
            e.push_back (p.monitorEdges[static_cast<std::size_t> (p.monitorFirst[i] + k)].load (std::memory_order_relaxed));
    }
    return edges;
}

std::vector<Engine::BoundParam> Engine::getBoundParams() const
{
    std::vector<BoundParam> bound;
    const std::lock_guard<std::mutex> guard (compileLock);
    const auto* snapshot = current.load (std::memory_order_acquire);
    if (snapshot == nullptr || snapshot->bindings == nullptr || snapshot->plan == nullptr)
        return bound;
    const auto& plan = *snapshot->plan;
    const auto& program = *snapshot->bindings;
    for (std::size_t si = 0; si < program.slots.size(); ++si)
    {
        const auto& slot = program.slots[si];
        BoundParam b;
        for (std::size_t k = 0; k < program.steps.size(); ++k)
            if (program.steps[k].config.slot == static_cast<int> (si))
                b.targets.push_back (program.ids[k]);
        for (std::size_t i = 0; i < plan.nodes.size(); ++i)
            if (plan.nodes[i].get() == slot.node)
                b.node = plan.nodeIds[i];
        const auto& spec = slot.node->getParamSpecs()[static_cast<std::size_t> (slot.param)];
        b.param = spec.id;
        b.name = spec.name;
        b.unit = spec.unit;
        b.value = slot.node->getParam (slot.param);
        b.normalized = toNormalized (spec, b.value);
        bound.push_back (std::move (b));
    }
    return bound;
}

void Engine::setSwapFades (bool enabled)
{
    const std::lock_guard<std::mutex> guard (compileLock);
    compileState.fades = enabled;
}

int Engine::getNumGhosts() const
{
    const std::lock_guard<std::mutex> guard (compileLock);
    int live = 0;
    for (const auto& g : compileState.ghosts)
        live += g->finished.load (std::memory_order_relaxed) ? 0 : 1;
    return live;
}

void Engine::setCpuBudget (float fraction)
{
    const std::lock_guard<std::mutex> guard (compileLock);
    cpuBudget = fraction;
}

float Engine::getProjectedLoad (const RigDescription& rig) const
{
    const std::lock_guard<std::mutex> guard (compileLock);
    return projectedLoadLocked (rig);
}

float Engine::projectedLoadLocked (const RigDescription& rig) const
{
    if (sampleRate <= 0.0)
        return 0.0f;
    const auto key = [] (const EffectNode& n) { return std::string (n.getInfo().type) + "/" + n.getInfo().variant; };

    double ns = 0.0;
    for (const auto& [id, node] : compileState.nodes)
    {
        ns += static_cast<double> (node->getCostNsPerSample());
        typeCosts[key (*node)] = node->getCostNsPerSample();
    }
    for (const auto& g : compileState.ghosts)
        if (! g->finished.load (std::memory_order_relaxed))
            ns += static_cast<double> (g->node->getCostNsPerSample());

    // Every block that will be a new instance adds itself (what it replaces becomes a ghost)
    for (const auto& d : rig.nodes)
    {
        const auto it = compileState.nodes.find (d.id);
        if (it != compileState.nodes.end() && d.type == it->second->getInfo().type
            && (d.variant.empty() || d.variant == it->second->getInfo().variant))
            continue;  // reused
        float cost = 0.0f;
        if (const auto t = typeCosts.find (d.type + "/" + d.variant); t != typeCosts.end())
            cost = t->second;
        else if (it != compileState.nodes.end())
            cost = it->second->getCostNsPerSample();  // the variant it replaces
        ns += static_cast<double> (cost);
    }
    return static_cast<float> (ns * sampleRate * 1.0e-9);  // fraction of real time
}

void Engine::waitForCpu (RigDescription& rig, Origin& origin)
{
    bool counted = false;
    for (int i = 0; i < 13000 / 5; ++i)
    {
        {
            const std::lock_guard<std::mutex> guard (compileLock);
            int ghosts = 0;
            for (const auto& g : compileState.ghosts)
                ghosts += g->finished.load (std::memory_order_relaxed) ? 0 : 1;
            if (ghosts == 0 || projectedLoadLocked (rig) <= cpuBudget)
                return;
        }
        if (! counted)
        {
            ++cpuGuardWaits;
            counted = true;
        }
        std::this_thread::sleep_for (std::chrono::milliseconds (5));
        const std::lock_guard<std::mutex> guard (queueLock);
        if (pending.has_value())
        {
            rig = std::move (*pending);
            pending.reset();
            origin.merge (pendingOrigin);  // what it includes lands with it (a take records it)
            pendingOrigin = {};
        }
        if (quit || freshWanted.load (std::memory_order_acquire))
            return;  // a fresh start drops the tails it would wait for
    }
}

void Engine::waitForTransition()
{
    // A new plan would cut the current one's fade-ins short, so let them finish first
    // (at most ~30 ms). Give up after 250 ms in case audio isn't running.
    for (int i = 0; i < 250; ++i)
    {
        {
            const std::lock_guard<std::mutex> guard (compileLock);
            if (livePlan == nullptr || livePlan->transitionDone())
                return;
        }
        std::this_thread::sleep_for (std::chrono::milliseconds (1));
    }
}

void Engine::workerLoop()
{
    for (;;)
    {
        std::optional<RigDescription> rig;
        Origin origin;
        {
            std::unique_lock<std::mutex> guard (queueLock);
            queueSignal.wait (guard, [this] { return quit || pending.has_value() || recompilePending; });
            if (quit)
                return;
            rig = std::move (pending);
            pending.reset();
            recompilePending = false;  // a rig compile picks up the current bindings too
            origin = pendingOrigin;
            pendingOrigin = {};
            workerBusy = true;
        }
        struct Idle
        {
            Engine& e;
            ~Idle()
            {
                {
                    const std::lock_guard<std::mutex> guard (e.queueLock);
                    e.workerBusy = false;
                }
                e.workerIdle.notify_all();
            }
        } idle { *this };
        waitForTransition();
        if (! rig.has_value())
        {
            compileAndPublish (nullptr, origin);  // bindings changed
            continue;
        }
        waitForCpu (*rig, origin);
        {
            // A newer request may have arrived while waiting: take it instead
            const std::lock_guard<std::mutex> guard (queueLock);
            if (pending.has_value())
            {
                rig = std::move (pending);
                pending.reset();
                origin.merge (pendingOrigin);
                pendingOrigin = {};
            }
        }
        compileAndPublish (&*rig, origin);
    }
}

std::string Engine::compileAndPublish (const RigDescription* newRig, Origin origin)
{
    std::string error;
    {
        const std::lock_guard<std::mutex> guard (compileLock);
        if (newRig != nullptr)
            currentRig = *newRig;
        included.merge (origin);
        const auto& rig = currentRig;

        if (sampleRate <= 0.0 || ! powered.load (std::memory_order_acquire))
        {
            error = "";  // not prepared yet (compiled on prepare()) or power off (compiled at power on)
        }
        else
        {
            const float load = projectedLoadLocked (rig);
            auto result = RigCompiler::compile (rig, compileState, sampleRate, maxBlock);
            lastWarnings = result.warnings;
            if (load > cpuBudget)
                lastWarnings += "projected DSP load " + std::to_string (static_cast<int> (load * 100.0f)) + " % exceeds the "
                              + std::to_string (static_cast<int> (cpuBudget * 100.0f)) + " % budget\n";
            lastError = result.error;
            error = result.error;

            if (result.plan != nullptr)
            {
                std::unique_ptr<BindingProgram> program;
                bindingError.clear();
                unresolvedTargets.clear();
                if (! currentBindings.blocks.empty())
                {
                    auto b = BindingCompiler::compile (currentBindings, bindingState, *result.plan, &ioDirectory);
                    bindingError = b.error;
                    unresolvedTargets = b.unresolved;
                    lastWarnings += b.warnings + (b.error.empty() ? "" : b.error + "\n");
                    program = std::move (b.program);
                }

                nodeViews.clear();
                for (std::size_t i = 0; i < result.plan->steps.size(); ++i)
                    if (result.plan->steps[i].ghost == nullptr)
                        nodeViews.push_back ({ result.plan->nodeIds[i], result.plan->nodes[i], result.plan->steps[i].latency });
                cordViews = compileState.cords;
                publish (std::move (result.plan), std::move (program));
            }
        }
    }

    releasePool.collect();

    if (onCompiled)
        onCompiled (error);

    return error;
}

void Engine::publish (std::unique_ptr<RenderPlan> plan, std::unique_ptr<BindingProgram> bindings)
{
    livePlan = plan.get();
    auto* snapshot = new EngineSnapshot { std::move (plan), std::move (bindings), included.graphSeq, included.manual, ++snapshotCounter, freshEpoch };
    releasePool.retire (current.exchange (snapshot, std::memory_order_seq_cst));
}

void Engine::collectGarbage()
{
    if (! powered.load (std::memory_order_acquire) && silent.load (std::memory_order_acquire))
    {
        const std::lock_guard<std::mutex> guard (compileLock);
        if (! powered.load (std::memory_order_acquire) && current.load() != nullptr)
            dropWhileOffLocked();
    }
    releasePool.collect();
}

std::vector<Engine::NodeView> Engine::getNodes() const
{
    const std::lock_guard<std::mutex> guard (compileLock);
    return nodeViews;
}

std::vector<RigCompiler::State::CompiledCord> Engine::getCords() const
{
    const std::lock_guard<std::mutex> guard (compileLock);
    return cordViews;
}

std::string Engine::getLastError() const
{
    const std::lock_guard<std::mutex> guard (compileLock);
    return lastError;
}

std::string Engine::getLastWarnings() const
{
    const std::lock_guard<std::mutex> guard (compileLock);
    return lastWarnings;
}

//==============================================================================
void Engine::process (const float* const* inputs, int numInputs, float* const* outputs, int numOutputs, int n,
                      const ControllerState* pad, const MidiInputState* midi, const MidiInBatch* midiEvents) noexcept TUBARIG_NONBLOCKING
{
    const yup::ScopedNoDenormals noDenormals;

    // Nothing to do for an empty block; missing pointer arrays mean no channels
    if (n <= 0)
        return;
    if (inputs == nullptr)
        numInputs = 0;
    if (outputs == nullptr)
        numOutputs = 0;

    for (int ch = 0; ch < numOutputs; ++ch)
        if (outputs[ch] != nullptr)
            std::memset (outputs[ch], 0, sizeof (float) * static_cast<std::size_t> (n));

    // Acquire the current snapshot (see the class comment)
    EngineSnapshot* snapshot = current.load (std::memory_order_seq_cst);
    for (;;)
    {
        acquired.store (snapshot, std::memory_order_seq_cst);
        auto* again = current.load (std::memory_order_seq_cst);
        if (again == snapshot)
            break;
        snapshot = again;
    }
    if (snapshot != nullptr)
    {
        if (snapshot->freshEpoch != handledEpoch)
        {
            // A fresh start (restartFresh): fade in from silence with a reset analyser, as a
            // fresh Engine's first callback would (offline replay starts there)
            handledEpoch = snapshot->freshEpoch;
            powerPhase = 0.0;
            analyzer.reset();
            bindingAnalysis = {};
            seenGraphSeq = snapshot->graphSeq;
            seenManualEdits = snapshot->manualEdits;
        }
        if (snapshot->id != appliedSnapshot)
        {
            // The plan's param values land with it, before the bindings tick (RenderPlan::paramWrites)
            appliedSnapshot = snapshot->id;
            if (snapshot->plan != nullptr)
                for (const auto& w : snapshot->plan->paramWrites)
                    w.node->setParam (w.index, w.value);
        }
    }

    // A take (PLAN_CAPTURE §2) records what enters the engine this callback: the clock, the
    // counters and the MIDI state it started from (first callback), the pad, MIDI and tempo
    // commands, Link's changes to the clock, graph actions fired and rig changes landed, then
    // the audio. It begins on the first callback of its fresh start.
    const bool capturing = recorder.begin (n, snapshot != nullptr ? snapshot->freshEpoch : 0);
    if (capturing)
    {
        if (recorder.needsStart())
        {
            recorder.noteStart ({ tempoClock.getState(), graphActions.getFired(), seenGraphSeq, seenManualEdits });
            if (midi != nullptr)
                recorder.noteMidiState (*midi);
        }
        recorder.notePad (pad != nullptr ? *pad : idlePad);
        if (midiEvents != nullptr)
            recorder.noteMidi (*midiEvents);
    }
    ReplayClock* replay = replayClock.load (std::memory_order_acquire);

    // Tempo commands from the UI take effect on sample 0 of this block (also while off)
    LinkBridge::Leads leads;
    for (TempoCommand command; tempoCommands.pop (command);)
    {
        tempoClock.apply (command);
        leads.note (command.type);
        if (capturing)
            recorder.noteTempo (command);
    }

    // Ableton Link: capture the session, send this block's local changes, follow it
    LinkBridge* link = linkForAudio.load (std::memory_order_acquire);
    const auto clockBefore = capturing && link != nullptr ? tempoClock.getState() : TempoClock::State {};
    const bool linked = link != nullptr && link->beginBlock (tempoClock, n, leads);
    if (capturing && link != nullptr)
        if (const auto after = tempoClock.getState(); ! (after == clockBefore))
            recorder.noteLink (capture::linkAfterBegin, after);
    if (replay != nullptr)
        replay->apply (capture::linkAfterBegin, tempoClock);

    // Power off and faded out: run nothing (the clock keeps Link's time)
    const bool on = powered.load (std::memory_order_acquire);
    if (! on && powerPhase <= 0.0)
    {
        silent.store (true, std::memory_order_release);
        if (linked)
            tempoClock.advance (n);
        publishTempo();
        if (capturing)
            recorder.finish (inputs, numInputs, outputs, numOutputs, tempoClock.getBeatPosition());
        acquired.store (nullptr, std::memory_order_release);
        return;
    }
    if (on && silent.load (std::memory_order_relaxed))
        silent.store (false, std::memory_order_release);

    if (snapshot != nullptr && (snapshot->graphSeq != seenGraphSeq || snapshot->manualEdits != seenManualEdits))
    {
        // A rig change lands on this callback: a graph action's (replayed) or a manual one (counted)
        if (capturing && snapshot->graphSeq != seenGraphSeq)
            recorder.noteGraphLanded (snapshot->graphSeq);
        if (capturing && snapshot->manualEdits != seenManualEdits)
            recorder.noteManualLanded (snapshot->manualEdits);
        seenGraphSeq = snapshot->graphSeq;
        seenManualEdits = snapshot->manualEdits;
    }

    if (snapshot != nullptr && snapshot->plan != nullptr && snapshot->plan->maxBlock > 0)
    {
        auto& plan = *snapshot->plan;
        if (snapshot->bindings != nullptr)
        {
            // The bindings see the clock over this whole device block and the last block's
            // analysis; their tempo commands (Tap Tempo, Transport) apply before the audio, so
            // they take effect on sample 0 of this block (PLAN_TEMPO §1.1)
            const TempoContext blockTempo = tempoClock.peek (n);
            BindingEnvironment env;
            env.tempo = &blockTempo;
            env.analysis = &bindingAnalysis;
            env.tempoSink = &bindingTempoCommands;
            env.time = static_cast<double> (tempoClock.getSampleCount()) / plan.sampleRate;
            env.samples = n;
            env.rumble = rumbleQueue.load (std::memory_order_acquire);
            env.midi = midi;
            env.midiOut = midiOutQueue.load (std::memory_order_acquire);
            env.osc = oscOutQueue.load (std::memory_order_acquire);
            bindingTempoCommands.clear();
            snapshot->bindings->tick (pad != nullptr ? *pad : idlePad, static_cast<float> (n / plan.sampleRate), &graphActions, env);
            LinkBridge::Leads bindingLeads;
            for (int i = 0; i < bindingTempoCommands.count; ++i)
            {
                const auto& command = bindingTempoCommands.commands[static_cast<std::size_t> (i)];
                tempoClock.apply (command);
                bindingLeads.note (command.type);
            }
            bindingTempoCommands.clear();
            if (linked && bindingLeads.any())
            {
                link->lead (tempoClock, bindingLeads);
                if (capturing)
                    recorder.noteLink (capture::linkAfterBindings, tempoClock.getState());
            }
            if (replay != nullptr)
                replay->apply (capture::linkAfterBindings, tempoClock);
            if (capturing)
                recorder.noteFired (graphActions.getFired());
        }
        bool onsetInBlock = false;
        numInputs = std::min (numInputs, maxDeviceChannels);
        numOutputs = std::min (numOutputs, maxDeviceChannels);

        for (int offset = 0; offset < n;)
        {
            const int chunk = std::min (n - offset, plan.maxBlock);
            const bool fading = computePowerGains (chunk);
            for (int ch = 0; ch < numInputs; ++ch)
            {
                inChunk[ch] = inputs[ch] != nullptr ? inputs[ch] + offset : nullptr;
                if (fading && inChunk[ch] != nullptr)
                {
                    // Fade the input too, so fresh delay lines and reverbs never see a step
                    // (their echoes would replay it at full level after the output fade)
                    float* faded = powerInputs.data() + ch * plan.maxBlock;
                    for (int i = 0; i < chunk; ++i)
                        faded[i] = inChunk[ch][i] * powerGains[static_cast<std::size_t> (i)];
                    inChunk[ch] = faded;
                }
            }
            for (int ch = 0; ch < numOutputs; ++ch)
                outChunk[ch] = outputs[ch] != nullptr ? outputs[ch] + offset : nullptr;

            // Analyse the (raw) channel the first Input block reads, then run the rig with it
            const float* analysed = nullptr;
            if (plan.analysisInput != nullptr)
            {
                const int ch = static_cast<int> (plan.analysisInput->getParam (0));  // InputBlock::channel
                if (ch >= 0 && ch < numInputs && inputs[ch] != nullptr)
                    analysed = inputs[ch] + offset;
            }
            analyzer.process (analysed, chunk);
            if (analyzer.getContext().onset >= 0)
            {
                onsetCount.fetch_add (1, std::memory_order_relaxed);
                onsetInBlock = true;
            }

            const TempoContext tempo = tempoClock.advance (chunk);
            DeviceIO device { inChunk, numInputs, outChunk, numOutputs };
            blockTempoCommands.clear();
            plan.process (device, chunk, analyzer.getContext(), tempo, &blockTempoCommands);
            if (blockTempoCommands.count > 0)
            {
                // From blocks (the Overdub looper's Auto length): from the next chunk on
                LinkBridge::Leads blockLeads;
                for (int i = 0; i < blockTempoCommands.count; ++i)
                {
                    const auto& command = blockTempoCommands.commands[static_cast<std::size_t> (i)];
                    tempoClock.apply (command);
                    blockLeads.note (command.type);
                }
                blockTempoCommands.clear();
                if (linked && blockLeads.any())
                {
                    link->lead (tempoClock, blockLeads);
                    if (capturing)
                        recorder.noteLink (offset, tempoClock.getState());
                }
            }
            if (replay != nullptr)
                replay->apply (offset, tempoClock);

            if (fading)
                for (int ch = 0; ch < numOutputs; ++ch)
                    if (outChunk[ch] != nullptr)
                        for (int i = 0; i < chunk; ++i)
                            outChunk[ch][i] *= powerGains[static_cast<std::size_t> (i)];
            offset += chunk;
        }
        bindingAnalysis = analyzer.getContext();
        bindingAnalysis.onset = onsetInBlock ? 0 : -1;
    }
    else if (on)
    {
        powerPhase = 0.0;  // nothing to play yet (powering up): fade in once a plan arrives
        tempoClock.advance (n);  // the clock keeps time
    }
    publishTempo();

    const auto& analysis = analyzer.getContext();
    shownPitch.store (analysis.pitchHz, std::memory_order_relaxed);
    shownConfidence.store (analysis.confidence, std::memory_order_relaxed);
    shownEnvelope.store (analysis.envelope, std::memory_order_relaxed);
    shownPlaying.store (analysis.isPlaying, std::memory_order_relaxed);

    if (capturing)
        recorder.finish (inputs, numInputs, outputs, numOutputs, tempoClock.getBeatPosition());
    acquired.store (nullptr, std::memory_order_release);
}

//==============================================================================
std::string Engine::startTake (capture::TakeSettings settings)
{
    double rate = 0.0;
    int block = 0;
    {
        const std::lock_guard<std::mutex> guard (compileLock);
        rate = sampleRate;
        block = maxBlock;
        const auto param = [] (const RigDescription::Node& node, const char* id, float def)
        {
            for (const auto& [pid, value] : node.params)
                if (pid == id)
                    return value;
            return def;
        };
        std::vector<int> dry, heard;
        for (const auto& node : currentRig.nodes)
        {
            if (node.type == "Input")
                dry.push_back (static_cast<int> (param (node, "channel", 0.0f)));
            else if (node.type == "Output")
            {
                const int first = static_cast<int> (param (node, "first_channel", 0.0f));
                heard.push_back (first);
                heard.push_back (first + 1);
            }
        }
        const auto tidy = [] (std::vector<int>& v, std::vector<int> fallback)
        {
            std::sort (v.begin(), v.end());
            v.erase (std::unique (v.begin(), v.end()), v.end());
            if (v.empty())
                v = std::move (fallback);
        };
        tidy (dry, { 0 });
        tidy (heard, { 0, 1 });
        if (settings.dryChannels.empty())
            settings.dryChannels = dry;
        if (settings.heardChannels.empty())
            settings.heardChannels = heard;
    }
    if (! powered.load (std::memory_order_acquire))
        return "power is off";
    if (settings.linkPeers == 0)
        settings.linkPeers = getLinkPeers();
    std::uint32_t epoch = 0;
    {
        const std::lock_guard<std::mutex> guard (compileLock);
        epoch = freshEpoch + 1;  // restartFresh() below makes it (only the main thread calls it)
        settings.ioDirectory = ioDirectory;
    }
    settings.maxBlock = block;
    if (auto error = recorder.start (settings, rate, block, epoch); ! error.empty())
        return error;
    if (auto error = restartFresh (settings.fadeOut); ! error.empty())
    {
        recorder.stop();
        return "the rig didn't compile: " + error;
    }
    return {};
}

capture::TakeSummary Engine::stopTake()
{
    auto summary = recorder.stop();
    if (! summary.folder.empty())
    {
        const std::lock_guard<std::mutex> guard (takeLock);
        lastTake = summary;
    }
    return summary;
}

capture::TakeSummary Engine::getLastTake() const
{
    const std::lock_guard<std::mutex> guard (takeLock);
    return lastTake;
}

AnalysisContext Engine::getAnalysis() const noexcept
{
    AnalysisContext c;
    c.pitchHz = shownPitch.load (std::memory_order_relaxed);
    c.confidence = shownConfidence.load (std::memory_order_relaxed);
    c.envelope = shownEnvelope.load (std::memory_order_relaxed);
    c.isPlaying = shownPlaying.load (std::memory_order_relaxed);
    return c;
}

void Engine::publishTempo() noexcept
{
    const auto t = tempoClock.snapshot();
    shownBpm.store (t.bpm, std::memory_order_relaxed);
    shownBeatsPerBar.store (t.beatsPerBar, std::memory_order_relaxed);
    shownSwing.store (t.swing, std::memory_order_relaxed);
    shownBeatPhase.store (t.beatPhase, std::memory_order_relaxed);
    shownBarPhase.store (t.barPhase, std::memory_order_relaxed);
    shownTransport.store (t.playing, std::memory_order_relaxed);
    shownLink.store (t.linkEnabled, std::memory_order_relaxed);
    shownBeatCount.store (t.beatCount, std::memory_order_relaxed);
}

TempoSnapshot Engine::getTempoSnapshot() const noexcept
{
    TempoSnapshot t;
    t.linkPeers = getLinkPeers();
    t.bpm = shownBpm.load (std::memory_order_relaxed);
    t.beatsPerBar = shownBeatsPerBar.load (std::memory_order_relaxed);
    t.swing = shownSwing.load (std::memory_order_relaxed);
    t.beatPhase = shownBeatPhase.load (std::memory_order_relaxed);
    t.barPhase = shownBarPhase.load (std::memory_order_relaxed);
    t.playing = shownTransport.load (std::memory_order_relaxed);
    t.linkEnabled = shownLink.load (std::memory_order_relaxed);
    t.beatCount = shownBeatCount.load (std::memory_order_relaxed);
    return t;
}

bool Engine::applyTempoDefaults (const TempoDefaults& defaults)
{
    const auto* link = getLinkBridge();
    const bool followLink = link != nullptr && link->isEnabled() && link->getNumPeers() > 0;
    if (! followLink)
        setBpm (defaults.bpm);
    setBeatsPerBar (defaults.beatsPerBar);
    setSwing (defaults.swing);
    if (! followLink)
        setLinkEnabled (defaults.linkEnabled);
    return ! followLink;
}

bool Engine::setLinkEnabled (bool enabled)
{
    if (! LinkBridge::available)
        return false;
    if (enabled && linkBridge == nullptr)
    {
        auto bridge = std::make_unique<LinkBridge> (getTempoSnapshot().bpm);
        {
            const std::lock_guard<std::mutex> guard (compileLock);
            bridge->prepare (sampleRate > 0.0 ? sampleRate : 48000.0);
        }
        bridge->setOutputLatencyMicros (outputLatencyMicros.load (std::memory_order_relaxed));
        bridge->setStartStopSync (linkStartStopSync);
        linkBridge = std::move (bridge);
        linkForAudio.store (linkBridge.get(), std::memory_order_release);  // prepared before the audio thread sees it
    }
    if (linkBridge != nullptr)
        linkBridge->setEnabled (enabled);
    sendTempoCommand ({ TempoCommand::Type::setLinkEnabled, enabled ? 1.0 : 0.0 });
    return true;
}

void Engine::setLinkStartStopSync (bool enabled)
{
    linkStartStopSync = enabled;
    if (linkBridge != nullptr)
        linkBridge->setStartStopSync (enabled);
}

int Engine::getLinkPeers() const noexcept
{
    const auto* link = getLinkBridge();
    return link != nullptr && link->isEnabled() ? link->getNumPeers() : 0;
}

void Engine::setOutputLatencyMicros (double micros) noexcept
{
    outputLatencyMicros.store (micros, std::memory_order_relaxed);
    if (auto* link = getLinkBridge())
        link->setOutputLatencyMicros (micros);
}

TempoDefaults Engine::captureTempoDefaults() const noexcept
{
    const auto t = getTempoSnapshot();
    return { t.bpm, t.beatsPerBar, t.swing, t.linkEnabled };
}

bool Engine::computePowerGains (int n) noexcept
{
    const double target = powered.load (std::memory_order_relaxed) ? 1.0 : 0.0;
    if (powerPhase == target || powerGains.size() < static_cast<std::size_t> (n))
        return false;

    // Raised-cosine fade (no slope corners at either end)
    const double step = target > powerPhase ? powerStep : -powerStep;
    for (int i = 0; i < n; ++i)
    {
        powerPhase = std::clamp (powerPhase + step, 0.0, 1.0);
        powerGains[static_cast<std::size_t> (i)] = static_cast<float> (0.5 - 0.5 * std::cos (yup::MathConstants<double>::pi * powerPhase));
    }
    return true;
}

} // namespace tubarig
