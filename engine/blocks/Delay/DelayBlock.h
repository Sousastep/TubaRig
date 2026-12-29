// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/DelaySource.h"
#include "engine/core/EffectNode.h"
#include "engine/dsp/DelayLine.h"
#include "engine/dsp/LoopLevel.h"
#include "engine/dsp/RbjBand.h"
#include "engine/dsp/TempoSync.h"
#include "engine/dsp/TimeGlide.h"

namespace tubarig
{

/** Digital delay (PLAN.md §5). The feedback loop has a high-pass, a low-pass and a peak
    limiter. Feedback is the Delay family's curve (0..100 %, 100 % = 0 dB) times Bar boost
    (delayfb::loopGain), so at 100 % the loop swells Bar boost dB per bar into the limiter instead
    of exploding. Freeze mutes the input to the loop and holds what is in it (feedback 100 %,
    filters out of the loop), crossfaded over 20 ms. Delay time glides (TimeGlide: critically
    damped, Smooth up when it gets shorter, Smooth down when longer), which repitches like tape
    while it moves. Mono or stereo.
    Two outlets, not summed: port 0 `dry` (the input, untouched) and port 1 `wet` (the
    repeats). `delay_send` (-60 dB = off .. 0 dB) scales only what enters the delay.
    Tempo sync (8e): with `sync` on, the time is the `subdiv` at the engine tempo (up to 4 s,
    so 1 bar reaches down to 60 BPM); tempo and subdiv changes glide (repitch) like the knob. */
class DelayBlock final : public EffectNode, public DelaySource
{
public:
    enum Param { timeMs, feedback, barBoostDb, hpHz, lpHz, limitDb, freeze, delaySend, sync, subdiv, smoothUp, smoothDown };

    static constexpr float maxTimeMs = 2000.0f;    // the Time knob
    static constexpr double maxBufferMs = 4000.0;  // synced times (1 bar at 60 BPM)

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;
    float tailEstimateSeconds() const override;
    float getLoopLevel() const noexcept override { return isIdle() ? 0.0f : loopLevel.get(); }

private:
    double sr = 48000.0;
    TimeGlide timeGlide;  // the echo time, in samples
    DelayLine line;
    RbjBand hp, lp;
    LinearSmoother feedbackGain, freezeAmount, sendGain;
    float limiterEnv = 0.0f, limiterRelease = 0.999f;
    bool snapTime = true;  // the first block after prepare() starts at its time (no glide)
    tempo::TempoMemo tempoMemo;
    LoopLevel loopLevel;  // what is in the line (DelayState)

    double effectiveMs (const TempoContext& t) const noexcept;
};

} // namespace tubarig
