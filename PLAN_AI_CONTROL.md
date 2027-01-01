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
- Blocks without coordinates are placed beside what they connect to (`Arrange.h`). As built,
  only below a `near` block or the lowest one, stepped right past overlaps; 11e (§6) replaces it.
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

**The Visuals canvas (2027-01-01):** the same tools for its blocks: `list_visual_blocks`, `describe_visual_block`,
`get_visuals`, `add_visual_block`, `delete_visual_blocks`, `connect_visual` / `disconnect_visual`,
`insert_on_visual_wire`, `set_visual_settings`, `move_visual_blocks`; `undo` and `arrange` take `which: visuals`, and a
batch folds into one step there too. One code path with the Bindings (`Controller::editBlocks`). The live canvas only:
candidates have no visuals. An error is in the reply at once (`visuals_error`), as the visuals compile on the main thread.

## 4. Safety (11b)

- Any decibel param (except thresholds) rises at most 6 dB per `set_param`; the reply says
  when it was limited. Loop checks refuse feedback cords.
- The user can edit at the same time (one thread, no races); the AI re-reads after every call.

## 5. 11d: effects written while the app runs (YDSP; built 2026-12-31, on the Mac)

**Status: built** as the Script block, for the human (an editor in the app) and the AI (`get_script`,
`write_script`). On the Pi it is deferred: the player passes the sound through, as for plugins.
How it differs from the sketch below:
- The engine knows only `engine/core/ScriptHost.h`; the compiler is `scripting/YdspHost`, in the
  app, tubarig-render and the tests.
- An edit is compiled *and* run for a second of sound before it enters the rig (it must keep up and
  put out numbers), so a bad one never replaces a good one.
- Params are ramped by the block itself (20 ms), so sources needn't ask for `smooth()`.
- The limiter holds +6 dBFS; one that puts out NaN is muted for a moment and restarted.
- A script's own help comes from `declare description`; the block's text covers the catalog.
- The inputs `sidechain`, `mod`, `pitch` and `env` are found by name.

**Deferred: scripts on the Pi.** Looks small (read through 2026-12-31, nothing built there): YUP's YDSP
supports Linux on ARM64 and `scripting/` has nothing Mac-specific. Widen the `APPLE` condition in
`CMakeLists.txt`, add the compiler to `tubarig-player`, set a `YdspHost` when it starts, run `Script.*` on
the Pi. Then measure there: the load of a real rig (the try-out runs on the Mac, so the player needs a check
of its own) and how long compiling delays a rig's loading. If compiling there turns out to be a problem, YUP
can also compile scripts ahead of time on the Mac for Linux ARM64 (`third_party/yup/docs/audio/ydsp/`:
`command-line.md`, `bundle-format.md`), but that is more work.

The investigation it started from (YUP v3.0.0, 2026-12-15) follows; both modules are moving:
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

## 6. 11e: Tidy layout (planned 2026-12-16)

From the human's request ("make it easier for agents to work with the MCP server while keeping
the graph canvas looking organized") and their answers to the review. Agents are poor at 2D
coordinates; today `placeIn()` puts a box below its `near` block or below the lowest box and
steps right past overlaps, so cords run upward and sideways, and agents end up calling
`move_blocks` by guesswork.

### Decisions (the human's answers)

1. **Agent edits place only the blocks they touch** (incremental placement). The whole canvas is
   re-laid out only when an agent or the human asks (`arrange`), as one undo step.
2. **The human gets the same tidy as a canvas command**, in both editors.
3. **The Rig flows top to bottom** (Input at the top, Output at the bottom, as today), with
   **modulators in a side column** to the right of the block they drive (as Synced Wobble has
   them). The Bindings canvas flows top to bottom too (controller, shapers, Target).
4. **Our own layered (Sugiyama-style) layout in C++, not a library.** ELK is Java (elkjs is
   JavaScript), Graphviz is a large C dependency (disk space is tight). We need none of their
   hard parts: both compilers refuse loops (no cycle removal), cords are drawn Max-style (no
   orthogonal routing), there are no nested groups, and graphs have fewer than ~100 boxes, so
   the simple version of each phase is fast enough.

### The layout core (`engine/graph/Layout.h/.cpp`, pure C++, no YUP, beside `Arrange.h`)

Input: boxes (id, top-left, width, ports in and out with a mod flag, a `side` flag, a `fixed`
flag) and edges (from box/port, to box/port, mod or not). Output: a new top-left per box. One
function for both canvases; adapters build the input from `RigModel` (via `blockCatalog()`:
port counts and kinds) and `BindingModel` (via the binding registry: every wire is an edge).

- **Box size without the UI:** height 20, width = max (label chars × 7.2 + 16, ports × 15, 40),
  the label being the id plus the variant (JetBrains Mono's 0.6 em advance at 12 px, the same
  sum `Canvas::boxBounds` makes). `Canvas::boxBounds` switches to this shared function, so the
  layout and the drawing can't disagree.
- **Phases:**
  1. **Components:** weakly connected parts, each laid out on its own.
  2. **Side nodes (Rig):** a block with no audio outlet and at least one mod outlet (LFO, Env
     Follower, Env Window, Mod Crossfade) is taken out of the layering. After the main layout
     it goes in a column right of its first target, on that target's row; a chain of them
     (LFO -> Mod Crossfade -> Filter) stacks upward and rightward from the target. Mod cords
     from audio blocks (a Noise Gate's isGating into an Env Window) don't move the side node.
  3. **Layers (rows):** longest path from the sources, then each source is pulled down to just
     above its first consumer (a Metronome or Drum Sampler joins the chain where it mixes in,
     not the top row). A cord spanning several rows gets a placeholder in each row it crosses,
     so a lane stays free for it and no box sits on top of it.
  4. **Order within rows:** barycentre sweeps down and up (port positions, not box centres, as
     the human's Gemini notes stress: inlet 0 is at a box's left edge, the last at its right),
     ~24 sweeps, keeping the order with the fewest crossings. Ties keep the current
     left-to-right order, so a tidy respects how the human had things.
  5. **Coordinates:** rows 70 apart (the pitch `placeIn` and the human's rigs use), boxes at
     least 30 apart in a row. x: each box is pulled toward the x that makes its main cord
     (outlet 0 to inlet 0, else its first) vertical, then overlaps are pushed apart (a priority
     pass: boxes with more cords move least). Whole pixels.
  6. **Packing:** the main component (the one with the most boxes) keeps its old top-left, so
     the view doesn't jump; the others go to its right in their old left-to-right order. On the
     Bindings canvas the chains go side by side in their old order, wrapping to a new band
     below when a band would pass ~1600 units wide.
- **Fixed boxes:** the incremental mode (below) runs phases 3-5 with untouched boxes fixed:
  only the touched ones get places, ordered among the fixed ones by barycentre.

### Incremental placement (agent edits, the default)

- `add_block` / `add_binding_block` without x/y: placed provisionally to the right of the
  canvas's boxes, top row (as now when nothing is near), and marked **agent-placed**.
- Each later edit that connects an agent-placed block (`connect`, `insert_on_cord`,
  `connect_binding`, `insert_on_wire`) re-places it from its cords: below its source, above its
  target, between both for an insert, in the side column for a modulator. If the new box
  overlaps something below it, the boxes downstream of it (reachable from it, at or below its
  row) move down a row, and only those: the rest of the canvas stays still.
- A block is agent-placed from the edit that added it until the human drags it (its position no
  longer equals what the controller last set). Then the agent never moves it again unless asked
  (`arrange`).
- `x`/`y` and `near` stay in the tool schemas as hints, described as "normally leave out:
  TubaRig places the block from its cords". The MCP instructions gain: "Don't tidy with
  move_blocks; call arrange".
- All of it goes through `edits::moveBlocks` / `bedits::moveBlocks` inside the edit's own undo
  step, so a batch still folds to one step.

### The `arrange` tool and the canvas command

- **MCP:** `arrange { which: rig | bindings, scope: all | touched | ids }`. `touched` = the
  blocks the last batch added or connected; `ids` = a list. Moves are one undo step, always
  apart from the build: refused inside a batch (2026-12-21, the human's wish: a tidy they
  dislike comes back with one Cmd+Z, the build stays). The reply lists how many boxes moved. Reveals and flashes the arranged boxes, as edits do.
- **Canvas:** **Shift+Cmd+Y** (Cmd+Y is align, so tidy sits beside it) and a right-click canvas
  menu item **Tidy layout**, in both editors: the selection if 2+ boxes are selected (the rest
  fixed), else everything. One undo step.

### Sub-steps and gates

1. **11e-1 Layout core:** `Layout.h/.cpp`, the shared box width, the two adapters. Tests (no
   app): no two boxes overlap; every non-mod cord runs downward (target row below source); side
   nodes sit right of their target on its row; crossings never more than before on every
   fixture rig, factory preset and binding set (and fewer on a scrambled copy of each);
   deterministic and idempotent (tidy twice = once); left-to-right order kept where it costs
   no crossing; 100 boxes laid out in under 5 ms (Debug). `just test`.
   **As built (11e-1, 2026-12-16):** as planned, with two deviations. Crossings are checked over
   all the saved layouts together (12 -> 8), not file by file: three script-written fixtures
   (dynamics, limiters, filters) stack boxes 40 units apart, where straight sidechain cords
   happen not to cross, and gain 1-3 crossings in rows. Separate groups are packed in reading
   order (bands of groups whose tops are within a row, then left to right), which a second tidy
   reproduces.
2. **11e-2 `arrange` + canvas command:** the tool, Shift+Cmd+Y, the menu item, one undo step
   each (test through `Controller`; the canvas command checked in the app). `just test`,
   `just canvas-fps`.
   **As built (11e-2, 2026-12-16):** as planned. `touched` = the blocks the batch's edits added,
   wired or changed (the batch's reveal list). In fixed-box mode, cords to and from modulators
   don't set a box's row (an LFO beside a block no longer pushes it down a row).
   **Follow-up (2026-12-16, after the human tried it on their D-pad bindings):** Bindings boxes
   take the room of their live readouts (`Node::readout`); two or more blocks that feed nothing,
   fed only from one outlet, hang in a **staircase** under it (40 units a step, each far enough
   left that every cord below passes left of it), and the next row starts below the staircase.
3. **11e-3 Incremental placement:** agent-placed tracking, re-placing on connect / insert,
   pushing downstream boxes. Tests in `ControlEdits.*` / `ControlBindings.*`: an agent build of
   Input -> Overdrive -> Filter (+ LFO) -> Output from unplaced blocks gives downward cords, the
   LFO beside the Filter and no overlaps; a block the human moved is left alone; a batch is
   still one undo step. Then a live run with the human's rig and a real AI client. `just test`,
   `just rtsan`, `just swap-test`, `just canvas-fps` (the engine source list changes).

   **As built (11e-3, 2026-12-16):** as planned. A block added with `near` is agent-placed too
   (it starts below that block); only x / y opt out. Outside a batch, the edit and its placement
   are folded into one undo step the way `end_batch` folds (undo both, replay the end state).

### Known limits

- Cords are straight Max-style lines: a long cord can still pass close to a box in a row it
  crosses; the placeholders keep its lane clear only where the line actually runs.
- A tidy of everything rearranges a hand layout (undoable, and only on request).
- Bindings sets with one source fanning out to many chains (the left stick's SplitAxes) become one
  wide component; the wrap rule keeps it on screen.
- Widths assume ASCII labels (block ids are ASCII; catalog text is).

## 7. Setup

```bash
claude mcp add tubarig -- /Volumes/Dev/TubaRig/build/Debug/tubarig-mcp
```

Then open TubaRig, click **AI: off** so it reads **AI: ON**, and ask the AI about the rig.
