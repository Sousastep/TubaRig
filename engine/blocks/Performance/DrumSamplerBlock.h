// SPDX-License-Identifier: GPL-2.0-or-later
// Drum Sampler (PLAN_TEMPO 8i), written for TubaRig.
#pragma once

#include "engine/core/EffectNode.h"
#include "engine/dsp/SampleFile.h"
#include "engine/dsp/TempoSync.h"

#include <array>
#include <cstdint>

namespace tubarig
{

/** Drum Sampler: four pads (Kick, Snare, Clap, Tom) playing one sample each.

    - Each pad is a momentary `padN` param: a press plays the sample at once (at the start of
      the block it is seen in); a Target on it (absolute) plays it from a gamepad button.
    - `padN_roll` (Off, 1/4, 1/8, 1/16, 1/32, 1/8T, 1/16T): while the pad is held, it also
      plays on every line of that grid of the engine's beat (a roll, at the tempo also while the
      transport is stopped), each hit at its exact fractional sample. A grid line less than
      half a step after the press is skipped.
    - Hits sound `lead` (2) samples after their time (see `lead`).
    - Per pad: `padN_level_db` (smoothed), `padN_pan` (latched per hit; a mono sample pans
      equal-power with unity in the centre, a stereo one as a balance) and `padN_tune` (±12
      semitones, latched per hit; cubic-interpolated playback at file rate × 2^(tune/12) / rate).
    - `padN_mode` Retrigger (default; Overlap on the clap): a new hit of the pad fades out the
      pad's sounding hits over 3 ms from the new hit's own sample (a choke); Overlap lets them
      ring on together.
    - 8 voices sound at once; a ninth hit fades the oldest out over 2 ms (12 voice slots, so
      fading voices never cut the new one).
    - Outlets: `out` (stereo) and `kick` (mod): the kick's level, 0..1, from its sample's own
      envelope (1 ms attack, 60 ms release, peak 1) × the kick pad's level (≤ 1), for ducking.
    - Samples are the block's file slots (`pad1`..`pad4`), loaded in prepare() on the compile
      thread (a change makes a new instance, which swaps in). The defaults are the factory kit
      (the human's BKE Beat Thang samples: kick1, snare6, clap5, tom5); "builtin:" or a file
      that can't be read plays a synthesized 808-style sound instead.
    - Bypass (ring-out): new hits are ignored; sounding hits ring out. */
class DrumSamplerBlock final : public EffectNode
{
public:
    static constexpr int numPads = 4;
    static constexpr int paramsPerPad = 6;
    enum PadParam { gate, levelDb, pan, tune, roll, mode };
    enum VoiceMode { retrigger, overlap };
    static constexpr int paramIndex (int pad, PadParam p) noexcept { return pad * paramsPerPad + static_cast<int> (p); }

    /** Beats per roll step for each `padN_roll` choice (0 = Off). */
    static constexpr double rollBeats[] = { 0.0, 1.0, 0.5, 0.25, 0.125, 1.0 / 3.0, 1.0 / 6.0 };

    /** Hits sound this many samples after their (fractional) time, so the cubic interpolator's
        lead-in (frames before the sample's first) is played too: each hit's centroid is then
        exactly its time + lead. Not reported as latency (it would delay parallel audio paths). */
    static constexpr double lead = 2.0;

    static constexpr int maxVoices = 8, voiceSlots = 12;
    static constexpr double stealSeconds = 0.002, chokeSeconds = 0.003;

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;
    float tailEstimateSeconds() const override;

    /** After prepare(): the sample a pad plays (the built-in sound if its file couldn't be read). */
    const SampleBuffer& getSample (int pad) const noexcept { return pads[static_cast<std::size_t> (pad)].sample; }
    /** After prepare(): true when a pad's file couldn't be read (it plays the built-in sound). */
    bool isFallback (int pad) const noexcept { return pads[static_cast<std::size_t> (pad)].fallback; }
    bool isFileMissing (int slot) const noexcept override
    {
        return slot >= 0 && slot < numPads && pads[static_cast<std::size_t> (slot)].missing;
    }
    /** The built-in sound of a pad at a rate (also what a missing file plays). */
    static SampleBuffer builtinSample (int pad, double sampleRate);

private:
    struct Pad
    {
        SampleBuffer sample;
        bool fallback = false;
        bool missing = false;  // a file was named ("builtin:" isn't) but couldn't be read
        std::vector<float> envelope;  // kick only: the sample's level, 0..1 (peak 1)
        LinearSmoother level;
        bool pressed = false;
        double lastHit = 0.0;  // beat position of the last hit
    };

    struct Voice
    {
        bool on = false, releasing = false;
        int pad = 0;
        double start = 0.0;  // fractional start, in samples from this block's sample 0 (negative once started)
        double inc = 1.0;    // sample frames per output sample
        float gainL = 1.0f, gainR = 1.0f;
        float fade = 1.0f;   // releasing: falls to 0 by fadeStep a sample (from releaseStart)
        float fadeStep = 0.0f;
        double releaseStart = 0.0;  // releasing: the fade's first sample, from this block's sample 0
        std::int64_t age = 0;
    };

    void trigger (int pad, double offset) noexcept;
    void renderVoice (Voice& v, float* l, float* r, float* kick, int n) noexcept;

    double sr = 48000.0;
    std::array<Pad, numPads> pads;
    std::array<Voice, voiceSlots> voices {};
    std::int64_t triggers = 0;
    float stealStep = 1.0f, chokeStep = 1.0f;
    std::vector<float> padL, padR, kickScratch;  // one pad's voices, before its level

    tempo::BeatTracker tracker;
};

} // namespace tubarig
