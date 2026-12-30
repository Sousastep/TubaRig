// SPDX-License-Identifier: GPL-2.0-or-later
#include "OverdubLooperBlock.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
constexpr double tie = 1.0e-9;  // beats: an event at beat e starts on the first sample at or after e - tie
constexpr double pi = 3.141592653589793;

inline float hermite (float xm1, float x0, float x1, float x2, float f) noexcept
{
    const float c1 = 0.5f * (x1 - xm1);
    const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
    const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
    return ((c3 * f + c2) * f + c1) * f + x0;
}

} // namespace

BlockInfo OverdubLooperBlock::info() const
{
    BlockInfo b;
    b.type = "Looper";
    b.variant = "Overdub";
    b.inputs = { { "in", PortSpec::autoChannels }, PortSpec::modulation ("mod"), { "fx", 2 }, PortSpec::modulation ("mod fx") };
    b.outputs = { { "dry", 2 }, { "loop", 2 }, PortSpec::modulation ("mod dry"), PortSpec::modulation ("mod wet") };
    b.dryWetOutputs = true;
    b.modLane = true;
    b.fxInlets = true;
    b.params = {
        { "button", "Button", 0.0f, 1.0f, 0.0f, Taper::toggle, "", SmoothMode::none, 0.0f, "button" },
        { "quantize", "Quantize", 0.0f, 2.0f, 2.0f, Taper::integer, "", SmoothMode::none, 0.0f, "quantize" },
        { "looper_length", "Length", 0.0f, 5.0f, 0.0f, Taper::integer, "", SmoothMode::none, 0.0f, "overdub_length" },
        { "overdub_fb", "Overdub feedback", 0.0f, 100.0f, 100.0f, Taper::linear, "%", SmoothMode::none, 0.0f, "overdub_fb" },
        silentAtMin ({ "loop_level_db", "Loop level", -60.0f, 6.0f, 0.0f, Taper::decibels, "dB", SmoothMode::linear, 20.0f, "loop_level" }),
    };
    b.params[quantize].choices = "Free|Beat|Bar";
    b.params[looperLength].choices = "Auto|1 bar|2 bars|4 bars|8 bars|16 bars";
    b.tailPolicy = TailPolicy::ringOut;
    b.latencyMeasurable = false;
    return b;
}

void OverdubLooperBlock::prepare (double sampleRate, int maxBlockSize)
{
    (void) maxBlockSize;
    sr = sampleRate;
    seamLength = std::max<std::int64_t> (1, std::llround (seamSeconds * sr));
    capacity = static_cast<std::int64_t> (bufferSeconds * sr) + seamLength + 8;
    for (auto& b : buf)  // 3 x 2 x 60 s: ~69 MB at 48 kHz
        for (auto& ch : b)
            ch.assign (static_cast<std::size_t> (capacity), 0.0f);
    lane.prepare (static_cast<std::size_t> (3 * capacity));
    mod = lane.get();
    stamp.assign (static_cast<std::size_t> (capacity), 0);
    gStep = static_cast<float> (1.0 / (seamSeconds * sr));
    doubleTapSamples = std::llround (doubleTapSeconds * sr);
    holdSamples = std::llround (holdSeconds * sr);
    level.prepare (sr, 20.0f);
    fxGuard.prepare (sr);
    reset();
}

void OverdubLooperBlock::prepareInput (int port)
{
    if (port == 1 || port == 3)
        lane.allocate();  // process() picks it up
}

void OverdubLooperBlock::reset() noexcept
{
    // The buffers are never cleared here: nothing reads past what this recording wrote
    clearAll();
    prevPressed = holdFired = lastWasDouble = false;
    clock = 0;
    lastDown = -doubleTapSamples - 1;
    lastAction = Action::none;
    prevBypassed = getParam (numBlockParams() + EffectNode::bypass) >= 0.5f;
    level.reset (dbToGainOrOff (getParam (loopLevelDb)));
    fxGuard.reset();
    beats.reset();
    publish();
}

LooperStatus OverdubLooperBlock::getLooperStatus() const noexcept
{
    LooperStatus s;
    s.state = static_cast<LooperState> (stState.load (std::memory_order_relaxed));
    s.activeBars = stBars.load (std::memory_order_relaxed);
    s.recordProgress = stRec.load (std::memory_order_relaxed);
    s.position = stPosition.load (std::memory_order_relaxed);
    s.headAProgress = s.position;
    s.headAActive = s.state == LooperState::playing || s.state == LooperState::overdubbing;
    s.hasLoop = stHasLoop.load (std::memory_order_relaxed);
    s.canUndo = stUndo.load (std::memory_order_relaxed);
    s.canRedo = stRedo.load (std::memory_order_relaxed);
    s.loopStarts = stLoopStarts.load (std::memory_order_relaxed);
    return s;
}

void OverdubLooperBlock::publish() noexcept
{
    stState.store (static_cast<int> (state), std::memory_order_relaxed);
    stBars.store (loopBars, std::memory_order_relaxed);
    float rec = 0.0f;
    if (state == LooperState::recording)
    {
        const double bpb = beats.beatsPerBar();
        const double e = std::max (0.0, beats.beatAt (0.0) - recStartBeat);
        rec = closeBeat >= 0.0 ? static_cast<float> (e / std::max (1.0e-9, closeBeat - recStartBeat)) : static_cast<float> (tempo::frac (e / bpb));
    }
    stRec.store (rec, std::memory_order_relaxed);
    const bool sounding = hasLoop && (state == LooperState::playing || state == LooperState::overdubbing);
    stPosition.store (sounding && loopLength > 0.0 ? static_cast<float> (position / loopLength) : 0.0f, std::memory_order_relaxed);
    stHasLoop.store (hasLoop, std::memory_order_relaxed);
    stUndo.store (canUndo, std::memory_order_relaxed);
    stRedo.store (canRedo, std::memory_order_relaxed);
    stLoopStarts.store (loopStarts, std::memory_order_relaxed);
}

//==============================================================================
OverdubLooperBlock::Source OverdubLooperBlock::currentSource() const noexcept
{
    return layerActive ? layerMix : cur;
}

float OverdubLooperBlock::sampleAt (Source s, int ch, std::int64_t j) const noexcept
{
    if (loopInt <= 0)
        return 0.0f;
    j %= loopInt;
    if (j < 0)
        j += loopInt;
    const auto k = static_cast<std::size_t> (j);
    if (s == layerMix)
        return channelOf (stamp[k] == layerId ? lay : cur, ch)[k];
    return channelOf (s, ch)[k];
}

/** The seam: sample w, recorded past the loop's end, crossfaded into sample j of its start. */
void OverdubLooperBlock::seamSample (std::size_t j, std::size_t w) noexcept
{
    const float out = 0.5f + 0.5f * static_cast<float> (std::cos (pi * (static_cast<double> (j) + 0.5) / static_cast<double> (seamLength)));
    for (int ch = 0; ch < 2; ++ch)
        buf[cur][ch][j] = buf[cur][ch][j] * (1.0f - out) + buf[cur][ch][w] * out;
    if (mod != nullptr)
        modBuf (cur)[j] = modBuf (cur)[j] * (1.0f - out) + modBuf (cur)[w] * out;
}

float OverdubLooperBlock::readAt (Source s, int ch, double pos) const noexcept
{
    const double fl = std::floor (pos);
    const auto i = static_cast<std::int64_t> (fl);
    return hermite (sampleAt (s, ch, i - 1), sampleAt (s, ch, i), sampleAt (s, ch, i + 1), sampleAt (s, ch, i + 2), static_cast<float> (pos - fl));
}

double OverdubLooperBlock::lineAfter (double beat, int q) const noexcept
{
    const double grid = q == qBeat ? 1.0 : beats.beatsPerBar();
    return std::ceil ((beat - tie) / grid) * grid;
}

void OverdubLooperBlock::startCrossfade() noexcept
{
    xfading = true;
    xFade = 1.0f;
    xSource = currentSource();
    xPosition = position;
}

//==============================================================================
void OverdubLooperBlock::clearAll() noexcept
{
    hasLoop = false;
    state = LooperState::stopped;
    pending = {};
    layerActive = overdubbing = false;
    canUndo = canRedo = false;
    closed = false;
    closeBeat = -1.0;
    dubAfterClose = false;
    stopPending = false;
    outFade = outTarget = 0.0f;
    xfading = false;
    loopBars = 0;
    loopLength = 0.0;
    loopInt = 0;
    position = 0.0;
    prevPosition = -1.0;
    sampleClock = false;
}

void OverdubLooperBlock::stopNow() noexcept
{
    pending = {};
    overdubbing = false;  // a layer being written finishes copying when the loop plays again
    if (! hasLoop)
    {
        clearAll();
        return;
    }
    state = LooperState::stopped;
    stopPending = outFade > 0.0f;
    outTarget = 0.0f;
    outStep = static_cast<float> (1.0 / (stopSeconds * sr));
    if (! stopPending)
        prevPosition = -1.0;
}

void OverdubLooperBlock::discardLayer() noexcept
{
    if (! layerActive)
        return;
    startCrossfade();  // from the layer mix (its stamps stay until the next layer) to the committed buffer
    layerActive = overdubbing = false;
    if (state == LooperState::overdubbing)
        state = LooperState::playing;
}

void OverdubLooperBlock::startRecording (double beat) noexcept
{
    clearAll();
    state = LooperState::recording;
    recStartBeat = beat;
    recWrite = 0;
    seamDone = 0;
    fxGuard.start();
    cur = 0;
    prev = 1;
    lay = 2;
    layerId = static_cast<std::uint8_t> (layerId == 255 ? 1 : layerId + 1);
    baseId = layerId;
    const int bars = lengthBars[std::clamp (static_cast<int> (std::lround (getParam (looperLength))), 0, 5)];
    loopBars = bars;
    closeBeat = bars > 0 ? beat + bars * beats.beatsPerBar() : -1.0;
    ++loopStarts;
}

void OverdubLooperBlock::closeLoop (double beat, int i) noexcept
{
    if (state != LooperState::recording)
        return;
    const double bpb = beats.beatsPerBar();
    const double bps = std::max (1.0e-12, beats.beatsPerSample());
    const auto& t = beats.tempo();
    const bool gridOn = t.playing || t.linkActive;

    if (closeBeat >= 0.0 || gridOn)
    {
        // Whole bars on the grid: a fixed length, or Auto's nearest bar (later: wait for it)
        int n = loopBars;
        if (closeBeat < 0.0)
        {
            n = std::max (1, static_cast<int> (std::lround ((beat - recStartBeat) / bpb)));
            const double end = recStartBeat + n * bpb;
            if (end > beat + tie)
            {
                pending = { Action::closeLoop, end };
                closeBeat = end;
                loopBars = n;
                return;
            }
        }
        loopBars = n;
        loopBeats = n * bpb;
        loopLength = loopBeats / bps;
        startBeat = recStartBeat;
        sampleClock = false;
    }
    else
    {
        // Transport stopped, Link off: the recording's length is the loop; set the BPM to the
        // bar count nearest the current tempo and start the transport at the loop start
        loopLength = static_cast<double> (std::max<std::int64_t> (1, recWrite));
        const double seconds = loopLength / sr;
        auto bpmFor = [&] (int bars) { return bars * bpb * 60.0 / seconds; };
        int n = std::max (1, static_cast<int> (std::lround (seconds * t.bpm / (60.0 * bpb))));
        if (bpmFor (n) > 300.0)
            n = std::max (1, static_cast<int> (std::floor (300.0 * seconds / (60.0 * bpb))));
        if (bpmFor (n) < 20.0)
            n = static_cast<int> (std::ceil (20.0 * seconds / (60.0 * bpb)));
        loopBars = n;
        if (sink != nullptr)
        {
            loopBeats = n * bpb;
            startBeat = 0.0;
            sampleClock = true;  // until the next block, whose clock starts with this loop
            const double newBps = loopBeats / loopLength;
            sink->push ({ TempoCommand::Type::setBpm, bpmFor (n) });
            sink->push ({ TempoCommand::Type::play, 0.0 });
            pendingBeatOffset = newBps;  // times the samples left in this block (process() sends it)
            pendingBeatSample = i;
        }
        else
        {
            // No engine to set the tempo: lock to the current clock instead
            loopBeats = loopLength * bps;
            startBeat = beat;
            sampleClock = false;
        }
    }

    loopInt = std::max<std::int64_t> (1, static_cast<std::int64_t> (std::ceil (loopLength - 1.0e-6)));
    // Samples the recording didn't reach (at most one): silence
    for (std::int64_t j = recWrite; j < loopInt && j < capacity; ++j)
        for (int ch = 0; ch < 2; ++ch)
            buf[cur][ch][static_cast<std::size_t> (j)] = 0.0f;
    if (mod != nullptr)
        for (std::int64_t j = recWrite; j < loopInt && j < capacity; ++j)
            modBuf (cur)[j] = 0.0f;

    hasLoop = true;
    closed = true;
    closeBeat = -1.0;
    pending = {};
    // Recorded past the close already (Auto, late): mix that much of the seam now
    seamDone = 0;
    while (seamDone < seamLength && loopInt + seamDone < recWrite)
    {
        const auto j = static_cast<std::size_t> (seamDone);
        const auto w = static_cast<std::size_t> (loopInt + seamDone);
        seamSample (j, w);
        ++seamDone;
    }

    position = sampleClock ? 0.0 : tempo::frac ((beat - startBeat) / loopBeats) * loopLength;
    prevPosition = -1.0;
    outFade = 0.0f;
    outTarget = 1.0f;
    outStep = static_cast<float> (1.0 / (startSeconds * sr));
    ++loopStarts;
    state = LooperState::playing;
    if (dubAfterClose)
        apply (Action::punchIn, beat, i);
    dubAfterClose = false;
}

void OverdubLooperBlock::apply (Action a, double beat, int i) noexcept
{
    switch (a)
    {
        case Action::record:
            startRecording (beat);
            break;
        case Action::closeLoop:
            closeLoop (beat, i);
            break;
        case Action::punchIn:
            if (! hasLoop)
                break;
            if (xfading)  // a crossfade still reads the old layer: start on the next sample
            {
                pending = { Action::punchIn, beat };
                break;
            }
            if (! layerActive)
            {
                // A fresh id: no sample in the loop carries it (a committed layer stamps them all)
                auto next = static_cast<std::uint8_t> (layerId == 255 ? 1 : layerId + 1);
                layerId = next;
                layerActive = true;
                layerCovered = 0;
                lastWriteIndex = -1;
                gOld = 1.0f;
                gIn = 0.0f;
            }
            // Straight on from the recording (its seam still being written), or back in before the
            // punch-out has faded: the same take goes on
            if (! closed && gIn <= 0.0f)
                fxGuard.start();
            overdubbing = true;
            state = LooperState::overdubbing;
            break;
        case Action::punchOut:
            overdubbing = false;
            if (state == LooperState::overdubbing)
                state = LooperState::playing;
            break;
        case Action::playFromStop:
            if (! hasLoop)
                break;
            state = LooperState::playing;
            stopPending = false;
            startBeat = beat;
            sampleClock = false;
            position = 0.0;
            prevPosition = -1.0;
            outFade = 0.0f;
            outTarget = 1.0f;
            outStep = static_cast<float> (1.0 / (startSeconds * sr));
            ++loopStarts;
            break;
        case Action::none:
            break;
    }
}

void OverdubLooperBlock::act (Action a, double beat, bool gridOn) noexcept
{
    const int q = std::clamp (static_cast<int> (std::lround (getParam (quantize))), 0, 2);
    if (q == qFree || ! gridOn || a == Action::closeLoop)
    {
        apply (a, beat, currentSample);
        lastActionPending = false;
        return;
    }
    pending = { a, lineAfter (beat, q) };
    if (a == Action::record)
        state = LooperState::armed;
    lastActionPending = true;
    if (pending.beat <= beat + tie)  // on a line: now
    {
        const auto p = pending;
        pending = {};
        if (a == Action::record)
            state = LooperState::stopped;
        apply (p.action, beat, currentSample);
        lastActionPending = false;
    }
}

void OverdubLooperBlock::revertLast() noexcept
{
    switch (lastAction)
    {
        case Action::record:
            if (state == LooperState::armed || state == LooperState::recording)
                clearAll();
            break;
        case Action::punchIn:
            if (pending.action == Action::punchIn)
                pending = {};
            else
                discardLayer();
            break;
        case Action::playFromStop:
            if (pending.action == Action::playFromStop)
                pending = {};
            else if (state == LooperState::playing)
                stopNow();
            break;
        case Action::closeLoop:
        case Action::punchOut:
        case Action::none:
            break;
    }
    lastAction = Action::none;
}

void OverdubLooperBlock::gesture (Gesture g, double beat, bool gridOn) noexcept
{
    if (g == Gesture::single)
    {
        Action a = Action::none;
        switch (state)
        {
            case LooperState::stopped: a = hasLoop ? Action::playFromStop : Action::record; break;
            case LooperState::recording:
                if (closeBeat >= 0.0 && pending.action != Action::closeLoop)
                    dubAfterClose = ! dubAfterClose;  // a fixed length closes by itself
                else
                    a = Action::closeLoop;
                break;
            case LooperState::playing: a = Action::punchIn; break;
            case LooperState::overdubbing: a = Action::punchOut; break;
            case LooperState::armed:
            case LooperState::stopping: break;
        }
        if (a != Action::none)
            act (a, beat, gridOn);
        lastAction = a;
        lastActionTime = clock;
        return;
    }

    // Double tap and hold: undo what the press itself did, then the gesture
    if (g == Gesture::doubleTap || lastActionTime == lastDown)
        revertLast();

    if (g == Gesture::doubleTap)
    {
        if (state == LooperState::recording)
        {
            // Close at once (whole bars that have passed; Auto with the transport stopped: as
            // recorded), then stop; under a bar on the grid: nothing to keep
            const auto& t = beats.tempo();
            const double bpb = beats.beatsPerBar();
            const double e = beat - recStartBeat;
            if (t.playing || t.linkActive || closeBeat >= 0.0)
            {
                const int n = static_cast<int> (std::floor (e / bpb + tie));
                if (n < 1)
                {
                    clearAll();
                    return;
                }
                loopBars = n;
                pending = {};
                closeBeat = recStartBeat + n * bpb;  // the grid branch, with this bar count
                closeLoop (beat, currentSample);
            }
            else
            {
                closeLoop (beat, currentSample);
            }
            stopNow();
        }
        else if (state == LooperState::playing || state == LooperState::overdubbing || state == LooperState::armed)
        {
            stopNow();
        }
        return;
    }

    // Hold
    switch (state)
    {
        case LooperState::recording:
        case LooperState::armed:
            clearAll();
            break;
        case LooperState::playing:
        case LooperState::overdubbing:
            if (layerActive)
                discardLayer();
            else if (canUndo || canRedo)
            {
                startCrossfade();
                std::swap (cur, prev);
                std::swap (canUndo, canRedo);
            }
            break;
        case LooperState::stopped:
            if (hasLoop && ! stopPending)
                clearAll();
            break;
        case LooperState::stopping: break;
    }
}

//==============================================================================
void OverdubLooperBlock::process (AudioPorts& audio, ControlPorts& control, int n) noexcept
{
    const auto& t = *control.tempo;
    sink = control.tempoSink;
    beats.begin (t, sr, n);
    const bool gridOn = t.playing || t.linkActive;
    if (sampleClock)
    {
        // The block after an Auto close that set the tempo: the clock now starts with the loop
        sampleClock = false;
        prevPosition = -1.0;
    }
    level.setTarget (dbToGainOrOff (getParam (loopLevelDb)));
    const float fb = std::clamp (getParam (overdubFb) * 0.01f, 0.0f, 1.0f);

    const bool bypassed = getParam (numBlockParams() + EffectNode::bypass) >= 0.5f;
    if (bypassed && ! prevBypassed)
    {
        if (state == LooperState::recording || state == LooperState::armed)
            clearAll();
        else
            stopNow();
    }
    prevBypassed = bypassed;
    const bool down = getParam (button) >= 0.5f && ! bypassed;

    const ChannelBuffer* in = audio.numInputs > 0 ? audio.inputs[0] : nullptr;
    const float* inL = in != nullptr && in->getNumChannels() > 0 ? in->channel (0) : nullptr;
    const float* inR = in != nullptr && in->getNumChannels() > 1 ? in->channel (1) : inL;
    // The effects beside the input: heard as they are, recorded as fxGuard says
    const bool hasFx = audio.numInputs > 2 && audio.connected[2];
    const float* fxL = hasFx ? audio.inputs[2]->channel (0) : nullptr;
    const float* fxR = hasFx ? audio.inputs[2]->channel (1) : nullptr;
    // Port 0 the dry, port 1 the loop (a lone port is the loop)
    auto* loopPort = audio.numOutputs > 0 ? audio.outputs[audio.numOutputs > 1 ? 1 : 0] : nullptr;
    float* outL = loopPort != nullptr ? loopPort->channel (0) : nullptr;
    float* outR = loopPort != nullptr && loopPort->getNumChannels() > 1 ? loopPort->channel (1) : nullptr;
    if (audio.numOutputs > 1)
    {
        auto& dry = *audio.outputs[0];
        for (int ch = 0; ch < dry.getNumChannels(); ++ch)
        {
            const float* src = ch == 0 ? inL : inR;
            if (src != nullptr)
                std::copy_n (src, n, dry.channel (ch));
            else
                std::fill_n (dry.channel (ch), n, 0.0f);
            if (const float* fx = ch == 0 ? fxL : fxR; fx != nullptr)
                for (int i = 0; i < n; ++i)
                    dry.channel (ch)[i] += fx[i];
        }
    }

    // The modulation lane (null until `mod` is wired: its outlets are then 0)
    mod = lane.get();
    const float* modIn = audio.numInputs > 1 ? audio.inputs[1]->channel (0) : nullptr;
    const float* modFxIn = audio.numInputs > 3 && audio.connected[3] ? audio.inputs[3]->channel (0) : nullptr;
    float* modDry = mod != nullptr && audio.numOutputs > 3 ? audio.outputs[2]->channel (0) : nullptr;
    float* modWet = mod != nullptr && audio.numOutputs > 3 ? audio.outputs[3]->channel (0) : nullptr;
    if (mod == nullptr && audio.numOutputs > 3)
    {
        audio.outputs[2]->clear (n);
        audio.outputs[3]->clear (n);
    }

    const float xStep = gStep;
    for (int i = 0; i < n; ++i)
    {
        currentSample = i;
        ++clock;
        const double beat = beats.beatAt (static_cast<double> (i));
        // The button: a press, a double tap, a hold
        if (down && ! prevPressed)
        {
            const bool isDouble = ! lastWasDouble && clock - lastDown < doubleTapSamples;
            lastDown = clock;
            holdFired = false;
            lastWasDouble = isDouble;
            gesture (isDouble ? Gesture::doubleTap : Gesture::single, beat, gridOn);
        }
        if (down && ! holdFired && clock - lastDown >= holdSamples)
        {
            holdFired = true;
            gesture (Gesture::hold, beat, gridOn);
        }
        prevPressed = down;

        // A quantized action (or Auto's close) reaching its line
        if (pending.action != Action::none && beat >= pending.beat - tie)
        {
            const auto p = pending;
            pending = {};
            if (p.action == Action::record)
                state = LooperState::stopped;
            // A record or play starts on this sample: its beat is the loop's start (a line can fall
            // between samples; the loop is then a fraction of a sample later than the line)
            const bool starts = p.action == Action::record || p.action == Action::playFromStop;
            apply (p.action, starts ? beat : p.beat, i);
        }
        // A fixed length reaching its end
        if (state == LooperState::recording && closeBeat >= 0.0 && beat >= closeBeat - tie)
            closeLoop (beat, i);
        // Recording: past the end of the buffer, close as it is
        if (state == LooperState::recording && recWrite + seamLength + 4 >= capacity)
        {
            closeBeat = -1.0;
            if (gridOn)
                closeBeat = recStartBeat + std::max (1.0, std::floor ((beat - recStartBeat) / beats.beatsPerBar())) * beats.beatsPerBar();
            closeLoop (beat, i);
        }

        // The input, and as much of the effects as this recording takes
        const float fl = hasFx ? fxL[i] : 0.0f;
        const float fr = hasFx ? fxR[i] : 0.0f;
        const float gFx = fxGuard.process (fl, fr);
        const float xl = (inL != nullptr ? inL[i] : 0.0f) + fl * gFx;
        const float xr = (inR != nullptr ? inR[i] : 0.0f) + fr * gFx;
        const float dm = mod != nullptr && modIn != nullptr ? modIn[i] : 0.0f;
        const float fm = mod != nullptr && modFxIn != nullptr ? modFxIn[i] : 0.0f;
        const float xm = clampMod (dm + fm * gFx);

        // Record (and, after the close, the seam: the next 10 ms crossfaded into the start)
        if ((state == LooperState::recording || (closed && seamDone < seamLength)) && recWrite < capacity)
        {
            const auto w = static_cast<std::size_t> (recWrite);
            buf[cur][0][w] = xl;
            buf[cur][1][w] = xr;
            if (mod != nullptr)
                modBuf (cur)[w] = xm;
            stamp[w] = baseId;
            if (closed && recWrite >= loopInt)
            {
                const auto j = static_cast<std::size_t> (recWrite - loopInt);
                if (static_cast<std::int64_t> (j) == seamDone)
                {
                    seamSample (j, w);
                    ++seamDone;
                }
            }
            ++recWrite;
        }
        if (closed && seamDone >= seamLength)
            closed = false;

        // Play
        float yl = 0.0f, yr = 0.0f, ym = 0.0f;
        const bool sounding = hasLoop && (state == LooperState::playing || state == LooperState::overdubbing || stopPending);
        if (sounding && loopLength > 0.0)
        {
            if (! sampleClock)
                position = tempo::frac ((beat - startBeat) / loopBeats) * loopLength;

            if (prevPosition >= 0.0)
            {
                double step = position - prevPosition;
                if (step < -0.5 * loopLength)
                {
                    step += loopLength;
                    ++loopStarts;
                }
                else if (step > 0.5 * loopLength)
                {
                    step -= loopLength;
                }
                if (std::abs (step - prevStep) > 2.0)  // a jump in the clock: crossfade from where it was
                {
                    xfading = true;
                    xFade = 1.0f;
                    xSource = currentSource();
                    xPosition = prevPosition + prevStep;
                }
                else
                {
                    prevStep = step;
                }
            }

            const Source src = currentSource();
            yl = readAt (src, 0, position);
            yr = readAt (src, 1, position);
            if (mod != nullptr)
                ym = readAt (src, modChannel, position);
            if (xfading)
            {
                if (xPosition >= loopLength)
                    xPosition -= loopLength;
                const float w = 0.5f - 0.5f * std::cos (static_cast<float> (pi) * xFade);
                yl = yl * (1.0f - w) + readAt (xSource, 0, xPosition) * w;
                yr = yr * (1.0f - w) + readAt (xSource, 1, xPosition) * w;
                if (mod != nullptr)
                    ym = ym * (1.0f - w) + readAt (xSource, modChannel, xPosition) * w;
                xPosition += prevStep;
                xFade -= xStep;
                if (xFade <= 0.0f)
                    xfading = false;
            }

            // Overdub: the layer takes old x feedback + input where the head is (after the read)
            if (layerActive)
            {
                gOld += std::clamp ((overdubbing ? fb : 1.0f) - gOld, -gStep, gStep);
                gIn += std::clamp ((overdubbing ? 1.0f : 0.0f) - gIn, -gStep, gStep);
                auto k = static_cast<std::int64_t> (std::llround (position));
                if (k >= loopInt)
                    k -= loopInt;
                if (k != lastWriteIndex)
                {
                    const int o = lay;
                    const auto write = [&] (std::int64_t idx, float inl, float inr, float inm)
                    {
                        const auto u = static_cast<std::size_t> (idx);
                        const bool mine = stamp[u] == layerId;
                        const float al = mine ? buf[o][0][u] : buf[cur][0][u];
                        const float ar = mine ? buf[o][1][u] : buf[cur][1][u];
                        buf[o][0][u] = al * gOld + inl * gIn;
                        buf[o][1][u] = ar * gOld + inr * gIn;
                        if (mod != nullptr)
                            modBuf (o)[u] = clampMod (modBuf (mine ? o : cur)[u] * gOld + inm * gIn);
                        if (! mine)
                        {
                            stamp[u] = layerId;
                            ++layerCovered;
                        }
                    };
                    if (lastWriteIndex >= 0)  // the head skipped samples (a faster tempo): copy them
                    {
                        const auto d = (k - lastWriteIndex + loopInt) % loopInt;
                        if (d > 1 && d < loopInt / 2)
                            for (std::int64_t m = 1; m < d; ++m)
                                write ((lastWriteIndex + m) % loopInt, 0.0f, 0.0f, 0.0f);
                    }
                    write (k, xl, xr, xm);
                    lastWriteIndex = k;
                }
                if (! overdubbing && gIn <= 0.0f && gOld >= 1.0f && layerCovered >= loopInt && ! xfading)
                {
                    // Every sample is in the layer buffer: commit it; the loop before it becomes undo
                    const int oldPrev = prev;
                    prev = cur;
                    cur = lay;
                    lay = oldPrev;
                    layerActive = false;
                    canUndo = true;
                    canRedo = false;
                }
            }

            prevPosition = position;
            if (sampleClock)  // (counted from the close, until the next block)
            {
                position += 1.0;
                if (position >= loopLength)
                    position -= loopLength;
            }
            outFade += std::clamp (outTarget - outFade, -outStep, outStep);
            if (stopPending && outFade <= 0.0f)
            {
                stopPending = false;
                prevPosition = -1.0;
                xfading = false;
            }
        }

        if (modDry != nullptr)
        {
            modDry[i] = clampMod (dm + fm);
            modWet[i] = clampMod (ym * outFade);
        }
        const float g = level.next() * outFade;
        if (outL != nullptr)
            outL[i] = yl * g;
        if (outR != nullptr)
            outR[i] = yr * g;
    }

    if (pendingBeatSample >= 0 && sink != nullptr)
    {
        // Auto set the tempo: beat 0 was at the close; the next block starts this far in
        sink->push ({ TempoCommand::Type::setBeatPosition, pendingBeatOffset * static_cast<double> (n - pendingBeatSample) });
    }
    pendingBeatSample = -1;
    sink = nullptr;
    publish();
}

} // namespace tubarig
