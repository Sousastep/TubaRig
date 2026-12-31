// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/canvas/Canvas.h"
#include "app/canvas/Palette.h"
#include "app/editor/BindingSettingsPanel.h"
#include "app/editor/BlockDocument.h"
#include "app/ui/SideTab.h"
#include "engine/bindings/BindingEdits.h"
#include "engine/graph/FocusKeys.h"

#include <map>
#include <set>

namespace tubarig
{

/** The Binding editor (PLAN.md §5, Step 5b), on the shared canvas: a palette of binding
    blocks, the canvas (Value/Gate cords thin, Trigger dotted, Index dashed, Vec2 double;
    a Target whose parameter is gone is red), live number boxes beside every block, and the
    settings panel. Learn: with learning on, moving a gamepad control drops its Source block
    and clicking a parameter in the Rig editor's inspector drops a Target for it. Same keys as
    the Rig editor (Delete, cmd+Z / shift+cmd+Z, cmd+C/X/V, cmd+A, cmd+Y align, shift+opt+cmd+H / V
    distribute). Hovering a port shows what it is for. Right-clicking a Target selects the Rig block it
    drives and marks the parameter in the Inspector; a LooperState or DelayState, the Looper or Delay it reads. Cmd+C also copies the blocks' text.
    Cmd+K gives the selected block a quick-focus key.

    The Visuals canvas (PLAN_VFX 14c) is a second one of these, on a VisualsDocument: its own palette, no
    Learn, and right-clicking a block that reads the Rig selects what it reads. Right-clicking a
    ToVisuals or a FromBindings shows the blocks of the same name on the other canvas. */
class BindingEditor final : public yup::Component
{
public:
    BindingEditor (RigSession& session, BlockDocument& document);

    /** Main thread, 60 Hz. */
    void update (bool live = true);

    /** Main thread, 60 Hz, from the timer (it may switch Split view's side panel): with nothing
        selected, the block under the pointer shows its help in the side panel, as in the
        palette. allowed: false while the other canvas of Split view has a selection. */
    void updateHover (bool allowed);

    /** Learn (PLAN.md §5). */
    void setLearning (bool shouldLearn);
    bool isLearning() const noexcept { return learning; }
    /** Call with the UI gamepad state every frame: drops a Source for a control that moved. */
    void learnFromGamepad (const ControllerState& pad);
    /** Learn from a MIDI input message (PLAN_MIDI_OSC.md): a note, a CC that moves (two
        different values), a bend past a quarter, a program change or pressure drops its
        MIDI block, tied to that device and channel. Each control is learnt once per Learn. */
    void learnFromMidi (const IoDevice& device, const MidiInEvent& e);
    /** Drops a Target for this Rig parameter (normalized mode), as Learn does (also called
        with Learn off: Option-click on an inspector row). */
    void learnTarget (const std::string& node, const std::string& param);

    /** Pans the canvas to these blocks (when it's showing) and flashes them. */
    void highlight (const std::set<std::string>& ids);
    /** A quick-focus key: selects this block, centres it if it is out of view, and flashes it. */
    void focus (const std::string& id);
    /** Shows the blocks of this type and name: selects, brings into view and flashes them. False
        if there are none. */
    bool focusNamed (const std::string& type, const std::string& name);
    /** Selects these blocks, brings them into view and flashes them. False if there are none. */
    bool focusAll (const std::vector<std::string>& ids);
    /** Right-click on a named ToVisuals or FromBindings: the type it is paired with on the other
        canvas, and the name they share. False if there is no such block: the box's menu opens
        and says so. */
    std::function<bool (const std::string& type, const std::string& name)> onShowPaired;
    /** Called after a Learn drop (e.g. to show a status line). */
    std::function<void (const yup::String& what)> onLearned;
    /** Right-click on a Target, a LooperState, a DelayState, or on what reads the Rig on the Visuals canvas: that Rig block (its
        `node` setting, which may name a block that is gone) and the Target's param ("": none). */
    std::function<void (const std::string& node, const std::string& param)> onShowRigBlock;

    /** Shows a candidate's bindings read-only (PLAN_CAPTURE 12e), `marked` ringed, no live
        values, no settings panel; nullptr shows the live bindings again. */
    void setPreview (const BindingModel* candidate, std::set<std::string> marked = {}, const RigModel* candidateRig = nullptr);
    Canvas& getCanvas() noexcept { return canvas; }
    Palette& getPalette() noexcept { return palette; }
    BindingSettingsPanel& getSettingsPanel() noexcept { return settings; }

    /** The help of a block pointed at, in the palette or on the canvas, is up (true) or gone (false).
        The main window shows this editor's side panel meanwhile in Split view. */
    std::function<void (bool showing)> onPaletteHelp;

    /** Split view: the settings panel is laid out by the main window; false takes it back. */
    void setPanelExternal (bool external);

    /** Which of its sidebars are collapsed to their strips: the palette, and the side panel (laid
        out here only outside Split view). The boxes stay where they are on the screen. */
    void setCollapsed (bool paletteCollapsed, bool panelCollapsed);
    /** A sidebar's strip was clicked. */
    std::function<void()> onTogglePalette, onTogglePanel;

    /** Asks for a quick-focus key for this block (Cmd+K, the block's menu); the main window reads it. */
    std::function<void (const std::string& id)> onAskFocusKey;
    /** The blocks shown with this quick-focus key. */
    std::vector<std::string> blocksWithKey (char key) const { return focuskeys::blocksWith (shown().getTree(), key); }
    /** Gives the block the key (0: none), taking it from any other here; "" only takes it. One undo
        step. False if nothing changed. */
    bool setFocusKey (const std::string& id, char key);

    /** The palette's and the settings panel's zoom (Cmd+= / Cmd+- over them). */
    void setPaneZooms (float paletteZoom, float panelZoom);

    void resized() override;
    void paint (yup::Graphics& g) override;

    /** Where the canvas is scrolled to, restored at launch: the first rebuild keeps this
        instead of centring the boxes. centreNextRebuild(): a loaded file centres its boxes
        when it is next shown. */
    void restoreCanvasOffset (yup::Point<float> offset) { canvas.setOffset (offset); centreFirst = false; }
    void centreNextRebuild() noexcept { centrePending = true; }

private:
    void rebuild();
    void showHelp();
    std::string paletteHelp, canvasHelp, shownHelp;  // block types pointed at in the palette, on the canvas
    void commit();
    bool handleKey (const yup::KeyPress& key);
    void paintValues (yup::Graphics& g, const CanvasBox& box, yup::Rectangle<float> r);
    void showBoxMenu (const std::string& id, yup::Point<float> screen, const yup::String& note = {});  // note: a dimmed first line
    /** Show each parameter in the Rig, Merge the selected Targets, Split this one. */
    void showTargetMenu (const std::string& id, yup::Point<float> screen);
    void showAddMenu (yup::Point<float> canvasPos, yup::Point<float> screen);
    yup::Point<float> learnSpot (bool source) const;
    /** learnt: dropped by Learn, so it is revealed and flashed. */
    std::string add (const std::string& type, yup::Point<float> at, const std::vector<std::pair<std::string, yup::var>>& blockSettings, bool learnt = false);

    void arrange (int how);  // 0 align, 1 distribute horizontally, 2 vertically
    /** Shift+Cmd+Y / the canvas menu: tidies the selection (2+ boxes; the rest stay put), else
        everything (engine/graph/Layout), one undo step. */
    void tidy();

    RigSession& session;
    const BindingModel* preview = nullptr;
    const BindingModel& shown() const { return preview != nullptr ? *preview : document.get(); }
    BlockDocument& document;
    bool panelExternal = false;
    float paletteZoom = 1.0f, panelZoom = 1.0f;
    bool paletteCollapsed = false, panelCollapsed = false;
    Canvas canvas;
    BindingSettingsPanel settings;
    Palette palette;
    SideTab paletteTab, panelTab { "Settings", false };
    int shownRevision = -1;
    const RigModel* previewRig = nullptr;  // the candidate's rig: its names
    const RigModel& shownRig() const { return preview != nullptr && previewRig != nullptr ? *previewRig : session.getModel(); }
    int shownRigRevision = -1;
    std::vector<yup::String> targetNames() const;  // what the boxes show of the Rig (blocks' names)
    std::vector<yup::String> shownTargetNames;
    bool centreFirst = true, centrePending = false;
    std::vector<std::string> unresolved;
    std::map<std::string, std::vector<Signal>> values;
    /** Squares (Gates, Triggers) stay lit at least this long after the value goes on, so a
        pulse shorter than a frame shows. Per block id and value: last edge count, lit until (ms). */
    static constexpr double blinkHoldMs = 100.0;
    struct Blink
    {
        std::uint32_t edges = 0;
        double litUntil = 0.0;
    };
    std::map<std::string, std::vector<Blink>> blinks;
    bool wasLit = false;  // a square was lit last frame: repaint once more as it goes out
    bedits::Clip clipboard;
    int pastes = 0;
    yup::PopupMenu::Ptr menu;
    bool learning = false, waitForRest = false;
    std::map<std::string, int> midiFirstValue;  // Learn: a CC's first value, by device/channel/number
    std::set<std::string> midiLearnt;           // Learn: controls already learnt
};

} // namespace tubarig
