// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/EffectNode.h"

#include <atomic>
#include <cstdint>

namespace tubarig
{

/** Auto Gain: a gain you calibrate by playing, for an interface whose input knob moves too
    easily. Turn Calibrate on, then play as loud as you will: from the first note it listens
    for Listen seconds, measures the loudest 100 ms RMS of its input, and the app sets Gain so
    that level lands on Target (Gain = Target - loudest, -24..+36 dB) and turns Calibrate off
    (one undo step). Turning Calibrate off early ends the listening with what it has heard
    (nothing heard: Gain stays). It doesn't ride the level while you play: between
    calibrations it's a plain smoothed gain, mono or stereo as its input.

    The audio thread measures; the main thread polls takeResult() (the app writes the params:
    a block can't edit the rig). Bound to a held button, Calibrate listens while it is held
    (and ends at Listen if held longer); it listens again only after Calibrate goes off. */
class AutoGainBlock final : public EffectNode
{
public:
    enum Param { gainDb, calibrate, listenSeconds, targetDb };
    static constexpr float minGainDb = -24.0f, maxGainDb = 36.0f;
    static constexpr float noteOnDb = -50.0f;  // listening starts above this (100 ms RMS)

    enum class State : int { idle, waiting, listening, done };

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;

    /** Main thread: a calibration that ended since the last call. `loudestDb` is the loudest
        100 ms RMS of the input it heard (dBFS), or below -200 if it heard nothing. */
    bool takeResult (float& loudestDb) noexcept;

    /** Any thread: what it is doing now, and the seconds it has listened. */
    State getState() const noexcept { return static_cast<State> (state.load (std::memory_order_relaxed)); }
    float getListenedSeconds() const noexcept { return listened.load (std::memory_order_relaxed); }

    /** The Gain (dB) that puts `loudestDb` on `targetDb`, within the param's range. */
    static float gainFor (float loudestDb, float targetDb) noexcept;

private:
    void finish (bool calibrateStillOn) noexcept;

    LinearSmoother gain;
    double powerCoeff = 0.0, power = 0.0, loudestPower = 0.0;
    std::int64_t heardSamples = 0;
    double sr = 48000.0;
    std::atomic<int> state { 0 };
    std::atomic<float> listened { 0.0f };
    std::atomic<float> resultDb { -300.0f };
    std::atomic<std::uint32_t> resultSeq { 0 };
    std::uint32_t takenSeq = 0;  // main thread
};

} // namespace tubarig
