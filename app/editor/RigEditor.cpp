// SPDX-License-Identifier: GPL-2.0-or-later
#include "RigEditor.h"
#include "app/ui/PaneZoom.h"
#include "app/ui/TextDraw.h"
#include "app/ui/Biome.h"
#include "app/ui/Theme.h"

#include "engine/graph/Arrange.h"
#include "engine/graph/LayoutModels.h"
#include "engine/graph/BlockRegistry.h"
#include "engine/graph/RigEdits.h"

#include <cmath>

namespace tubarig
{

namespace
{
const yup::Color &ink = theme::colors.ink, &red = theme::colors.red, &paper = theme::colors.paper;

// Extras under a non-PD biome (PLAN_BIOMES): cords may run beneath them, so they get an opaque
// paper backing; in its High Contrast the 0.45-alpha "inactive" tones become opaque (Detail for
// text and outlines), as composited alpha can't promise their contrast. PD is unchanged.
bool biomeOn() { return biome::active() != biome::Id::pd; }
yup::Color inactive (const yup::Color& c, bool keepHue = false)
{
    if (biomeOn() && theme::isHighContrast())
        return keepHue ? c : biome::colors().detail;
    return c.withAlpha (0.45f);
}
void backing (yup::Graphics& g, yup::Rectangle<float> r)
{
    if (! biomeOn())
        return;
    g.setFillColor (biome::colors().paper);
    g.fillRect (r);
}

float meterFill (float peak) noexcept
{
    const float db = peak > 1.0e-6f ? 20.0f * std::log10 (peak) : -120.0f;
    return std::clamp ((db + 60.0f) / 60.0f, 0.0f, 1.0f);
}

std::string prop (const yup::DataTree& t, const yup::Identifier& p) { return t.getProperty (p).toString().toStdString(); }

/** One section per category (PLAN_EFFECTS §4), one row per type (its default variant),
    then Experimental: one row per experimental variant. */
std::vector<Palette::Section> paletteSections()
{
    std::vector<Palette::Section> sections;
    for (const char* category : blockCategories)
    {
        Palette::Section section { category, {}, false };
        for (const auto& e : blockCatalog())
            if (e.category == category && ! e.experimental && (section.items.empty() || section.items.back().type != e.type))
                section.items.push_back ({ e.type, {}, e.type });
        sections.push_back (std::move (section));
    }
    Palette::Section experimental { "Experimental", {}, true };
    for (const auto& e : blockCatalog())
        if (e.experimental)
            experimental.items.push_back ({ e.type, e.variant, e.type + " " + e.variant });
    sections.push_back (std::move (experimental));
    return sections;
}
} // namespace

//==============================================================================
RigEditor::RigEditor (RigSession& s, Engine& e, MeterBank& m)
    : session (s)
    , engine (e)
    , meters (m)
    , inspector (s, e)
    , palette (canvas, "effects", paletteSections())
{
    palette.onDrop = [this] (const Palette::Item& item, yup::Point<float> p) { dropFromPalette (item.type, item.variant, p); };
    palette.onHover = [this] (const Palette::Item* item)
    {
        paletteHelp = item != nullptr ? findCatalogEntry (item->type, item->variant) : nullptr;
        showHelp();
    };
    palette.previewLabel = [] (const Palette::Item& item)
    {
        const auto* entry = findCatalogEntry (item.type, item.variant);
        return entry != nullptr && ! entry->variant.empty() ? yup::String (item.type + " " + entry->variant) : yup::String (item.type);
    };
    canvas.canConnect = [this] (const std::string& from, int fp, const std::string& to, int tp)
    { return edits::canWire (session.getModel(), from, fp, to, tp); };
    canvas.canDropOnCords = [this] (const std::string& id, const std::vector<int>& touched)
    { return edits::insertableCords (session.getModel(), id, touched); };
    palette.canDropOnCords = [this] (const Palette::Item& item, const std::vector<int>& touched)
    { return edits::insertableCordsForType (session.getModel(), item.type, touched); };
    canvas.onExtract = [this] (const std::string& id)
    {
        if (! edits::canExtract (session.getModel(), id) || ! edits::extractBlock (session.getModelForEdit(), id))
            return false;
        commit();
        return true;
    };
    addAndMakeVisible (palette);
    addAndMakeVisible (canvas);
    addAndMakeVisible (inspector);
    addAndMakeVisible (paletteTab);
    addAndMakeVisible (panelTab);
    paletteTab.onClick = [this] { if (onTogglePalette) onTogglePalette(); };
    panelTab.onClick = [this] { if (onTogglePanel) onTogglePanel(); };
    inspector.onCommitted = [this] { rebuild(); canvas.takeKeyboardFocus(); };
    canvas.onKey = [this] (const yup::KeyPress& key) { return handleKey (key); };

    canvas.onConnect = [this] (const std::string& from, int fp, const std::string& to, int tp)
    {
        if (edits::connect (session.getModelForEdit(), from, fp, to, tp))
            commit();
    };
    canvas.onDisconnect = [this] (int cord)
    {
        edits::disconnect (session.getModelForEdit(), cord);
        commit();
    };
    canvas.onMoved = [this] (const std::vector<std::pair<std::string, yup::Point<float>>>& moved)
    {
        std::vector<std::pair<std::string, std::pair<float, float>>> moves;
        for (const auto& [id, pos] : moved)
            moves.push_back ({ id, { pos.getX(), pos.getY() } });
        edits::moveBlocks (session.getModelForEdit(), moves);  // one undo step for the whole selection
        session.commit (false);  // positions don't change the sound
        shownRevision = session.getRevision();
    };
    canvas.onDroppedOnCords = [this] (const std::string& id, const std::vector<int>& cords)
    {
        if (edits::insertOnCords (session.getModelForEdit(), id, cords))
            commit();
    };
    canvas.onDelete = [this] (const std::vector<std::string>& ids)
    {
        edits::deleteBlocks (session.getModelForEdit(), ids);
        commit();
    };
    canvas.onVariantClicked = [this] (const std::string& id, yup::Rectangle<float> area) { showVariantMenu (id, area); };
    canvas.onBackgroundMenu = [this] (yup::Point<float> pos, yup::Point<float> screen) { showAddMenu (pos, screen); };
    canvas.onBoxMenu = [this] (const std::string& id, yup::Point<float> screen) { showBoxMenu (id, screen); };
    canvas.onCordMenu = [this] (int cord, yup::Point<float> screen) { showCordMenu (cord, screen); };
    canvas.paintBoxExtras = [this] (yup::Graphics& g, const CanvasBox& box, yup::Rectangle<float> r) { paintMeters (g, box, r); };
    canvas.portHelp = [this] (const std::string& id, bool isInput, int port) -> std::pair<yup::String, yup::String>
    {
        const auto node = shown().findNode (yup::String (id));
        const auto* entry = node.isValid() ? findCatalogEntry (prop (node, ids::type), prop (node, ids::variant)) : nullptr;
        if (entry == nullptr)
            return {};
        const auto& names = isInput ? entry->inputNames : entry->outputNames;
        const auto& help = isInput ? entry->inputHelp : entry->outputHelp;
        const auto& kinds = isInput ? entry->inputKinds : entry->outputKinds;
        const auto k = static_cast<std::size_t> (port);
        if (k >= names.size() || k >= help.size())
            return {};
        const yup::String title = yup::String (isInput ? "inlet " : "outlet ") + yup::String (port + 1) + ": " + yup::String (names[k])
                                + (kinds[k] == PortKind::mod ? "  (modulation)" : "  (audio)");
        return { title, yup::String (help[k]) };
    };
}

void RigEditor::setPanelExternal (bool external)
{
    if (external == panelExternal)
        return;
    panelExternal = external;
    if (! external)
        addAndMakeVisible (inspector);
    resized();
}

void RigEditor::setCollapsed (bool isPaletteCollapsed, bool isPanelCollapsed)
{
    if (isPaletteCollapsed == paletteCollapsed && isPanelCollapsed == panelCollapsed)
        return;
    paletteCollapsed = isPaletteCollapsed;
    panelCollapsed = isPanelCollapsed;
    paletteTab.setCollapsed (paletteCollapsed);
    panelTab.setCollapsed (panelCollapsed);
    const auto before = canvas.getBounds();
    resized();
    if (before.getWidth() > 0.0f)  // the canvas's left edge moved, the boxes don't
        canvas.setOffset (canvas.getOffset() + yup::Point<float> (before.getX() - canvas.getX(), 0.0f));
}

bool RigEditor::setFocusKey (const std::string& id, char key)
{
    auto& model = session.getModelForEdit();
    if (preview != nullptr || ! focuskeys::assign (model.getTree(), model.getUndoManager(), id, key))
        return false;
    session.commit (false);  // only the editor uses it
    rebuild();
    return true;
}

void RigEditor::focus (const std::string& id)
{
    if (session.getRevision() != shownRevision)
        rebuild();  // hidden editors don't update: the boxes may be stale
    canvas.setSelection ({ id });
    canvas.focusOn (id);
    canvas.flash ({ id });
    canvas.takeKeyboardFocus();
}

void RigEditor::showBoxMenu (const std::string& id, yup::Point<float> screen)
{
    const auto block = shown().findNode (yup::String (id));
    if (! block.isValid())
        return;
    const char key = focuskeys::keyOf (block);
    menu = yup::PopupMenu::create (yup::PopupMenu::Options().withParentComponent (&canvas).withPosition (screen));
    menu->addItem (key != 0 ? "Quick-focus key (" + yup::String (std::string (1, key)) + ")..." : yup::String ("Quick-focus key..."), 1);
    if (key != 0)
        menu->addItem ("Remove quick-focus key", 2);
    menu->show ([this, id] (int chosen)
    {
        if (chosen == 1 && onAskFocusKey)
            onAskFocusKey (id);
        else if (chosen == 2)
            setFocusKey (id, 0);
    });
}

void RigEditor::setPaneZooms (float paletteScale, float panelScale)
{
    paletteZoom = paletteScale;
    panelZoom = panelScale;
    resized();
}

void RigEditor::arrange (int how)
{
    const auto selected = canvas.getSelectedBounds();
    std::vector<arrange::Box> boxes;
    for (const auto& [id, r] : selected)
        boxes.push_back ({ r.getX(), r.getY(), r.getWidth(), r.getHeight() });
    const auto to = how == 0 ? arrange::align (boxes) : arrange::distribute (boxes, how == 1);
    std::vector<std::pair<std::string, std::pair<float, float>>> moves;
    for (std::size_t i = 0; i < selected.size(); ++i)
        if (to[i].x != boxes[i].x || to[i].y != boxes[i].y)
            moves.push_back ({ selected[i].first, { to[i].x, to[i].y } });
    if (moves.empty())
        return;
    edits::moveBlocks (session.getModelForEdit(), moves);
    session.commit (false);  // positions don't change the sound
    rebuild();
}

void RigEditor::tidy()
{
    const auto& sel = canvas.getSelection();
    const std::set<std::string> only = sel.size() >= 2 ? std::set<std::string> (sel.begin(), sel.end()) : std::set<std::string> {};
    if (layout::tidyRig (session.getModelForEdit(), only).empty())
        return;
    session.commit (false);
    rebuild();
}


void RigEditor::resized()
{
    auto area = getLocalBounds();
    palette.setVisible (! paletteCollapsed);
    if (! paletteCollapsed)
        zoom::setBounds (palette, area.removeFromLeft (std::round (palette.getPreferredWidth() * paletteZoom)), paletteZoom);
    paletteTab.layout (area);
    panelTab.setVisible (! panelExternal);
    if (! panelExternal)
    {
        inspector.setVisible (! panelCollapsed);
        if (! panelCollapsed)
            zoom::setBounds (inspector, area.removeFromRight (std::round (240.0f * panelZoom)), panelZoom);
        panelTab.layout (area);
    }
    canvas.setBounds (area);
    if (shownRevision < 0)
        rebuild();
}

void RigEditor::paint (yup::Graphics& g)
{
    g.setFillColor (paper);
    g.fillAll();
}

void RigEditor::commit()
{
    session.commit();
    rebuild();
}

void RigEditor::rebuild()
{
    const bool first = shownRevision < 0;
    shownRevision = session.getRevision();

    std::vector<CanvasBox> boxes;
    std::vector<CanvasCord> cords;
    const auto& tree = shown().getTree();
    for (int i = 0; i < tree.getNumChildren(); ++i)
    {
        const auto c = tree.getChild (i);
        if (c.getType() == ids::Node)
        {
            CanvasBox b;
            b.id = prop (c, ids::id);
            const auto type = prop (c, ids::type);
            const auto* entry = findCatalogEntry (type, prop (c, ids::variant));
            b.label = yup::String (type);
            const auto name = prop (c, ids::name);
            b.name = yup::String (name);
            b.nameSaysType = edits::nameSaysType (name, type);
            b.variant = yup::String (entry != nullptr ? entry->variant : prop (c, ids::variant));
            b.key = focuskeys::keyOf (c);
            b.hasVariants = variantsOf (type).size() > 1;
            if (type == "Output")  // which device outputs: main vs monitor at a glance ("Output 3-4")
            {
                const auto p = c.findChild ([] (const yup::DataTree& k)
                                            { return k.getType() == ids::Param && k.getProperty (ids::id).toString() == "first_channel"; });
                b.variant = Inspector::pairName (p.isValid() ? static_cast<int> (static_cast<double> (p.getProperty (ids::value))) : 0);
            }
            b.pos = { static_cast<float> (static_cast<double> (c.getProperty (ids::x))), static_cast<float> (static_cast<double> (c.getProperty (ids::y))) };
            b.numInputs = entry != nullptr ? entry->numInputs : 1;
            b.numOutputs = entry != nullptr ? entry->numOutputs : 1;
            if (entry != nullptr)
            {
                for (const auto k : entry->inputKinds)
                    b.modInputs.push_back (k == PortKind::mod);
                for (const auto k : entry->outputKinds)
                    b.modOutputs.push_back (k == PortKind::mod);
            }
            boxes.push_back (std::move (b));
        }
        else if (c.getType() == ids::Cord)
        {
            // Modulation cords are thin and in the mod colour; their kind is the source outlet's
            const auto from = prop (c, ids::from);
            const int fromPort = static_cast<int> (c.getProperty (ids::fromPort));
            const auto node = shown().findNode (yup::String (from));
            const auto* entry = node.isValid() ? findCatalogEntry (prop (node, ids::type), prop (node, ids::variant)) : nullptr;
            const bool mod = entry != nullptr && fromPort >= 0 && fromPort < entry->numOutputs
                          && entry->outputKinds[static_cast<std::size_t> (fromPort)] == PortKind::mod;
            cords.push_back ({ from, fromPort, prop (c, ids::to), static_cast<int> (c.getProperty (ids::toPort)),
                               mod ? CordStyle::mod : CordStyle::audio, ! edits::compensates (c), edits::isFaded (c) });
        }
    }
    canvas.setContent (std::move (boxes), std::move (cords));
    if ((first && centreFirst) || (centrePending && canvas.getWidth() > 0.0f))
    {
        canvas.centreOnBoxes();
        centrePending = false;
    }
}

void RigEditor::setPreview (const RigModel* candidate, std::set<std::string> marked)
{
    const bool entering = preview == nullptr && candidate != nullptr;
    preview = candidate;
    canvas.setReadOnly (candidate != nullptr);
    canvas.setMarked (candidate != nullptr ? std::move (marked) : std::set<std::string> {});
    inspector.setPreview (candidate);
    palette.setEnabled (candidate == nullptr);
    if (entering)
        canvas.clearSelection();
    rebuild();
}

void RigEditor::update (bool live)
{
    if (session.getRevision() != shownRevision)
        rebuild();
    const auto& sel = canvas.getSelection();
    inspector.show (sel.size() == 1 ? *sel.begin() : std::string());
    if (live)
        canvas.repaint();  // meters, analysis, looper readouts
}

void RigEditor::updateHover (bool allowed)
{
    const auto id = allowed ? canvas.getPointedBox() : std::string();
    const auto node = id.empty() ? yup::DataTree() : shown().findNode (yup::String (id));
    canvasHelp = node.isValid() ? findCatalogEntry (prop (node, ids::type), prop (node, ids::variant)) : nullptr;
    showHelp();
}

void RigEditor::showHelp()
{
    const auto* help = paletteHelp != nullptr ? paletteHelp : canvasHelp;
    if (help == shownHelp)
        return;
    shownHelp = help;
    inspector.showPaletteHelp (help);
    if (onPaletteHelp)
        onPaletteHelp (help != nullptr);
}

void RigEditor::highlight (const std::set<std::string>& ids)
{
    if (session.getRevision() != shownRevision)
        rebuild();
    if (ids.empty())
        return;
    if (canvas.isShowing())
        canvas.reveal (ids);
    canvas.flash (ids);
}

bool RigEditor::select (const std::string& id, const std::string& param)
{
    if (preview == nullptr && session.getRevision() != shownRevision)
        rebuild();
    if (! shown().findNode (yup::String (id)).isValid())
        return false;
    canvas.setSelection ({ id });
    inspector.show (id);
    if (canvas.isShowing())
        canvas.reveal ({ id });
    canvas.flash ({ id });
    if (! param.empty())
        inspector.showParam (param);
    return true;
}

void RigEditor::undo()
{
    if (preview != nullptr)
        return;
    if (session.getModelForEdit().getUndoManager().undo())
        commit();
}

void RigEditor::redo()
{
    if (preview != nullptr)
        return;
    if (session.getModelForEdit().getUndoManager().redo())
        commit();
}

bool RigEditor::handleKey (const yup::KeyPress& key)
{
    const auto mods = key.getModifiers();
    if (! mods.isCommandDown())
        return false;
    const int k = key.getKey();
    if (preview != nullptr && k != yup::KeyPress::textAKey && k != yup::KeyPress::textCKey)
        return true;  // read-only: nothing that edits
    if (mods.isShiftDown() && mods.isAltDown() && (k == yup::KeyPress::textHKey || k == yup::KeyPress::textVKey))
        arrange (k == yup::KeyPress::textHKey ? 1 : 2);
    else if (k == yup::KeyPress::textZKey)
        mods.isShiftDown() ? redo() : undo();
    else if (k == yup::KeyPress::textYKey)
        mods.isShiftDown() ? tidy() : arrange (0);
    else if (k == yup::KeyPress::textCKey || k == yup::KeyPress::textXKey)
    {
        const auto& sel = canvas.getSelection();
        if (sel.empty())
            return true;
        const std::vector<std::string> chosen (sel.begin(), sel.end());
        clipboard = edits::copyBlocks (shown(), chosen);
        yup::SystemClipboard::copyTextToClipboard (canvas.getSelectionText());
        pastes = 0;
        if (k == yup::KeyPress::textXKey)
        {
            canvas.clearSelection();
            edits::deleteBlocks (session.getModelForEdit(), chosen);
            commit();
        }
    }
    else if (k == yup::KeyPress::textVKey)
    {
        if (clipboard.empty())
            return true;
        const float d = 20.0f * static_cast<float> (++pastes);
        const auto added = edits::pasteBlocks (session.getModelForEdit(), clipboard, d, d);
        commit();
        canvas.setSelection ({ added.begin(), added.end() });
    }
    else if (k == yup::KeyPress::textKKey)
    {
        if (const auto& sel = canvas.getSelection(); sel.size() == 1 && onAskFocusKey)
            onAskFocusKey (*sel.begin());
    }
    else if (k == yup::KeyPress::textRKey)
    {
        const auto& sel = canvas.getSelection();
        if (sel.size() == 1)
        {
            if (onNeedPanel)
                onNeedPanel();
            inspector.show (*sel.begin());
            inspector.openNameEditor();
        }
    }
    else if (k == yup::KeyPress::textAKey)
    {
        std::set<std::string> all;
        const auto& tree = shown().getTree();
        for (int i = 0; i < tree.getNumChildren(); ++i)
            if (tree.getChild (i).getType() == ids::Node)
                all.insert (prop (tree.getChild (i), ids::id));
        canvas.setSelection (std::move (all));
    }
    else
        return false;
    return true;
}

void RigEditor::paintAnalysis (yup::Graphics& g, const std::string& id, yup::Rectangle<float> r)
{
    // Under the Pitch Tracker box: note and cents, Hz, confidence, envelope, playing/onset
    // (of the sound wired into it, else the engine's analysis of the tuba)
    auto a = engine.getAnalysis();
    auto onsets = engine.getOnsetCount();
    if (const auto* m = meters.find (id); m != nullptr && m->node != nullptr)
        m->node->readAnalysis (a, onsets);
    auto& flash = onsetFlashes[id];
    const double now = yup::Time::getMillisecondCounterHiRes();
    if (onsets != flash.count)
    {
        flash.count = onsets;
        flash.until = now + 150.0;
    }

    yup::String text = "-";
    if (a.pitchHz > 0.0f)
    {
        static const char* names[] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
        const double midi = 69.0 + 12.0 * std::log2 (static_cast<double> (a.pitchHz) / 440.0);
        const int note = static_cast<int> (std::lround (midi));
        const int cents = static_cast<int> (std::lround ((midi - note) * 100.0));
        text = yup::String (names[((note % 12) + 12) % 12]) + yup::String (note / 12 - 1) + (cents >= 0 ? " +" : " ") + yup::String (cents)
             + "c  " + yup::String (a.pitchHz, 1) + " Hz";
    }
    const float envDb = a.envelope > 1.0e-6f ? 20.0f * std::log10 (a.envelope) : -120.0f;
    text << "\nconf " << yup::String (a.confidence, 2) << "  env " << yup::String (std::max (envDb, -99.0f), 0) << " dB";

    const float z = canvas.getZoom();
    const auto font = yup::ApplicationTheme::getGlobalTheme()->getDefaultMonospaceFont().withHeight (11.0f * z);
    const yup::Rectangle<float> area { r.getX(), r.getBottom() + 3.0f * z, 190.0f * z, 30.0f * z };
    backing (g, area);
    g.setFillColor (a.isPlaying ? ink : inactive (ink));
    g.fillFittedText (text, font, area, yup::Justification::topLeft);

    // Onset: a square that flashes on each note attack
    const float s = 8.0f * z;
    const yup::Rectangle<float> dot { r.getRight() + 12.0f * z, r.getY() + (r.getHeight() - s) * 0.5f, s, s };
    backing (g, dot);
    g.setStrokeColor (ink);
    g.setStrokeWidth (1.0f);
    g.strokeRect (dot);
    if (now < flash.until)
    {
        g.setFillColor (ink);
        g.fillRect (dot);
    }
}

void RigEditor::paintMeters (yup::Graphics& g, const CanvasBox& box, yup::Rectangle<float> r)
{
    if (preview != nullptr)
        return;  // a candidate isn't playing
    if (box.label == "Pitch Tracker")
        paintAnalysis (g, box.id, r);
    const auto* m = meters.find (box.id);
    if (m == nullptr)
        return;
    const float z = canvas.getZoom();
    const float w = 3.0f * z, gap = 3.0f * z;
    float x = r.getRight() + gap;
    for (const bool isOut : { false, true })
    {
        const float v = isOut ? m->outPeak : m->inPeak;
        // A modulator's output is its 0..1 value, drawn linearly in the mod colour
        const bool modOut = isOut && m->modulator;
        const float h = r.getHeight() * (modOut ? std::clamp (v, 0.0f, 1.0f) : meterFill (v));
        backing (g, { x, r.getY(), w, r.getHeight() });
        g.setFillColor (modOut ? theme::colors.mod : (m->clipped ? red : ink));
        g.fillRect (x, r.getBottom() - h, w, h);
        x += w + 1.0f;
    }
    if (m->grShare >= 0.0f)  // gain reduction: down from the top, 0..24 dB (a Gate: how closed)
    {
        backing (g, { x, r.getY(), w, r.getHeight() });
        g.setFillColor (theme::colors.mod);
        g.fillRect (x, r.getY(), w, r.getHeight() * m->grShare);
        x += w + 1.0f;
    }
    if (const auto* looper = dynamic_cast<const LooperSource*> (m->node.get()))
        paintLooperStatus (g, r, looper->getLooperStatus(), x, dynamic_cast<const OverdubLooperBlock*> (m->node.get()) != nullptr);
}

void RigEditor::paintLooperStatus (yup::Graphics& g, yup::Rectangle<float> r, const LooperStatus& s, float xStart, bool overdub)
{
    // A state dot and tag, then two stacked progress bars. Dual-head: recording (top) and its
    // tail (bottom), or head A (top) and head B (bottom) while playing. Overdub: the recording
    // (its bar, with Auto length) or the loop's position (top), undo/redo marks (bottom)
    const float z = canvas.getZoom();
    const auto& c = theme::colors;
    const float x0 = xStart + 4.0f * z;
    const float dot = 7.0f * z;
    const float cy = r.getCenterY();
    const yup::Rectangle<float> dotRect { x0, cy - dot * 0.5f, dot, dot };
    backing (g, { xStart, r.getY(), (x0 + dot + 4.0f * z + 7.0f * 0.6f * 11.0f * z + 4.0f * z + 48.0f * z) - xStart, r.getHeight() });

    yup::String tag;
    yup::Color tone = c.dim;
    switch (s.state)
    {
        case LooperState::stopped: tag = "STOP"; tone = inactive (c.dim); break;
        case LooperState::recording: tag = "REC"; tone = c.red; break;
        case LooperState::playing: tag = "PLAY"; tone = c.green; break;
        case LooperState::stopping: tag = "STOP..."; tone = c.blue; break;
        case LooperState::armed: tag = "ARM"; tone = inactive (c.red, true); break;
        case LooperState::overdubbing: tag = "DUB"; tone = c.red; break;
    }
    if (s.state == LooperState::stopped || s.state == LooperState::armed)
    {
        g.setStrokeColor (tone);
        g.setStrokeWidth (1.0f);
        g.strokeRect (dotRect);
    }
    else
    {
        g.setFillColor (tone);
        g.fillEllipse (dotRect);
    }

    const auto font = yup::ApplicationTheme::getGlobalTheme()->getDefaultMonospaceFont().withHeight (11.0f * z);
    const float tagX = x0 + dot + 4.0f * z;
    const float tagW = 7.0f * 0.6f * 11.0f * z + 2.0f * z;  // "STOP..." in monospace
    g.setFillColor (s.state == LooperState::stopped ? inactive (ink) : ink);
    text::fillLine (g, tag, font, { tagX, r.getY(), tagW, r.getHeight() }, yup::Justification::centerLeft);

    // The bars
    const float bx = tagX + tagW + 2.0f * z, bw = 48.0f * z;
    const float bh = std::max (3.0f, 5.0f * z), gap = 2.0f * z;
    const yup::Rectangle<float> top { bx, cy - gap * 0.5f - bh, bw, bh };
    const yup::Rectangle<float> bottom { bx, cy + gap * 0.5f, bw, bh };
    const auto bar = [&] (yup::Rectangle<float> b, float main, float tail, yup::Color col)
    {
        g.setFillColor (c.faint);
        g.fillRect (b);
        if (main > 0.0f)
        {
            g.setFillColor (col);
            g.fillRect (b.getX(), b.getY(), b.getWidth() * std::clamp (main, 0.0f, 1.0f), b.getHeight());
        }
        if (tail > 0.0f)  // the pass's tail, after the main phrase: lighter, from the left
        {
            g.setFillColor (col.withAlpha (0.45f));
            g.fillRect (b.getX(), b.getY(), b.getWidth() * std::clamp (tail, 0.0f, 1.0f), b.getHeight());
        }
        g.setStrokeColor (ink);
        g.setStrokeWidth (1.0f);
        g.strokeRect (b);
    };

    if (overdub)
    {
        const yup::Rectangle<float> track { bx, cy - bh - gap * 0.5f, bw, 2.0f * bh + gap };
        switch (s.state)
        {
            case LooperState::stopped:
            case LooperState::armed:
                g.setStrokeColor (inactive (ink));
                g.setStrokeWidth (1.0f);
                g.strokeRect (track);
                g.setFillColor (inactive (ink));
                text::fillLine (g, s.hasLoop ? yup::String (s.activeBars) + "b" : yup::String ("empty"), font, track, yup::Justification::center);
                break;
            case LooperState::recording:
                bar (top, s.recordProgress, 0.0f, c.red);
                break;
            case LooperState::playing:
            case LooperState::overdubbing:
            case LooperState::stopping:
                bar (top, s.position, 0.0f, s.state == LooperState::overdubbing ? c.red : c.green);
                break;
        }
        if (s.state != LooperState::stopped && s.state != LooperState::armed && (s.canUndo || s.canRedo))
        {
            g.setFillColor (ink);
            text::fillLine (g, s.canUndo ? "undo" : "redo", font.withHeight (9.0f * z), bottom.withHeight (bh + 4.0f * z), yup::Justification::centerLeft);
        }
        return;
    }

    switch (s.state)
    {
        case LooperState::armed:
        case LooperState::overdubbing:
            break;
        case LooperState::stopped:
        {
            const yup::Rectangle<float> track { bx, cy - bh - gap * 0.5f, bw, 2.0f * bh + gap };
            g.setStrokeColor (inactive (ink));
            g.setStrokeWidth (1.0f);
            g.strokeRect (track);
            g.setFillColor (inactive (ink));
            text::fillLine (g, yup::String (s.activeBars) + "b", font, track, yup::Justification::center);
            break;
        }
        case LooperState::recording:
            bar (top, s.recordProgress, 0.0f, c.red);
            bar (bottom, 0.0f, s.recordProgress - 1.0f, c.red);
            if (s.headBActive)  // head B already plays the top while the tail is captured
            {
                const float hx = bottom.getX() + bottom.getWidth() * std::clamp (s.headBProgress, 0.0f, 1.0f);
                g.setFillColor (c.green);
                g.fillRect (hx - 0.5f * z, bottom.getY() - 1.0f * z, std::max (1.0f, 1.5f * z), bottom.getHeight() + 2.0f * z);
            }
            break;
        case LooperState::playing:
        case LooperState::stopping:
        {
            const yup::Color col = s.state == LooperState::playing ? c.green : c.blue;
            bar (top, s.headAActive ? s.headAProgress : 0.0f, s.headAActive ? s.headAProgress - 1.0f : 0.0f, col);
            bar (bottom, s.headBActive ? s.headBProgress : 0.0f, s.headBActive ? s.headBProgress - 1.0f : 0.0f, col);
            break;
        }
    }
}

void RigEditor::dropFromPalette (const std::string& type, const std::string& variant, yup::Point<float> canvasScreen)
{
    if (preview != nullptr)
        return;
    auto& model = session.getModelForEdit();
    const auto* entry = findCatalogEntry (type, variant);
    if (entry == nullptr)
        return;

    // Centre the new box on the drop point
    CanvasBox probe;
    probe.label = yup::String (type);
    probe.variant = yup::String (entry->variant);
    probe.numInputs = entry->numInputs;
    probe.numOutputs = entry->numOutputs;
    const auto size = canvas.boxBounds (probe);
    const auto at = canvas.screenToCanvas (canvasScreen);
    const auto id = edits::addBlock (model, type, entry->variant, std::round (at.getX() - size.getWidth() * 0.5f),
                                     std::round (at.getY() - size.getHeight() * 0.5f));

    if (const auto drop = canvas.getDropCords(); ! drop.empty() && ! id.empty())
        edits::insertOnCords (model, id, drop);
    commit();
}

void RigEditor::showVariantMenu (const std::string& id, yup::Rectangle<float> area)
{
    const auto node = session.getModel().findNode (yup::String (id));
    if (! node.isValid())
        return;
    const auto variants = variantsOf (prop (node, ids::type));
    const auto* entry = findCatalogEntry (prop (node, ids::type), prop (node, ids::variant));

    menu = yup::PopupMenu::create (yup::PopupMenu::Options().withParentComponent (&canvas).withTargetArea (area));
    for (std::size_t i = 0; i < variants.size(); ++i)
        menu->addItem (yup::String (variants[i]), static_cast<int> (i) + 1, true, entry != nullptr && entry->variant == variants[i]);
    menu->show ([this, id, variants] (int chosen)
    {
        if (chosen <= 0)
            return;
        edits::setVariant (session.getModelForEdit(), id, variants[static_cast<std::size_t> (chosen - 1)]);
        commit();
    });
}

void RigEditor::showCordMenu (int cordIndex, yup::Point<float> screen)
{
    const auto all = edits::cords (session.getModel());
    if (cordIndex < 0 || cordIndex >= static_cast<int> (all.size()))
        return;
    const auto& cord = all[static_cast<std::size_t> (cordIndex)];
    const bool on = edits::compensates (cord), faded = edits::isFaded (cord);

    // On: say how much delay it adds now (as last compiled)
    yup::String label ("Latency compensation");
    if (on)
    {
        const auto from = prop (cord, ids::from), to = prop (cord, ids::to);
        const int fromPort = static_cast<int> (cord.getProperty (ids::fromPort)), toPort = static_cast<int> (cord.getProperty (ids::toPort));
        for (const auto& c : engine.getCords())
            if (c.cord.from == from && c.cord.to == to && c.cord.fromPort == fromPort && c.cord.toPort == toPort)
            {
                const double sr = engine.getSampleRate();
                label << (c.delay <= 0 || sr <= 0.0 ? yup::String (" (adds none)")
                                                   : " (adds " + yup::String (1000.0 * c.delay / sr, 1) + " ms)");
                break;
            }
    }

    menu = yup::PopupMenu::create (yup::PopupMenu::Options().withParentComponent (&canvas).withPosition (screen));
    menu->addItem (label, 1, true, on);
    menu->addItem ("Faded (50%)", 2, true, faded);
    menu->show ([this, cordIndex, on, faded] (int chosen)
    {
        if (chosen == 2)
        {
            edits::setFaded (session.getModelForEdit(), cordIndex, ! faded);
            session.commit (false);  // only a look: the sound doesn't change
            rebuild();
            canvas.setSelection (canvas.getSelection());  // unselects the cord, so its new look shows
        }
        if (chosen != 1)
            return;
        edits::setCompensation (session.getModelForEdit(), cordIndex, ! on);
        commit();
    });
}

namespace
{
constexpr int tidyItem = 1000000;  // above every Add item
} // namespace

void RigEditor::showAddMenu (yup::Point<float> canvasPos, yup::Point<float> screen)
{
    // One submenu per palette section; items are (type, variant)
    std::vector<std::pair<std::string, std::string>> items;
    menu = yup::PopupMenu::create (yup::PopupMenu::Options().withParentComponent (&canvas).withPosition (screen));
    menu->addItem ("Tidy layout", tidyItem);
    menu->addSeparator();
    for (const auto& section : paletteSections())
    {
        if (section.items.empty())
            continue;
        auto sub = yup::PopupMenu::create();
        for (const auto& item : section.items)
        {
            items.push_back ({ item.type, item.variant });
            sub->addItem (yup::String (item.label), static_cast<int> (items.size()));
        }
        menu->addSubMenu (yup::String (section.name), sub);
    }
    menu->show ([this, items, canvasPos] (int chosen)
    {
        if (chosen == tidyItem)
            return tidy();
        if (chosen <= 0)
            return;
        const auto& [type, variant] = items[static_cast<std::size_t> (chosen - 1)];
        edits::addBlock (session.getModelForEdit(), type, variant, std::round (canvasPos.getX()), std::round (canvasPos.getY()));
        commit();
    });
}

} // namespace tubarig
