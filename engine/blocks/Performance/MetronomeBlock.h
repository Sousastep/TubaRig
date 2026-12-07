// SPDX-License-Identifier: GPL-2.0-or-later
// Metronome (PLAN_TEMPO 8g), written for TubaRig.
#pragma once

#include "engine/core/EffectNode.h"
#include "engine/dsp/TempoSync.h"

#include <array>
#include <cstdint>
#include <vector>

namespace tubarig
{

/** Metronome: synthesized clicks on the engine's beat grid, written only to the monitor bus
    (DeviceIO::monitor), never to the main outputs. No ports.

    An accented click on beat 1 (a fifth above `tone_hz`, `accent_db` louder), a click on the
    other beats (at `tone_hz`) and, optionally, a softer, shorter tick on the subdivisions
    (`subdiv_click` 1/8, 1/8T or 1/16; 12 dB under the beat click, an octave above). Each click
    is a short sine with an inharmonic partial (a woodblock) plus a high-passed noise burst,
    with a 0.3 ms raised-cosine attack and a smooth end.

    Clicks start at the exact (fractional) sample time of their grid line, derived from
    `beatAtBlockStart + i * beatsPerSample` (never accumulated), so they never drift from the
    clock. They sound only while the transport plays; `active` off (or bypass) stops new
    clicks (bypass also fades what is ringing over 20 ms). The level (`level_db` + trim_out)
    is smoothed. */
class MetronomeBlock final : public EffectNode
{
public:
    enum Param { active, levelDb, subdivClick, accentDb, toneHz };

    /** Subdivision clicks per beat for each `subdiv_click` choice (Off, 1/8, 1/8T, 1/16). */
    static constexpr int divisionsFor[] = { 1, 2, 3, 4 };
    /** The sub tick's level against the beat click. */
    static constexpr float subLevelDb = -12.0f;

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;

private:
    enum class Kind : std::uint8_t { accent, beat, sub };

    struct Voice
    {
        bool on = false;
        double start = 0.0;  // fractional start, in samples from this block's sample 0 (negative once started)
        double freq = 1000.0, tau = 0.012, length = 0.084;  // Hz, s, s
        float amp = 0.0f;
        std::uint32_t noise = 0;  // the burst's generator, restarted every click
        float noisePrev = 0.0f;
        std::int64_t age = 0;  // trigger order, for stealing
    };

    void trigger (Kind kind, double offset) noexcept;
    void renderVoice (Voice& v, float* out, int n) noexcept;

    double sr = 48000.0;
    std::array<Voice, 4> voices {};
    std::int64_t triggers = 0;
    std::vector<float> work;  // the click sum for one block (mono)
    LinearSmoother level;     // level_db + trim_out, x bypass gate

    // Grid state (audio thread)
    tempo::BeatTracker tracker;
    bool haveNext = false;
    std::int64_t nextK = 0;  // the next grid line, in 1/divisions beats
    int divisions = 1;
    double expectedStart = 0.0;
    std::uint64_t generation = 0;
};

} // namespace tubarig
