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

## 5. Later (11d, its own review)

Live new DSP: if YUP's Cmajor support can compile a block on a background thread and swap it in
like a variant, the AI could write a new effect and the user hears it seconds later. Check what
YUP actually provides first.

## 6. Setup

```bash
claude mcp add tubarig -- /Users/jbaylies/Documents/TubaRig/build/Debug/tubarig-mcp
```

Then open TubaRig, click **AI: off** so it reads **AI: ON**, and ask the AI about the rig.
