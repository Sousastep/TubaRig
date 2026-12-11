# TubaRig QA Pass — Batch A: DSP & Bindings

Handoff plan for QA fixes covering effect blocks, DSP behavior, binding palette organization, and binding activity indicators. Follow `AGENTS.md` (especially audio-thread / RTSan rules, `just` verification gates, and appending to `PROGRESS.md` on completion).

---

## 1. Split `Filter / SVF` Out & Make `JB LPF` Default

**Relevant files:** `engine/graph/BlockRegistry.cpp`, `engine/blocks/Filter/`

- Move `"Filter" / "SVF"` (`SvfFilterBlock`) out of the `Filter` block into its own standalone block type.
- Reorder the remaining `Filter` variants so `"JB LPF"` is the first (default) option.
- Preserve compatibility with existing presets/rigs if any reference `Filter` with variant `SVF` (or migrate them cleanly on load).
- Update any affected descriptions, tests, or presets.

## 2. Metronome Fixes

**Relevant files:** `engine/blocks/Performance/MetronomeBlock.h`, `engine/blocks/Performance/MetronomeBlock.cpp`

- **Remove `In Trim`:** Metronome is a generator with no audio input and does not need an `In Trim` parameter.
- **Fix `Subdivision`:** Investigate why the `Subdivision` parameter currently appears to have no effect, and fix it so subdivision ticks fire as intended.

## 3. Drum Sampler Per-Pad Retrigger vs. Overlap Mode

**Relevant files:** `engine/blocks/Performance/DrumSamplerBlock.h`, `engine/blocks/Performance/DrumSamplerBlock.cpp`

- Add a per-pad voice-mode parameter with two choices:
  - **Retrigger:** Silences/chokes the previous playing instance of that pad before playing the new trigger (smooth/de-click as appropriate to avoid pops).
  - **Overlap:** Allows consecutive triggers on the same pad to ring out concurrently.

## 4. Organize Ungrouped Binding Blocks

**Relevant files:** `engine/bindings/blocks/` (e.g. `BindingBlocks.cpp`, `UtilityBindingBlocks.cpp`), `app/editor/BindingEditor.cpp`

- Add a dedicated palette group for gamepad-related binding blocks.
- Sort the remaining currently ungrouped binding blocks into 1–2 logical groups so no binding blocks are left ungrouped in the palette or right-click context menu.

## 5. Minimum Blink Duration on Binding Activity Squares

**Relevant files:** `app/editor/BindingEditor.cpp`, `app/canvas/Canvas.cpp`

- The trigger/activity indicator squares next to some binding blocks currently blink so briefly that fast pulses often fail to appear on screen.
- Enforce a ~100 ms minimum visible hold/blink duration so every trigger pulse reliably registers visually.

---

## Verification

- Run `just test` and `just rtsan` (all gates must pass).
- Verify visually in the app (`just run` or `just run-no-audio`) for palette grouping, Filter/SVF split, Metronome params, Drum Sampler voice mode, and binding square blinks.
- Append a short summary to `PROGRESS.md` and commit logically grouped changes.
