# TubaRig biomes

**Proposal for orchestrator review** · Prepared against TubaRig `be46d95` and YUP 3.0.0 at `cb65d96a`. No implementation has started under this plan.

## 1. Brief for Neon

Give musicians a choice of how their patches look and how easily they can follow a signal. A **biome** determines the drawing style of the patch. A **theme** determines its light, dark or high-contrast appearance. A musician should be able to switch from PD to a dimensional patchboard during playback, recognize every object in place, trace a cable, and return to PD without changing the rig.

**Fixed requirements**

- **PD (Pure Data)** is the existing appearance and the default for new and upgrading users. Preserve the user's current theme and accessibility choices.
- Every biome supports **Light, Dark and High Contrast**. Switching either axis preserves the other.
- Develop multiple alternatives spanning practical readability and expressive art direction. There is no fixed count. Spend available agent usage on complete, distinct designs and their verification.
- Give YUI a substantial role wherever supported by the pinned toolkit and the live editor's performance needs.

**Proposed scope for review.** One app-wide preference for Rig, Bindings and Visuals, including visible Split panes. Start with the patch surface, objects, ports, cords and their feedback. Keep the surrounding toolbar, panels, Perform view and dialogs on the existing theme system apart from the biome selector. Revisit the surrounding UI once the canvases work. A Visuals biome affects the editor only. Preserve actual bell colours, preview content and hardware output.

**First response requested from Neon.** Review the plan against the current checkout. Return the available agents and assignments, any changes to scope, the proposed first two non-PD studies, YUI feasibility questions, usage available for implementation and verification, and the first measurable milestone. Distinguish findings from assumptions. This document is a review handoff.

## 2. Proposed team

| Seat | Responsibility | Deliverable |
|---|---|---|
| Gemini Neon / Antigravity Neon | Orchestrator and technical PM | Reconcile project rules, budget and staffing. Sequence edits, own integration, resolve design conflicts, and report evidence and outstanding risks. |
| GPT Astra / Codex macOS | GUI architecture and creative lead | Define the visual studies and comparison scenes, own the biome contract, preferences and shared canvas integration, review visual results on macOS. |
| Claude Opus | GUI implementation and graphics lead | Prove the YUI workflow, build reusable drawings and cable treatments, profile them, and deliver the biome variants with visual evidence. |

The brief names GPT Astra and the role sketch names Codex macOS. Confirm which model and local runtime are actually available. Treat these as one proposed seat until confirmed. If separate, Astra can direct the studies and Codex can integrate and verify locally. Keep one owner for each shared file. Pair on the first working biome before parallelizing individual styles. Have the other lead review each change against the same patch and interaction checklist.

## 3. What the visuals should solve

Use the two original screenshots in `/Users/jbaylies/Desktop/TubaRig_GUI_exploration/` where available. The 3.25.08 PM image shows Bindings and 3.25.31 PM shows Rig. These are local references. Supply equivalent test patches for collaborators without access to the Mac. Screenshots alone cannot establish hidden connections.

- **Rig.** Follow Main Input through Bassline and Solo to the outputs, then trace the orange modulation paths across the audio chains. Preserve the readable vertical stacks. Make crossings and actual terminations unmistakable.
- **Bindings.** Trace a single destination back through the dense fan below Stick right. Distinguish separate outlets even when long lines nearly coincide. Keep one-to-many relationships clear at overview zoom.
- **Visuals.** Check a busy connected patch with live feedback and bell preview. Ensure decorative colour cannot be mistaken for emitted colour or activity.
- **Across views.** Compare identical coordinates at overview, working zoom and close-up. Test a short wire, a near-parallel crossing, a cable behind a long label, a crowded socket, overlapping objects and a disconnected block. Never tidy a patch just to improve a comparison.

### Candidate studies

Working titles only. Start with **Drafting** and **Underpass** to test two different answers to the same problem. Add or replace studies freely.

| Biome | Visual direction and practical test | High Contrast treatment |
|---|---|---|
| PD | Preserve today's typography, straight segments, markers, object bounds and interactions. Use as the control. | Existing High Contrast rendering. |
| Drafting | Precise schematic with crisp ports, thin edge casings and small gaps at crossings. Can you follow a path without hovering? | Solid outlines, explicit separation at crossings and distinct line patterns. |
| Underpass | Top-down 2.5D patchboard. Raised faces cast short shadows onto recessed cables. Can you tell a hidden pass-through from a plugged-in wire? | Replace subtle shading with hard rims, underpass gaps and strong socket silhouettes. |
| Loom | Group long runs from a common outlet into a ribbon of individually traceable strands. Can you isolate one Stick right destination? | Separated lanes, visible branches and a strong selected strand. |
| Cut Paper | Layered paper shapes, offset edges and restrained block colours. Can the silhouette distinguish a source, processor and target at a distance? | Distinct cut edges and corner shapes with flat fills. |
| Night Garden | Botanical branching, small bud-like sockets and luminous signal accents. Keep text on opaque faces. Test a daylight version with ink and pigment. | Preserve the branch and socket shapes. Remove glows and texture behind information. |

Reserve Loom for a later pass if routing changes would put editing at risk. A new biome should earn its place through a distinct visual idea or a measurable improvement in tracing. A palette swap belongs to the theme axis.

### Underpass art direction

Keep the camera perpendicular to the canvas. The user edits X and Y only. Depth comes from occlusion, edge treatment, shadow and contrast. Start with straight projected paths so the study isolates depth from routing.

1. A cord leaves a clearly marked socket at the face of its object. Give the first and last few screen pixels a bright rim or collar.
2. The middle settles toward the background. As it approaches an unrelated object, shade only the nearby section, hide it under the opaque face and restore it symmetrically on exit. A short wire should still read as continuous.
3. At a wire crossing, give the upper stroke a narrow casing that interrupts the lower stroke. Keep the order stable while panning, zooming and repainting. A crossing never implies a junction. Preserve the existing double ticks for uncompensated latency.
4. On focus or selection, lift the traced path above other cords and emphasize both endpoints. Keep labels legible. Preserve existing indications of faded state, invalid drops and actual signal activity. Avoid moving hit targets.
5. At overview zoom, drop textures and wide shadows before losing port marks or wire continuity. High Contrast must convey the same relationships with geometry alone. Reduce Motion should yield an immediate, stable result.

Useful references include [Mini Motorways concept studies](https://dinopoloclub.com/2023/07/23/behind-the-scenes-concepting-mini-motorways/) for elevation, [cased graph drawings, figure 1](https://alexandria.tue.nl/openaccess/Metis210775.pdf#page=1) for crossings, [Voltage Modular cable controls](https://docs.cherryaudio.com/voltage-modular-user-guide/settings) for tracing and [yFiles edge grouping](https://docs.yworks.com/yfiles-html/dguide/layout-edge_grouping/) for shared runs. Use original artwork.

## 4. Architecture to evaluate

Read `AGENTS.md`, the standing gotchas in `PROGRESS.md`, `PLAN.md` §§7–9 and `PLAN_ACCESSIBILITY.md` first. Recheck paths and current behavior before editing.

- **Selection.** Add a checked Biome menu beside or within the existing Theme controls in `app/Main.cpp`. Keep both controls independently discoverable and keyboard operable. Show the active choice, allow an immediate return to PD and update all open canvases. A preview should use the current effective theme.
- **Persistence.** Use a stable ID such as `pd` and a display name. Store the selection once in local UI preferences. Evaluate a separate appearance preference alongside `accessibility.json` to avoid changing its migration logic. Missing, unknown or broken choices fall back to PD without resetting other settings. Never serialize a biome into a rig, binding or VFX file. Changing it must leave undo history, dirty flags, selection, zoom, scroll, focus and playback intact.
- **Theme resolution.** Keep `app/ui/ThemeData.h` and `Theme.cpp` authoritative for effective mode, Follow System Contrast and system preferences. Resolve each biome against semantic roles for paper, face, ink, focus, cable types, errors and meters. High Contrast overrides decorative choices. Respect Differentiate Without Color and Reduce Motion in all modes.
- **Canvas.** Inspect `app/canvas/Canvas.{h,cpp}`, its editor callbacks and the layout helpers. Today cords paint before boxes. Retain shared editing, geometry and state. Introduce the smallest drawing interface that lets PD use its existing path and other biomes vary surface, cords, faces, sockets and feedback. Keep text metrics, port positions and box extents stable. Account for extras painted by each editor.
- **Interaction.** Preserve audio, control, dotted, dashed, doubled and modulation styles, latency marks, hover, focus, selection, flashes, meters, drag previews and valid/invalid insertion. If later styles change paths, use the same geometry for paint, picking, wire previews and `cordsTouching`. Resolve individual strand selection before shipping bundling.
- **Cost.** Cache static drawings by relevant style, scale and state. Invalidate geometry on edits and appearance on theme changes. Avoid per-frame all-pairs crossing searches, document parsing or one heavyweight component per cord. Profile before adding complex caches. Keep all presentation work in the GUI app, away from the audio thread, engine and headless shared targets.

## 5. Make YUI earn a central role

The pinned checkout documents `yup_gui_markup`, declarative drawings, palette roles and a standalone tool in `third_party/yup/docs/ui/yui/{index,drawing,styles,tooling,hot-reload}.md`. The current top-level CMake file does not explicitly opt into markup. Tool availability and runtime cost need verification.

**First experiment for Opus and the architecture lead**

1. Check the pinned headers, CMake resource helpers and tool build options. Keep generated files outside the vendored tree. Expose the needed checks through TubaRig's `just` workflow. Do not upgrade or edit YUP. Record missing capabilities in `YUP_UPSTREAM.md`.
2. Author one reusable YUI object face, port and focus treatment. Bind the same drawing to a short label, a long label and a selected block. Render a small comparison sheet in all three themes. Confirm which text, palette and state inputs the actual host can supply.
3. Exercise those drawings in the real canvas alongside native cables and live overlays. Measure cold load, switching, steady repaint, zoom and dense patch behavior. Verify packaged resources with the source tree unavailable. Keep development reload optional and out of performance sessions.
4. Prefer reusable YUI drawings for biome identity and YUI for the selector/gallery where practical. Keep dynamic graph geometry, hit testing and latency-sensitive overlays in C++ where that simplifies correctness. Verify and render resources with the pinned tool, then compare in-app captures because the tool's default palette may differ.
5. If live drawings are too costly, try cached YUI-rendered ornament and face assets at appropriate scales with native text, ports and feedback. If that also fails, retain YUI for the gallery and visual studies, document the measured limitation and have Neon review the tradeoff. A missing resource must leave PD usable.

## 6. Delivery order and evidence

| Step | Work | Exit evidence |
|---|---|---|
| 0 · Review | Neon reconciles roles, checkout, usage and scope. Capture PD before refactoring. | Baseline images for three canvases × three themes, reproducible fixtures, timings and named owners. |
| 1 · Study | Compare Drafting and Underpass on the same difficult crop. Run the YUI experiment. | Side-by-side studies, one working in-app sample, measured YUI recommendation and identified risks. |
| 2 · Foundation | Integrate preference, selector, fallback and a first complete alternative. Preserve PD. | Restart and switching tests, unchanged PD comparisons and a passing first biome across the matrix. |
| 3 · Range | Complete the complementary alternative. Iterate on additional practical and expressive designs while budget permits. | For each, record what it improves, where it struggles and its complete verification results. |
| 4 · Handoff | Review the gallery and live editor. Document adding another biome and returning to PD. | Tested inventory, known limitations, remaining studies, commit references and concise instructions for the musician. |

Reserve usage for integration and testing before starting another design. If usage runs low, finish the current coherent set and leave unfinished studies out of the shipping menu. Report any unmet goals explicitly.

### Verification for every shipping biome

- Capture Rig, Bindings and Visuals in Light, Dark and High Contrast with the same fixtures, viewport and scale. Include Split, Retina scaling, overview and close-up spot checks. Compare PD before/after with time-dependent meters frozen or excluded. Investigate visible differences.
- Test missing and invalid preferences, restart, repeated switching, Follow System Contrast changing while open, keyboard navigation, colour-independent identification and reduced motion. Extend `tests/AccessibilityTests.cpp` coverage for new colour pairs. Preserve existing role-specific contrast thresholds and check composited backgrounds.
- Select, move, wire, reconnect, insert by dropping on a cord, cancel, undo, redo and edit labels. Trace a faded route, an uncompensated route and a dense fan. Verify hover help, inspector, flashes and live readouts. Confirm switching alone leaves serialized patch data unchanged.
- Run `just build`, `just test` and applicable project gates. Use `just run-no-audio` for isolated visual checks and `just canvas-fps 5 --no-audio` for repeatable rendering comparisons. Verify which biome and theme the benchmark actually loaded. Keep the existing 20-box Rig gate of at least 59 fps and mean paint below 8 ms. Report mean, maximum and longest gap alongside PD on the same machine. Separately stress the dense Bindings fixture and live Visuals view.
- Verify real playback and live controls with `just run` in a suitable setup. Listen for interruptions while switching. Record any untested hardware or audio checks as pending. Follow repository sub-step rules for full tests, progress entries and commits. Keep unrelated work intact.

**Final review question for the musician.** With the same crowded patch open, which biome makes it easiest to answer “what is controlling this?”, and which one makes you want to keep patching? Keep room for different answers.
