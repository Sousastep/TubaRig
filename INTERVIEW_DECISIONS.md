# Planning interview decisions (2026-11-27)

Answers from the planning interview on PLAN_YUP.md. These override the plan where they conflict.

## Direction
- **Product over measurement.** The rig for young tubists is the goal.
- **AI benchmark removed.** Drop EVAL_LOG, frozen prompts, the intervention taxonomy, the framework-hallucination metric, the A/B runs and the benchmark side of M8. Reason: token cost.
- **Framework: YUP, decided.** Drop the dual-M0 hedge (§15.3). Archive PLAN.md and PLAN_IPLUG.md.
- **Your role:** hands-off. Step in at milestone gates or when the agent is stuck.

## Plan files
- Merge the shared parts of PLAN.md into the YUP plan, so it no longer depends on PLAN.md.
- Shape: a **lean core plan** (~150–200 lines) focused on the mini-rig, plus an **appendix** file for the full catalogs (44 binding blocks, 40 effect families, swap policies, preset kinds) and the later milestones. Agents read the appendix only when needed.

## First milestone: the playable mini-rig
- Mic in, gamepad in, hot-swap without clicks, **with the visual graph editors** (pulls parts of M3/M5 forward).
- **Effects:** Gain, EQ, Overdrive, Delay, Reverb. Delay and reverb also exercise tail ring-out on swap.
- **Editors:** two canvases (Rig graph and Binding graph), as in the plan, both drawn in a **minimal Pure Data look**: plain boxes, thin cords, thick cords for audio and thin cords for control, very little chrome. This is visual style only. No type-to-create boxes, no edit/run mode toggle, no libpd.
- **Gamepads on day one:** Xbox family (Elite 2 etc.). Others later via SDL.

## Scope cuts
- **YDSP deferred.** Remove it from the mini-rig and from the M0 spikes (including the JIT/notarization spike). Keep a short "later" note.
- **Testing: lean safety net.** Keep RealtimeSanitizer checks, a swap/click test and a few unit tests. Drop golden renders, null tests and PNG plots.

## License
- ~~Standard Improved BSD License~~ → changed 2026-11-29 to **GPL-2.0-or-later**, so Ableton Link (GPLv2+) can be built in. YUP ISC, SDL3 zlib, Rive MIT, AsmJit zlib are all compatible.
