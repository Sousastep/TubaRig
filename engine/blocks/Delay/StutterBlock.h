// SPDX-License-Identifier: GPL-2.0-or-later
// Stutter / beat repeat (PLAN_TEMPO 8e), written for TubaRig.
#pragma once

#include "engine/blocks/StereoFxBlock.h"

#include <array>
#include <cstdint>
#include <vector>

namespace tubarig
{

/** Stutter: a tempo-locked beat repeat.

    The input is recorded all the time into a preallocated stereo ring (a little over two
    4 s slices). When `active` engages, the slice of `subdiv` that ends at the capture point is
    repeated from there on, one repeat per `subdiv`, on the engine's beat grid. The capture
    point is the engage moment (`quantize` Immediate) or the next subdivision / beat line.
    While the slice is held the ring stops recording once the slice (and a margin) is in, so
    the slice can't be overwritten; it records again on release.

    Each repeat is a voice reading the slice at a sub-sample position derived from the beat
    position, so the repeats stay locked to the TempoContext indefinitely (no accumulation).
    Repeats meet in 5 ms raised-cosine (unity-sum) crossfades: the outgoing one plays on past
    the slice end into the audio that followed it, so a constant-tempo repeat is click-free.
    The dry fades out over the same 5 ms as the first repeat fades in.

    Per repeat (latched at its start, so changes never click): `reverse`, the repeat length
    (`subdiv`), the playback rate (x `accel` per repeat: a pitch ramp; content that runs out
    fades over 5 ms and leaves silence until the next repeat), the level (x `decay` per repeat:
    100 % holds, 0 % plays one repeat) and the pan (`autopan` alternates left / right).
    `gate` closes each repeat after that share of it (5 ms fade). `mix` blends the repeats with
    the dry while held (100 % replaces it).

    Release (`active` off) lets the playing repeat finish on its grid line (tail), with the
    dry back at once (ring-out). Re-engaging during that tail crossfades the tail out. */
class StutterBlock final : public StereoFxBlock
{
public:
    enum Param { active, subdiv, quantize, reverse, accel, gate, decay, autopan, mix };
    enum Quantize { immediate = 0, toSubdiv = 1, toBeat = 2 };

    static constexpr double maxSliceSeconds = 4.0;  // 1 bar at 60 BPM
    static constexpr double fadeSeconds = 0.005;

protected:
    const char* familyName() const override { return "Stutter"; }
    const char* variantName() const override { return ""; }
    std::vector<ParamSpec> paramSpecs() const override;
    TailPolicy tailPolicy() const override { return TailPolicy::ringOut; }
    float tailEstimateSeconds() const override;
    void prepareCore() override;
    void resetCore() noexcept override;
    void beginBlock() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    struct Voice
    {
        bool on = false;
        bool fadingOut = false;
        bool reverse = false;
        double startBeat = 0.0, lenBeats = 1.0;  // on the grid
        double t0 = 0.0, sliceLen = 1.0;  // the slice: ends at ring position t0, sliceLen samples long
        double c = 0.0, rate = 1.0;       // content position (samples into the slice) and its step
        double phi = 0.0;                 // output samples since the repeat started
        double env = 0.0;                 // crossfade ramp 0..1 (raised cosine of it is the gain)
        double level = 1.0, panL = 1.0, panR = 1.0;
    };

    void startVoice (double startBeat, double offsetSamples) noexcept;
    void fadeOut (Voice& v, double offsetSamples) noexcept;
    double readRing (const std::vector<float>& ring, double pos) const noexcept;

    std::vector<float> ringL, ringR;
    std::int64_t mask = 0, written = 0, freezeAt = 0;
    double fadeLen = 240.0, margin = 0.0;  // samples

    std::array<Voice, 3> voices {};
    int current = -1;  // the voice on the grid (-1 = none)

    // The capture
    bool wasActive = false, pending = false, holding = false;
    double captureBeat = 0.0, t0 = 0.0, sliceLen = 0.0;

    // Per repeat
    int repeat = 0;
    double rate = 1.0, level = 1.0;

    double holdRamp = 0.0;  // dry -> repeats crossfade
    tempo::TempoMemo tempoMemo;
};

} // namespace tubarig
