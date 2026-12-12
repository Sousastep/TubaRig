# TubaRig: accessibility plan (milestone 9)

Adds macOS accessibility support to TubaRig following [Apple's Accessibility guidelines](https://developer.apple.com/documentation/accessibility):

1. **High-contrast mode** — a dedicated high-contrast palette matched to oeksound `soothe3` (reference screenshot: `/Users/jbaylies/Desktop/soothe3.png`), plus macOS `Increase Contrast` and `Differentiate Without Color` support.
2. **Screen reader support (VoiceOver)** — a native macOS `NSAccessibility` bridge exposing TubaRig's toolbar, transport, palettes, canvases (boxes, ports, cords), inspectors, meters, and live announcements.
3. **Optional key navigation** — an opt-in full keyboard navigation mode (auto-enabled when VoiceOver is active) so every action in TubaRig can be performed without a mouse, without changing the default mouse-first workflow when off.

**Status:** **9a done (2026-12-12)** (`PROGRESS.md`); **9b–9e deferred** pending upstream YUP support (`NSAccessibility`, `TextButton::keyDown`, `PopupMenu::keyDown` — logged in `YUP_UPSTREAM.md`). The human will notify the agent when those upstream items land, at which point the temporary `WORKAROUND(YUP_UPSTREAM)` button-border overlays in `app/Main.cpp` and `app/ui/TransportBar.cpp` can also be simplified or removed.
**Platform scope:** macOS first (AppKit / `NSAccessibility` / `NSWorkspace`). The C++ semantic tree (`app/a11y/A11yTree.h`) is kept platform-neutral so a future Windows UI Automation (UIA) backend plugs into the same tree without touching UI components.

---

## 1. Ground rules & constraints

All `AGENTS.md` / `PLAN.md` §9 rules apply, with three accessibility-specific invariants:

1. **Audio thread stays 100% untouched (Rule 1).** Every accessibility call (`NSAccessibility`, `NSWorkspace`, focus traversal, tree building, announcements) runs strictly on the main (UI) thread. Never touch ObjC/Cocoa, focus state, or strings from `Engine::process()`, `AudioEngine`, or `GamepadInput`'s poll thread. `just rtsan` must stay clean after every sub-step.
2. **Canvas stays ≥ 60 fps (`just canvas-fps`).** Never allocate or rebuild `NSAccessibilityElement` objects inside `paint()` or the 60 Hz `timerCallback()`. Rebuild accessibility nodes lazily on structural revision changes (rig/binding revision, view/split switch, selection change, layout/bounds change). Meters (`GainStrip`, per-block meters) report values **on demand** when VoiceOver queries `accessibilityValue`, never posting 60 Hz `ValueChanged` notifications.
3. **Never edit `third_party/yup` directly (Rule 9 & 11).** YUP (`third_party/yup`, pinned at `825dbebe`) has **no** built-in accessibility layer, and its stock `yup::TextButton` and `yup::PopupMenu` do not override `keyDown()`. Keep TubaRig's accessibility bridge in `app/a11y/`; if a small YUP patch is needed for `PopupMenu` keyboard navigation, add a numbered patch in `patches/yup/` and log every YUP gap in `YUP_UPSTREAM.md`.

---

## 2. Design & architecture

### 2.1 High-contrast mode (soothe3 palette)

Matched to the oeksound `soothe3` high-contrast UI (`/Users/jbaylies/Desktop/soothe3.png`):
- **Surface:** deep cool near-black canvas (`#070c12`) and slightly elevated dark navy panels (`#0b131d`), separated by crisp 1-px white dividers (`#ffffff`).
- **Foreground & chrome:** pure white (`#ffffff`) for primary text, box outlines, pill borders, active arcs, and curves; medium-light steel grey (`#7d8994` / `#b8c4d0`) for inactive tracks and secondary labels; dark slate (`#1a2430`) for subtle grid/faint backgrounds.
- **Active / selected controls:** inverted solid white fill (`#ffffff`) with deep navy-black text (`#070c12`) — matching `soothe3`'s `soft` and `a` toggle pills.
- **Focus indicator:** crisp white corner brackets (`[ ... ]`) or a 2-px pure white outline with 1-px dark inner gap — matching `soothe3`'s focused `6.0` readout box under `depth`.
- **Accents:** `soothe3`'s vivid 4-color node palette (all passing WCAG AA/AAA against `#070c12`), outlined with crisp white where drawn as filled markers so they remain unmistakable:

| Role (`theme::Colors`) | Light (Pd) | Dark | High Contrast (`soothe3`) | Contrast on `#070c12` |
| --- | --- | --- | --- | --- |
| `paper` (canvas / page bg) | `#ffffff` | `#1c1c1e` | `#070c12` | — |
| `surface` (sidebar / toolbar / panel bg) | `#f7f7f7` | `#222225` | `#0b131d` | — |
| `ink` (primary text, box borders, dividers) | `#000000` | `#e6e6e6` | `#ffffff` | 19.9 : 1 (AAA) |
| `invertedInk` (text on active white pills) | `#ffffff` | `#1c1c1e` | `#070c12` | 19.9 : 1 on `#fff` |
| `dim` (secondary text, inactive labels) | `#808080` | `#8c8c8c` | `#b8c4d0` | 11.5 : 1 (AAA) |
| `grey` (inactive borders, grid lines, tracks) | `#909090` | `#7a7a7a` | `#7d8994` | 5.5 : 1 (AA+) |
| `light` (idle controller parts) | `#b0b0b0` | `#5a5a5a` | `#4c5866` | 3.0 : 1 (AA UI) |
| `faint` (bar backgrounds, subtle grid) | `#eeeeee` | `#2a2a2c` | `#1a2430` | — |
| `fill` (slider fills, curve reduction fill) | `#d8d8d8` | `#3e3e42` | `#243447` (slider) / `#969ca3` (meter/fill) | — |
| `focus` (keyboard focus brackets / ring) | `#0050d8` | `#5c9dff` | `#ffffff` | 19.9 : 1 (AAA) |
| `blue` (selection, active indicator, node 3) | `#0000ff` | `#5c9dff` | `#1fa4ff` | 7.5 : 1 (AAA) |
| `red` (errors, clip latch, node 1) | `#d02020` | `#ff5c5c` | `#ff3b5c` | 5.8 : 1 (AA+) |
| `green` (playing, valid wire, node 4) | `#20a040` | `#3cc060` | `#18c964` | 9.2 : 1 (AAA) |
| `mod` (modulation ports/cords, node 2 violet) | `#e07000` | `#ffa040` | `#c06eff` | 6.6 : 1 (AA+) |
| `meterYellow` (GainStrip −18..−6 dBFS) | `#e0c020` | `#e0c020` | `#ffd60a` | 14.3 : 1 (AAA) |
| `meterOrange` (GainStrip −6..−1 dBFS) | `#eb8a1e` | `#eb8a1e` | `#ff9500` | 9.1 : 1 (AAA) |

#### Theme API & hardcoded color cleanup
- Replace `bool dark` in `app/ui/Theme.h` / `app/ui/Theme.cpp` with `enum class Mode { light, dark, highContrast }` (keep `isDark()` returning `mode != Mode::light` for callers that need dark-mode semantics, plus `isHighContrast()` and `mode()`).
- Move the 4 hardcoded meter zone colors out of `app/ui/GainStrip.cpp` (line 18: `green`, `yellow`, `orange`, `red`) into `theme::Colors` so High Contrast recolors every meter in the app.
- Update `yup::ThemePalette` in `Theme.cpp::apply()` so YUP's own widgets (`TextButton`, `PopupMenu`, `InPlaceTextEditor`, `AudioDeviceManagerWindow`) receive crisp high-contrast colors (`#070c12` background, `#ffffff` ink, `#1fa4ff` accent). In High Contrast mode, give toolbar buttons explicit 1-px `#ffffff` borders (and inverted `#ffffff` fill + `#070c12` text for active toggle states like `Power: on`, `Learn: ON`, `Play` active, `Link` active) to match `soothe3`'s pill styling. *(Temporary workaround note: mark any TubaRig-side custom border/fill pass on stock `yup::TextButton`s clearly so it can be removed or simplified once YUP gains native high-contrast widget/theme support upstream.)*
- **macOS `Increase Contrast` integration:** query `[[NSWorkspace sharedWorkspace] accessibilityDisplayShouldIncreaseContrast]` on startup and observe `NSWorkspaceAccessibilityDisplayOptionsDidChangeNotification`.
  - Default preference `followSystemContrast = true`: if macOS `Increase Contrast` is enabled, automatically use `Mode::highContrast` (and revert to the user's chosen `light`/`dark` when macOS `Increase Contrast` is turned off).
  - If the user explicitly cycles the toolbar Theme button (`Light` → `Dark` → `High Contrast`), persist their explicit choice and honor it.
- **Differentiate Without Color** (always helpful, and reinforced when `accessibilityDisplayShouldDifferentiateWithoutColor` is true or High Contrast is active):
  - **Modulation ports:** draw as diamonds (or circles) rather than squares used for audio ports; modulation cords use a distinct dash/dot pattern in addition to color.
  - **Error boxes / missing bindings:** show a `[!]` prefix or dashed double border in addition to red.
  - **Bypassed blocks:** show `[BYP]` badge (or strikethrough label) in addition to dimmed color.
  - **Clip latch (GainStrip & block meters):** draw `!` or `CLIP` inside/above the latched box in addition to red.
  - **Bound parameters (Inspector):** draw a small link/dot glyph beside the parameter name in addition to the blue outline.
  - **Active toggle buttons (Toolbar / Transport):** clear state text (`Power: ON` / `Power: off`, `Learn: ON` / `Learn: off`, `Link: ON (N)` / `Link: off`) plus inverted fill in High Contrast.

---

### 2.2 macOS Accessibility Bridge (`app/a11y/`) — VoiceOver & Apple APIs

#### How YUP windows work on macOS
- `yup::Component::getNativeHandle()` on macOS returns `(__bridge void*) NSWindow*` (verified in `third_party/yup/modules/yup_gui/native/yup_WindowingUtilities_sdl.cpp:283`).
- YUP draws all components onto SDL3's single `NSView` (`nsWindow.contentView`). AppKit has no knowledge of YUP's `Component` tree, so VoiceOver currently sees an empty window.

#### Bridge architecture (zero YUP patches, zero ObjC swizzling)
```
  TubaRig UI components (C++)
    MainComponent, TransportBar, Palette, Canvas, Inspector,
    BindingSettingsPanel, GainStrip, ActiveBindings, GamepadView
            │
            ▼  (expose semantic descriptors on revision/layout change)
  app/a11y/A11yTree.h/.cpp   (platform-neutral C++ tree of A11yNode)
            │
            ▼  (macOS backend, compiled only on APPLE)
  app/a11y/A11yBridge_mac.mm (ObjC++: TubaRigAccessibilityView + TubaRigA11yElement)
            │
            ▼  (attached as transparent overlay subview on nsWindow.contentView)
  AppKit NSAccessibility  ──►  VoiceOver / Accessibility Inspector / Zoom
```

1. **Overlay `NSView` (`TubaRigAccessibilityView : NSView`):**
   - Added once to `nsWindow.contentView` when `MainWindow` is shown, sized to `contentView.bounds` with `NSViewWidthSizable | NSViewHeightSizable`.
   - Overrides `- (NSView*)hitTest:(NSPoint)point { return nil; }` so **all** mouse clicks, drags, hovers, and wheel events pass straight through to SDL3's view with zero interference.
   - Overrides `- (BOOL)isAccessibilityElement { return NO; }`, `- (NSAccessibilityRole)accessibilityRole { return NSAccessibilityGroupRole; }`, `- (NSArray*)accessibilityChildren`, `- (id)accessibilityHitTest:(NSPoint)point`, and `- (id)accessibilityFocusedUIElement`.
   - Uses `[nsWindow convertRectToScreen:]` after converting YUP component bounds (top-left origin in logical points) to `contentView` bounds (bottom-left origin in Cocoa points: `cocoaY = contentHeight - yupRect.getBottom()`).
2. **`TubaRigA11yElement : NSAccessibilityElement`:**
   - Each `A11yNode` in `A11yTree` has a stable string ID (e.g. `"toolbar.power"`, `"rig.box.n3"`, `"rig.inspector.param.drive_db"`, `"perform.gainstrip.n3"`), so `TubaRigA11yElement` instances are **reused across updates** by ID — VoiceOver never loses its cursor when a parameter or label updates!
   - Implements the standard `NSAccessibility` getters dynamically from the backing `A11yNode` callbacks:
     - `accessibilityRole` / `accessibilitySubrole` / `accessibilityRoleDescription`
     - `accessibilityLabel` / `accessibilityTitle` / `accessibilityHelp` (populated directly from `CatalogEntry` and `BindingDescriptions` hover help!)
     - `accessibilityValue` / `accessibilityMinValue` / `accessibilityMaxValue`
     - `accessibilityFrame` (screen coordinates)
     - `accessibilityParent` / `accessibilityChildren`
     - `accessibilityEnabled` / `accessibilityFocused` / `accessibilitySelected`
   - Implements `NSAccessibility` actions:
     - `accessibilityPerformPress` (buttons, toggles, palette items, opening menus)
     - `accessibilityPerformIncrement` / `accessibilityPerformDecrement` (Inspector sliders, BPM readout)
     - `accessibilityPerformShowMenu` (variant dropdown, canvas background menu, overflow menu)
     - `accessibilityPerformDelete` (selected canvas boxes/cords)
     - `accessibilityCustomActions` (`NSAccessibilityCustomAction`) for domain actions: `"Change variant"`, `"Toggle bypass"`, `"Connect from outlet..."`, `"Disconnect cord..."`, `"Reset to default"`, `"Learn binding"`.
3. **Live Notifications (`NSAccessibilityPostNotification`):**
   - `NSAccessibilityFocusedUIElementChangedNotification` when keyboard/logical focus changes.
   - `NSAccessibilityValueChangedNotification` when a user edits a slider, toggle, or BPM (debounced to ≤ 10 Hz during continuous drags).
   - `NSAccessibilitySelectedChildrenChangedNotification` when Canvas selection changes.
   - `NSAccessibilityLayoutChangedNotification` when switching views (`Rig` / `Bindings` / `Perform` / `Split`), opening/closing panels, or adding/removing boxes.
   - `NSAccessibilityAnnouncementRequestedNotification` (with `NSAccessibilityAnnouncementKey` and `NSAccessibilityPriorityKey`) for:
     - `MainComponent::flash(...)` messages
     - Learn captures (`"Learned Left Stick Y"`, `"Target: Delay Feedback"`)
     - Power On / Off, Preset loaded / saved, Undo / Redo description
     - Clip latch alert (debounced, e.g. at most once per 3 s, when a block clips)
     - Wiring feedback (`"Connected Overdrive to Delay"`, `"Cannot connect modulation to audio"`)
4. **System Preferences observer (`app/a11y/SystemPrefs_mac.mm`):**
   - Reads and observes `NSWorkspace`:
     - `accessibilityDisplayShouldIncreaseContrast`
     - `accessibilityDisplayShouldDifferentiateWithoutColor`
     - `accessibilityDisplayShouldReduceMotion`
     - `isVoiceOverEnabled` (macOS 10.13+)
   - Calls a C++ callback on the main thread whenever `NSWorkspaceAccessibilityDisplayOptionsDidChangeNotification` fires.
5. **CMake integration (`CMakeLists.txt`):**
   - `project(TubaRig ...)` already enables `OBJC OBJCXX` on `APPLE`.
   - Add `if (APPLE)` glob for `"${CMAKE_CURRENT_LIST_DIR}/app/*.mm"` into `app_sources` (with `-fobjc-arc` on those `.mm` files and AppKit already linked via YUP). Keep `engine/`, `cli/`, and `tests/` pure C++.

#### Semantic tree mapping for every TubaRig view

| TubaRig Region / Control | `NSAccessibilityRole` | Label / Value / Help | Actions |
| --- | --- | --- | --- |
| **Toolbar** | `NSAccessibilityToolbarRole` | `"Toolbar"` | — |
| Power button | `NSAccessibilityCheckBoxRole` (`Switch`) | `"Audio Power"`, value `1`/`0` (`"On"`/`"Off"`) | Press |
| Audio, Load, Save, Overflow | `NSAccessibilityButtonRole` | `"Audio settings"`, `"Load rig"`, `"Save rig"`, `"More toolbar items"` | Press |
| View switcher (`ViewButton`) | `NSAccessibilityGroupRole` with 3 child buttons | `"Previous view"`, `"Split view"` (toggle), `"Next view"` + current view label | Press |
| Learn toggle | `NSAccessibilityCheckBoxRole` (`Switch`) | `"Learn binding"`, value `1`/`0` | Press |
| Theme / Accessibility menu | `NSAccessibilityPopUpButtonRole` | `"Appearance"`, value `"Light"` / `"Dark"` / `"High Contrast"` | Press / ShowMenu |
| Status text | `NSAccessibilityStaticTextRole` | Current device/rig/error status string | — |
| **TransportBar** | `NSAccessibilityGroupRole` | `"Transport"` | — |
| Play / Stop | `NSAccessibilityCheckBoxRole` | `"Play"`, value `1`/`0` | Press |
| BPM readout | `NSAccessibilityIncrementorRole` or `SliderRole` | `"Tempo"`, value `"120.0 BPM"`, min `20`, max `300` | Increment, Decrement, Press (type) |
| Tap, Time Sig, Link | `ButtonRole` / `PopUpButtonRole` / `CheckBoxRole` | `"Tap tempo"`, `"Time signature"`, `"Ableton Link"` (`"N peers"`) | Press |
| Beat indicator | `NSAccessibilityStaticTextRole` | `"Beat 1 of 4"` (queried on demand, no 60 Hz spam) | — |
| **Palette** (Rig & Bindings) | `NSAccessibilityOutlineRole` / `ListRole` | `"Effects palette"` / `"Binding blocks palette"` | — |
| Section header | `NSAccessibilityDisclosureTriangleRole` | Section name, value expanded/collapsed | Press |
| Palette item | `NSAccessibilityButtonRole` | Block name; help = `CatalogEntry::summary` / `BindingBlockInfo::summary` | Press (inserts block) |
| **Canvas** (Rig & Bindings) | `NSAccessibilityLayoutAreaRole` | `"Rig canvas"` / `"Binding canvas"` | ShowMenu |
| Canvas box | `NSAccessibilityLayoutItemRole` | `"Overdrive (Simper)"` + bypass/error/connection summary; help = block description | Press (select/inspect), Delete, ShowMenu (variants), Custom: Connect / Disconnect / Bypass |
| Canvas cords (optional sub-list or box summary) | `NSAccessibilityGroupRole` / custom actions | `"Cord: Overdrive out 1 to Delay in 1 (Audio)"` | Delete |
| **Inspector** (Rig) | `NSAccessibilityScrollAreaRole` / `ListRole` | `"Block inspector: <name>"` | — |
| Parameter slider | `NSAccessibilitySliderRole` | Param name (plus `"bound"` if Target-driven), formatted value + unit, min/max, help = param description | Increment, Decrement, Custom: Reset to default, Learn target |
| Parameter toggle | `NSAccessibilityCheckBoxRole` | Param name, value `1`/`0`, help | Press |
| Choice / Output pair / File slot | `NSAccessibilityPopUpButtonRole` | Param/slot name, current choice/filename | Press / ShowMenu |
| **BindingSettingsPanel** | `NSAccessibilityListRole` | `"Binding block settings: <name>"` | — |
| Setting row | `PopUpButtonRole` or `TextFieldRole` | Setting name, current value, help | Press / Edit |
| **GainStrip** | `NSAccessibilityGroupRole` | `"Gain strip"` + `"Show all"` toggle | — |
| Stage meter | `NSAccessibilityLevelIndicatorRole` | Block name, value `"-14.2 dB RMS, -8.1 dB peak, +2.0 dB delta"` (or `"CLIPPED"`) | Press (clear clip latch) |
| **ActiveBindings** (Perform) | `NSAccessibilityListRole` | `"Active bindings"` | — |
| Binding row | `NSAccessibilityRowRole` | `"Left Stick Y to Delay Feedback: 45%"` (or missing target error) | — |
| **GamepadView** | `NSAccessibilityGroupRole` | `"Controller: <name>"`, on-demand summary of connected state & deadzone | — |

---

### 2.3 Optional key navigation (`app/a11y/KeyNavigator.h/.cpp`)

#### Opt-in behavior & persistence
- Stored in `~/Library/Application Support/TubaRig/accessibility.json` (JSON with `schemaVersion: 1`; gracefully migrates existing `appearance.txt` on first run so existing Dark mode users keep their choice):
  ```json
  {
    "schemaVersion": 1,
    "theme": "light",
    "followSystemContrast": true,
    "keyNavigation": "auto"
  }
  ```
  - `theme`: `"light"` | `"dark"` | `"highContrast"`
  - `followSystemContrast`: `true` | `false`
  - `keyNavigation`: `"off"` | `"on"` | `"auto"` (default `"auto"`: off for normal mouse users, automatically active when VoiceOver is running; can be explicitly forced `"on"` or `"off"`).
- **Toggle access:**
  - Shortcut `Cmd+Option+K` toggles Key Navigation on/off at any time and flashes + announces `"Key navigation: on"` / `"Key navigation: off"`.
  - Also accessible from the Toolbar's Appearance / Accessibility menu (replace the single `Theme: light` button with a compact `Theme` / `A11y` menu button, or keep `Theme` cycling `Light → Dark → High Contrast` with a right-click / `>>` overflow menu entry for `Key navigation` and `Follow system contrast`).
- **When Key Navigation is OFF:**
  - `KeyNavigator` (`DesktopInputFilter`) does **not** intercept `Tab`, arrows, or draw focus rings.
  - Mouse-first ergonomics and all existing shortcuts (`T` tap tempo, `Space` pan, `Cmd+Z/C/X/V/A`, `Cmd+/-/0`, `Delete`) behave 100% identically to today.

#### When Key Navigation is ON
- **Focus Ring rendering (`app/a11y/FocusRing.h`):**
  - Shared helper called by components (or painted in `paintOverChildren`) when `KeyNavigator::isEnabled()` and the component/sub-item has focus.
  - In **High Contrast (`soothe3`)** mode: crisp 1.5–2 px pure white corner brackets (like `soothe3`'s `[ 6.0 ]` box) on compact controls/boxes and 2-px pure white border on full rows.
  - In **Light / Dark** modes: crisp 2-px `theme::colors.focus` outline.
- **Landmark / Pane navigation:**
  - `F6` / `Shift+F6` (and `Ctrl+Tab` / `Ctrl+Shift+Tab`) cycles focus across visible landmarks in order:
    `Toolbar` → `Palette` → `Canvas` (→ `Binding Canvas` in Split) → `Inspector / Settings` → `Gain Strip` (→ `Active Bindings` in Perform).
  - Announces the entered landmark to VoiceOver (`"Rig canvas, 6 blocks"`).
- **Toolbar & Transport:**
  - `Tab` / `Shift+Tab` (or `Left` / `Right`) moves across visible toolbar controls.
  - `Space` / `Enter` activates any focused `yup::TextButton` (handled by `KeyNavigator` since `yup::TextButton` has no `keyDown`).
  - `ViewButton` exposes 3 keyboard stops (or `Left`/`Right` = prev/next view, `Enter`/`Space` = toggle split) so mouse-region clicking is never required.
  - `BpmReadout`: `Up`/`Down` ±1 BPM, `Shift+Up`/`Down` ±0.1 BPM, `Enter` opens inline text editor.
- **Palette:**
  - `Up`/`Down` moves through visible section headers and block items (auto-scrolling into view and updating the Inspector's help panel!).
  - `Space`/`Enter` or `Left`/`Right` on a section header collapses/expands it.
  - `Enter` on an item adds the block to the canvas (after the currently selected box if one is selected and has an open/splittable outlet, otherwise at the center of the visible canvas), selects it, and announces `"Added <Block>"`.
- **Canvas (Rig & Binding editors):**
  - `Tab` / `Shift+Tab` cycles boxes in topological signal order (Input → ... → Output).
  - `Up`/`Down`/`Left`/`Right` moves focus to the nearest box in that direction (spatial navigation).
  - `Shift+Arrow` nudges selected box(es) by 10 canvas units (`Alt+Shift+Arrow` by 1 unit); commits one undo step.
  - `Enter` on a focused box moves focus directly into the Inspector (Rig) or BindingSettingsPanel (Bindings) for that box; `Escape` returns focus to the box on the canvas.
  - `V` opens the variant dropdown menu (if the box has variants).
  - `B` toggles bypass on the selected Rig box(es) and announces `"<Block> bypassed"` / `"<Block> active"`.
  - **Keyboard wiring mode (`C`):**
    1. Pressing `C` on a focused box enters wire-connect mode from its outlet (if multiple outlets, `Left`/`Right` picks the outlet and announces its name & kind, e.g. `"Audio out 1"` or `"GR modulation out"`).
    2. `Tab` / `Up` / `Down` navigates candidate target boxes (highlighting the live wire preview on the canvas!).
    3. `Left`/`Right` selects the target inlet (announcing compatibility via `canConnect`).
    4. `Enter` creates the cord and announces `"Connected <A> to <B>"`; `Escape` cancels.
  - **Keyboard cord removal (`D`):** opens a small menu (or cycles attached cords) to disconnect a cord from the focused box, or `Delete`/`Backspace` deletes the currently selected box(es)/cord.
  - **Pane zoom fallback:** update `PaneInputFilter` (`app/Main.cpp`) so `Cmd+=` / `Cmd+-` / `Cmd+0` zooms the pane containing keyboard focus when key navigation is on (falling back to pointer position when off).
- **Inspector & BindingSettingsPanel:**
  - `Up`/`Down` moves row focus across parameters, output pairs, file slots, or binding settings (auto-scrolling into view and updating the bottom Help panel!).
  - `Left`/`Right` adjusts slider by ~2% (`Shift+Left`/`Right` fine ~0.2%, `PageUp`/`PageDown` ~10%, `Home`/`End` min/max); commits cleanly with undo support.
  - `0` or `Backspace` resets the focused parameter to its default value.
  - `Space`/`Enter` toggles booleans, opens choice/output-pair/file-slot menus, opens inline text edit for numeric values, or triggers Learn target capture when `Learn` is active.
- **GainStrip & Perform view:**
  - `Left`/`Right` steps through stage meters in signal order; `Space`/`Enter` clears clip latches; `A` toggles Main Path vs All.
  - `ActiveBindings`: `Up`/`Down` steps through active bindings (and missing targets).
- **Popup menus (`yup::PopupMenu`):**
  - Add keyboard navigation (`Up`/`Down` to highlight item, `Enter`/`Space` to choose, `Escape` to dismiss, `Right`/`Left` for submenus) via a minimal idempotent patch in `patches/yup/` (and log in `YUP_UPSTREAM.md` as `Upstream: yes`).

---

## 3. Sub-steps (Milestone 9)

Run each sub-step in a fresh agent session (PLAN.md §8). Every sub-step ends with passing gates, a short entry appended to `PROGRESS.md`, any new `YUP_UPSTREAM.md` entries, and a clean commit.

| # | Sub-step | Status | Model | Builds |
| --- | --- | --- | --- | --- |
| **9a** | **High-contrast theme (`soothe3`) & system display prefs** | **Done** | Sonnet | Expand `theme::Colors` (`surface`, `invertedInk`, `focus`, `meterYellow`, `meterOrange`), add `Mode::highContrast` matched to `/Users/jbaylies/Desktop/soothe3.png`, remove hardcoded colors in `GainStrip.cpp`, add `accessibility.json` (migrating `appearance.txt`), add macOS `SystemPrefs_mac.mm` (`NSWorkspace` Increase Contrast / Differentiate Without Color / Reduce Motion / VoiceOver observer), add `app/*.mm` to `CMakeLists.txt`, apply `Differentiate Without Color` cues (mod port shapes, `[BYP]`, `[!]`, `CLIP`, bound glyph) and `soothe3`-style crisp borders/inverted active pills in High Contrast. |
| **9b** | **Accessibility tree & macOS VoiceOver bridge (core + Toolbar/Transport/Perform)** | Deferred (`YUP_UPSTREAM.md`) | Opus | Platform-neutral `app/a11y/A11yTree.h/.cpp` (stable IDs, lazy revision-gated rebuilds, live announcement queue, throttled value updates) and macOS `app/a11y/A11yBridge_mac.mm` (`TubaRigAccessibilityView` overlay `NSView` with `hitTest: -> nil`, `TubaRigA11yElement : NSAccessibilityElement`, coordinate conversion, `NSAccessibilityPostNotification`). Wire up `MainWindow`, Toolbar (splitting `ViewButton` into 3 accessible actions), `TransportBar`, `GainStrip`, `ActiveBindings`, `GamepadView`, and `MainComponent::flash()` announcements. |
| **9c** | **VoiceOver bridge for Editors (Palette, Canvas, Inspector, BindingSettingsPanel)** | Deferred (`YUP_UPSTREAM.md`) | Opus | Expose `Palette` sections & items (with hover-help descriptions), `Canvas` boxes (label, variant, bypass/error state, connection summary, custom actions for Variant/Bypass/Delete), `Inspector` parameter sliders/toggles/choices/file-slots (with increment/decrement/reset/Learn actions and `CatalogEntry` help text), and `BindingSettingsPanel` rows to `A11yTree`. Verify `just canvas-fps` ≥ 60 fps with VoiceOver bridge attached. |
| **9d** | **Optional key navigation (core, Toolbar, Palette, Inspector, PopupMenu)** | Deferred (`YUP_UPSTREAM.md`) | Sonnet | Add `app/a11y/KeyNavigator.h/.cpp` (`DesktopInputFilter` + `FocusRing.h` with `soothe3` corner brackets), `Cmd+Option+K` toggle + menu toggle + auto-enable when VoiceOver is running. Landmark cycling (`F6` / `Shift+F6`), Toolbar & Transport keyboard control, Palette keyboard expand/collapse & `Enter`-to-insert, Inspector & `BindingSettingsPanel` full keyboard editing & Learn, GainStrip/Perform keyboard reading, `PaneInputFilter` zoom fallback to focused pane. Patch `yup::PopupMenu` keyboard navigation in `patches/yup/` (and log in `YUP_UPSTREAM.md`). |
| **9e** | **Canvas keyboard navigation, wiring & final accessibility polish** | Deferred (`YUP_UPSTREAM.md`) | Sonnet (Opus if focus/VoiceOver sync gets tricky) | Full Canvas keyboard control: topological `Tab` & spatial Arrow box traversal, `Shift+Arrow` nudge with undo, `Enter`→Inspector / `Escape`→Canvas round-trip, `V` variant menu, `B` bypass, `C` keyboard cord-wiring mode (outlet → target box → inlet with live visual wire & VoiceOver announcements), `D` cord disconnect. Sync `KeyNavigator` focus ↔ VoiceOver `NSAccessibilityFocusedUIElementChangedNotification` in both directions. End-to-end audit with macOS Accessibility Inspector & VoiceOver. |

---

## 4. Per-sub-step gates & verification

### Automated gates (run by the agent on every sub-step)
1. `just build` — clean compile with `-Wall -Wextra -Wpedantic -Wshadow -Wconversion` (including ObjC++ `.mm` files on macOS). Remember: after adding new `.cpp`/`.mm`/`.h` files, Xcode may need a second build (glob re-check).
2. `just test` — full GoogleTest suite, including new headless unit tests in `tests/AccessibilityTests.cpp`:
   - **9a:** WCAG relative-luminance contrast ratio assertions for the High Contrast (`soothe3`) palette (every primary text/ink pair ≥ 7:1 AAA, every accent/UI pair ≥ 4.5:1 AA on `#070c12`), `accessibility.json` round-trip & `appearance.txt` migration.
   - **9b/9c:** `A11yTree` structure & stable-ID reuse tests, YUP→Cocoa coordinate flip math tests, notification throttling tests (confirming 60 Hz updates do not flood).
   - **9d/9e:** Key navigation state machine tests (landmark cycling, topological box ordering, spatial nearest-box selection, wire-connect mode valid/invalid transitions, no-op when key navigation is off).
3. `just rtsan` — clean (confirms zero audio-thread impact).
4. `just canvas-fps 5 --no-audio` (in 9a, 9c, 9e) — ≥ 60 fps with 20 boxes and meters running, proving the accessibility bridge and High Contrast rendering add negligible frame cost.
5. `just run-no-audio` — visual sanity check (never triggers macOS Microphone prompt).

### Manual macOS verification checklist (for the human at the end of 9a, 9c, 9e)
- **High Contrast (9a):** Compare TubaRig in High Contrast mode side-by-side with `/Users/jbaylies/Desktop/soothe3.png`. Toggle macOS **System Settings → Accessibility → Display → Increase Contrast** and **Differentiate without color** while TubaRig is open and verify live switching.
- **Accessibility Inspector (9b/9c):** Open Xcode's **Accessibility Inspector**, target TubaRig, run an Audit, and hover-inspect Toolbar buttons, Canvas boxes, Inspector sliders, and GainStrip meters — verify bounding boxes align 1:1 on Retina displays and every element has role, label, value, and help.
- **VoiceOver (9c/9e):** Press `Cmd+F5` to start VoiceOver; navigate Toolbar → Palette (add a Delay) → Canvas (select Delay, open Inspector) → adjust Delay Time & Feedback with VoiceOver increment/decrement → toggle Power & Learn → switch to Perform view and read GainStrip stages. Verify zero audio glitches and no 60 Hz speech spam.
- **Keyboard-only workflow (9e):** With mouse untouched and Key Navigation ON (`Cmd+Option+K`), build a chain `Input → Overdrive → Delay → Output`, wire it with `C`, change Overdrive variant with `V`, tweak drive in Inspector, bypass with `B`, and save the rig. Then turn Key Navigation OFF and verify normal mouse workflow is unchanged.

---

## 5. `YUP_UPSTREAM.md` entries (logged)

All three gaps are logged in `YUP_UPSTREAM.md` against YUP commit `825dbebe31adee7edb45b6364842a30e1fef6ba6`:

1. **No platform accessibility layer (`NSAccessibility` / UIA) in `yup_gui`** (`Kind: feature request`, `Upstream: yes`) — YUP renders onto a single native view with no accessibility bridge; describe our `TubaRigAccessibilityView` overlay workaround.
2. **`yup::Button` / `yup::TextButton` does not handle `Space`/`Enter` in `keyDown()`** (`Kind: missing feature`, `Upstream: yes`) — buttons can take focus but cannot be activated from the keyboard; describe our `KeyNavigator` workaround.
3. **`yup::PopupMenu` has no keyboard navigation (`Up`/`Down`/`Enter`/`Escape`)** (`Kind: missing feature`, `Upstream: yes`) — popup menus are mouse-only; reference our `patches/yup/` patch if added in 9d.

---

## 6. Out of scope (for now)

- **Windows UI Automation (UIA) / Linux AT-SPI backends:** deferred until the Windows release milestone; `app/a11y/A11yTree.h` is intentionally platform-neutral so UIA can be added later as `A11yBridge_win.cpp`.
- **`AudioDeviceManagerWindow` deep accessibility:** YUP's stock audio settings window is owned by `yup_audio_gui`; log its accessibility gap in `YUP_UPSTREAM.md` rather than forking it in this milestone.
- **Custom speech synthesis / audio cues:** rely on macOS VoiceOver and system announcements rather than bundling TTS.
