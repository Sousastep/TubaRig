# TubaRig QA Pass — Batch B: UI, Layout, Zoom, Shortcuts & Tooltips

Handoff plan for QA fixes covering the top toolbar, Split View, Gain Strip, independent per-pane zoom, canvas padding/alignment shortcuts, and hover tooltips/descriptions. Follow `AGENTS.md` (`just` verification gates and appending to `PROGRESS.md` on completion).

---

## 1. View Switcher Indicator & Split View

**Relevant files:** `app/Main.cpp`, `app/editor/RigEditor.*`, `app/editor/BindingEditor.*`

- **3-view indicator on the `View` button:** Give the top-toolbar `View` button a clear visual indicator that it cycles through three views — e.g. a thin blue accent line along the bottom occupying 1/3 of the button width, positioned according to the active view.
- **Split View:** Add a Split View mode that displays both **Rig View** and **Bindings View** side-by-side with a vertical separator.
- **Suggested button interaction:** Clicking the left or right side of the `View` button cycles through the three views (Rig / Bindings / Perform), while clicking the middle toggles Split View. Reflect Split View clearly in the button's visual state/indicator.

## 2. Top Toolbar Narrow-Width Collapse Behavior

**Relevant files:** `app/Main.cpp`

- Instead of squishing or truncating toolbar buttons and status text as the window narrows, hide toolbar items cleanly the moment their text would begin to get cut off.

## 3. Gain Strip Text Wrap

**Relevant files:** `app/ui/GainStrip.h`, `app/ui/GainStrip.cpp`

- Fix text wrapping/clipping issues in the Gain Strip.

## 4. Independent Per-Pane Zoom (`Cmd+=` / `Cmd+-`)

**Relevant files:** `app/Main.cpp`, `app/canvas/Canvas.*`, `app/canvas/Palette.*`, `app/editor/RigEditor.*`, `app/editor/BindingEditor.*`, `app/editor/Inspector.*`, `app/editor/BindingSettingsPanel.*`, `app/ui/ActiveBindings.*`

- Bind `Cmd+=` (zoom in) and `Cmd+-` (zoom out) to zoom whichever UI region is currently under the mouse cursor.
- Maintain separate, independent zoom levels for each of the 5 panes:
  1. **Blocks sidebar (Palette)**
  2. **Rig View**
  3. **Binding View**
  4. **Perform View**
  5. **Inspector**

## 5. Tighter Block Padding in Canvas Views

**Relevant files:** `app/canvas/Canvas.cpp`, `app/editor/RigEditor.cpp`, `app/editor/BindingEditor.cpp`

- Reduce the amount of padding around objects/blocks in the canvas views for a tighter layout.

## 6. Multi-Select Alignment & Distribution Shortcuts

**Relevant files:** `app/canvas/Canvas.*`, `app/editor/RigEditor.cpp`, `app/editor/BindingEditor.cpp`

Add keyboard shortcuts for arranging multiple selected blocks (in both Rig View and Binding View, integrated with undo/redo):
- `Shift+Opt+Cmd+H`: Distribute selected blocks evenly horizontally.
- `Shift+Opt+Cmd+V`: Distribute selected blocks evenly vertically.
- `Cmd+Y`: Auto-align selected blocks either vertically or horizontally, choosing whichever axis makes more sense from their current positions.

## 7. Binding Inspector Hover Descriptions

**Relevant files:** `app/editor/BindingSettingsPanel.cpp`, `app/editor/Inspector.cpp`

- Hovering over a binding block's name or parameters in the inspector should reveal a description in the same way that hovering works for effect blocks in `Inspector`.

## 8. Outlet Tooltips (All Blocks)

**Relevant files:** `app/canvas/Canvas.*`, `app/editor/RigEditor.cpp`, `app/editor/BindingEditor.cpp`, `engine/graph/`, `engine/bindings/`

- Hovering over any outlet on any object (both effect blocks and binding blocks) should reveal a tooltip with a brief explanation of that outlet's purpose.

---

## Verification

- Run `just test` (and `just build` / `just run-no-audio` to verify UI changes visually).
- Check Split View, narrow-window toolbar collapse, Gain Strip text, per-pane zoom, alignment shortcuts, inspector hover descriptions, and outlet tooltips.
- Append a short summary to `PROGRESS.md` and commit logically grouped changes.
