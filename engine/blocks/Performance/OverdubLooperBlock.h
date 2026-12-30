// SPDX-License-Identifier: GPL-2.0-or-later
// Looper, variant Overdub (PLAN_TEMPO 8h2), written for TubaRig.
#pragma once

#include "engine/core/EffectNode.h"
#include "engine/core/Looper.h"
#include "engine/core/ModLane.h"
#include "engine/dsp/LoopFxGuard.h"
#include "engine/dsp/TempoSync.h"

#include <atomic>
#include <cstdint>
#include <vector>

namespace tubarig
{

/** Looper, variant Overdub: a one-head looper with overdub, undo/redo, locked to the beat grid.

    One button (`button`, momentary; PLAN_TEMPO 8h2). A press acts at once, at the next
    `quantize` line (Free | Beat | Bar; only while the transport plays or Link is on: with the
    transport stopped a press acts on its own sample):
    - Empty: record (state armed until the line).
    - Recording: Auto length: close the loop and play. A fixed length closes by itself at its
      length (then plays); a press while recording makes it overdub instead once it closes.
    - Playing: overdub. Overdubbing: play (punch out). Stopped with a loop: play from the top.
    - Double tap (a second press < 400 ms after the first): stop (20 ms fade; the loop is kept).
      The first press's action is undone if it can be (a record start is cancelled, a punch-in's
      layer discarded, a play from stopped stops). While recording, a double tap closes the loop
      at once (Auto: to the nearest whole bar) and stops.
    - Hold >= 1 s: the press's own action is undone (as above), then: playing or overdubbing =
      undo the last overdub layer (an unfinished one is discarded; hold again = redo); stopped =
      clear; recording = clear.

    `looper_length` (Auto | 1 | 2 | 4 | 8 | 16 bars). Auto: the closing press sets the bar count,
    the nearest whole bar (at least 1) while the transport plays or Link is on (if that bar line
    has passed, the loop closes at once and plays from where the grid is). With the transport
    stopped and Link off it sets the BPM instead: the bar count whose BPM is nearest the current
    one (20..300), then starts the transport with beat 1 at the loop start.

    The loop is locked to the beat grid: its position is (beat - loop start beat) / loop beats,
    times its length in samples, read with cubic interpolation, so it never drifts (and follows a
    tempo change by varispeed). A jump in the clock (transport restart, tap, align) crossfades
    over 10 ms. The 10 ms recorded after the loop closes are crossfaded into its start, so the
    seam never clicks.

    Overdub: each sample the head passes becomes old x `overdub_fb` + input (10 ms fades at the
    punch in and out). A layer is written into the second buffer, sample by sample as the head
    passes (a per-sample layer stamp says which buffer holds a sample), so there is no copy on
    the audio thread: after a punch out the head copies the rest of the loop as it plays, then
    the layer is committed. Three 60 s stereo buffers, preallocated: the loop, the one before
    the last layer (undo; redo after an undo) and the layer being written, so a layer never
    touches what undo needs. Undo/redo swap the first two, crossfaded over 10 ms.

    Modulation lane (PLAN_VFX §4): what `mod` carries is recorded, layered (added, limited to
    0..1), undone and played with the audio, from three buffers of its own that share the audio's
    positions and layer stamps, allocated only once `mod` is wired. `mod dry` is the inlet, `mod wet`
    the loop's, with the start and stop fades but not `loop_level_db`.

    `fx` and `mod fx`, as Dual-head: effects still sounding at a record start or a punch in are
    recorded only once they have been silent (LoopFxGuard.h).

    Two stereo outputs, not summed (as Dual-head): port 0 `dry` (the input) and port 1 `loop`
    (the loop, `loop_level_db`). Bypass (ring-out) stops the loop (kept). */
class OverdubLooperBlock final : public EffectNode, public LooperSource
{
public:
    enum Param { button, quantize, looperLength, overdubFb, loopLevelDb };
    enum Quantize { qFree, qBeat, qBar };

    static constexpr double bufferSeconds = 60.0;
    static constexpr double seamSeconds = 0.010;   // crossfade at the loop seam, punch in/out, swaps
    static constexpr double stopSeconds = 0.020;   // fade on stop
    static constexpr double startSeconds = 0.005;  // fade in on play from stopped
    static constexpr double doubleTapSeconds = 0.400, holdSeconds = 1.0;
    static constexpr int lengthBars[] = { 0, 1, 2, 4, 8, 16 };  // 0 = Auto

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;
    float tailEstimateSeconds() const override { return 0.1f; }
    void prepareInput (int port) override;

    LooperStatus getLooperStatus() const noexcept override;

    /** Test access: the loop's length in samples (0 = no loop) and beats. */
    double getLoopSamples() const noexcept { return hasLoop ? loopLength : 0.0; }
    double getLoopBeats() const noexcept { return hasLoop ? loopBeats : 0.0; }

private:
    enum class Action : std::uint8_t { none, record, closeLoop, punchIn, punchOut, playFromStop };
    enum class Gesture : std::uint8_t { single, doubleTap, hold };

    struct Pending
    {
        Action action = Action::none;
        double beat = 0.0;  // takes effect on the first sample at or after this beat
    };

    // A read's source: a buffer (0..2), or layerMix (stamped samples from the layer buffer, others from cur)
    using Source = int;
    static constexpr Source layerMix = 3;

    void gesture (Gesture g, double beat, bool gridOn) noexcept;
    void act (Action a, double beat, bool gridOn) noexcept;
    void revertLast() noexcept;
    void apply (Action a, double beat, int i) noexcept;
    void startRecording (double beat) noexcept;
    void closeLoop (double beat, int i) noexcept;
    void stopNow() noexcept;
    void clearAll() noexcept;
    void discardLayer() noexcept;
    void startCrossfade() noexcept;
    void seamSample (std::size_t j, std::size_t w) noexcept;
    float sampleAt (Source s, int ch, std::int64_t j) const noexcept;
    float readAt (Source s, int ch, double pos) const noexcept;
    const float* channelOf (int buffer, int ch) const noexcept { return ch < modChannel ? buf[buffer][ch].data() : modBuf (buffer); }
    float* modBuf (int buffer) const noexcept { return mod + buffer * capacity; }
    Source currentSource() const noexcept;
    double lineAfter (double beat, int q) const noexcept;
    void publish() noexcept;

    double sr = 48000.0;
    std::int64_t capacity = 1;  // samples per buffer channel
    std::vector<float> buf[3][2];  // [buffer][channel]
    static constexpr int modChannel = 2;  // sampleAt / readAt: the modulation lane
    ModLane lane;                         // [buffer * capacity + sample]
    float* mod = nullptr;                 // its memory, this process() (null: not wired)
    std::vector<std::uint8_t> stamp;
    std::uint8_t layerId = 1, baseId = 1;

    // Loop
    bool hasLoop = false;
    int cur = 0, prev = 1, lay = 2;      // the loop, the one before the last layer, the layer buffer
    double loopLength = 0.0;             // samples (fractional)
    std::int64_t loopInt = 0;            // ceil (loopLength): buffer samples in the loop
    double loopBeats = 0.0, startBeat = 0.0;
    int loopBars = 0;
    LooperState state = LooperState::stopped;

    // Recording
    double recStartBeat = 0.0;
    std::int64_t recWrite = 0;           // samples written since the record start
    bool closed = false;                 // recording past the close: the seam tail
    std::int64_t seamDone = 0;           // seam samples mixed
    std::int64_t seamLength = 1;
    bool dubAfterClose = false;
    double closeBeat = -1.0;             // fixed length: the close line

    // Layer
    bool layerActive = false, overdubbing = false;
    std::int64_t layerCovered = 0, lastWriteIndex = -1;
    float gOld = 1.0f, gIn = 0.0f, gStep = 1.0f;
    bool canUndo = false, canRedo = false;

    // Playback
    double position = 0.0, prevPosition = -1.0, prevStep = 1.0;
    bool sampleClock = false;            // after an Auto close that sets the tempo: count samples until the next block
    float outFade = 0.0f, outTarget = 0.0f, outStep = 1.0f;
    bool stopPending = false;            // fading out to stopped
    LinearSmoother level;
    LoopFxGuard fxGuard;

    // Crossfade (undo/redo, discard, clock jumps): the old read continues while it fades out
    bool xfading = false;
    Source xSource = 0;
    double xPosition = 0.0;
    float xFade = 0.0f;

    // Gestures
    bool prevPressed = false, holdFired = false, lastWasDouble = false;
    std::int64_t clock = 0, lastDown = -1000000000;
    std::int64_t doubleTapSamples = 1, holdSamples = 1;
    Action lastAction = Action::none;
    bool lastActionPending = false;
    std::int64_t lastActionTime = 0;
    Pending pending;
    bool prevBypassed = false;

    TempoCommandSink* sink = nullptr;    // this block's commands (process() only)
    int currentSample = 0;               // the sample process() is on
    double pendingBeatOffset = 0.0;      // Auto set the tempo: beats per sample from the close...
    int pendingBeatSample = -1;          // ...which was on this sample of the block
    tempo::BeatTracker beats;
    std::uint32_t loopStarts = 0;

    std::atomic<int> stState { 0 }, stBars { 0 };
    std::atomic<float> stRec { 0.0f }, stPosition { 0.0f };
    std::atomic<bool> stHasLoop { false }, stUndo { false }, stRedo { false };
    std::atomic<std::uint32_t> stLoopStarts { 0 };
};

} // namespace tubarig
