// SPDX-License-Identifier: GPL-2.0-or-later
// Sampler: one pad, one sample or a folder of them (PLAN_TEMPO 8i, as the Drum Sampler), written for TubaRig.
#pragma once

#include "engine/core/EffectNode.h"
#include "engine/core/Subdivision.h"
#include "engine/dsp/SampleFile.h"
#include "engine/dsp/TempoSync.h"
#include "engine/dsp/Urn.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace tubarig
{

/** Sampler: a pad that plays one sample, or one of a folder's.

    - `pad` is momentary: a press plays the sample at once (at the start of the block it is
      seen in); a Target on it (absolute) plays it from a gamepad button.
    - `roll` (the shared note-length table, so a SubdivMap or Subdivision block drives it as it
      does a `subdiv` param; then Off, the default): while the pad is held, it also plays on
      every line of that grid of the engine's beat (a roll, at the tempo also while the
      transport is stopped), each hit at its exact fractional sample. A grid line less than half
      a step after the press is skipped.
    - Hits sound `lead` (2) samples after their time (see `lead`).
    - `level_db` (smoothed), `pan` (latched per hit; a mono sample pans equal-power with unity in
      the centre, a stereo one as a balance) and `tune` (±12 semitones, latched per hit;
      cubic-interpolated playback at file rate × 2^(tune/12) / rate).
    - `mode` Retrigger: a new hit fades out the sounding ones over 3 ms from the new hit's own
      sample (a choke); Overlap lets them ring on together.
    - 8 voices sound at once; a ninth hit fades the oldest out over 2 ms (12 voice slots, so
      fading voices never cut the new one).
    - Outlets: `out` (stereo) and `env` (mod): the level of what plays, 0..1, from each sample's
      own envelope (1 ms attack, 60 ms release, peak 1) × the level (≤ 1), for ducking.
    - The file slot `sample` is a WAV file, a folder of them or a built-in sound, loaded in
      prepare() on the compile thread (a change makes a new instance, which swaps in). A file
      that can't be read plays the built-in kick instead.
    - `randomize` (momentary): a press draws the next sample of the folder from an Urn (each once
      before any comes again); hits play it from then on, including one in the same block, and
      what sounds rings on. Until the first draw it is the folder's first by name. The draw
      depends only on the beat of each press, so a take's replay draws the same.
    - Bypass (ring-out): new hits are ignored; sounding hits ring out. */
class SamplerBlock final : public EffectNode
{
public:
    enum Param { pad, levelDb, pan, tune, roll, mode, randomize, numParams };
    enum VoiceMode { retrigger, overlap };
    enum Builtin { kick, snare, clap, tom, numBuiltins };

    /** `roll`'s last choice, after the note lengths of engine/core/Subdivision.h. */
    static constexpr int rollOff = numSubdivisions;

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

    /** After prepare(): what it can play (always at least one) and which of them plays now. */
    int getNumSamples() const noexcept { return static_cast<int> (loaded.size()); }
    const SampleBuffer& getSample (int index) const noexcept { return loaded[static_cast<std::size_t> (index)].sample; }
    int getCurrent() const noexcept { return current.load (std::memory_order_relaxed); }

    bool isFileMissing (int slot) const noexcept override { return slot == 0 && missing; }
    std::string fileWarning (int slot) const override { return slot == 0 ? warning : std::string(); }
    std::string currentFile (int slot) const override;

    /** The sound a "builtin:<name>" path means (just "builtin:": the kick). */
    static Builtin builtinOf (const std::string& path);
    /** A built-in sound at a rate. */
    static SampleBuffer builtinSample (Builtin sound, double sampleRate);

private:
    struct Loaded
    {
        SampleBuffer sample;
        std::vector<float> envelope;  // the sample's level, 0..1 (peak 1)
        std::string name;             // its file, in a folder
    };

    struct Voice
    {
        bool on = false, releasing = false;
        int sample = 0;      // which of `loaded`
        double start = 0.0;  // fractional start, in samples from this block's sample 0 (negative once started)
        double inc = 1.0;    // sample frames per output sample
        float gainL = 1.0f, gainR = 1.0f;
        float fade = 1.0f;   // releasing: falls to 0 by fadeStep a sample (from releaseStart)
        float fadeStep = 0.0f;
        double releaseStart = 0.0;  // releasing: the fade's first sample, from this block's sample 0
        std::int64_t age = 0;
    };

    void load (const std::string& path);
    void trigger (double offset) noexcept;
    void renderVoice (Voice& v, float* l, float* r, float* env, int n) noexcept;

    double sr = 48000.0;
    std::vector<Loaded> loaded;
    bool folder = false, missing = false;
    std::string warning;
    std::atomic<int> current { 0 };
    Urn urn;

    LinearSmoother level;
    bool pressed = false, randomizePressed = false;
    double lastHit = 0.0;  // beat position of the last hit
    std::array<Voice, voiceSlots> voices {};
    std::int64_t triggers = 0;
    float stealStep = 1.0f, chokeStep = 1.0f;
    std::vector<float> sumL, sumR, sumEnv;  // the voices, before the level

    tempo::BeatTracker tracker;
};

} // namespace tubarig
