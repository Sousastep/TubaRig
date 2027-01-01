// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine/control/ControlProtocol.h"

#include <cmath>
#include <cstdio>
#include <random>
#include <string>

namespace tubarig::control
{

namespace
{
constexpr const char* noArgs = R"json({"type":"object","properties":{},"additionalProperties":false})json";
} // namespace

const std::vector<Tool>& tools()
{
    static std::vector<Tool> all {
        { "status", "TubaRig status",
          "Overview of the running TubaRig: power, audio device, tempo, the rig's and bindings' names "
          "and sizes, the visuals' too, and any compile error or unresolved binding Target or visual source. Call this first. TubaRig is a "
          "live effects rig for electronic tuba: a Rig (effect blocks joined by cords, shown on the Rig "
          "canvas) and Bindings (controller logic: gamepad, MIDI and tempo blocks joined by wires, that "
          "drive Rig parameters through Target blocks), and Visuals (what an LED light in the tuba's bell shows).",
          noArgs },
        { "list_effect_blocks", "List effect block types",
          "Every effect block type the Rig can hold, by palette category, with its variants and a one-line "
          "summary of each. Use describe_effect_block for a type's ports and parameters.",
          R"json({"type":"object","properties":{"category":{"type":"string","description":"Only this palette category (e.g. \"Dynamics\", \"EQ & filters\", \"Time & space\")"}},"additionalProperties":false})json" },
        { "describe_effect_block", "Describe an effect block",
          "One effect block type (and variant): what it does, its inlets and outlets (audio or modulation, "
          "with what each is for) and its parameters (id, range, default, unit, choices, help). Parameter "
          "ids are what bindings' Targets and get_rig use.",
          R"json({"type":"object","properties":{"type":{"type":"string","description":"Block type, as list_effect_blocks names it (e.g. \"Delay\")"},"variant":{"type":"string","description":"Variant name; omit for the type's default variant"}},"required":["type"],"additionalProperties":false})json" },
        { "get_rig", "Read the rig",
          "The current Rig: every block (id, the user's own name for it if it has one, type, variant, canvas position, every parameter's current "
          "value; choice parameters by name, toggles as true/false) and every cord (index, from block and "
          "outlet, to block and inlet; ports count from 0). Audio flows from Input blocks to Output blocks. "
          "`selected` lists the blocks selected on the canvas (what the user may mean by \"this one\").",
          noArgs },
        { "get_script", "Read a script",
          "The text (YDSP) a Script block runs, with what the compiler says about it. Without an id: how to write one "
          "for write_script, the inputs a script can have, and an example. Read that before you write your first.",
          R"json({"type":"object","properties":{"id":{"type":"string","description":"A Script block; omit for the guide"}},"additionalProperties":false})json" },
        { "list_binding_blocks", "List binding block types",
          "Every binding block type, by palette group (Gamepad, MIDI, OSC, Shape, Logic, Rig, Tempo, "
          "Utility), with a one-line summary. Use describe_binding_block for its ports and settings.",
          R"json({"type":"object","properties":{"group":{"type":"string","description":"Only this palette group (e.g. \"Gamepad\")"}},"additionalProperties":false})json" },
        { "describe_binding_block", "Describe a binding block",
          "One binding block type: what it does, its inlets and outlets (Value, Gate, Trigger, Index or "
          "Vec2) and its settings (choices, defaults, help).",
          R"json({"type":"object","properties":{"type":{"type":"string","description":"Binding block type, as list_binding_blocks names it (e.g. \"Button\")"}},"required":["type"],"additionalProperties":false})json" },
        { "get_bindings", "Read the bindings",
          "The current Bindings: every block (id, type, canvas position, settings, a short summary as shown "
          "on its box) and every wire (index, from block and outlet, to block and inlet, with port names).",
          noArgs },
        { "list_visual_blocks", "List visual block types",
          "Every block type of the Visuals canvas, by palette group (Sources, Looks, Output, and the shapers, logic and "
          "tempo blocks it shares with the Bindings), with a one-line summary. Use describe_visual_block for its ports and settings.",
          R"json({"type":"object","properties":{"group":{"type":"string","description":"Only this palette group (e.g. \"Looks\")"}},"additionalProperties":false})json" },
        { "describe_visual_block", "Describe a visual block",
          "One block type of the Visuals canvas: what it does, its inlets and outlets (Value, Gate, Trigger, Index or "
          "Look) and its settings (choices, defaults, how to write a Look's or Palette's rows, help).",
          R"json({"type":"object","properties":{"type":{"type":"string","description":"Block type, as list_visual_blocks names it (e.g. \"Look\")"}},"required":["type"],"additionalProperties":false})json" },
        { "get_visuals", "Read the visuals",
          "The current Visuals, which draw the picture on the LED bell: every block (id, type, canvas position, settings that were "
          "set, a short summary as shown on its box) and every wire (index, from block and outlet, to block and inlet, with port names).",
          noArgs },
        { "get_meters", "Read the meters",
          "Each Rig block's level right now, in signal order: output RMS and 1.5 s peak hold in dBFS, gain "
          "reduction for dynamics blocks (0..1 of the meter), whether it clipped, and modulators' current "
          "value. Readings only move while the audio runs and power is on.",
          noArgs },

        // Rig edits (11b): each is one undo step, shown on the Rig canvas as it happens
        { "add_block", "Add an effect block",
          "Adds an unconnected block to the Rig and returns its id. Normally leave out x / y: TubaRig places it "
          "from its cords as you wire it (connect, insert_on_cord): below its source, above its target, a "
          "modulator beside the block it drives, making room below. Until then it waits at the top right. "
          "x/y (canvas units, y grows downward) put it there and leave it; `near` (a block id) starts it below that "
          "block.",
          R"json({"type":"object","properties":{"type":{"type":"string","description":"Block type, as list_effect_blocks names it"},"variant":{"type":"string","description":"Variant; omit for the default"},"x":{"type":"number"},"y":{"type":"number"},"near":{"type":"string","description":"Place it below this block"}},"required":["type"],"additionalProperties":false})json",
          false },
        { "delete_blocks", "Delete blocks",
          "Deletes blocks and their cords, then closes each gap the way the editor does: whatever fed a deleted "
          "block is wired to whatever it fed (where the port kinds match and it wouldn't loop).",
          R"json({"type":"object","properties":{"ids":{"type":"array","items":{"type":"string"},"minItems":1}},"required":["ids"],"additionalProperties":false})json",
          false, true },
        { "connect", "Connect two blocks",
          "Adds a cord from an outlet to an inlet (ports count from 0). Audio outlets feed audio inlets, "
          "modulation outlets feed modulation inlets. Several cords into one inlet are mixed. Refused if it "
          "exists already or would make a loop.",
          R"json({"type":"object","properties":{"from":{"type":"string"},"from_port":{"type":"integer","minimum":0,"default":0},"to":{"type":"string"},"to_port":{"type":"integer","minimum":0,"default":0}},"required":["from","to"],"additionalProperties":false})json",
          false },
        { "disconnect", "Remove a cord",
          "Removes one cord: by its index (get_rig), or by its ends (from, to, and ports, default 0).",
          R"json({"type":"object","properties":{"index":{"type":"integer","minimum":0},"from":{"type":"string"},"from_port":{"type":"integer","minimum":0,"default":0},"to":{"type":"string"},"to_port":{"type":"integer","minimum":0,"default":0}},"additionalProperties":false})json",
          false, true },
        { "insert_on_cord", "Insert a block into a cord",
          "Puts an unconnected block (fresh from add_block) into an existing cord: source -> block -> target, as "
          "dropping a box on a cord does. A dry/wet block sends both outlets on. Name the cord by index or by "
          "its ends.",
          R"json({"type":"object","properties":{"id":{"type":"string","description":"The block to insert"},"index":{"type":"integer","minimum":0},"from":{"type":"string"},"from_port":{"type":"integer","minimum":0,"default":0},"to":{"type":"string"},"to_port":{"type":"integer","minimum":0,"default":0}},"required":["id"],"additionalProperties":false})json",
          false },
        { "set_param", "Set a parameter",
          "Sets a block's parameter: a number in its own units (clamped to its range), a choice by name, or "
          "true/false for a toggle (\"bypass\" too). For safety a decibel level rises at most 6 dB per call. A "
          "param a binding drives is overwritten by it (the reply says so).",
          R"json({"type":"object","properties":{"id":{"type":"string"},"param":{"type":"string"},"value":{"type":["number","string","boolean"]}},"required":["id","param","value"],"additionalProperties":false})json",
          false },
        { "set_params", "Set several parameters",
          "Sets several parameters, and cords' latency compensation, in one undo step: all of them, or none if any is "
          "wrong. Values as set_param takes them. Turning a cord's latency_compensation off makes a sidechain cord hear "
          "the sound early (lookahead); leave it on for audio that is mixed again later. On the live rig the decibel levels "
          "may rise by at most 6 dB in all per call (else it's refused).",
          R"json({"type":"object","properties":{"params":{"type":"array","items":{"type":"object","properties":{"id":{"type":"string"},"param":{"type":"string"},"value":{"type":["number","string","boolean"]}},"required":["id","param","value"],"additionalProperties":false}},"cords":{"type":"array","description":"Each cord by index (get_rig), or by its ends (from, to, and ports, default 0)","items":{"type":"object","properties":{"index":{"type":"integer","minimum":0},"from":{"type":"string"},"from_port":{"type":"integer","minimum":0,"default":0},"to":{"type":"string"},"to_port":{"type":"integer","minimum":0,"default":0},"latency_compensation":{"type":"boolean"}},"required":["latency_compensation"],"additionalProperties":false}}},"additionalProperties":false})json",
          false },
        { "set_variant", "Change a block's variant",
          "Swaps a block to another variant of its type (hot-swapped while playing). Params shared by role carry over.",
          R"json({"type":"object","properties":{"id":{"type":"string"},"variant":{"type":"string"}},"required":["id","variant"],"additionalProperties":false})json",
          false },
        { "write_script", "Write an effect",
          "Gives a Script block (add_block type Script, wired like any effect) the text of an effect in YDSP. It is compiled and "
          "tried out first: if it has errors, is too slow or puts out no numbers, nothing changes and the reply says why, with "
          "line numbers. Else it takes over at once and the reply lists its params, which set_param and Targets then use. "
          "Values of params it still has are kept. Read the guide first (get_script without an id). One undo step.",
          R"json({"type":"object","properties":{"id":{"type":"string","description":"The Script block"},"source":{"type":"string","description":"The whole text"}},"required":["id","source"],"additionalProperties":false})json",
          false },
        { "set_block_name", "Name a block",
          "Gives a block the user's own name for it (\"Drum\", \"Bass line\"), shown on its box, the Gain Strip and "
          "the Targets that drive it; \"\" removes it. Only a label: every tool still takes the block's id. At most "
          "40 characters.",
          R"json({"type":"object","properties":{"id":{"type":"string"},"name":{"type":"string"}},"required":["id","name"],"additionalProperties":false})json",
          false },
        { "move_blocks", "Move blocks",
          "Moves blocks on the Rig canvas (one undo step). Positions don't change the sound.",
          R"json({"type":"object","properties":{"moves":{"type":"array","minItems":1,"items":{"type":"object","properties":{"id":{"type":"string"},"x":{"type":"number"},"y":{"type":"number"}},"required":["id","x","y"],"additionalProperties":false}}},"required":["moves"],"additionalProperties":false})json",
          false },
        { "arrange", "Tidy a canvas",
          "Lays out the Rig, the Bindings or the Visuals canvas neatly (one undo step): rows top to bottom in signal order, "
          "cords running straight down where they can, modulators beside the block they drive. scope all (default): "
          "every block; touched: only the blocks the last batch added, wired or changed, the rest stay put; ids: only "
          "those listed. Always its own undo step: call it after end_batch, never inside a batch, so the user can "
          "take the tidy back and keep the build. Use it instead of placing boxes with move_blocks.",
          R"json({"type":"object","properties":{"which":{"type":"string","enum":["rig","bindings","visuals"],"default":"rig"},"scope":{"type":"string","enum":["all","touched","ids"],"default":"all"},"ids":{"type":"array","items":{"type":"string"},"minItems":1}},"additionalProperties":false})json",
          false },
        { "undo", "Undo",
          "Undoes the last edits, yours or the user's (as cmd+Z in that editor), `steps` of them (default 1), in "
          "the Rig, the Bindings or the Visuals (`which`, default rig). Not inside a batch.",
          R"json({"type":"object","properties":{"steps":{"type":"integer","minimum":1,"maximum":50,"default":1},"which":{"type":"string","enum":["rig","bindings","visuals"],"default":"rig"}},"additionalProperties":false})json",
          false, true },

        // Binding edits (11c): each is one undo step, shown on the Bindings canvas as it happens
        { "add_binding_block", "Add a binding block",
          "Adds an unconnected binding block (a controller input, a shaper, logic, or a Target that moves a Rig "
          "parameter) and returns its id. Optional settings (key: value, as describe_binding_block lists). "
          "Placement as add_block: normally leave out x / y, and it is placed from its wires as you connect it. A "
          "Target needs settings node (a Rig block id), param (its param id) and usually mode.",
          R"json({"type":"object","properties":{"type":{"type":"string","description":"Binding block type, as list_binding_blocks names it"},"settings":{"type":"object","description":"Setting key: value"},"x":{"type":"number"},"y":{"type":"number"},"near":{"type":"string"}},"required":["type"],"additionalProperties":false})json",
          false },
        { "delete_binding_blocks", "Delete binding blocks",
          "Deletes binding blocks and their wires (as the editor does).",
          R"json({"type":"object","properties":{"ids":{"type":"array","items":{"type":"string"},"minItems":1}},"required":["ids"],"additionalProperties":false})json",
          false, true },
        { "connect_binding", "Wire two binding blocks",
          "Adds a wire from an outlet to an inlet; ports by number (from 0) or by name. An inlet takes one wire: "
          "a new one replaces the old (the reply says so). Types must connect: a Trigger can't feed a Value inlet "
          "directly (put a Toggle, Logic or Gate between). Refused if it would make a loop.",
          R"json({"type":"object","properties":{"from":{"type":"string"},"from_port":{"type":["integer","string"]},"to":{"type":"string"},"to_port":{"type":["integer","string"]}},"required":["from","to"],"additionalProperties":false})json",
          false },
        { "disconnect_binding", "Remove a wire",
          "Removes one binding wire: by its index (get_bindings), or by its ends (ports by number or name, default 0).",
          R"json({"type":"object","properties":{"index":{"type":"integer","minimum":0},"from":{"type":"string"},"from_port":{"type":["integer","string"]},"to":{"type":"string"},"to_port":{"type":["integer","string"]}},"additionalProperties":false})json",
          false, true },
        { "insert_on_wire", "Insert a block into a wire",
          "Puts an unconnected binding block (fresh from add_binding_block) into a wire: source -> block inlet 0, "
          "block outlet 0 -> target. E.g. a Scale or Curve between a stick and a Target.",
          R"json({"type":"object","properties":{"id":{"type":"string"},"index":{"type":"integer","minimum":0},"from":{"type":"string"},"from_port":{"type":["integer","string"]},"to":{"type":"string"},"to_port":{"type":["integer","string"]}},"required":["id"],"additionalProperties":false})json",
          false },
        { "set_binding_settings", "Change binding settings",
          "Sets one or more settings of a binding block in one step: choices by name, numbers, a Target's node "
          "and param (warned if they don't name a Rig block and param).",
          R"json({"type":"object","properties":{"id":{"type":"string"},"settings":{"type":"object","description":"Setting key: value"}},"required":["id","settings"],"additionalProperties":false})json",
          false },
        { "move_binding_blocks", "Move binding blocks",
          "Moves binding blocks on the Bindings canvas (one undo step).",
          R"json({"type":"object","properties":{"moves":{"type":"array","minItems":1,"items":{"type":"object","properties":{"id":{"type":"string"},"x":{"type":"number"},"y":{"type":"number"}},"required":["id","x","y"],"additionalProperties":false}}},"required":["moves"],"additionalProperties":false})json",
          false },

        // The Visuals canvas: the same edits, one undo step each, shown there as they happen
        { "add_visual_block", "Add a visual block",
          "Adds an unconnected block to the Visuals canvas (a source, a shaper or logic block, a Look, the LED Bell) and returns its id. "
          "Optional settings (key: value, as describe_visual_block lists). Placement as add_block: normally leave out x / y. "
          "FromRig reads a VFX Send block of the Rig (its settings' node); FromBindings reads a ToVisuals block of the Bindings by "
          "name (buttons, sticks and MIDI are wired there). Only one LedBell.",
          R"json({"type":"object","properties":{"type":{"type":"string","description":"Block type, as list_visual_blocks names it"},"settings":{"type":"object","description":"Setting key: value"},"x":{"type":"number"},"y":{"type":"number"},"near":{"type":"string"}},"required":["type"],"additionalProperties":false})json",
          false },
        { "delete_visual_blocks", "Delete visual blocks",
          "Deletes blocks of the Visuals canvas and their wires (as the editor does).",
          R"json({"type":"object","properties":{"ids":{"type":"array","items":{"type":"string"},"minItems":1}},"required":["ids"],"additionalProperties":false})json",
          false, true },
        { "connect_visual", "Wire two visual blocks",
          "Adds a wire on the Visuals canvas from an outlet to an inlet; ports by number (from 0) or by name. An inlet takes one wire: "
          "a new one replaces the old (the reply says so). Types must connect: a Look only feeds a Look inlet, and a Gate "
          "becomes a Trigger through an Edge block. Refused if it would make a loop.",
          R"json({"type":"object","properties":{"from":{"type":"string"},"from_port":{"type":["integer","string"]},"to":{"type":"string"},"to_port":{"type":["integer","string"]}},"required":["from","to"],"additionalProperties":false})json",
          false },
        { "disconnect_visual", "Remove a visual wire",
          "Removes one wire of the Visuals canvas: by its index (get_visuals), or by its ends (ports by number or name, default 0).",
          R"json({"type":"object","properties":{"index":{"type":"integer","minimum":0},"from":{"type":"string"},"from_port":{"type":["integer","string"]},"to":{"type":"string"},"to_port":{"type":["integer","string"]}},"additionalProperties":false})json",
          false, true },
        { "insert_on_visual_wire", "Insert a block into a visual wire",
          "Puts an unconnected block (fresh from add_visual_block) into a wire of the Visuals canvas: source -> block inlet 0, "
          "block outlet 0 -> target. E.g. a Smooth or Curve after a source, or a Palette between Scenes and the LED Bell.",
          R"json({"type":"object","properties":{"id":{"type":"string"},"index":{"type":"integer","minimum":0},"from":{"type":"string"},"from_port":{"type":["integer","string"]},"to":{"type":"string"},"to_port":{"type":["integer","string"]}},"required":["id"],"additionalProperties":false})json",
          false },
        { "set_visual_settings", "Change visual settings",
          "Sets one or more settings of a block on the Visuals canvas in one step: choices by name, numbers, and a Look's or Palette's rows as "
          "text (\"fixed 0.5\", \"song 0.2..0.8\", \"driven 0 > 1\": describe_visual_block). All of them, or none if any is wrong.",
          R"json({"type":"object","properties":{"id":{"type":"string"},"settings":{"type":"object","description":"Setting key: value"}},"required":["id","settings"],"additionalProperties":false})json",
          false },
        { "move_visual_blocks", "Move visual blocks",
          "Moves blocks on the Visuals canvas (one undo step).",
          R"json({"type":"object","properties":{"moves":{"type":"array","minItems":1,"items":{"type":"object","properties":{"id":{"type":"string"},"x":{"type":"number"},"y":{"type":"number"}},"required":["id","x","y"],"additionalProperties":false}}},"required":["moves"],"additionalProperties":false})json",
          false },
        { "begin_batch", "Begin a batch of edits",
          "Starts a group of edits (e.g. building a whole chain and its controls). Each edit still shows on its "
          "canvas as it happens; end_batch folds them into one undo step per editor (Rig, Bindings, Visuals), so one cmd+Z "
          "in each takes the batch back.",
          R"json({"type":"object","properties":{"label":{"type":"string","description":"What the batch does, e.g. 'Add dub delay chain'"}},"additionalProperties":false})json",
          false },
        { "end_batch", "End the batch",
          "Ends the batch begin_batch started, folding its edits into one undo step.",
          noArgs, false },

        // Reference mixing (PLAN_CAPTURE 12e): takes, references, analyses, candidates, renders
        { "list_takes", "List takes",
          "The takes the human recorded (newest first): the name to use as `take`, length, size, tempo, whether heard.wav "
          "was kept, damage, manual edits made while recording (replay doesn't repeat them), notes. Recording is only "
          "ever started by the human (the Rec button).",
          noArgs },
        { "get_take", "Describe a take",
          "One take: its take.json (rate, block size, tempo, Link, graph actions, build) and the rig it started with.",
          R"json({"type":"object","properties":{"take":{"type":"string","description":"As list_takes names it (a unique part is enough)"}},"required":["take"],"additionalProperties":false})json" },
        { "add_reference", "Add a reference recording",
          "Registers a reference mix: an absolute path to a WAV or AIFF (CAF, M4A, MP3 also read), an optional region in "
          "seconds (e.g. the drop) and a name, and its tempo if known. The file is never copied: only its path, region and "
          "SHA-256 are kept, and a missing or changed file is refused later. The same name replaces the entry.",
          R"json({"type":"object","properties":{"path":{"type":"string"},"name":{"type":"string"},"from_s":{"type":"number","minimum":0},"to_s":{"type":"number"},"tempo_bpm":{"type":"number"}},"required":["path"],"additionalProperties":false})json",
          false },
        { "list_references", "List references",
          "The references added, with their region, tempo and whether the file is still there unchanged.",
          noArgs },
        { "analyse_take", "Analyse a take",
          "Measures a take: as heard while recording (heard.wav, default), or rendered offline with the live rig "
          "(\"live\") or a candidate (\"candidate:<name>\"), whole or a region. Returns the analysis JSON path (loudness, "
          "third-octave spectrum and its dynamics, tilt, stereo, texture, decay, motion in beats) of one Output's pair "
          "(1-2 unless `output` says: a metronome or monitor on 3-4 stays out), a summary, and three "
          "PNGs (spectrogram, spectrum, envelopes): read them as images. Renders run in a background pool: if it isn't "
          "done within ~10 s the reply has `pending` and a job: call get_job.",
          R"json({"type":"object","properties":{"take":{"type":"string"},"as":{"type":"string","description":"heard (default), live, or candidate:<name>"},"from_s":{"type":"number","minimum":0},"to_s":{"type":"number"},"tempo_bpm":{"type":"number","description":"Override the take's starting tempo"},"output":{"type":"string","description":"Which device outputs to measure, as an Output block names them: 1-2 (default, the main mix), 3-4, ..."}},"required":["take"],"additionalProperties":false})json" },
        { "measure_blocks", "Measure every block in a take",
          "What each Rig block's meters read while a take replays: input peak and RMS (after In trim), output peak and RMS "
          "(after Out trim; a dry/wet block's wet outlet, else its first outlet), when the peak came, and a dynamics block's "
          "gain reduction (most, mean, and % of the time at 0.5 dB or more). `over_0_db` lists blocks that reach 0 dBFS, "
          "where the Gain Strip's red light comes on (no distortion inside the rig, which is float, but it is at a device "
          "output). Use it to find where a level goes wrong, and after moving gain between blocks to check "
          "each one, not only the output. Runs as analyse_take does (`pending`: get_job).",
          R"json({"type":"object","properties":{"take":{"type":"string"},"as":{"type":"string","description":"The rig it replays with: take (default, the one it was recorded with), live, or candidate:<name>"},"from_s":{"type":"number","minimum":0},"to_s":{"type":"number"},"blocks":{"type":"array","items":{"type":"string"},"description":"Only these block ids (default: all; the over_0_db list always covers all)"}},"required":["take"],"additionalProperties":false})json" },
        { "analyse_reference", "Analyse a reference",
          "Measures a reference's region (as analyse_take). Its tempo is the one given to add_reference, else detected "
          "(70-180 BPM: give tempo_bpm for half- or double-time music). An analysis of the unchanged file is reused "
          "(again: true redoes it).",
          R"json({"type":"object","properties":{"name":{"type":"string"},"tempo_bpm":{"type":"number"},"again":{"type":"boolean"}},"required":["name"],"additionalProperties":false})json" },
        { "compare", "Compare two analyses",
          "Compares analysis a (a take or render) against b (usually reference:<name>): per-band deltas (b - a) of the "
          "spectrum shape and its dynamics, loudness, LRA, PLR, true peak, tilt, width, texture, decay and modulation depth "
          "by note value, and a score (a distance in dB, lower is closer) with its terms: spectrum shape (bands weighted "
          "1 / 0.5 / 0.2 by the tuba's range), tilt, band dynamics, LRA, PLR, motion, tail, width. Also an overlay PNG of both spectra.",
          R"json({"type":"object","properties":{"a":{"type":"string","description":"An analysis JSON path"},"b":{"type":"string","description":"An analysis JSON path, or reference:<name>"}},"required":["a","b"],"additionalProperties":false})json" },
        { "create_candidate", "Create a candidate",
          "Makes a candidate: a named copy of the rig and bindings to edit instead of the live ones (from the live rig, "
          "a take's rig with \"take:<take>\", or another candidate). Edit it with the edit tools and target "
          "\"candidate:<name>\": nothing is compiled or heard, the canvas doesn't move, and the 6 dB limit doesn't apply. "
          "Candidates are saved and outlive the app.",
          R"json({"type":"object","properties":{"name":{"type":"string"},"from":{"type":"string","description":"live (default), take:<take>, or candidate:<name>"},"notes":{"type":"string","description":"What it tries"}},"required":["name"],"additionalProperties":false})json",
          false },
        { "list_candidates", "List candidates",
          "The candidates: where each came from, notes, how it differs from live (counts), the takes it was rendered on, and "
          "whether the human applied it.",
          noArgs },
        { "diff_candidate", "Diff a candidate",
          "What a candidate changes against live (or another candidate): blocks added, removed and changed (variant, params "
          "from -> to), cords, binding blocks and settings, wires.",
          R"json({"type":"object","properties":{"name":{"type":"string"},"against":{"type":"string","description":"live (default) or candidate:<name>"}},"required":["name"],"additionalProperties":false})json" },
        { "drop_candidate", "Drop a candidate",
          "Deletes a candidate: its saved rig and bindings and every render of it (the WAVs too).",
          R"json({"type":"object","properties":{"name":{"type":"string"}},"required":["name"],"additionalProperties":false})json",
          false, true },
        { "render_candidates", "Render candidates on takes",
          "Renders every candidate (or \"live\") on every take offline, in parallel at low priority, replaying each take's "
          "recorded playing, controller and MIDI through it, and analyses each. With `reference` (analysed first), each "
          "render (of the main Output on 1-2, unless `output` names another pair) is scored against it and the candidates are ranked by their mean score over the takes (the worst take "
          "shown too): score across several takes so a mix doesn't fit one performance. Render WAVs are kept for the "
          "human's A/B (2 GB in all, oldest dropped). Returns a job: results arrive within ~10 s or through get_job.",
          R"json({"type":"object","properties":{"candidates":{"type":"array","items":{"type":"string"},"minItems":1},"takes":{"type":"array","items":{"type":"string"},"minItems":1},"reference":{"type":"string","description":"A reference name"},"from_s":{"type":"number","minimum":0},"to_s":{"type":"number"},"output":{"type":"string","description":"Which device outputs to measure and score: 1-2 (default, the main mix), 3-4, ..."}},"required":["candidates","takes"],"additionalProperties":false})json" },
        { "get_job", "Results of a render job",
          "Waits up to ~10 s for a job (analyse_take, measure_blocks, analyse_reference, render_candidates) and returns its results, or "
          "`pending` with its progress.",
          R"json({"type":"object","properties":{"job":{"type":"integer","minimum":1}},"required":["job"],"additionalProperties":false})json" },
        { "show_candidate", "Show a candidate to the human",
          "Shows a candidate read-only on the Rig and Bindings canvases (added and changed blocks ringed), with Apply... and "
          "Back to live; name \"live\" goes back. With `take` (rendered already), the Takes window opens on it with A/B "
          "flipping between the live rig and the candidate's render.",
          R"json({"type":"object","properties":{"name":{"type":"string"},"take":{"type":"string"}},"required":["name"],"additionalProperties":false})json",
          false },
        { "apply_candidate", "Ask to apply a candidate",
          "Asks the human (a dialog in TubaRig) to make a candidate live: the live rig and bindings become it, one undo step "
          "in each editor. The reply comes before they answer; list_candidates shows `applied` once they accept.",
          R"json({"type":"object","properties":{"name":{"type":"string"}},"required":["name"],"additionalProperties":false})json",
          false },
    };
    // `target` on the reads of the rig and bindings and on every edit (12e)
    static const bool targeted = []
    {
        static std::vector<std::string> schemas;  // keeps the edited schema text alive
        schemas.reserve (all.size());
        constexpr const char* target = R"json("target":{"type":"string","description":"live (default) or candidate:<name>: edit (or read) a candidate instead of the live rig"})json";
        for (auto& t : all)
        {
            const std::string name = t.name;
            const bool studio = name == "list_takes" || name == "get_take" || name == "add_reference" || name == "list_references"
                             || name == "analyse_take" || name == "measure_blocks" || name == "analyse_reference" || name == "compare" || name == "create_candidate"
                             || name == "list_candidates" || name == "diff_candidate" || name == "drop_candidate"
                             || name == "render_candidates" || name == "get_job" || name == "show_candidate" || name == "apply_candidate";
            if (studio || isVisualTool (t.name) || (t.readOnly && name != "get_rig" && name != "get_bindings" && name != "get_script"))
                continue;
            std::string schema = t.inputSchema;
            const auto at = schema.find ("\"properties\":{");
            if (at == std::string::npos)
                continue;
            const auto insert = at + std::string ("\"properties\":{").size();
            schema.insert (insert, std::string (target) + (schema[insert] == '}' ? "" : ","));
            schemas.push_back (schema);
            t.inputSchema = schemas.back().c_str();
        }
        return true;
    }();
    (void) targeted;
    return all;
}

bool isVisualTool (const yup::String& name)
{
    return name == "list_visual_blocks" || name == "describe_visual_block" || name == "get_visuals" || name == "add_visual_block"
        || name == "delete_visual_blocks" || name == "connect_visual" || name == "disconnect_visual" || name == "insert_on_visual_wire"
        || name == "set_visual_settings" || name == "move_visual_blocks";
}

const Tool* findTool (const yup::String& name)
{
    for (const auto& t : tools())
        if (name == t.name)
            return &t;
    return nullptr;
}

//==============================================================================
yup::var object()
{
    return yup::var (new yup::DynamicObject());
}

void set (yup::var& obj, const char* key, const yup::var& value)
{
    if (auto* o = obj.getDynamicObject())
        o->setProperty (yup::Identifier (key), value);
}

namespace
{
void writeString (std::string& out, const std::string& s)
{
    out += '"';
    for (const char ch : s)
    {
        const auto c = static_cast<unsigned char> (ch);
        switch (c)
        {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20)
                {
                    char hex[8];
                    std::snprintf (hex, sizeof (hex), "\\u%04x", c);
                    out += hex;
                }
                else
                    out += ch;  // UTF-8 passes through
        }
    }
    out += '"';
}

void write (std::string& out, const yup::var& v, bool spaced)
{
    if (v.isVoid() || v.isUndefined())
        out += "null";
    else if (v.isBool())
        out += static_cast<bool> (v) ? "true" : "false";
    else if (v.isInt() || v.isInt64())
        out += std::to_string (static_cast<yup::int64> (v));
    else if (v.isDouble())
    {
        const auto d = static_cast<double> (v);
        if (! std::isfinite (d))
            out += "null";
        else
        {
            char text[32];
            std::snprintf (text, sizeof (text), "%.6g", d);  // 0.3, not 0.30000001192092896
            out += text;
        }
    }
    else if (const auto* array = v.getArray())
    {
        out += '[';
        for (int i = 0; i < array->size(); ++i)
        {
            if (i > 0)
                out += spaced ? ", " : ",";
            write (out, array->getReference (i), spaced);
        }
        out += ']';
    }
    else if (auto* object = v.getDynamicObject())
    {
        out += '{';
        bool first = true;
        for (const auto& p : object->getProperties())
        {
            if (! first)
                out += spaced ? ", " : ",";
            first = false;
            writeString (out, p.name.toString().toStdString());
            out += spaced ? ": " : ":";
            write (out, p.value, spaced);
        }
        out += '}';
    }
    else
        writeString (out, v.toString().toStdString());
}
} // namespace

yup::String toJsonLine (const yup::var& v, bool spaced)
{
    std::string out;
    write (out, v, spaced);
    return yup::String::fromUTF8 (out.data(), static_cast<int> (out.size()));
}

yup::String toJson (const Endpoint& e)
{
    auto o = object();
    set (o, "protocol", protocolVersion);
    set (o, "port", e.port);
    set (o, "token", e.token);
    return yup::JSON::toString (o);
}

std::optional<Endpoint> endpointFromJson (const yup::String& json)
{
    yup::var v;
    if (yup::JSON::parse (json, v).failed() || ! v.isObject())
        return std::nullopt;
    Endpoint e;
    e.port = static_cast<int> (v.getProperty ("port", 0));
    e.token = v.getProperty ("token", "").toString();
    if (e.port <= 0 || e.port > 65535 || e.token.isEmpty())
        return std::nullopt;
    return e;
}

yup::File appDataDirectory()
{
    const auto base = yup::File::getSpecialLocation (yup::File::userApplicationDataDirectory);
#if YUP_MAC
    return base.getChildFile ("Application Support").getChildFile ("TubaRig");
#else
    return base.getChildFile ("TubaRig");
#endif
}

yup::File endpointFile (const yup::File& appDataDir)
{
    return appDataDir.getChildFile ("control.json");
}

//==============================================================================
yup::String encode (const Request& r)
{
    auto o = object();
    set (o, "token", r.token);
    set (o, "tool", r.tool);
    set (o, "args", r.args.isObject() ? r.args : object());
    if (r.client.isNotEmpty())
        set (o, "client", r.client);
    if (r.clientName.isNotEmpty())
        set (o, "client_name", r.clientName);
    return toJsonLine (o);
}

std::optional<Request> decodeRequest (const yup::String& line)
{
    yup::var v;
    if (yup::JSON::parse (line, v).failed() || ! v.isObject())
        return std::nullopt;
    Request r;
    r.token = v.getProperty ("token", "").toString();
    r.tool = v.getProperty ("tool", "").toString();
    r.args = v.getProperty ("args", yup::var());
    r.client = v.getProperty ("client", "").toString();
    r.clientName = v.getProperty ("client_name", "").toString();
    if (! r.args.isObject())
        r.args = object();
    if (r.tool.isEmpty())
        return std::nullopt;
    return r;
}

yup::String encode (const Reply& r)
{
    auto o = object();
    set (o, "ok", r.ok);
    if (r.ok)
        set (o, "result", r.result);
    else
        set (o, "error", r.error);
    return toJsonLine (o);
}

Reply decodeReply (const yup::String& line)
{
    yup::var v;
    if (yup::JSON::parse (line, v).failed() || ! v.isObject() || ! v.hasProperty ("ok"))
        return Reply::failure ("TubaRig sent an unreadable reply");
    if (static_cast<bool> (v.getProperty ("ok", false)))
        return Reply::success (v.getProperty ("result", yup::var()));
    return Reply::failure (v.getProperty ("error", "unknown error").toString());
}

//==============================================================================
yup::String newToken()
{
    std::random_device rd;  // arc4random on macOS
    yup::String s;
    for (int i = 0; i < 4; ++i)
        s << yup::String::toHexString (static_cast<int> (rd())).paddedLeft ('0', 8);
    return s;
}

bool tokensMatch (const yup::String& a, const yup::String& b) noexcept
{
    const auto sa = a.toStdString(), sb = b.toStdString();
    if (sa.size() != sb.size() || sa.empty())
        return false;
    unsigned char diff = 0;
    for (std::size_t i = 0; i < sa.size(); ++i)
        diff |= static_cast<unsigned char> (sa[i] ^ sb[i]);
    return diff == 0;
}

} // namespace tubarig::control
