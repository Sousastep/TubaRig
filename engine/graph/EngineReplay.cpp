// SPDX-License-Identifier: GPL-2.0-or-later
// In-app replay (PLAN_CAPTURE 12c): Engine's side of capture::LiveReplay.
#include "Engine.h"

#include <yup_audio_basics/yup_audio_basics.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <thread>

namespace tubarig
{

namespace
{
/** 0 -> 1 without slope corners. */
inline double raisedCosine (double x) noexcept
{
    x = std::clamp (x, 0.0, 1.0);
    return 0.5 - 0.5 * std::cos (3.14159265358979323846 * x);
}

using capture::LiveReplay;
} // namespace

//==============================================================================
// Main thread

std::string Engine::startReplay (std::shared_ptr<const capture::LoadedTake> take, const capture::ReplaySettings& settings,
                                 const std::function<void (const GraphAction&)>& applyPending)
{
    if (take == nullptr)
        return "no take";
    if (recorder.isRecording())
        return "recording: stop the take first";
    if (! powered.load (std::memory_order_acquire))
        return "power is off";
    if (replayOwned != nullptr)
    {
        fadeReplayOut();
        removeReplay();
    }

    double rate = 0.0;
    int block = 0;
    std::uint32_t epoch = 0;
    {
        const std::lock_guard<std::mutex> guard (compileLock);
        rate = sampleRate;
        block = maxBlock;
        epoch = freshEpoch;
    }
    if (std::abs (rate - take->control.sampleRate) > 0.5)
        return "the take was recorded at " + std::to_string (static_cast<int> (take->control.sampleRate)) + " Hz and the device runs at "
             + std::to_string (static_cast<int> (rate)) + " Hz: switch the device's sample rate";

    auto r = std::make_unique<LiveReplay> (std::move (take), settings, rate, block);
    r->armedEpoch = epoch + 1;  // restartFresh below makes it
    auto* raw = r.get();
    replayOwned = std::move (r);
    replaySlot.store (raw, std::memory_order_seq_cst);

    // Let the callback fade out what plays now (20 ms), unless audio isn't running
    const auto before = callbacksRun.load (std::memory_order_relaxed);
    for (int i = 0; i < 200 && raw->state.load (std::memory_order_acquire) == LiveReplay::arming; ++i)
    {
        std::this_thread::sleep_for (std::chrono::milliseconds (1));
        if (i == 20 && callbacksRun.load (std::memory_order_relaxed) == before)
            break;
    }

    // Graph actions the bindings fired before (live playing) and the app hasn't applied go to
    // applyPending, so their rig changes are in the fresh start, not landing during the replay
    if (auto e = restartFresh (false, applyPending); ! e.empty())
    {
        removeReplay();
        return e;
    }
    return {};
}

void Engine::stopReplay (const std::function<void (const GraphAction&)>& applyPending)
{
    if (replayOwned == nullptr)
        return;
    // Its loops, tails and latches go with it: they would play on, with nothing the player does
    // to stop them. The callback is silent until the replay is removed, so none is heard
    fadeReplayOut();
    restartFresh (false, applyPending);
    removeReplay();
}

void Engine::fadeReplayOut()
{
    auto* r = replayOwned.get();
    r->stopRequested.store (true, std::memory_order_release);
    const auto before = callbacksRun.load (std::memory_order_relaxed);
    for (int i = 0; i < 200 && r->state.load (std::memory_order_acquire) != LiveReplay::finished; ++i)
    {
        std::this_thread::sleep_for (std::chrono::milliseconds (1));
        if (i == 20 && callbacksRun.load (std::memory_order_relaxed) == before)
            break;  // audio isn't running
    }
}

void Engine::removeReplay()
{
    auto* old = replaySlot.exchange (nullptr, std::memory_order_seq_cst);
    for (int i = 0; old != nullptr && i < 1000 && replayInUse.load (std::memory_order_seq_cst) == old; ++i)
        std::this_thread::sleep_for (std::chrono::milliseconds (1));
    replayOwned.reset();
}

capture::ReplayStatus Engine::getReplayStatus() const
{
    capture::ReplayStatus s;
    const auto* r = replayOwned.get();
    if (r == nullptr)
        return s;
    const int state = r->state.load (std::memory_order_acquire);
    const double rate = r->getTake().control.sampleRate > 0.0 ? r->getTake().control.sampleRate : 48000.0;
    s.active = true;
    s.playing = r->shownPlaying.load (std::memory_order_relaxed);
    s.finished = state == LiveReplay::finished;
    s.looping = state == LiveReplay::looping;
    s.heard = r->wantHeard.load (std::memory_order_relaxed);
    s.hasHeard = r->getTake().heard.has_value();
    s.position = r->shownPosition.load (std::memory_order_relaxed);
    s.seconds = static_cast<double> (s.position) / rate;
    s.from = r->from;
    s.to = r->end;
    s.start = r->startSample;
    s.verified = r->shownVerified.load (std::memory_order_relaxed);
    s.diverged = r->shownDiverged.load (std::memory_order_relaxed);
    s.firstDivergent = r->shownFirstDivergent.load (std::memory_order_relaxed);
    const auto& starts = r->getTake().startOf;
    if (s.firstDivergent >= 0 && static_cast<std::size_t> (s.firstDivergent) < starts.size())
        s.divergentSeconds = static_cast<double> (starts[static_cast<std::size_t> (s.firstDivergent)]) / rate;
    s.underruns = r->shownUnderruns.load (std::memory_order_relaxed);
    s.lateLandings = r->shownLate.load (std::memory_order_relaxed);
    s.exactPossible = r->exactPossible && s.lateLandings == 0;
    s.notes = r->notes;
    return s;
}

void Engine::setReplayHeard (bool heard) noexcept
{
    if (auto* r = replayOwned.get())
        r->wantHeard.store (heard && r->getTake().heard.has_value(), std::memory_order_release);
}

bool Engine::getReplayPad (ControllerState& pad) const noexcept
{
    const auto* r = replayOwned.get();
    return r != nullptr && r->shownPlaying.load (std::memory_order_relaxed) && r->readPad (pad);
}

std::shared_ptr<const capture::LoadedTake> Engine::getReplayTake() const
{
    return replayOwned != nullptr ? replayOwned->take : nullptr;
}

//==============================================================================
// Audio thread

std::uint32_t Engine::peekEpoch() noexcept
{
    EngineSnapshot* snapshot = current.load (std::memory_order_seq_cst);
    for (;;)
    {
        acquired.store (snapshot, std::memory_order_seq_cst);
        auto* again = current.load (std::memory_order_seq_cst);
        if (again == snapshot)
            break;
        snapshot = again;
    }
    const auto epoch = snapshot != nullptr ? snapshot->freshEpoch : std::numeric_limits<std::uint32_t>::max();
    acquired.store (nullptr, std::memory_order_release);
    return epoch;
}

void Engine::finishReplay (LiveReplay& r, int state) noexcept
{
    if (state == LiveReplay::finished)
    {
        powerPhase = 0.0;  // live again once it is removed: fade in
        kept.store (nullptr, std::memory_order_seq_cst);
    }
    r.shownPlaying.store (false, std::memory_order_relaxed);
    r.state.store (state, std::memory_order_release);
}

void Engine::processReplay (LiveReplay& r, float* const* outputs, int numOutputs, int n) noexcept
{
    numOutputs = std::min (numOutputs, LiveReplay::maxChannels);
    for (int ch = 0; ch < numOutputs; ++ch)
        if (outputs[ch] != nullptr)
            std::memset (outputs[ch], 0, sizeof (float) * static_cast<std::size_t> (n));

    int state = r.state.load (std::memory_order_relaxed);
    const bool stop = r.stopRequested.load (std::memory_order_acquire);
    if (stop && (state == LiveReplay::arming || state == LiveReplay::waitingFresh || state == LiveReplay::looping))
    {
        finishReplay (r, LiveReplay::finished);  // nothing of the take is heard yet (or any more)
        return;
    }
    if (state == LiveReplay::looping || state == LiveReplay::finished)
        return;

    if (state == LiveReplay::arming)
    {
        if (peekEpoch() == r.armedEpoch)
        {
            state = LiveReplay::waitingFresh;  // the fresh start is already there (no audio ran meanwhile)
        }
        else
        {
            // Fade out what plays now: the rig, fed silence (no mic, no pad), as the fresh start
            // will drop it
            if (r.fadePhase > 0.0)
            {
                Feed quiet;
                quiet.bindings = false;  // no graph action fires now (startReplay drops the earlier ones)
                processCore (nullptr, 0, outputs, numOutputs, n, &idlePad, nullptr, nullptr, &quiet, nullptr);
                const double step = 1.0 / r.fade;
                for (int i = 0; i < n; ++i)
                {
                    r.fadePhase = std::max (0.0, r.fadePhase - step);
                    const auto g = static_cast<float> (raisedCosine (r.fadePhase));
                    for (int ch = 0; ch < numOutputs; ++ch)
                        if (outputs[ch] != nullptr)
                            outputs[ch][i] *= g;
                }
            }
            if (r.fadePhase <= 0.0)
                r.state.store (LiveReplay::waitingFresh, std::memory_order_release);
            return;
        }
    }

    if (state == LiveReplay::waitingFresh)
    {
        if (peekEpoch() != r.armedEpoch)
            return;
        // The fresh start's first callback: the take begins here, as offline replay does
        r.liveBase = graphActions.getFired();
        r.landed = r.takeBase;
        replayLandedLive.store (r.liveBase, std::memory_order_release);
        tempoClock.setState (r.startClock);
        kept.store (nullptr, std::memory_order_seq_cst);
        r.begun = true;
        r.fadePhase = 1.0;
        state = LiveReplay::running;
        r.state.store (state, std::memory_order_release);
        r.shownPlaying.store (true, std::memory_order_relaxed);
    }

    if (stop && state == LiveReplay::running)
    {
        state = LiveReplay::ending;
        r.state.store (state, std::memory_order_release);
    }

    // Run the take's callbacks into the FIFO, keeping `lead` samples ahead of the device. While
    // it fills the lead it runs one device block's worth (the device hears silence); later up to
    // 1.25 blocks, so a lead used up waiting for a compile comes back without a CPU spike
    const auto atEnd = [&r] { return r.feeder.done() || r.feeder.samplePosition() >= r.end; };
    const int budget = r.primed ? n + n / 4 : n;
    int produced = 0;
    while (produced < budget && r.fill < n + r.lead && ! atEnd())
    {
        const auto* next = r.feeder.peek();
        if (r.fill + next->n > r.capacity)
            break;
        if (! runReplayCallback (r, numOutputs))
        {
            r.waited += n;  // waiting for a graph action's compile
            break;
        }
        produced += next->n;
    }

    if (! r.primed)
    {
        if (r.fill < r.lead && ! atEnd())
            return;
        r.primed = true;
    }
    consumeReplay (r, outputs, numOutputs, n);

    r.shownPosition.store (r.readPosition, std::memory_order_relaxed);
    r.shownVerified.store (r.feeder.verified, std::memory_order_relaxed);
    r.shownDiverged.store (r.feeder.diverged, std::memory_order_relaxed);
    r.shownFirstDivergent.store (r.feeder.firstDivergent, std::memory_order_relaxed);

    const bool consumed = r.readPosition >= r.end || (r.fill == 0 && atEnd());
    if (state == LiveReplay::ending && r.fadePhase <= 0.0)
        finishReplay (r, LiveReplay::finished);
    else if (consumed)
        finishReplay (r, state == LiveReplay::running && r.settings.loop ? LiveReplay::looping : LiveReplay::finished);
}

bool Engine::runReplayCallback (LiveReplay& r, int numOutputs) noexcept
{
    const auto* record = r.feeder.peek();
    if (record->graphLanded.has_value())
    {
        const auto seq = *record->graphLanded;
        if (seq > r.landed || (seq == r.landed && r.landingAt == r.feeder.position()))  // (again: waiting for it)
        {
            // Its rig change lands here. If the replay fired it and the compile isn't published
            // yet, wait (the lead plays meanwhile); after maxWait it lands when it comes (late)
            // (The compiler may skip an action's own rig when the take landed a later one
            // with it: replayLandedLive)
            r.landed = seq;
            r.landingAt = r.feeder.position();
            replayLandedLive.store (r.liveBase + (seq - r.takeBase), std::memory_order_release);
            const bool fired = r.toTake (graphActions.getFired()) >= seq;
            const bool compiled = r.toTake (latestGraphSeq.load (std::memory_order_acquire)) >= seq;
            if (fired && ! compiled)
            {
                if (r.waited < r.maxWait)
                    return false;
                r.shownLate.fetch_add (1, std::memory_order_relaxed);
            }
        }
    }
    r.waited = 0;

    const auto& c = r.feeder.next();
    const int numProc = std::min (LiveReplay::maxChannels, std::max (numOutputs, r.getTake().numOuts));
    const Feed feed { c.tempo, c.numTempo, c.clock, r.chunkLimit };
    processCore (c.inputs, c.numInputs, r.scratchOut.data(), numProc, c.n, c.pad, c.midi, c.midiEvents, &feed, &r);
    r.feeder.verify (c, r.scratchOut.data(), numProc);
    r.publishPad (*c.pad);

    // Into the FIFO
    const int cap = r.capacity;
    const int write = (r.readIndex + r.fill) % cap;
    const int first = std::min (c.n, cap - write);
    for (int ch = 0; ch < numOutputs; ++ch)
    {
        float* ring = r.fifo.data() + static_cast<std::size_t> (ch) * static_cast<std::size_t> (cap);
        const float* src = r.scratchOut[static_cast<std::size_t> (ch)];
        std::memcpy (ring + write, src, sizeof (float) * static_cast<std::size_t> (first));
        if (c.n > first)
            std::memcpy (ring, src + first, sizeof (float) * static_cast<std::size_t> (c.n - first));
    }
    r.fill += c.n;
    return true;
}

void Engine::consumeReplay (LiveReplay& r, float* const* outputs, int numOutputs, int n) noexcept
{
    const auto& take = r.getTake();
    int avail = std::min (r.fill, n);
    if (r.readPosition >= r.end)
        avail = 0;
    else if (r.readPosition + static_cast<std::uint64_t> (avail) > r.end)
        avail = static_cast<int> (r.end - r.readPosition);
    const bool atEnd = r.feeder.done() || r.feeder.samplePosition() >= r.end;
    if (avail < n && ! (atEnd && r.fill == avail))
        r.shownUnderruns.fetch_add (1, std::memory_order_relaxed);

    const bool region = r.from > r.startSample;      // a pre-roll before `from`
    const bool cutEnd = r.end < take.samples;        // fades out before `end`
    const double step = 1.0 / r.fade;
    const bool ending = r.state.load (std::memory_order_relaxed) == LiveReplay::ending;
    const double abTarget = r.wantHeard.load (std::memory_order_relaxed) ? 1.0 : 0.0;
    const int cap = r.capacity;
    const int piece = static_cast<int> (r.gainRig.size());

    for (int done = 0; done < avail;)
    {
        const int count = std::min (piece, avail - done);
        for (int i = 0; i < count; ++i)
        {
            const auto p = r.readPosition + static_cast<std::uint64_t> (done + i);
            double m = 1.0;
            if (region)
                m = p < r.from ? 0.0 : (p < r.from + static_cast<std::uint64_t> (r.fade) ? raisedCosine (static_cast<double> (p - r.from + 1) * step) : 1.0);
            if (cutEnd && p + static_cast<std::uint64_t> (r.fade) > r.end)
                m *= raisedCosine (static_cast<double> (r.end - p) * step);
            if (ending)
            {
                r.fadePhase = std::max (0.0, r.fadePhase - step);
                m *= raisedCosine (r.fadePhase);
            }
            if (r.abPhase != abTarget)
                r.abPhase = abTarget > r.abPhase ? std::min (abTarget, r.abPhase + step) : std::max (abTarget, r.abPhase - step);
            const auto g = static_cast<float> (raisedCosine (r.abPhase));
            r.gainRig[static_cast<std::size_t> (i)] = static_cast<float> (m) * (1.0f - g);
            r.gainHeard[static_cast<std::size_t> (i)] = static_cast<float> (m) * g;
        }

        for (int ch = 0; ch < numOutputs; ++ch)
        {
            float* out = outputs[ch];
            if (out == nullptr)
                continue;
            out += done;
            const float* ring = r.fifo.data() + static_cast<std::size_t> (ch) * static_cast<std::size_t> (cap);
            const int hc = r.heardOf[static_cast<std::size_t> (ch)];
            const std::vector<float>* heard = hc >= 0 ? &take.heard->channels[static_cast<std::size_t> (hc)] : nullptr;
            int index = (r.readIndex + done) % cap;
            for (int i = 0; i < count; ++i)
            {
                const float x = ring[index];
                index = index + 1 == cap ? 0 : index + 1;
                const float gr = r.gainRig[static_cast<std::size_t> (i)], gh = r.gainHeard[static_cast<std::size_t> (i)];
                if (gh == 0.0f)
                {
                    out[i] = gr == 1.0f ? x : x * gr;  // the rig alone: its samples untouched
                    continue;
                }
                const auto p = r.readPosition + static_cast<std::uint64_t> (done + i);
                const float h = heard != nullptr && p < heard->size() ? (*heard)[static_cast<std::size_t> (p)] : 0.0f;
                out[i] = gr == 0.0f ? (gh == 1.0f ? h : h * gh) : x * gr + h * gh;
            }
        }
        done += count;
    }

    r.readIndex = (r.readIndex + avail) % cap;
    r.fill -= avail;
    r.readPosition += static_cast<std::uint64_t> (avail);
    if (avail == n || ! ending)
        return;
    // Ran out while fading: the fade is over
    r.fadePhase = 0.0;
}

} // namespace tubarig
