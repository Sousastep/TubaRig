# TubaRig: AI control (milestone 11)

**Date:** 2026-12-15. From the human's request ("vibe code with AI to add blocks to the rig in
real time, and see it happening on the canvas") and the plan they approved.

**Goal.** An AI client (Claude Code, Claude Desktop, any MCP client) builds and changes rigs and
bindings from the blocks TubaRig already has, through the same edit functions the mouse uses. The
user watches each block and cord appear on the canvas and hears it through the hot-swap path.

## 1. Decisions

1. **One path for every edit.** Requests run on the message thread through `edits::` /
   `bedits::` and `RigSession::commit()`, exactly as editor gestures do: the canvas updates
   live, the audio hot-swaps, every AI step is an undo step (Cmd+Z), the backup ring still
   protects the rig. No file-rewrite path (it would reload the whole rig per change, animate
   nothing, give the AI no errors, and race autosave).
2. **Transport:** the app listens on 127.0.0.1 (an ephemeral port) while AI control is on and
   writes `control.json` (port + a random 128-bit token, mode 0600) to its Application Support
   folder; off (or quit) removes it. One request per connection, a line of JSON each way.
3. **`tubarig-mcp`** (built by `just build`, `build/Debug/tubarig-mcp`): a stdio MCP server that
   answers initialize / tools/list itself (so a client sees the tools before TubaRig runs) and
   forwards tools/call to the app. Only the protocol files, not the engine.
4. **Off by default, at every launch:** the toolbar's **AI: off / AI: ON** button (left of
   Learn; in the `>>` menu when it doesn't fit). Nothing leaves the Mac.
5. **Tools describe themselves from the catalog** (`blockCatalog()`, `BindingRegistry`, the
   description tables), so a new block is known to the AI with no extra work.

## 2. Tools

- **11a (read):** `status`, `list_effect_blocks`, `describe_effect_block`, `get_rig`,
  `list_binding_blocks`, `describe_binding_block`, `get_bindings`, `get_meters`.
- **11b (rig edits):** `add_block`, `delete_blocks`, `connect` / `disconnect`,
  `insert_on_cord`, `set_param` (number, choice name or bool), `set_variant`, `move`, `undo`;
  `begin` / `end` to make a batch one undo step while still drawing a block at a time. Errors
  come back as text the AI can act on ("port kinds differ", "would loop").
- **11c (binding edits):** the same for bindings (blocks, wires, settings, Targets).

## 3. Making it visible (11b)

- Each new or changed block: `Canvas::reveal` pans to it, `Canvas::flash` rings it (as Learn).
- A short pause between steps (~150 ms, adjustable) so the user can follow.
- Blocks without coordinates are placed beside what they connect to (`Arrange.h`).
- The AI button shows a session is connected.

**As built (11b):** if the Rig canvas is hidden, an edit shows it (Split view from the Bindings
view, else the Rig view). `end_batch` folds a batch by undoing its steps and replaying the end
state as one step (`edits::replaceAll`); YUP's UndoManager can't merge transactions. A batch
the user also edited by hand stays as separate steps. `get_rig` marks params a binding drives
(`driven_by_bindings`: live value and Target ids).

**As built (11c):** binding tools are `add_binding_block` (with settings), `delete_binding_blocks`,
`connect_binding` / `disconnect_binding` (ports by number or name), `insert_on_wire`,
`set_binding_settings`, `move_binding_blocks`; `undo` takes `which`. A batch spans both editors
and folds into one step in each. Binding edits show the Bindings canvas (Split view from the Rig
view) and flash there.

## 4. Safety (11b)

- Any decibel param (except thresholds) rises at most 6 dB per `set_param`; the reply says
  when it was limited. Loop checks refuse feedback cords.
- The user can edit at the same time (one thread, no races); the AI re-reads after every call.

## 5. 11d: AI-written DSP blocks (deferred until the human asks)

**Status: deferred** (2026-12-15, the human's call). Investigated against YUP v3.0.0; nothing
built. Re-check these YUP docs before starting, since both modules are moving:
`third_party/yup/docs/audio/cmajor.md` and `third_party/yup/docs/audio/ydsp/` (`language.md` §5–8,
`generated-c.md`).

### Cmajor or YDSP?

| | `yup_cmajor` | `yup_dsp_jit` (YDSP) |
| --- | --- | --- |
| When code is compiled | **Build time only**: `cmaj generate` makes a C++ class; "no JIT, no engine" in the app | **At runtime**, on a control thread (`YdspCompiler::compile`), to native AArch64 / x86-64 (AsmJit) |
| Live, while TubaRig runs | No: a new patch needs a TubaRig rebuild | Yes: compile, `prepare()`, swap in |
| Realtime contract | Generated C++ (trusted) | Generated code never allocates, locks or throws; loops statically bounded; an execution report says whether a kernel is provably realtime-safe and its worst-case iterations |
| Errors back to the AI | Build log | `YdspDiagnostics` (line, column, message) from `compile()` |
| Parameters | Endpoint annotations | `getParameterInfo(slot)`: name, default, min, max |
| Later, baking a good block into TubaRig | Already C++ | `yup_add_ydsp_patch` generates C at build time: the same patch, no compiler in the binary |
| Licence | Cmajor GPLv3/commercial; generated code is ours | YUP's; AsmJit (zlib), SLEEF (Boost) |

**Recommendation: YDSP.** Cmajor in YUP can't do anything live: every new block means
rebuilding TubaRig, which defeats "vibe code a block and hear it". YDSP is made for code written
while the app runs, gives the AI line-numbered errors, and can later turn a block the user likes
into built-in C. Cmajor stays the better fit only for importing an existing Cmajor patch into a
release build, which isn't this feature.

### Sketch (to refine in 11d's own review)

- **A `Script` effect block** (one type, `engine/blocks/Script/`) whose YDSP source lives in the
  rig file as a node property, so presets carry it. Its params come from the compiled graph's
  `getParameterInfo` and are stored and bound like any other (bindings can drive them).
- **Compiled off the audio thread** (rule 1): on the compile thread the RigCompiler already
  uses, then `prepare()` at the device rate and block size, then swapped in through the existing
  hot-swap crossfade. A compile error keeps the old block running.
- **Tools:** `write_dsp_block {id?, source}` returns diagnostics or the new params and ports;
  the canvas flashes as for other edits; one undo step per source change.
- **Guards:** refuse a kernel the execution report doesn't prove realtime-safe; the existing
  NaN/denormal handling and a fixed output limiter after every Script block (rule 3 and the
  user's ears); a CPU estimate before swapping in (`getProjectedLoad`).
- **Description texts** (`engine/graph/descriptions/`) are compile-time today and the catalog
  tests require them: a Script block's text comes from YDSP metadata (or the AI's summary).

### Known gaps and risks

- **macOS JIT entitlement.** The hardened runtime needs `com.apple.security.cs.allow-jit` for
  AsmJit's `MAP_JIT` pages. `scripts/codesign-app.sh` only preserves the existing entitlements,
  so this must be added (and checked under `just run-release`).
- **YDSP v1 limits:** mono streams only (stereo = one instance per channel, or two streams);
  no feedback across a graph (`~` rejected, a feedback loop must sit inside one processor with
  `@`); transcendentals use libm, which isn't cycle-bounded; parameter changes step unless the
  source asks for `smooth()` (rule 2: the tools should require it, or wrap params in it).
- **RTSan:** `YdspAudioGraph::process` must run clean under `just rtsan`. Generated code is
  outside clang's view, so add a Script block to a fixture and render it there.
- **Rule 5:** every Script block must survive `prepare()` at 44.1/48/96 kHz and block sizes
  1–2048; the conformance suite should run a few reference YDSP sources.
- YDSP is young (v1). Expect API churn across YUP bumps (rule 10: its own task).

## 6. Setup

```bash
claude mcp add tubarig -- /Users/jbaylies/Documents/TubaRig/build/Debug/tubarig-mcp
```

Then open TubaRig, click **AI: off** so it reads **AI: ON**, and ask the AI about the rig.
