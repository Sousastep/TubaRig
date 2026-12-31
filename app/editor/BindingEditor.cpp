// SPDX-License-Identifier: GPL-2.0-or-later
#include "BindingEditor.h"
#include "app/ui/PaneZoom.h"
#include "app/ui/TextDraw.h"
#include "app/ui/Biome.h"
#include "app/ui/Theme.h"
#include "engine/bindings/BindingDescriptions.h"
#include "engine/graph/Arrange.h"
#include "engine/graph/LayoutModels.h"
#include "engine/graph/RigEdits.h"
#include "engine/visuals/VisualProgram.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
const yup::Color &ink = theme::colors.ink, &paper = theme::colors.paper, &dim = theme::colors.dim, &red = theme::colors.red, &blue = theme::colors.blue;
constexpr float statusHeight = 20.0f;

std::string prop (const yup::DataTree& t, const yup::Identifier& p) { return t.getProperty (p).toString().toStdString(); }

CordStyle styleFor (PortType t)
{
    switch (t)
    {
        case PortType::trigger: return CordStyle::dotted;
        case PortType::index: return CordStyle::dashed;
        case PortType::vec2: return CordStyle::doubled;
        case PortType::look:  // (Visuals canvas)
        case PortType::value:
        case PortType::gate: break;
    }
    return CordStyle::control;
}

const char* buttonName (GamepadButton b)
{
    switch (b)
    {
        case GamepadButton::south: return "a";
        case GamepadButton::east: return "b";
        case GamepadButton::west: return "x";
        case GamepadButton::north: return "y";
        case GamepadButton::back: return "back";
        case GamepadButton::guide: return "guide";
        case GamepadButton::start: return "start";
        case GamepadButton::leftStick: return "ls";
        case GamepadButton::rightStick: return "rs";
        case GamepadButton::leftShoulder: return "lb";
        case GamepadButton::rightShoulder: return "rb";
        case GamepadButton::misc1: return "share";
        case GamepadButton::rightPaddle1: return "p1";
        case GamepadButton::leftPaddle1: return "p2";
        case GamepadButton::rightPaddle2: return "p3";
        case GamepadButton::leftPaddle2: return "p4";
        default: return nullptr;
    }
}

bool atRest (const ControllerState& pad)
{
    const auto mag = [&] (GamepadAxis x, GamepadAxis y) { return std::hypot (pad.axis (x), pad.axis (y)); };
    return pad.buttons == 0 && mag (GamepadAxis::leftX, GamepadAxis::leftY) < 0.3f && mag (GamepadAxis::rightX, GamepadAxis::rightY) < 0.3f
        && pad.axis (GamepadAxis::leftTrigger) < 0.2f && pad.axis (GamepadAxis::rightTrigger) < 0.2f;
}
} // namespace

BindingEditor::BindingEditor (RigSession& s, BlockDocument& d)
    : session (s)
    , document (d)
    , settings (s, d)
    , palette (canvas, d.isVisuals() ? "visuals" : "bindings", [&d] {
        // One section per block group, in the order each first appears in the registry
        std::vector<Palette::Section> sections;
        for (const auto& e : d.getTypes())
        {
            const std::string group = bedits::infoForType (e.type)->group;
            auto it = std::find_if (sections.begin(), sections.end(), [&] (const Palette::Section& s) { return s.name == group; });
            if (it == sections.end())
                it = sections.insert (sections.end(), Palette::Section { group, {} });
            it->items.push_back ({ e.type, {}, e.type });
        }
        return sections;
    }())
    , paletteTab (d.isVisuals() ? "Visuals" : "Bindings", true)
{
    addAndMakeVisible (palette);
    addAndMakeVisible (canvas);
    addAndMakeVisible (settings);
    addAndMakeVisible (paletteTab);
    addAndMakeVisible (panelTab);
    paletteTab.onClick = [this] { if (onTogglePalette) onTogglePalette(); };
    panelTab.onClick = [this] { if (onTogglePanel) onTogglePanel(); };

    canvas.canConnect = [this] (const std::string& from, int fp, const std::string& to, int tp)
    { return bedits::canWire (document.get(), from, fp, to, tp); };
    canvas.canDropOnCords = [this] (const std::string& id, const std::vector<int>& touched)
    { return bedits::insertableCords (document.get(), id, touched); };
    palette.canDropOnCords = [this] (const Palette::Item& item, const std::vector<int>& touched)
    { return bedits::insertableCordsForType (document.get(), item.type, touched); };
    canvas.onDroppedOnCords = [this] (const std::string& id, const std::vector<int>& wires)
    {
        if (bedits::insertOnCords (document.getForEdit(), id, wires))
            commit();
    };
    canvas.onExtract = [this] (const std::string& id)
    {
        if (! bedits::canExtract (document.get(), id) || ! bedits::extractBlock (document.getForEdit(), id))
            return false;
        commit();
        return true;
    };
    palette.onHover = [this] (const Palette::Item* item)
    {
        paletteHelp = item != nullptr ? item->type : std::string();
        showHelp();
    };
    palette.onDrop = [this] (const Palette::Item& item, yup::Point<float> p)
    {
        if (preview != nullptr)
            return;
        const auto& type = item.type;
        // Centred on the drop point, like the preview; into the wires it lit blue, if any
        const auto drop = canvas.getDropCords();
        CanvasBox probe;
        probe.label = yup::String (type);
        const auto size = canvas.boxBounds (probe);
        const auto at = canvas.screenToCanvas (p);
        const auto id = add (type, { std::round (at.getX() - size.getWidth() * 0.5f), std::round (at.getY() - size.getHeight() * 0.5f) }, {});
        if (! drop.empty() && ! id.empty() && bedits::insertOnCords (document.getForEdit(), id, drop))
            commit();
    };
    settings.onCommitted = [this] { rebuild(); canvas.takeKeyboardFocus(); };

    canvas.onConnect = [this] (const std::string& from, int fp, const std::string& to, int tp)
    {
        if (bedits::connect (document.getForEdit(), from, fp, to, tp))
            commit();
    };
    canvas.onDisconnect = [this] (int wire)
    {
        bedits::disconnect (document.getForEdit(), wire);
        commit();
    };
    canvas.onMoved = [this] (const std::vector<std::pair<std::string, yup::Point<float>>>& moved)
    {
        std::vector<std::pair<std::string, std::pair<float, float>>> moves;
        for (const auto& [id, pos] : moved)
            moves.push_back ({ id, { pos.getX(), pos.getY() } });
        bedits::moveBlocks (document.getForEdit(), moves);  // one undo step for the whole selection
        document.commit (false);
        shownRevision = document.getRevision();
    };
    canvas.onDelete = [this] (const std::vector<std::string>& ids)
    {
        bedits::deleteBlocks (document.getForEdit(), ids);
        commit();
    };
    canvas.onKey = [this] (const yup::KeyPress& key) { return handleKey (key); };
    canvas.onBackgroundMenu = [this] (yup::Point<float> pos, yup::Point<float> screen) { showAddMenu (pos, screen); };
    canvas.onBoxMenu = [this] (const std::string& id, yup::Point<float> screen)
    {
        const auto block = shown().findBlock (yup::String (id));
        if (! block.isValid())
            return;
        // A Target with several parameters, or one of several selected: Show, Merge, Split
        const auto& sel = canvas.getSelection();
        if (prop (block, bids::type) == "Target" && ! document.isVisuals()
            && (targetParams (bedits::settingsOf (block)).size() > 1 || (sel.size() > 1 && sel.count (id) != 0)))
        {
            showTargetMenu (id, screen);
            return;
        }
        const auto read = bedits::rigBlockRead (block, shownRig());
        const auto node = ! read.empty() ? read : block.getProperty ("node").toString().toStdString();
        if ((prop (block, bids::type) == "Target" || ! read.empty() || document.isVisuals()) && onShowRigBlock && ! node.empty())
            onShowRigBlock (node, block.getProperty ("param").toString().toStdString());
        else if (const auto paired = visuals::pairedType (prop (block, bids::type)), name = prop (block, bids::name);
                 ! paired.empty() && ! name.empty() && onShowPaired)
        {
            if (! onShowPaired (paired, name))
                showBoxMenu (id, screen, "No " + yup::String (paired) + " named " + yup::String (name));
        }
        else
            showBoxMenu (id, screen);
    };
    canvas.paintBoxExtras = [this] (yup::Graphics& g, const CanvasBox& box, yup::Rectangle<float> r) { paintValues (g, box, r); };
    canvas.portHelp = [this] (const std::string& id, bool isInput, int port) -> std::pair<yup::String, yup::String>
    {
        const auto* info = bedits::infoFor (shown(), id);
        if (info == nullptr)
            return {};
        const auto& ports = isInput ? info->inputs : info->outputs;
        if (port < 0 || port >= static_cast<int> (ports.size()))
            return {};
        const auto& p = ports[static_cast<std::size_t> (port)];
        const yup::String title = yup::String (isInput ? "inlet " : "outlet ") + yup::String (port + 1) + ": " + p.name + "  ("
                                + toString (p.type) + ")";
        return { title, yup::String (bdescriptions::portText (info->type, isInput, p.name)) };
    };
}

void BindingEditor::setPanelExternal (bool external)
{
    if (external == panelExternal)
        return;
    panelExternal = external;
    if (! external)
        addAndMakeVisible (settings);
    resized();
}

void BindingEditor::setCollapsed (bool isPaletteCollapsed, bool isPanelCollapsed)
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

bool BindingEditor::setFocusKey (const std::string& id, char key)
{
    auto& model = document.getForEdit();
    if (preview != nullptr || ! focuskeys::assign (model.getTree(), model.getUndoManager(), id, key))
        return false;
    document.commit (false);  // only the editor uses it
    rebuild();
    return true;
}

void BindingEditor::focus (const std::string& id)
{
    if (document.getRevision() != shownRevision)
        rebuild();  // hidden editors don't update: the boxes may be stale
    canvas.setSelection ({ id });
    canvas.focusOn (id);
    canvas.flash ({ id });
    canvas.takeKeyboardFocus();
}

bool BindingEditor::focusNamed (const std::string& type, const std::string& name)
{
    return focusAll (visuals::blocksNamed (shown(), type, name));
}

bool BindingEditor::focusAll (const std::vector<std::string>& ids)
{
    if (ids.empty())
        return false;
    if (ids.size() == 1)
    {
        focus (ids.front());
        return true;
    }
    const std::set<std::string> all (ids.begin(), ids.end());
    highlight (all);  // rebuilds a stale canvas first
    canvas.setSelection (all);
    canvas.takeKeyboardFocus();
    return true;
}

void BindingEditor::showBoxMenu (const std::string& id, yup::Point<float> screen, const yup::String& note)
{
    const auto block = shown().findBlock (yup::String (id));
    if (! block.isValid())
        return;
    const char key = focuskeys::keyOf (block);
    menu = yup::PopupMenu::create (yup::PopupMenu::Options().withParentComponent (&canvas).withPosition (screen));
    if (note.isNotEmpty())
    {
        menu->addItem (note, 3, false);
        menu->addSeparator();
    }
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

void BindingEditor::showTargetMenu (const std::string& id, yup::Point<float> screen)
{
    constexpr int mergeItem = 1, splitItem = 2, keyItem = 3, firstShow = 100;
    const auto block = shown().findBlock (yup::String (id));
    const auto params = targetParams (bedits::settingsOf (block));
    const auto& sel = canvas.getSelection();
    const std::vector<std::string> chosenIds = sel.count (id) != 0 ? std::vector<std::string> (sel.begin(), sel.end()) : std::vector<std::string> {};
    menu = yup::PopupMenu::create (yup::PopupMenu::Options().withParentComponent (&canvas).withPosition (screen));
    for (std::size_t i = 0; i < params.size(); ++i)
        if (! params[i].node.empty())
            menu->addItem ("Show " + yup::String (edits::spokenName (shownRig(), params[i].node) + "." + params[i].param), firstShow + static_cast<int> (i));
    if (preview == nullptr)
    {
        menu->addSeparator();
        if (chosenIds.size() > 1)
        {
            const auto problem = bedits::mergeProblem (document.get(), chosenIds);
            menu->addItem (problem.empty() ? "Merge " + yup::String (static_cast<int> (chosenIds.size())) + " Targets" : "Can't merge: " + yup::String (problem),
                           mergeItem, problem.empty());
        }
        if (params.size() > 1)
            menu->addItem ("Split into " + yup::String (static_cast<int> (params.size())) + " Targets", splitItem);
        menu->addItem ("Quick-focus key...", keyItem);
    }
    menu->show ([this, id, params, chosenIds] (int chosen)
    {
        if (chosen >= firstShow && onShowRigBlock)
        {
            const auto& p = params[static_cast<std::size_t> (chosen - firstShow)];
            onShowRigBlock (p.node, p.param);
        }
        else if (chosen == mergeItem)
        {
            if (const auto kept = bedits::mergeTargets (document.getForEdit(), chosenIds); ! kept.empty())
            {
                commit();
                canvas.setSelection ({ kept });
            }
        }
        else if (chosen == splitItem)
        {
            if (const auto ids = bedits::splitTarget (document.getForEdit(), id); ! ids.empty())
            {
                commit();
                canvas.setSelection ({ ids.begin(), ids.end() });
            }
        }
        else if (chosen == keyItem && onAskFocusKey)
            onAskFocusKey (id);
    });
}

void BindingEditor::setPaneZooms (float paletteScale, float panelScale)
{
    paletteZoom = paletteScale;
    panelZoom = panelScale;
    resized();
}

void BindingEditor::arrange (int how)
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
    bedits::moveBlocks (document.getForEdit(), moves);
    document.commit (false);
    rebuild();
}

void BindingEditor::tidy()
{
    const auto& sel = canvas.getSelection();
    const std::set<std::string> only = sel.size() >= 2 ? std::set<std::string> (sel.begin(), sel.end()) : std::set<std::string> {};
    if (layout::tidyBindings (document.getForEdit(), only, &session.getModel()).empty())
        return;
    document.commit (false);
    rebuild();
}

void BindingEditor::resized()
{
    auto area = getLocalBounds();
    area.removeFromBottom (statusHeight);
    palette.setVisible (! paletteCollapsed);
    if (! paletteCollapsed)
        zoom::setBounds (palette, area.removeFromLeft (std::round (palette.getPreferredWidth() * paletteZoom)), paletteZoom);
    paletteTab.layout (area);
    panelTab.setVisible (! panelExternal);
    if (! panelExternal)
    {
        settings.setVisible (! panelCollapsed);
        if (! panelCollapsed)
            zoom::setBounds (settings, area.removeFromRight (std::round (240.0f * panelZoom)), panelZoom);
        panelTab.layout (area);
    }
    canvas.setBounds (area);
    if (shownRevision < 0)
        rebuild();
}

void BindingEditor::paint (yup::Graphics& g)
{
    g.setFillColor (paper);
    g.fillAll();
    const auto status = getLocalBounds().removeFromBottom (statusHeight);
    g.setStrokeColor (ink);
    g.setStrokeWidth (1.0f);
    g.strokeLine (0.0f, status.getY() + 0.5f, getWidth(), status.getY() + 0.5f);

    const auto font = yup::ApplicationTheme::getGlobalTheme()->getDefaultMonospaceFont().withHeight (11.0f);
    const auto error = document.getError();
    yup::String message;
    yup::Color colour = dim;
    if (! error.empty())
        message = yup::String (error), colour = red;
    else if (learning)
        message = "LEARN: move a gamepad control to add its source, or click a parameter in the Rig view to add a target", colour = blue;
    else if (! unresolved.empty())
        message = yup::String (static_cast<int> (unresolved.size())) + (document.isVisuals() ? " block(s) red: what they read isn't there" : " block(s) red: target not in the rig, or MIDI device not on; they do nothing"), colour = red;
    else
        message = yup::String ("drag blocks from the palette; outlet -> inlet to wire; right-click for Add") + (document.isVisuals() ? "" : "; hold Option to learn");
    g.setFillColor (colour);
    tubarig::text::fillLine (g, message, font, status.reduced (8.0f, 0.0f), yup::Justification::centerLeft);
}

void BindingEditor::commit()
{
    document.commit();
    rebuild();
}

void BindingEditor::rebuild()
{
    const bool first = shownRevision < 0;
    shownRevision = document.getRevision();
    shownRigRevision = session.getRevision();
    shownTargetNames = targetNames();

    const auto& model = shown();
    std::vector<CanvasBox> boxes;
    std::vector<CanvasCord> cords;
    const auto& tree = model.getTree();
    for (int i = 0; i < tree.getNumChildren(); ++i)
    {
        const auto c = tree.getChild (i);
        if (c.getType() == bids::Block)
        {
            CanvasBox b;
            b.id = prop (c, bids::id);
            const auto* info = bedits::infoForType (prop (c, bids::type));
            b.label = yup::String (prop (c, bids::type));
            b.variant = yup::String (bedits::summary (c, &shownRig()));
            b.pos = { static_cast<float> (static_cast<double> (c.getProperty (bids::x))), static_cast<float> (static_cast<double> (c.getProperty (bids::y))) };
            b.numInputs = info != nullptr ? static_cast<int> (info->inputs.size()) : 0;
            b.numOutputs = info != nullptr ? static_cast<int> (info->outputs.size()) : 0;
            b.key = focuskeys::keyOf (c);
            b.error = std::find (unresolved.begin(), unresolved.end(), b.id) != unresolved.end();
            boxes.push_back (std::move (b));
        }
        else if (c.getType() == bids::Wire)
        {
            const auto from = prop (c, bids::from);
            const int fromPort = static_cast<int> (c.getProperty (bids::fromPort));
            cords.push_back ({ from, fromPort, prop (c, bids::to), static_cast<int> (c.getProperty (bids::toPort)),
                               styleFor (bedits::outputType (model, from, fromPort)) });
        }
    }
    canvas.setContent (std::move (boxes), std::move (cords));
    if ((first && centreFirst) || (centrePending && canvas.getWidth() > 0.0f))
    {
        canvas.centreOnBoxes();
        centrePending = false;
    }
}

void BindingEditor::setPreview (const BindingModel* candidate, std::set<std::string> marked, const RigModel* candidateRig)
{
    const bool entering = preview == nullptr && candidate != nullptr;
    preview = candidate;
    previewRig = candidate != nullptr ? candidateRig : nullptr;
    canvas.setReadOnly (candidate != nullptr);
    canvas.setMarked (candidate != nullptr ? std::move (marked) : std::set<std::string> {});
    if (entering)
        canvas.clearSelection();
    rebuild();
    repaint();
}

std::vector<yup::String> BindingEditor::targetNames() const
{
    std::vector<yup::String> names;
    const auto& tree = shown().getTree();
    for (int i = 0; i < tree.getNumChildren(); ++i)
        if (const auto node = prop (tree.getChild (i), yup::Identifier ("node")); ! node.empty())
            names.push_back (yup::String (prop (tree.getChild (i), yup::Identifier ("also")).empty() ? edits::spokenName (shownRig(), node)
                                                                                                     : bedits::summary (tree.getChild (i), &shownRig())));
    return names;
}

void BindingEditor::updateHover (bool allowed)
{
    const auto id = allowed ? canvas.getPointedBox() : std::string();
    const auto block = id.empty() ? yup::DataTree() : shown().findBlock (yup::String (id));
    canvasHelp = block.isValid() ? prop (block, bids::type) : std::string();
    showHelp();
}

void BindingEditor::showHelp()
{
    const auto& help = paletteHelp.empty() ? canvasHelp : paletteHelp;
    if (help == shownHelp)
        return;
    shownHelp = help;
    settings.showPaletteHelp (help);
    if (onPaletteHelp)
        onPaletteHelp (! help.empty());
}

void BindingEditor::update (bool live)
{
    auto nowUnresolved = document.getUnresolved();
    if (document.getRevision() != shownRevision || nowUnresolved != unresolved || (centrePending && canvas.getWidth() > 0.0f))
    {
        unresolved = std::move (nowUnresolved);
        rebuild();
        repaint();
    }
    // A Rig block named (or renamed, or undone): the Targets that drive it read differently
    if (session.getRevision() != shownRigRevision)
    {
        shownRigRevision = session.getRevision();
        if (targetNames() != shownTargetNames)
        {
            rebuild();
            repaint();
        }
    }
    // The number boxes repaint when a value moves (or a square's blink starts or ends)
    auto nowValues = document.getValues();
    const auto sameSignals = [] (const std::vector<Signal>& a, const std::vector<Signal>& b)
    {
        return std::equal (a.begin(), a.end(), b.begin(), b.end(), [] (const Signal& x, const Signal& y) { return x.x == y.x && x.y == y.y; });
    };
    bool changed = live || nowValues.size() != values.size();
    for (auto a = nowValues.begin(), b = values.begin(); ! changed && a != nowValues.end(); ++a, ++b)
        changed = a->first != b->first || ! sameSignals (a->second, b->second);
    values = std::move (nowValues);
    // A changed edge count means the value went on since the last frame: hold its square lit.
    // A count back at 0 is a recompile (counts restart), not a pulse.
    const double now = yup::Time::getMillisecondCounterHiRes();
    const auto edges = document.getEdges();
    for (const auto& [id, counts] : edges)
    {
        auto& b = blinks[id];
        b.resize (counts.size());
        for (std::size_t k = 0; k < counts.size(); ++k)
        {
            if (counts[k] != b[k].edges && counts[k] != 0)
                b[k].litUntil = now + blinkHoldMs;
            b[k].edges = counts[k];
        }
    }
    for (auto it = blinks.begin(); it != blinks.end();)
        it = edges.count (it->first) != 0 ? std::next (it) : blinks.erase (it);
    bool lit = false;
    for (const auto& [id, bs] : blinks)
        for (const auto& b : bs)
            lit = lit || b.litUntil > now;
    const auto& sel = canvas.getSelection();
    settings.show (sel.size() == 1 && preview == nullptr ? *sel.begin() : std::string());
    if (sel.size() == 1)
        if (const auto it = values.find (*sel.begin()); it != values.end())
            settings.showValues (it->second);
    if (changed || lit || wasLit)
        canvas.repaint();
    wasLit = lit;
}

// The tidy layout leaves room for these (layout readoutWidth, engine/graph/LayoutModels.cpp):
// change the sizes in both places
void BindingEditor::paintValues (yup::Graphics& g, const CanvasBox& box, yup::Rectangle<float> r)
{
    const auto it = values.find (box.id);
    const auto* info = bedits::infoFor (document.get(), box.id);
    if (preview != nullptr || it == values.end() || info == nullptr)
        return;
    const float z = canvas.getZoom();
    const auto font = yup::ApplicationTheme::getGlobalTheme()->getDefaultMonospaceFont().withHeight (10.0f * z);
    const auto& ports = info->outputs.empty() ? info->inputs : info->outputs;
    const auto blink = blinks.find (box.id);
    const double now = yup::Time::getMillisecondCounterHiRes();
    float x = r.getRight() + 5.0f * z;
    const float h = 14.0f * z, y = r.getCenterY() - h * 0.5f;
    // A non-PD biome: readouts get a paper backing, as cords may run beneath them (PD unchanged)
    const bool opaque = biome::active() != biome::Id::pd;
    for (std::size_t k = 0; k < it->second.size() && k < ports.size(); ++k)
    {
        const auto v = it->second[k];
        const auto type = ports[k].type;
        if (type == PortType::look)
            continue;  // the bell's preview shows it
        if (type == PortType::gate || type == PortType::trigger)
        {
            const yup::Rectangle<float> t (x, y, h, h);
            if (opaque)
            {
                g.setFillColor (biome::colors().paper);
                g.fillRect (t);
            }
            g.setStrokeColor (ink);
            g.setStrokeWidth (1.0f);
            g.strokeRect (t);
            const bool held = blink != blinks.end() && k < blink->second.size() && now < blink->second[k].litUntil;
            if (v.on() || held)
            {
                g.setFillColor (ink);
                g.fillRect (t.reduced (3.0f * z));
            }
            x += h + 3.0f * z;
            continue;
        }
        yup::String text;
        if (type == PortType::index)
            text = yup::String (v.index());
        else if (type == PortType::vec2)
            text = yup::String (v.x, 2) + " " + yup::String (v.y, 2);
        else
            text = yup::String (v.x, 2);
        const float w = (static_cast<float> (text.length()) * 10.0f * 0.6f + 8.0f) * z;
        const yup::Rectangle<float> t (x, y, w, h);
        if (opaque)
        {
            g.setFillColor (biome::colors().paper);
            g.fillRect (t);
        }
        g.setStrokeColor (dim);
        g.setStrokeWidth (1.0f);
        g.strokeRect (t);
        g.setFillColor (ink);
        g.fillFittedText (text, font, t.reduced (3.0f * z, 0.0f), yup::Justification::centerLeft);
        x += w + 3.0f * z;
    }
}

bool BindingEditor::handleKey (const yup::KeyPress& key)
{
    const auto mods = key.getModifiers();
    if (! mods.isCommandDown())
        return false;
    if (preview != nullptr && key.getKey() != yup::KeyPress::textAKey && key.getKey() != yup::KeyPress::textCKey)
        return true;  // read-only: nothing that edits
    auto& model = document.getForEdit();
    const int k = key.getKey();
    if (mods.isShiftDown() && mods.isAltDown() && (k == yup::KeyPress::textHKey || k == yup::KeyPress::textVKey))
        arrange (k == yup::KeyPress::textHKey ? 1 : 2);
    else if (k == yup::KeyPress::textYKey)
        mods.isShiftDown() ? tidy() : arrange (0);
    else if (k == yup::KeyPress::textZKey)
    {
        if (mods.isShiftDown() ? model.getUndoManager().redo() : model.getUndoManager().undo())
            commit();
    }
    else if (k == yup::KeyPress::textCKey || k == yup::KeyPress::textXKey)
    {
        const auto& sel = canvas.getSelection();
        if (sel.empty())
            return true;
        const std::vector<std::string> chosen (sel.begin(), sel.end());
        clipboard = bedits::copyBlocks (shown(), chosen);
        yup::SystemClipboard::copyTextToClipboard (canvas.getSelectionText());
        pastes = 0;
        if (k == yup::KeyPress::textXKey)
        {
            canvas.clearSelection();
            bedits::deleteBlocks (model, chosen);
            commit();
        }
    }
    else if (k == yup::KeyPress::textVKey)
    {
        if (clipboard.empty())
            return true;
        const float d = 20.0f * static_cast<float> (++pastes);
        const auto added = bedits::pasteBlocks (model, clipboard, d, d);
        commit();
        canvas.setSelection ({ added.begin(), added.end() });
    }
    else if (k == yup::KeyPress::textKKey)
    {
        if (const auto& sel = canvas.getSelection(); sel.size() == 1 && onAskFocusKey)
            onAskFocusKey (*sel.begin());
    }
    else if (k == yup::KeyPress::textAKey)
    {
        std::set<std::string> all;
        for (const auto& b : canvas.getBoxes())
            all.insert (b.id);
        canvas.setSelection (std::move (all));
    }
    else
        return false;
    return true;
}

namespace
{
constexpr int tidyItem = 1000000;  // above every Add item
} // namespace

void BindingEditor::showAddMenu (yup::Point<float> canvasPos, yup::Point<float> screen)
{
    // One submenu per group, as the palette (a block with no group would go in the menu itself)
    std::vector<std::string> types;
    for (const auto& e : document.getTypes())
        types.push_back (e.type);
    menu = yup::PopupMenu::create (yup::PopupMenu::Options().withParentComponent (&canvas).withPosition (screen));
    menu->addItem ("Tidy layout", tidyItem);
    menu->addSeparator();
    std::vector<std::pair<std::string, yup::PopupMenu::Ptr>> groups;
    for (std::size_t i = 0; i < types.size(); ++i)
    {
        const std::string group = bedits::infoForType (types[i])->group;
        if (group.empty())
        {
            menu->addItem ("Add " + yup::String (types[i]), static_cast<int> (i) + 1);
            continue;
        }
        auto it = std::find_if (groups.begin(), groups.end(), [&] (const auto& g) { return g.first == group; });
        if (it == groups.end())
            it = groups.insert (groups.end(), { group, yup::PopupMenu::create() });
        it->second->addItem ("Add " + yup::String (types[i]), static_cast<int> (i) + 1);
    }
    for (auto& [name, sub] : groups)
        menu->addSubMenu (yup::String (name), sub);
    menu->show ([this, types, canvasPos] (int chosen)
    {
        if (chosen == tidyItem)
            return tidy();
        if (chosen > 0)
            add (types[static_cast<std::size_t> (chosen - 1)], { std::round (canvasPos.getX()), std::round (canvasPos.getY()) }, {});
    });
}

std::string BindingEditor::add (const std::string& type, yup::Point<float> at, const std::vector<std::pair<std::string, yup::var>>& blockSettings, bool learnt)
{
    auto& model = document.getForEdit();
    if (bedits::infoForType (type) == nullptr)
        return {};
    const auto id = bedits::uniqueId (model, type);
    model.getUndoManager().beginNewTransaction ("Add " + yup::String (type));  // one undo step with its settings
    model.addBlock (yup::String (id), yup::String (type), at.getX(), at.getY());
    for (const auto& [key, value] : blockSettings)
        model.set (yup::String (id), yup::String (key), value);
    model.getUndoManager().beginNewTransaction();
    commit();
    canvas.setSelection ({ id });
    if (learnt)
        highlight ({ id });  // Learn (e.g. in Split view) may drop it outside the visible part
    return id;
}

void BindingEditor::highlight (const std::set<std::string>& ids)
{
    if (document.getRevision() != shownRevision)
        rebuild();  // hidden editors don't update: the boxes may be stale
    if (canvas.isShowing())
        canvas.reveal (ids);
    canvas.flash (ids);
}

//==============================================================================
void BindingEditor::setLearning (bool shouldLearn)
{
    learning = shouldLearn;
    midiFirstValue.clear();
    midiLearnt.clear();
    waitForRest = true;  // a control already held when learning starts isn't learnt
    repaint();
}

yup::Point<float> BindingEditor::learnSpot (bool source) const
{
    const auto& boxes = canvas.getBoxes();
    float left = 0.0f, top = 0.0f, bottom = 0.0f;
    for (std::size_t i = 0; i < boxes.size(); ++i)
    {
        const auto b = canvas.boxBounds (boxes[i]);
        left = i == 0 ? b.getX() : std::min (left, b.getX());
        top = i == 0 ? b.getY() : std::min (top, b.getY());
        bottom = i == 0 ? b.getBottom() : std::max (bottom, b.getBottom());
    }
    // Sources along the top, targets along the bottom, at the first free spot
    const float y = boxes.empty() ? (source ? 0.0f : 200.0f) : (source ? top : bottom + 60.0f);
    const float spotHeight = canvas.getBoxHeight();
    for (float x = left;; x += 30.0f)
    {
        const yup::Rectangle<float> spot (x, y, 160.0f, spotHeight);
        if (std::none_of (boxes.begin(), boxes.end(), [&] (const CanvasBox& b) { return canvas.boxBounds (b).enlarged (10.0f).intersects (spot); }))
            return { x, y };
    }
}

void BindingEditor::learnFromGamepad (const ControllerState& pad)
{
    if (! learning)
        return;
    if (waitForRest)
    {
        waitForRest = ! atRest (pad);
        return;
    }

    yup::String what;
    const auto dpadMask = (1u << static_cast<unsigned> (GamepadButton::dpadUp)) | (1u << static_cast<unsigned> (GamepadButton::dpadDown))
                        | (1u << static_cast<unsigned> (GamepadButton::dpadLeft)) | (1u << static_cast<unsigned> (GamepadButton::dpadRight));
    if ((pad.buttons & dpadMask) != 0)
    {
        add ("DPad", learnSpot (true), {}, true);
        what = "D-pad";
    }
    else if (pad.buttons != 0)
    {
        for (int b = 0; b < ControllerState::numButtons; ++b)
            if (pad.button (static_cast<GamepadButton> (b)))
                if (const char* name = buttonName (static_cast<GamepadButton> (b)))
                {
                    add ("Button", learnSpot (true), { { "button", yup::String (name) } }, true);
                    what = yup::String ("button ") + name;
                    break;
                }
    }
    else
    {
        for (const bool right : { false, true })
        {
            const float x = pad.axis (right ? GamepadAxis::rightX : GamepadAxis::leftX), y = pad.axis (right ? GamepadAxis::rightY : GamepadAxis::leftY);
            if (std::hypot (x, y) > 0.6f && what.isEmpty())
            {
                add ("Stick", learnSpot (true), { { "side", right ? "right" : "left" } }, true);
                what = right ? "right stick" : "left stick";
            }
            if (pad.axis (right ? GamepadAxis::rightTrigger : GamepadAxis::leftTrigger) > 0.5f && what.isEmpty())
            {
                add ("AnalogTrigger", learnSpot (true), { { "side", right ? "right" : "left" } }, true);
                what = right ? "right trigger" : "left trigger";
            }
        }
    }
    if (what.isNotEmpty())
    {
        waitForRest = true;
        if (onLearned)
            onLearned ("learned " + what);
    }
}

void BindingEditor::learnFromMidi (const IoDevice& device, const MidiInEvent& e)
{
    if (! learning || e.size == 0 || e.status < 0x80 || e.status >= 0xf0)
        return;
    const int type = e.status & 0xf0, ch = e.status & 0x0f;
    const int d1 = e.data1 & 0x7f, d2 = e.data2 & 0x7f;
    const auto key = [&] (const char* what, int number) { return device.identifier + "/" + what + "/" + std::to_string (ch) + "/" + std::to_string (number); };
    const auto channel = yup::String ("ch") + yup::String (ch + 1);

    std::string blockType, learntKey;
    std::vector<std::pair<const char*, yup::var>> extra;
    yup::String what;
    if (type == 0x90 && d2 > 0)
    {
        blockType = "MidiNote", learntKey = key ("note", d1);
        extra = { { "note", d1 } };
        what = yup::String ("note ") + midiNoteName (d1);
    }
    else if (type == 0xb0)
    {
        // Moved, not just touched: a second, different value
        const auto k = key ("cc", d1);
        const auto first = midiFirstValue.find (k);
        if (first == midiFirstValue.end())
        {
            midiFirstValue[k] = d2;
            return;
        }
        if (first->second == d2)
            return;
        blockType = "MidiCC", learntKey = k;
        extra = { { "cc", d1 } };
        what = yup::String ("CC ") + yup::String (d1);
    }
    else if (type == 0xe0 && std::abs ((d1 | (d2 << 7)) - 8192) > 2048)
        blockType = "MidiBend", learntKey = key ("bend", 0), what = "pitch bend";
    else if (type == 0xc0)
        blockType = "MidiProgram", learntKey = key ("program", 0), what = "program change";
    else if (type == 0xd0 && d1 > 32)
        blockType = "MidiPressure", learntKey = key ("pressure", 0), what = "pressure";
    else if (type == 0xa0 && d2 > 32)
    {
        blockType = "MidiPressure", learntKey = key ("poly", d1);
        extra = { { "source", "poly" }, { "note", d1 } };
        what = yup::String ("poly pressure ") + midiNoteName (d1);
    }
    if (blockType.empty() || ! midiLearnt.insert (learntKey).second)
        return;

    std::vector<std::pair<std::string, yup::var>> blockSettings { { "device", yup::String (device.name) }, { "device_id", yup::String (device.identifier) },
                                                                  { "channel", channel } };
    for (const auto& [k, v] : extra)
        blockSettings.push_back ({ k, v });
    add (blockType, learnSpot (true), blockSettings, true);
    if (onLearned)
        onLearned ("learned " + yup::String (device.name) + " " + channel + " " + what);
}

void BindingEditor::learnTarget (const std::string& node, const std::string& param)
{
    const auto rigNode = session.getModel().findNode (yup::String (node));
    add ("Target", learnSpot (false), { { "node", yup::String (node) }, { "param", yup::String (param) }, { "mode", "normalized" },
                                        { "node_type", rigNode.isValid() ? rigNode.getProperty (ids::type) : yup::var ("") } }, true);
    if (onLearned)
        onLearned (yup::String ("learned ") + node + "." + param);
}

} // namespace tubarig
