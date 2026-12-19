// SPDX-License-Identifier: GPL-2.0-or-later
// Routing: Crossover, Mixer, Crossfade (PLAN_EFFECTS 7f).
#pragma once

#include "engine/core/EffectNode.h"
#include "engine/dsp/Svf.h"

#include <array>

namespace tubarig
{

/** One Linkwitz-Riley split of one channel, for one slope, built from TPT SVFs (Svf.h: the
    bilinear map keeps the analog sums, so low + high is an allpass):
    - 12 dB (LR2): an SVF at Q 0.5; high = -hp (the sign that makes the sum an allpass);
    - 24 dB (LR4): Butterworth 2 squared: a shared Q 0.707 section, then one more per band;
    - 48 dB (LR8): Butterworth 4 squared (sections at Q 0.54 and 1.31, twice per band). */
struct LrSplit
{
    enum Slope { lr2, lr4, lr8 };

    struct Coeffs
    {
        SvfCoeffs q05, q07, q4a, q4b;
        void set (double hz, double sampleRate) noexcept;
    };

    std::array<SvfState, 7> s {};

    void tick (int slope, double x, const Coeffs& c, double& low, double& high) noexcept;
    void reset() noexcept { s = {}; }
};

/** Crossover 2-band / 3-band: written for TubaRig (the SousaFX gain stage splits lows from
    highs at 80 Hz so the lows stay clean and are compressed on their own). One output per band
    (low first), each as wide as the input; the bands always sum to an allpass of the input
    (3-band: the low band goes through the upper split's allpass to stay in phase).
    Slope 12 / 24 / 48 dB (LR2 / LR4 / LR8): all three run, and a slope change crossfades
    over 20 ms. Frequencies glide (one-pole on the log, 20 ms). Bypassed, the low output
    carries the dry signal and the others fade to silence (EffectNode). */
class CrossoverBlock : public EffectNode
{
public:
    explicit CrossoverBlock (int numBands) : bands (numBands) {}

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;

private:
    int bands;
    double sr = 48000.0, lowLog = 0.0, highLog = 0.0, glide = 0.0;
    // [channel][slope]: split at the low frequency, then (3-band) the upper split of the
    // rest and the low band's matching allpass
    std::array<std::array<LrSplit, 3>, maxPortChannels> splitLow, splitHigh, allpass;
    std::array<LinearSmoother, 3> slopeWeight;
};

class Crossover2Band final : public CrossoverBlock
{
public:
    Crossover2Band() : CrossoverBlock (2) {}
};

class Crossover3Band final : public CrossoverBlock
{
public:
    Crossover3Band() : CrossoverBlock (3) {}
};

/** Mixer: written for TubaRig. Four audio inputs, each with a level (−60 dB = off) and pan,
    summed to a stereo output. A mono input pans equal-power with unity in the centre (+3 dB
    at the edge); a stereo input is balanced (the far side turned down). Unconnected inputs
    are silent. */
class MixerBlock final : public EffectNode
{
public:
    static constexpr int numInputs = 4;

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;

private:
    std::array<LinearSmoother, numInputs> level, pan;
};

/** Crossfade A/B: written for TubaRig. Between inputs `a` and `b`, stereo out. Each side has
    its own fade law: Equal power (A cos, B sin of the position x 90 degrees: steady loudness
    for unrelated signals) or Linear (A 1 - p, B p: steady level for the same signal on both).
    Both Linear: no +3 dB bump in the middle; A Linear, B Equal power: SousaFX's jb.crossfade
    shape for dry on A and wet on B (the old JB mode, with sin where it had sqrt). A law change
    blends from the old law to the new over 20 ms (raised cosine), per side. The position is
    the manual setting, plus the tuba's envelope (7b; −60..0 dBFS → 0..1) x env_amount, plus
    the `mix` mod inlet x mod_depth, clamped to 0..100 %. */
class CrossfadeBlock final : public EffectNode
{
public:
    enum Param { position, envAmount, modDepth, fadeA, fadeB };
    enum FadeMode { equalPower, linear, numFadeModes };

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;

    /** Side A's (b false) or B's gain at position p (0..1) for one fade law. */
    static double gain (bool b, int mode, double p) noexcept;

private:
    /** One side's law and its 20 ms blend: the Linear law's weight goes from `from` to `to`
        on a raised cosine as `t` runs 0 -> 1. */
    struct Side
    {
        double from = 0.0, to = 0.0, t = 1.0;
        int mode = 0;
        double weight() const noexcept;
    };
    int modeOf (Param p) const noexcept;
    void follow (Side& side, int mode) noexcept;

    double lastEnv = 0.0;
    LinearSmoother positionSmooth, envSmooth, modSmooth;
    Side sideA, sideB;
    double blendStep = 1.0;
};

} // namespace tubarig
