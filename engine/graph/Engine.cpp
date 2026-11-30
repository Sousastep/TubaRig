// SPDX-License-Identifier: GPL-2.0-or-later
#include "Engine.h"

#include <yup_audio_basics/yup_audio_basics.h>

#include <algorithm>
#include <chrono>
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
    RigDescription rig;
    {
        const std::lock_guard<std::mutex> guard (compileLock);
        sampleRate = newSampleRate;
        maxBlock = std::max (1, maxBlockSize);
        compileState.clear();  // fresh nodes: prepare() runs again at the new rate and size
        rig = currentRig;
    }
    compileAndPublish (rig);
}

void Engine::setRig (RigDescription rig)
{
    {
        const std::lock_guard<std::mutex> guard (queueLock);
        pending = std::move (rig);
    }
    queueSignal.notify_one();
}

std::string Engine::setRigNow (RigDescription rig)
{
    return compileAndPublish (rig);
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

void Engine::waitForCpu (RigDescription& rig)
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
        }
        if (quit)
            return;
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
        RigDescription rig;
        {
            std::unique_lock<std::mutex> guard (queueLock);
            queueSignal.wait (guard, [this] { return quit || pending.has_value(); });
            if (quit)
                return;
            rig = std::move (*pending);
            pending.reset();
        }
        waitForTransition();
        waitForCpu (rig);
        {
            // A newer request may have arrived while waiting: take it instead
            const std::lock_guard<std::mutex> guard (queueLock);
            if (pending.has_value())
            {
                rig = std::move (*pending);
                pending.reset();
            }
        }
        compileAndPublish (rig);
    }
}

std::string Engine::compileAndPublish (const RigDescription& rig)
{
    std::string error;
    {
        const std::lock_guard<std::mutex> guard (compileLock);
        currentRig = rig;

        if (sampleRate <= 0.0)
        {
            error = "";  // not prepared yet: compiled on prepare()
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
                nodeViews.clear();
                for (std::size_t i = 0; i < result.plan->steps.size(); ++i)
                    if (result.plan->steps[i].ghost == nullptr)
                        nodeViews.push_back ({ result.plan->nodeIds[i], result.plan->nodes[i], result.plan->steps[i].latency });
                publish (std::move (result.plan));
            }
        }
    }

    releasePool.collect();

    if (onCompiled)
        onCompiled (error);

    return error;
}

void Engine::publish (std::unique_ptr<RenderPlan> plan)
{
    livePlan = plan.get();
    auto* snapshot = new EngineSnapshot { std::move (plan) };
    releasePool.retire (current.exchange (snapshot, std::memory_order_seq_cst));
}

void Engine::collectGarbage()
{
    releasePool.collect();
}

std::vector<Engine::NodeView> Engine::getNodes() const
{
    const std::lock_guard<std::mutex> guard (compileLock);
    return nodeViews;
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
void Engine::process (const float* const* inputs, int numInputs, float* const* outputs, int numOutputs, int n) noexcept TUBARIG_NONBLOCKING
{
    const yup::ScopedNoDenormals noDenormals;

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

    if (snapshot != nullptr && snapshot->plan != nullptr && snapshot->plan->maxBlock > 0)
    {
        auto& plan = *snapshot->plan;
        numInputs = std::min (numInputs, maxDeviceChannels);
        numOutputs = std::min (numOutputs, maxDeviceChannels);

        for (int offset = 0; offset < n;)
        {
            const int chunk = std::min (n - offset, plan.maxBlock);
            for (int ch = 0; ch < numInputs; ++ch)
                inChunk[ch] = inputs[ch] != nullptr ? inputs[ch] + offset : nullptr;
            for (int ch = 0; ch < numOutputs; ++ch)
                outChunk[ch] = outputs[ch] != nullptr ? outputs[ch] + offset : nullptr;

            DeviceIO device { inChunk, numInputs, outChunk, numOutputs };
            plan.process (device, chunk);
            offset += chunk;
        }
    }

    acquired.store (nullptr, std::memory_order_release);
}

} // namespace tubarig
