// SPDX-License-Identifier: GPL-2.0-or-later
#include "LooperBlock.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace looper
{
void TapProcessor::prepare (double sampleRate) noexcept
{
    holdMax = std::max<std::int64_t> (1, std::llround (0.400 * sampleRate));
    window = std::max<std::int64_t> (1, std::llround (0.400 * sampleRate));
    reset();
}

void TapProcessor::reset() noexcept
{
    prevPressed = ignoreNextRelease = timingHold = windowOpen = false;
    holdSamples = windowRemaining = 0;
    tapCount = 0;
}

TapProcessor::Event TapProcessor::step (bool pressed, LooperState state) noexcept
{
    Event event = Event::none;
    if (pressed && ! prevPressed)
    {
        if (state == LooperState::stopped)
        {
            ignoreNextRelease = true;
            timingHold = windowOpen = false;
            tapCount = 0;
            prevPressed = pressed;
            return Event::start;
        }
        ignoreNextRelease = false;
        timingHold = true;
        holdSamples = 0;
    }
    if (pressed && timingHold)
        ++holdSamples;
    if (! pressed && prevPressed)
    {
        if (ignoreNextRelease)
            ignoreNextRelease = false;
        else if (timingHold)
        {
            timingHold = false;
            if (holdSamples < holdMax)
            {
                tapCount = std::min (4, tapCount + 1);
                if (! windowOpen)
                {
                    windowOpen = true;
                    windowRemaining = window;
                }
            }
        }
    }
    if (windowOpen && --windowRemaining <= 0)
    {
        windowOpen = false;
        const int k = tapCount;
        tapCount = 0;
        if (k == 1)
            event = Event::singleTap;
        else if (k >= 2)
            event = Event::multiTap;
    }
    prevPressed = pressed;
    return event;
}
} // namespace looper

namespace
{
double wrapHalf (double x) noexcept { return x - std::floor (x + 0.5); }  // into [-0.5, 0.5)
} // namespace

BlockInfo LooperBlock::info() const
{
    BlockInfo b;
    b.type = "Looper";
    b.variant = "Dual-head";
    b.inputs = { { "in", PortSpec::autoChannels }, PortSpec::modulation ("mod"), { "fx", 2 }, PortSpec::modulation ("mod fx") };
    b.outputs = { { "dry", 2 }, { "loop", 2 }, PortSpec::modulation ("mod dry"), PortSpec::modulation ("mod wet") };
    b.dryWetOutputs = true;
    b.modLane = true;
    b.fxInlets = true;
    b.params = {
        { "button", "Button", 0.0f, 1.0f, 0.0f, Taper::toggle, "", SmoothMode::none, 20.0f, "button" },
        { "looper_length", "Length", static_cast<float> (minBars), static_cast<float> (maxBars), 8.0f, Taper::integer, "bars",
          SmoothMode::none, 20.0f, "length" },
    };
    b.tailPolicy = TailPolicy::ringOut;
    b.latencyMeasurable = false;
    return b;
}

void LooperBlock::prepare (double sampleRate, int)
{
    sr = sampleRate;
    allocLen = static_cast<std::int64_t> (std::ceil (bufferSeconds * sr)) + 16;
    bufL.assign (static_cast<std::size_t> (allocLen), 0.0f);
    bufR.assign (static_cast<std::size_t> (allocLen), 0.0f);
    lane.prepare (static_cast<std::size_t> (allocLen));
    fadeSamples = std::max<std::int64_t> (1, std::llround (fadeSeconds * sr));
    armDelay = std::max<std::int64_t> (1, std::llround (armSeconds * sr));
    gateEnv.setTimes (1.0, gateRelease * sr);
    masterFade.setTimes (fadeSeconds * sr, fadeSeconds * sr);
    fxGuard.prepare (sr);
    taps.prepare (sr);
    reset();
}

void LooperBlock::prepareInput (int port)
{
    if (port == 1 || port == 3)
        lane.allocate();
}

void LooperBlock::reset() noexcept
{
    // No buffer clear: heads only ever read what this recording wrote (1..recLength)
    taps.reset();
    gateEnv.reset (0.0);
    fxGuard.reset();
    masterFade.reset (1.0);
    state = LooperState::stopped;
    activeBars = pendingBars();
    recActive = bufferFull = false;
    writeIdx = recLength = 0;
    headA = {};
    headB = {};
    started = false;
    prevPhiBar = phiLoop = 0.0;
    armRemaining = 0;
    accumEnabled = triggersEnabled = false;
    accum = 0;
    clearing = false;
    prevBypassed = getParam (numBlockParams() + bypass) >= 0.5f;
    beats.reset();
    publish (0.0);
}

int LooperBlock::pendingBars() const noexcept
{
    return std::clamp (static_cast<int> (std::lround (getParam (looperLength))), minBars, maxBars);
}

float LooperBlock::tailEstimateSeconds() const
{
    const auto t = tempoMemo.context();
    const double barsSec = static_cast<double> (stBars.load (std::memory_order_relaxed)) * t.beatsPerBar * 60.0 / std::max (20.0, t.bpm);
    return static_cast<float> (std::clamp (barsSec + 0.10, 0.10, 12.0));
}

LooperStatus LooperBlock::getLooperStatus() const noexcept
{
    LooperStatus s;
    s.state = static_cast<LooperState> (stState.load (std::memory_order_relaxed));
    s.activeBars = stBars.load (std::memory_order_relaxed);
    s.recordProgress = stRec.load (std::memory_order_relaxed);
    s.headAProgress = stHeadA.load (std::memory_order_relaxed);
    s.headBProgress = stHeadB.load (std::memory_order_relaxed);
    s.headAActive = stActiveA.load (std::memory_order_relaxed);
    s.headBActive = stActiveB.load (std::memory_order_relaxed);
    s.position = stPosition.load (std::memory_order_relaxed);
    s.loopStarts = stLoopStarts.load (std::memory_order_relaxed);
    s.finishes = stFinishes.load (std::memory_order_relaxed);
    s.hasLoop = s.state != LooperState::stopped;
    return s;
}

void LooperBlock::publish (double loopSamples) noexcept
{
    const double inv = loopSamples > 0.0 ? 1.0 / loopSamples : 0.0;
    stState.store (static_cast<int> (state), std::memory_order_relaxed);
    stBars.store (activeBars, std::memory_order_relaxed);
    stRec.store (state == LooperState::recording ? static_cast<float> (static_cast<double> (recLength) * inv) : 0.0f, std::memory_order_relaxed);
    stHeadA.store (headA.active ? static_cast<float> (static_cast<double> (headA.idx) * inv) : 0.0f, std::memory_order_relaxed);
    stHeadB.store (headB.active ? static_cast<float> (static_cast<double> (headB.idx) * inv) : 0.0f, std::memory_order_relaxed);
    stActiveA.store (headA.active, std::memory_order_relaxed);
    stActiveB.store (headB.active, std::memory_order_relaxed);
    stPosition.store (state == LooperState::stopped ? 0.0f : static_cast<float> (phiLoop), std::memory_order_relaxed);
    stLoopStarts.store (loopStarts, std::memory_order_relaxed);
    stFinishes.store (finishes, std::memory_order_relaxed);
}

void LooperBlock::startRecord() noexcept
{
    state = LooperState::recording;
    activeBars = pendingBars();
    recActive = true;
    bufferFull = false;
    fxGuard.start();
    writeIdx = recLength = 0;
    headA = {};
    headB = {};
    phiLoop = 0.0;
    ++loopStarts;  // the press is the loop's first start
    armRemaining = armDelay;
    accumEnabled = triggersEnabled = false;
    accum = 0;
}

void LooperBlock::startClear() noexcept
{
    recActive = false;
    writeIdx = 0;
    triggersEnabled = accumEnabled = false;
    armRemaining = 0;
    clearing = true;
}

void LooperBlock::fadeRecordingEnd() noexcept
{
    // A retroactive linear fade over the last 20 ms written, to 0 at the last sample
    const std::int64_t last = std::min (writeIdx, allocLen - 1);
    const std::int64_t m = std::min (fadeSamples, last);
    float* mod = lane.get();
    for (std::int64_t k = 0; k < m; ++k)
    {
        const auto g = static_cast<float> (static_cast<double> (k) / static_cast<double> (m));
        bufL[static_cast<std::size_t> (last - k)] *= g;
        bufR[static_cast<std::size_t> (last - k)] *= g;
        if (mod != nullptr)
            mod[last - k] *= g;
    }
}

void LooperBlock::finishRecording (bool fadeEnd) noexcept
{
    if (fadeEnd && recActive && writeIdx > 0)
        fadeRecordingEnd();
    recActive = false;
    writeIdx = 0;
}

void LooperBlock::toStopped() noexcept
{
    headA = {};
    headB = {};
    recActive = false;
    writeIdx = recLength = 0;
    accum = 0;
    accumEnabled = triggersEnabled = false;
    armRemaining = 0;
    state = LooperState::stopped;
    activeBars = pendingBars();
}

void LooperBlock::process (AudioPorts& audio, ControlPorts& control, int n) noexcept
{
    const auto& t = *control.tempo;
    tempoMemo.store (t);
    beats.begin (t, sr, n);
    const double bpb = std::max (1.0, beats.beatsPerBar());

    const ChannelBuffer* in = audio.numInputs > 0 ? audio.inputs[0] : nullptr;
    const float* inL = in != nullptr ? in->channel (0) : nullptr;
    const float* inR = in != nullptr ? in->channel (std::min (1, in->getNumChannels() - 1)) : nullptr;
    // The effects beside the input: heard as they are, recorded as fxGuard says
    const bool hasFx = audio.numInputs > 2 && audio.connected[2];
    const float* fxL = hasFx ? audio.inputs[2]->channel (0) : nullptr;
    const float* fxR = hasFx ? audio.inputs[2]->channel (1) : nullptr;
    auto* loopPort = audio.outputs[audio.numOutputs > 1 ? 1 : 0];
    float* loopL = loopPort->channel (0);
    float* loopR = loopPort->channel (1);
    float* dryL = audio.numOutputs > 1 ? audio.outputs[0]->channel (0) : nullptr;
    float* dryR = audio.numOutputs > 1 ? audio.outputs[0]->channel (1) : nullptr;

    // The modulation lane (null until `mod` is wired: its outlets are then 0)
    float* const mod = lane.get();
    const float* modIn = audio.numInputs > 1 ? audio.inputs[1]->channel (0) : nullptr;
    const float* modFxIn = audio.numInputs > 3 && audio.connected[3] ? audio.inputs[3]->channel (0) : nullptr;
    float* modDry = audio.numOutputs > 3 ? audio.outputs[2]->channel (0) : nullptr;
    float* modWet = audio.numOutputs > 3 ? audio.outputs[3]->channel (0) : nullptr;
    if (mod == nullptr && modDry != nullptr)
    {
        audio.outputs[2]->clear (n);
        audio.outputs[3]->clear (n);
    }

    if (state == LooperState::stopped)
        activeBars = pendingBars();

    // Bypass (ring-out): let what is sounding finish
    const bool bypassed = getParam (numBlockParams() + bypass) >= 0.5f;
    if (bypassed && ! prevBypassed && ! clearing)
    {
        if (state == LooperState::playing)
        {
            state = LooperState::stopping;
            triggersEnabled = false;
        }
        else if (state == LooperState::recording)
        {
            if (accum >= 1)
            {
                finishRecording (true);
                state = LooperState::stopping;
                triggersEnabled = false;
            }
            else
                startClear();
        }
    }
    else if (! bypassed && prevBypassed && state == LooperState::stopping && ! clearing)
    {
        // Back from bypass while still stopping (the node may have stopped running once the
        // tail went quiet, leaving the pass unfinished): fade out and be ready to record
        startClear();
    }
    prevBypassed = bypassed;

    for (int i = 0; i < n; ++i)
    {
        // The 1-bar phasor's slope (wrapped, so a transport jump is at most half a bar)
        const double phiBar = tempo::frac (beats.beatAt (static_cast<double> (i)) / bpb);
        if (! started)
        {
            prevPhiBar = phiBar;
            started = true;
        }
        const double dBar = wrapHalf (phiBar - prevPhiBar);
        prevPhiBar = phiBar;

        // The button
        const bool pressed = getParam (button) >= 0.5f;
        bool rStart = false;
        switch (taps.step (pressed, state))
        {
            case looper::TapProcessor::Event::start:
                if (state == LooperState::stopped && ! bypassed && ! clearing)
                {
                    startRecord();
                    rStart = true;
                }
                break;
            case looper::TapProcessor::Event::singleTap:
                if (state == LooperState::playing && ! clearing)
                {
                    state = LooperState::stopping;
                    triggersEnabled = false;
                }
                break;
            case looper::TapProcessor::Event::multiTap:
                if (state != LooperState::stopped)
                    startClear();
                break;
            case looper::TapProcessor::Event::none:
                break;
        }

        // The N-bar loop ramp, from 0 at the press; a wrap is a new loop pass
        bool wrapPulse = false;
        if (rStart)
            phiLoop = 0.0;
        else
        {
            const double prev = phiLoop;
            phiLoop = tempo::frac (phiLoop + dBar / static_cast<double> (activeBars));
            wrapPulse = phiLoop - prev <= -0.99;
        }

        if (armRemaining > 0 && --armRemaining == 0 && ! clearing)
            accumEnabled = triggersEnabled = (state == LooperState::recording);

        if (wrapPulse && state != LooperState::stopped && ! clearing)
            ++loopStarts;
        if (accumEnabled && wrapPulse)
        {
            ++accum;
            if (triggersEnabled)
            {
                Head& h = (accum % 2) == 1 ? headB : headA;
                h.active = true;
                h.idx = 0;
            }
        }

        // Input, and its peak envelope for the gate
        const float dl = inL != nullptr ? inL[i] : 0.0f;
        const float dr = inR != nullptr ? inR[i] : 0.0f;
        const float fl = hasFx ? fxL[i] : 0.0f;
        const float fr = hasFx ? fxR[i] : 0.0f;
        const float gFx = fxGuard.process (fl, fr);
        const float xl = dl + fl * gFx;
        const float xr = dr + fr * gFx;
        const float dm = mod != nullptr && modIn != nullptr ? modIn[i] : 0.0f;
        const float fm = mod != nullptr && modFxIn != nullptr ? modFxIn[i] : 0.0f;
        const float xm = clampMod (dm + fm * gFx);
        const double env = gateEnv.process (static_cast<double> (std::max (std::abs (xl), std::abs (xr))));

        // Auto-stop, only while recording
        if (state == LooperState::recording && ! clearing)
        {
            const bool hardCap = accum >= 2;
            if (hardCap || (accum >= 1 && env < gateThreshold))
            {
                finishRecording (hardCap);
                state = LooperState::playing;
            }
        }

        if (recActive)
        {
            if (writeIdx + 1 < allocLen)
            {
                ++writeIdx;
                recLength = std::max (recLength, writeIdx);
                const float gIn = static_cast<float> (static_cast<double> (std::min (writeIdx, fadeSamples)) / static_cast<double> (fadeSamples));
                bufL[static_cast<std::size_t> (writeIdx)] = xl * gIn;
                bufR[static_cast<std::size_t> (writeIdx)] = xr * gIn;
                if (mod != nullptr)
                    mod[writeIdx] = xm * gIn;
            }
            else if (! bufferFull)
            {
                // Out of buffer: end what was written with a fade and stop writing
                fadeRecordingEnd();
                bufferFull = true;
            }
        }

        // The heads
        float yl = 0.0f, yr = 0.0f, ym = 0.0f;
        for (Head* h : { &headA, &headB })
        {
            if (! h->active)
                continue;
            if (++h->idx > recLength || h->idx >= allocLen)
            {
                h->active = false;
                h->idx = 0;
                continue;
            }
            yl += bufL[static_cast<std::size_t> (h->idx)];
            yr += bufR[static_cast<std::size_t> (h->idx)];
            if (mod != nullptr)
                ym += mod[h->idx];
        }

        const auto gMute = static_cast<float> (masterFade.process (clearing ? 0.0 : 1.0));
        loopL[i] = yl * gMute;
        loopR[i] = yr * gMute;
        if (mod != nullptr && modDry != nullptr)
        {
            modDry[i] = clampMod (dm + fm);
            modWet[i] = clampMod (ym) * gMute;
        }
        if (dryL != nullptr)
        {
            dryL[i] = dl + fl;
            dryR[i] = dr + fr;
        }

        if (clearing && gMute <= 1.0e-6f)
        {
            toStopped();
            clearing = false;
            masterFade.reset (1.0);
        }
        else if (state == LooperState::stopping && ! headA.active && ! headB.active && ! triggersEnabled)
        {
            toStopped();
            ++finishes;
        }
    }

    const double bps = beats.beatsPerSample();
    publish (bps > 0.0 ? static_cast<double> (activeBars) * bpb / bps : 0.0);
}

} // namespace tubarig
