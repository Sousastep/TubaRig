// SPDX-License-Identifier: GPL-2.0-or-later
// Modulators (PLAN_EFFECTS 7c): standalone sources of audio-rate modulation, unipolar 0..1,
// out to a `mod` outlet. Written for TubaRig (no ported source).
#pragma once

#include "engine/core/EffectNode.h"
#include "engine/dsp/TempoSync.h"

#include <cstdint>

namespace tubarig
{

/** LFO, variant Classic. Shapes Sine, Tri, Saw Down, Saw Up, Square, S&H; skew warps the
    phase (pulse width for Square, a lopsided Sine/Tri, curved saws); out = offset + depth x
    wave, where depth is scaled by the tuba's envelope by env_scale (0 = fixed depth, 100 % =
    depth follows the envelope from -60 dBFS to 0). Retrigger restarts the cycle (at `phase`)
    on each onset or when playing starts (7b analysis). The output is smoothed over ~1.5 ms so
    Square and S&H edges and retriggers never click. No inputs.

    Tempo sync (8d): with Sync on, one cycle per Subdivision of the engine tempo, the phase
    taken from the clock's beat position (so it follows tempo changes, never drifts, and runs
    on at the tempo while the transport is stopped). Sync mode (Max's rate~, PLAN_TEMPO
    §1.4.1) for a live subdiv change: Off keeps the phase (out of phase from then on), Lock
    jumps in phase at once, Cycle jumps in phase at the next bar line. A retrigger (Onset,
    Play start, Bar, Beat) restarts the cycle from that sample's beat, so it stays locked to
    the tempo after it. Bar and Beat restart on the clock's bar / beat lines (synced or free). */
class LfoBlock final : public EffectNode
{
public:
    enum Param { rateHz, shape, skew, depth, offset, phase, retrigger, envScale, sync, subdiv, syncMode };
    enum Shape { sine, triangle, sawDown, sawUp, square, sampleHold, numShapes };
    enum Retrigger { retriggerOff, retriggerOnset, retriggerPlay, retriggerBar, retriggerBeat };

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;

    /** The raw wave (0..1) at phase p (0..1) for a shape and skew; `held` is S&H's value. */
    static float wave (int shape, float p, float skew, float held) noexcept;

private:
    float nextRandom() noexcept;

    double sr = 48000.0, cycle = 0.0, rate = 2.0, rateCoeff = 0.0, envCoeff = 0.0, outCoeff = 0.0;
    double env = 0.0, out = 0.0;
    float held = 0.5f;
    bool wasPlaying = false, wasSynced = false;
    double lastWhole = 0.0;  // synced: the cycle count at the last sample (S&H draws on each new cycle)
    tempo::BeatTracker beats;
    tempo::SyncedPhase phaser;
    std::uint32_t rng = 0x9e3779b9u;
    LinearSmoother depthSmooth, offsetSmooth, phaseSmooth, skewSmooth, envScaleSmooth;
};

/** Envelope Follower, variant Follower. Follows the tuba (the 7b analysis envelope, a
    5 ms / 250 ms peak follower of the Input block's raw channel; slower attack/release here
    smooth it further, faster ones can't speed it up) or the audio on its `side` inlet
    (full-wave, either channel), with its own attack/release, then gain, then a curve from
    linear amplitude (0 %) to dB over 60 dB (100 %), then optional invert. Out to `mod`. */
class EnvelopeFollowerBlock final : public EffectNode
{
public:
    enum Param { source, attackMs, releaseMs, gainDb, curve, invert };
    enum Source { sourceTuba, sourceSidechain };

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;

private:
    double sr = 48000.0, env = 0.0, lastTuba = 0.0;
    LinearSmoother gainSmooth, curveSmooth, invertSmooth, sourceSmooth;
};

} // namespace tubarig
