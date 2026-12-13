// SPDX-License-Identifier: GPL-2.0-or-later
// RissetDrop: a port of the human's RissetDrop plugin (github.com/jbaylies/RissetDrop, MIT). The
// engine (RissetEngine, RissetHistory) is its DSP, kept close to the source; this file is the
// TubaRig block around it.
#pragma once

#include "RissetEngine.h"

#include "engine/core/EffectNode.h"
#include "engine/dsp/TempoSync.h"

#include <atomic>
#include <vector>

namespace tubarig
{

/** RissetDrop: the Risset eternal accelerando, the rhythmic Shepard tone. Turn `drop` on and the
    last `loop` of what you played (aligned to the engine's beat grid) keeps accelerating
    without ever getting faster: 3-8 voices of the loop an octave of tempo apart climb the
    ladder while a window fades them in at the bottom and out at the top. Turn it off and it
    eases back to 1x on a trajectory that lands in time with the beat (`return_mode` On grid),
    then crossfades back to the live input.

    Two outlets, not summed (Batch 3's convention): port 0 `dry`, the input untouched (`dry_mode`
    Thru, default) or faded out while the drop sounds (Gated: dry + wet is then exactly the
    plugin at Mix 100 %); port 1 `wet`, only the voices (silent while idle), faded in over 15 ms
    at a drop and out over 30 ms after landing. Out trim and the meter act on the wet only.

    Changes from the plugin:
    - Tempo, metre and position come from the engine's clock (tempo::BeatTracker, so the grid
      keeps moving at the tempo while the transport is stopped); no Host/Manual tempo params.
    - No Mix: the wet outlet is 100 % wet (use Out trim, or Dry mode Gated to replace the dry).
    - Loop's bar choices are bars of the current metre (the plugin's "1 bar" was always 4 beats).
    - Bypass releases the drop (the return still lands on the grid), then the ring-out bypass
      stops the block once the wet is silent.
    - reset() doesn't zero the 2 x 21 s history (it runs on the audio thread); it is forgotten. */
class RissetDropBlock final : public EffectNode
{
public:
    enum Param { drop, rate, ramp, loop, voices, focus, returnMode, mode, capture, dryMode };

    /** Loop choices in beats; the bar ones (index >= firstBarChoice) are bars of the metre. */
    static constexpr double loopChoices[] = { 0.25, 0.5, 1.0, 2.0, 1.0, 2.0, 4.0 };
    static constexpr int numLoopChoices = 7, firstBarChoice = 4;
    static double loopBeatsFor (int choice, double beatsPerBar) noexcept;

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;
    float tailEstimateSeconds() const override;

    /** Tests and the UI's thread: the engine's phase (relaxed). */
    risset::Phase getPhase() const noexcept { return static_cast<risset::Phase> (phaseNow.load (std::memory_order_relaxed)); }
    /** Tests (audio thread / after processing): the engine itself. */
    const risset::Engine& getEngine() const noexcept { return engine; }

private:
    risset::Engine engine;
    std::vector<float> wetL, wetR, amount;
    LinearSmoother gate;  // Dry mode Gated: 1, Thru: 0
    tempo::BeatTracker beats;
    std::atomic<int> phaseNow { 0 };
    std::atomic<float> tailSeconds { 0.05f };
};

} // namespace tubarig
