// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <map>
#include <set>
#include <string>

#include "shared/RigSession.h"
#include "app/canvas/Canvas.h"
#include "app/canvas/Palette.h"
#include "app/editor/Inspector.h"
#include "app/ui/SideTab.h"
#include "shared/MeterBank.h"
#include "engine/blocks/Delay/LooperBlock.h"
#include "engine/blocks/Performance/OverdubLooperBlock.h"
#include "engine/graph/FocusKeys.h"
#include "engine/graph/RigEdits.h"

namespace tubarig
{

/** The Rig editor (PLAN.md §5, Step 4a): a palette of block types beside the Pd-style
    canvas. Drag a type onto the canvas to add it (onto a cord to insert it there); drag an
    unconnected box onto a cord to insert it; drag from an outlet to an inlet to connect;
    click a cord or box and press Delete (deleting a box closes the gap); click a box's
    underlined variant for the variant dropdown (a hot-swap). Right-click the background
    for an Add menu, a VFX Send for the FromRig blocks that read it (on the Visuals canvas). The inspector on the right edits the selected block's parameters.
    cmd+Z / shift+cmd+Z undo and redo; cmd+C, cmd+X, cmd+V copy, cut and paste blocks; cmd+Y
    aligns the selected blocks, cmd+R names the selected one (as clicking its title in the inspector), cmd+K gives it a quick-focus key, shift+opt+cmd+H / V distributes them (as in Max), ctrl+shift+opt+cmd+H spaces their left edges evenly. Every edit goes through edits:: (engine/graph/RigEdits.h) and
    RigSession::commit(), so the engine crossfades it while playing. Thin in/out meter
    bars sit beside each box. */
class RigEditor final : public yup::Component
{
public:
    RigEditor (RigSession& session, Engine& engine, MeterBank& meters);

    /** Main thread, 60 Hz (after MeterBank::update()): rebuilds the canvas if the rig changed.
        live: the meters and analysis are moving (power on, audio running), so the canvas
        repaints every frame; otherwise only when something changes. */
    void update (bool live = true);

    /** Main thread, 60 Hz, from the timer (it may switch Split view's side panel): with nothing
        selected, the block under the pointer shows its help in the side panel, as in the
        palette. allowed: false while the other canvas of Split view has a selection. */
    void updateHover (bool allowed);

    void undo();
    void redo();

    /** Pans to (when the canvas shows) and flashes these blocks, after rebuilding a canvas
        left stale while hidden (AI control's edits). */
    void highlight (const std::set<std::string>& ids);
    /** Selects this block (the Inspector shows it), pans to it and flashes it; false if the
        shown rig has no such block. */
    bool select (const std::string& id, const std::string& param = {});  // param: marked in the Inspector too
    /** A quick-focus key: selects this block, centres it if it is out of view, and flashes it. */
    void focus (const std::string& id);

    /** Shows a candidate read-only (PLAN_CAPTURE 12e): its blocks and cords, `marked` ringed,
        no meters, the inspector locked; nullptr shows the live rig again. Call it again (same
        model) after the candidate changes. */
    void setPreview (const RigModel* candidate, std::set<std::string> marked = {});
    bool isPreviewing() const noexcept { return preview != nullptr; }
    Canvas& getCanvas() noexcept { return canvas; }
    Inspector& getInspector() noexcept { return inspector; }
    Palette& getPalette() noexcept { return palette; }

    /** The help of a block pointed at, in the palette or on the canvas, is up (true) or gone (false).
        The main window shows this editor's side panel meanwhile in Split view. */
    std::function<void (bool showing)> onPaletteHelp;

    /** Split view: the inspector is laid out by the main window (beside both canvases); false
        takes it back. */
    void setPanelExternal (bool external);

    /** Which of its sidebars are collapsed to their strips: the palette, and the side panel (laid
        out here only outside Split view). The boxes stay where they are on the screen. */
    void setCollapsed (bool paletteCollapsed, bool panelCollapsed);
    /** A sidebar's strip was clicked. */
    std::function<void()> onTogglePalette, onTogglePanel;

    /** Right-click on a VFX Send: shows the FromRig blocks that read it on the Visuals canvas. False if
        there are none: the box's menu opens and says so. */
    std::function<bool (const std::string& id)> onShowFromRig;

    /** Asks for a quick-focus key for this block (Cmd+K, the block's menu); the main window reads it. */
    std::function<void (const std::string& id)> onAskFocusKey;
    /** The blocks shown with this quick-focus key. */
    std::vector<std::string> blocksWithKey (char key) const { return focuskeys::blocksWith (shown().getTree(), key); }
    /** Gives the block the key (0: none), taking it from any other here; "" only takes it. One undo
        step. False if nothing changed. */
    bool setFocusKey (const std::string& id, char key);
    /** Cmd+R is about to use the inspector: the main window opens it if it is collapsed. */
    std::function<void()> onNeedPanel;

    /** The palette's and the inspector's zoom (Cmd+= / Cmd+- over them). */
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
    const CatalogEntry *paletteHelp = nullptr, *canvasHelp = nullptr, *shownHelp = nullptr;  // pointed at in the palette, on the canvas
    void commit();
    void dropFromPalette (const std::string& type, const std::string& variant, yup::Point<float> canvasScreen);
    void showVariantMenu (const std::string& id, yup::Rectangle<float> area);
    void showCordMenu (int cordIndex, yup::Point<float> screen);
    void showBoxMenu (const std::string& id, yup::Point<float> screen, const yup::String& note = {});
    void showAddMenu (yup::Point<float> canvasPos, yup::Point<float> screen);
    bool handleKey (const yup::KeyPress& key);
    void paintMeters (yup::Graphics& g, const CanvasBox& box, yup::Rectangle<float> r);

    void paintOnset (yup::Graphics& g, const std::string& id, yup::Rectangle<float> r);
    /** Beside a Looper box (after its meters, from xStart): its state and progress bars. */
    void paintLooperStatus (yup::Graphics& g, yup::Rectangle<float> r, const LooperStatus& status, float xStart, bool overdub);

    void arrange (int how);  // 0 align, 1 distribute horizontally, 2 vertically, 3 left edges evenly
    /** Shift+Cmd+Y / the canvas menu: tidies the selection (2+ boxes; the rest stay put), else
        everything (engine/graph/Layout), one undo step. */
    void tidy();

    RigSession& session;
    Engine& engine;
    MeterBank& meters;
    const RigModel* preview = nullptr;
    const RigModel& shown() const { return preview != nullptr ? *preview : session.getModel(); }
    bool panelExternal = false;
    float paletteZoom = 1.0f, panelZoom = 1.0f;
    bool paletteCollapsed = false, panelCollapsed = false;
    struct OnsetFlash { unsigned count = 0; double until = 0.0; };
    std::map<std::string, OnsetFlash> onsetFlashes;  // per Pitch Tracker
    Canvas canvas;
    Inspector inspector;
    Palette palette;
    SideTab paletteTab { "Effects", true }, panelTab { "Inspector", false };
    int shownRevision = -1;
    bool centreFirst = true, centrePending = false;
    edits::Clip clipboard;
    int pastes = 0;
    yup::PopupMenu::Ptr menu;
};

} // namespace tubarig
