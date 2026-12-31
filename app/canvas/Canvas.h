// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/canvas/CanvasBiome.h"
#include "app/ui/Flash.h"
#include "engine/graph/Arrange.h"

#include <yup_gui_widgets/yup_gui_widgets.h>

#include <array>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace tubarig
{

/** One box on a Canvas. The canvas never owns the model: editors rebuild these from it. */
struct CanvasBox
{
    std::string id;
    yup::String label;    // e.g. "delay"
    yup::String variant;  // shown after the label; clickable (onVariantClicked) when hasVariants
    bool hasVariants = false;
    yup::Point<float> pos;  // top-left, canvas units
    int numInputs = 0, numOutputs = 0;
    std::vector<bool> modInputs, modOutputs;  // modulation ports: drawn in the mod colour
    yup::String name {};        // the user's own name, first and in ink; label and variant are dimmed after it
    bool nameSaysType = false;  // the name holds the label ("Drum delay"): the label isn't repeated
    /** What comes before the variant: "Drum Delay". */
    yup::String heading() const { return name.isEmpty() ? label : (nameSaysType ? name : name + " " + label); }
    char key = 0;  // its quick-focus key, on a cap at its left (0: none)
    bool error = false;  // drawn red (e.g. a binding Target whose parameter is gone)
};

/** Thick for audio, thin for control; control types differ subtly (PLAN.md §5). */
enum class CordStyle { audio, control, dotted, dashed, doubled, mod };  // mod: thin, mod colour

struct CanvasCord
{
    std::string from;
    int fromPort = 0;
    std::string to;
    int toPort = 0;
    CordStyle style = CordStyle::audio;
    /** Latency compensation off (Rig cords): drawn with a break mark, two short ticks across
        the cord near its inlet. */
    bool uncompensated = false;
    /** Drawn at half strength (Rig cords), except while pointed at or selected. */
    bool faded = false;
};

/** The shared editor canvas in the Pure Data look (PLAN.md §5): white page, 1-px black
    boxes with a monospace label, inlets on the top edge, outlets on the bottom, straight
    cords (thick audio, thin control), blue selection. Pan by dragging the background with
    space or the middle button, or two-finger scroll (the page follows the fingers); zoom
    with cmd + scroll. Scrolling stops a margin past the furthest boxes. Dragging boxes, a
    cord or a selection band to an edge scrolls that way (arrange::EdgeScroll). Cmd-click on a
    cord scrolls to its end that is out of view.

    Interaction (zoom/pan maths, port and cord hit tests, the wire-drag state machine) is
    adapted from YUP's AudioGraphComponent (ISC), restyled and decoupled from
    AudioGraphModel. One component paints everything (no child per box), so 20+ boxes
    with meters stay cheap. Edits are reported through the callbacks; the owner changes
    its model and calls setContent() again. */
class Canvas : public yup::Component,
               private yup::Timer
{
public:
    Canvas();

    void setContent (std::vector<CanvasBox> boxes, std::vector<CanvasCord> cords);
    const std::vector<CanvasBox>& getBoxes() const noexcept { return boxes; }
    const std::vector<CanvasCord>& getCords() const noexcept { return cords; }

    const std::set<std::string>& getSelection() const noexcept { return selection; }
    void clearSelection();
    void setSelection (std::set<std::string> ids) { selection = std::move (ids); selectedCord = -1; repaint(); }

    // Geometry (canvas units unless named screen)
    static constexpr float boxHeight = 20.0f, portWidth = 9.0f, portHeight = 3.0f, fontHeight = 12.0f;
    float getBoxHeight() const;
    /** From a box's left and right edges to its first and last port (canvas units). */
    float getPortInset() const;
    yup::Rectangle<float> boxBounds (const CanvasBox& box) const;
    yup::Point<float> inletPos (const CanvasBox& box, int port) const;
    yup::Point<float> outletPos (const CanvasBox& box, int port) const;
    yup::Point<float> canvasToScreen (yup::Point<float> p) const { return p * zoom + offset; }
    yup::Point<float> screenToCanvas (yup::Point<float> p) const { return (p - offset) / zoom; }
    yup::Rectangle<float> boxScreenBounds (const CanvasBox& box) const;
    yup::Rectangle<float> variantBounds (const CanvasBox& box) const;
    float getZoom() const noexcept { return zoom; }

    /** Frame statistics (just canvas-fps): paint() calls and the CPU time spent in them. */
    struct PaintStats { int frames = 0; double totalMs = 0.0, maxMs = 0.0, maxGapMs = 0.0, lastAt = 0.0; };
    const PaintStats& getPaintStats() const noexcept { return stats; }
    void resetPaintStats() noexcept { stats = {}; }

    /** Index of the cord under a screen point, or -1. */
    int cordAt (yup::Point<float> screen) const;

    /** Of the cords a dropped box touches (nearest its centre first), the ones it would go into. */
    using DropFilter = std::function<std::vector<int> (const std::vector<int>& touched)>;

    /** Palette drag preview: a box outline centred on a screen point (nullopt hides it). If
        the editor inserts on cords (onDroppedOnCords is set), every cord the outline touches
        is highlighted: blue if `allowed` keeps it (a drop inserts there), else red. Unset:
        only the nearest. */
    void setDropPreview (std::optional<yup::String> label, yup::Point<float> screen, DropFilter allowed = {});

    /** The cords highlighted blue for a drop (palette preview or a dragged box). */
    const std::vector<int>& getDropCords() const noexcept { return dropCords; }

    /** The scroll position (screen offset of the canvas origin), for saving and restoring. */
    yup::Point<float> getOffset() const noexcept { return offset; }
    void setOffset (yup::Point<float> newOffset) { stopGlide(); offset = newOffset; repaint(); }

    /** Scrolls so the boxes' bounding box is centred (at the current zoom). */
    void centreOnBoxes();

    /** Pans just enough (at the current zoom) that these boxes show with a margin; nothing if
        they already do or the canvas has no size. Learn calls it for the blocks it drops. */
    void reveal (const std::set<std::string>& ids);

    /** Brings one box into view (a quick-focus key): centred, unless all of it already shows. */
    void focusOn (const std::string& id);

    /** Shows "?" on this box's key cap while its quick-focus key is being chosen ("": none). */
    void setAwaitingKey (std::string id) { awaitingKey = std::move (id); repaint(); }

    /** Draws the eye to these boxes, also from the corner of it: a wide glow and a thick ring in
        the focus colour that pulse, with rings closing in on them, then fade (app/ui/Flash.h;
        held steady, then gone, with macOS Reduce Motion). Doesn't select them.
        Learn flashes the blocks it drops; the Inspector flashes the Targets of a bound param. */
    void flash (const std::set<std::string>& ids);
    static constexpr double flashSeconds = flash::seconds;
    /** Read-only (a candidate shown, PLAN_CAPTURE 12e): boxes can be selected and the view
        panned and zoomed, but nothing is dragged, wired, deleted or opened. */
    void setReadOnly (bool readOnly) { readOnlyMode = readOnly; interaction = Interaction::idle; repaint(); }
    bool isReadOnly() const noexcept { return readOnlyMode; }
    /** Boxes ringed steadily in the focus colour (a candidate's added and changed blocks). */
    void setMarked (std::set<std::string> ids) { marked = std::move (ids); repaint(); }
    /** The boxes still flashing (tests). */
    std::set<std::string> getFlashing() const;

    /** Zooms by a factor about a point (screen, this component's coordinates), as cmd+scroll
        does; kept within 0.25..4. */
    void zoomBy (float factor, yup::Point<float> about);
    /** Sets the zoom about the view's centre. */
    void setZoom (float newZoom);

    /** The selected boxes (in the canvas's order) and their bounds in canvas units. */
    std::vector<std::pair<std::string, yup::Rectangle<float>>> getSelectedBounds() const;

    /** What the selected boxes say ("Drum Delay JB"), from top to bottom, as Markdown code
        (copytext::markdown; "": none selected). Cmd+C puts it on the system clipboard, beside the editor's copy of the blocks. */
    yup::String getSelectionText() const;

    /** The box under the resting pointer, for the editors' hover help: "" while a box is
        selected, during a drag or a palette drop, and when the pointer is elsewhere. */
    std::string getPointedBox() const;

    /** Called on any mouse-down in the canvas (the editor becomes the active one in Split view). */
    std::function<void()> onActivated;

    /** Hover tooltip for a port: its title and description ("" title: none). Shown after the
        pointer rests on the port for tooltipDelayMs (a one-shot timer repaints then), also
        while dragging a cord; placed clear of the pointer. */
    std::function<std::pair<yup::String, yup::String> (const std::string& boxId, bool isInput, int port)> portHelp;
    static constexpr double tooltipDelayMs = 500.0;

    // Edits requested by the user
    std::function<void (const std::string& from, int fromPort, const std::string& to, int toPort)> onConnect;
    /** Whether onConnect would accept a cord: the target port is drawn green or red while
        dragging a cord. Unset = always green. */
    std::function<bool (const std::string& from, int fromPort, const std::string& to, int toPort)> canConnect;
    std::function<void (int cordIndex)> onDisconnect;
    std::function<void (const std::vector<std::pair<std::string, yup::Point<float>>>& moved)> onMoved;
    /** A lone dragged box dropped on cords: the blue ones (all inserted in one edit). */
    std::function<void (const std::string& id, const std::vector<int>& cords)> onDroppedOnCords;
    /** Of the cords a dragged box touches (nearest first), the ones it can go into (blue);
        the rest light red. Unset: the nearest, if the box is unconnected. */
    std::function<std::vector<int> (const std::string& id, const std::vector<int>& touched)> canDropOnCords;
    /** Shift-drag a box: pull it out of its cords and join them (as in Max). Return true if
        it was pulled out; false and the drag is an ordinary shift-select drag. */
    std::function<bool (const std::string& id)> onExtract;
    std::function<void (const std::vector<std::string>& ids)> onDelete;
    /** Keys the canvas doesn't use itself (undo, copy...). Return true if handled. */
    std::function<bool (const yup::KeyPress& key)> onKey;
    std::function<void (const std::string& id, yup::Rectangle<float> screenArea)> onVariantClicked;
    std::function<void (yup::Point<float> canvasPos, yup::Point<float> screen)> onBackgroundMenu;
    /** Right-click on a cord (not over a box): the cord is selected first. */
    std::function<void (int cordIndex, yup::Point<float> screen)> onCordMenu;
    /** Right-click on a box (not in read-only mode). The selection is left as it is. */
    std::function<void (const std::string& id, yup::Point<float> screen)> onBoxMenu;

    /** The Visuals canvas: a non-PD biome keeps its decoration quieter there (no grid at overview). */
    void setVisualsMode (bool isVisuals) { visualsMode = isVisuals; repaint(); }

    /** A noninteractive preview (the Biome Gallery's miniatures): this canvas draws `id` with
        `colorsFor (id, theme::mode())` instead of the active biome, which it never reads or
        changes. nullopt follows the active biome again. The renderer is made (or released) at
        once, so a caller can scope its stamp caches (YuiStampCache::PrivateScope). */
    void setBiomeOverride (std::optional<biome::Id> id);

    /** --snapshot: every canvas draws a living biome at t = 0, its resting picture, for the rest of
        the process. */
    static void freezeBiomeAnimation() noexcept { biomeAnimFrozen = true; }

    /** canvas-fps: what the active biome renderer did ("" for PD). */
    yup::String describeBiome() const;
    void resetBiomeStats() { if (biomeRenderer != nullptr) biomeRenderer->resetStats(); }

    /** Extra painting per box after it is drawn (meters beside it). */
    std::function<void (yup::Graphics&, const CanvasBox&, yup::Rectangle<float> screen)> paintBoxExtras;

    void paint (yup::Graphics& g) override;
    void visibilityChanged() override;
    void mouseDown (const yup::MouseEvent& e) override;
    void mouseDrag (const yup::MouseEvent& e) override;
    void mouseUp (const yup::MouseEvent& e) override;
    bool mouseWheel (const yup::MouseEvent& e, const yup::MouseWheelData& wheel) override;
    void mouseMove (const yup::MouseEvent& e) override;
    void mouseExit (const yup::MouseEvent& e) override;
    bool keyDown (const yup::KeyPress& key, const yup::Point<float>& position) override;
    bool keyUp (const yup::KeyPress& key, const yup::Point<float>& position) override;

private:
    struct PortHit
    {
        int box = -1, port = 0;
        bool isInput = false;
    };

    enum class Interaction { idle, panning, draggingBoxes, draggingWire, rubberBand };

    int boxAt (yup::Point<float> screen) const;
    std::optional<PortHit> portAt (yup::Point<float> screen) const;
    yup::Point<float> portScreenPos (const PortHit& p) const;
    void paintBreakMark (yup::Graphics& g, yup::Point<float> from, yup::Point<float> to) const;
    bool boxHasCords (const std::string& id) const;
    int findBox (const std::string& id) const;
    std::optional<PortHit> wireTargetAt (yup::Point<float> screen) const;
    bool wireAllowed (const PortHit& target) const;
    std::vector<int> cordsTouching (yup::Rectangle<float> screen, const std::string& ignoreBox = {}) const;
    void startBoxDrag();
    void dragTo (yup::Point<float> pos, bool shiftDown);
    /** Boxes or a cord held at an edge: the page moves on by itself, what is dragged stays under
        the pointer. */
    yup::Point<float> autoScrollVelocity() const;
    void tickAutoScroll();
    /** Cmd-click on a cord: glides (critically damped; at once with Reduce Motion) to its end that
        is out of view, or to the one farther from the click if both are. */
    void glideAlongCord (int cord, yup::Point<float> click);
    void tickGlide();
    void stopGlide();
    yup::Rectangle<float> previewBounds() const;
    void clampOffset (yup::Point<float> previous);
    void paintBox (yup::Graphics& g, const CanvasBox& box, bool selected) const;
    void paintTooltip (yup::Graphics& g);
    void setTooltipPort (std::optional<PortHit> port, yup::Point<float> at);

    std::vector<CanvasBox> boxes;
    std::vector<CanvasCord> cords;
    std::set<std::string> selection;
    int selectedCord = -1;
    std::optional<yup::Point<float>> pointer;  // the pointer, while it is over the canvas and no button is down
    int pointedCord = -1;  // the faded cord under the pointer: drawn at full strength
    void setPointedCord (int cord);

    float zoom = 1.0f;
    yup::Point<float> offset { 40.0f, 30.0f };
    yup::Font font;

    Interaction interaction = Interaction::idle;
    bool spaceDown = false;
    yup::Point<float> downScreen, lastScreen, panStart;
    bool dragBegan = false;  // this press has moved past the drag threshold
    bool hadSelectionOnDown = false;  // the press began with a selection (a background click then only clears it)
    arrange::EdgeScroll edgeScroll;
    bool dragShift = false;  // shift at the drag's last move (a band adds to the selection)
    double autoScrollAt = 0.0;  // ms, the last auto-scroll step (0: not scrolling)
    std::optional<yup::Point<float>> glideTo;  // the offset a glide ends at (none: not gliding)
    yup::Point<float> glideVel {};             // screen px / s
    double glideAt = 0.0;                      // ms, the last glide step
    std::vector<std::pair<int, yup::Point<float>>> dragStart;  // box index, start pos
    PortHit wireFrom;
    std::vector<int> hoverCords;  // cords touched while dragging a box or a palette item
    std::vector<int> dropCords;   // of those, the ones a drop inserts into (blue; the rest red)
    std::string shiftDownId;  // shift-press on a box: select toggle on click, extract on drag
    std::optional<PortHit> wireTarget;  // port under a dragged cord
    static constexpr float scrollMargin = 60.0f;  // screen px past the furthest boxes

    std::optional<PortHit> tipPort;  // the port under the pointer: lit at once, its tooltip later
    yup::Point<float> tipAt;  // the pointer
    double tipSince = 0.0;
    bool tipShown = false;  // drawn in the last paint
    void timerCallback() override;

    PaintStats stats;
    void paintContent (yup::Graphics& g);  // PD, untouched by the biomes

    // A non-PD biome (PLAN_BIOMES): null for PD, which never builds any of this
    struct ResolvedHudFont
    {
        yup::Font font;
        float spaceWidth = 0.0f;
        yup::String diagnostic;
        yup::uint32 themeGeneration = 0;
        std::string family, style, alternateFamily, alternateStyle;
        float height = 0.0f;
        bool monoFallback = false;
        mutable float lineHeightZoom = -1.0f;
        mutable float lineHeightVal = 0.0f;
    };
    struct CachedBoxLayout
    {
        bool valid = false;
        std::string id;
        yup::String name, label, variant;
        bool nameSaysType = false;
        int numInputs = 0, numOutputs = 0;
        BoxLayout layout;
        float shapedZoom = -1.0f;
        std::array<yup::StyledText, 3> shapedRuns {};
        std::array<float, 3> shapedHeights { 0.0f, 0.0f, 0.0f };
    };
    std::unique_ptr<CanvasBiome> biomeRenderer;
    biome::Id biomeId = biome::Id::pd;
    std::optional<biome::Id> previewBiome;  // setBiomeOverride
    biome::BiomeColors previewColours {};
    biome::Id shownBiome() const noexcept { return previewBiome.value_or (biome::active()); }
    mutable std::optional<ResolvedHudFont> hudFont;
    mutable std::vector<CachedBoxLayout> boxLayouts;
    CordGeometry geometry;
    mutable bool geometryDirty = true;
    bool visualsMode = false;
    std::vector<std::vector<char>> connectedIn, connectedOut;  // per box index, per port
    std::vector<BoxPorts::Port> portScratch;
    int tracedCord = -1;  // any cord under the pointer (non-PD only)
    void syncBiome();
    void syncBiomeIfNeeded() const;
    const ResolvedHudFont& resolveHudFont (const BoxTypography& typography) const;
    BoxLayout hudBoxLayout (const CanvasBox& box, const BoxTypography& typography) const;
    static BoxLayout measureHudBoxLayout (const CanvasBox& box, const BoxMetrics& metrics, const ResolvedHudFont& rf);
    void syncBiomeGeometry();
    /** Before a hit test: the biome switched or the content changed since the last paint (a
        routed biome's hits must use the routes it paints). PD: one comparison, nothing built. */
    void ensureBiomeGeometry();
    /** The active biome's router (Loom), else null: straight cords. */
    CordRouteProvider* routing() const noexcept { return biomeRenderer != nullptr ? biomeRenderer->routeProvider() : nullptr; }
    /** The routed strand nearest a screen point; strands it can't be told from there go in `tied`. */
    int routedCordAt (yup::Point<float> screen, std::vector<int>* tied) const;
    /** Of the strands touched by a drop, the nearest per ribbon (a box over a ribbon covers lanes
        that are not the one aimed at), plus every unbundled cord. */
    std::vector<int> oneStrandPerRibbon (std::vector<int> touched) const;
    /** Several strands coincide under a click (a shared socket's escape): a menu names each, so a
        selection, disconnect or cord menu never takes the first of a bundle silently. */
    enum class StrandUse { select, cordMenu, glide };
    void chooseStrand (const std::vector<int>& candidates, yup::Point<float> screen, StrandUse use);
    yup::String cordName (int cord) const;  // "SplitAxes [3] -> Target Delay.feedback [1]"
    void pollStrandMenu();  // traces the strand whose item the menu's highlight is on
    yup::PopupMenu::Ptr strandMenu;
    std::vector<int> strandChoices;
    CordRoute wirePreview;  // the routed cord being dragged (paint scratch)
    void paintBiomeContent (yup::Graphics& g);
    void paintBiomeLabel (yup::Graphics& g, const CanvasBox& box, const biome::BiomeColors& c) const;
    void setTracedCord (int cord);

    std::optional<yup::String> previewLabel;
    yup::Point<float> previewScreen;

    std::map<std::string, double> flashes;  // box id -> flash start (ms, getMillisecondCounterHiRes)
    bool readOnlyMode = false;
    std::set<std::string> marked;
    std::string awaitingKey;
    void paintKeyCap (yup::Graphics& g, const CanvasBox& box) const;
    void paintFlashes (yup::Graphics& g) const;
    void paintGlows (yup::Graphics& g) const;  // a flash's part under the boxes
    /** High Contrast in a glass or living biome (biome::solidHcFlashes): paintFlashes without alpha, the steady
        marked ring and an opaque square-corner focus outline while a flash lasts. */
    void paintSolidFlashes (yup::Graphics& g) const;
    void paintPortHighlight (yup::Graphics& g, const PortHit& port, const yup::Color& colour) const;
    void tickFlashes();
    // A living biome's clock (CanvasBiome::isAnimated): runs only while its motion can be seen
    double biomeAnimTime = 0.0;     // seconds, 0 .. 3600; kept while the clock is stopped
    double biomeAnimLastMs = 0.0;   // the last tick (0: the next one is the first)
    double biomeAnimPaintMs = 0.0;  // the last repaint the clock asked for
    static inline bool biomeAnimFrozen = false;  // freezeBiomeAnimation
    void tickBiomeAnimation();
    void updateBiomeAnimation();
    // Step 7E: at the deepest zoom the view follows the animal (critically damped) while it shows
    yup::Point<float> critterFollowVel {};  // screen px / s
    bool critterFollowActive = false;
    double manualScrollUntilMs = 0.0;       // the user moved the view: no following until then
    void pauseCritterFollow (double ms = 250.0);
    // Last: repaints the flash every frame while one runs, then lets the window idle
    yup::FrameAttachment flashFrames { *this, [this] (double) { tickFlashes(); }, false };
    yup::FrameAttachment autoScrollFrames { *this, [this] (double) { tickAutoScroll(); }, false };
    yup::FrameAttachment glideFrames { *this, [this] (double) { tickGlide(); }, false };
    yup::FrameAttachment strandFrames { *this, [this] (double) { pollStrandMenu(); }, false };
    yup::FrameAttachment biomeAnimFrames { *this, [this] (double) { tickBiomeAnimation(); }, false };
};

} // namespace tubarig
