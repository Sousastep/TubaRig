// SPDX-License-Identifier: GPL-2.0-or-later
#include "RigEditor.h"

#include "engine/graph/RigEdits.h"

#include <cmath>

namespace tubarig
{

namespace
{
const yup::Color ink (0xff000000), red (0xffd02020), paper (0xffffffff);

float meterFill (float peak) noexcept
{
    const float db = peak > 1.0e-6f ? 20.0f * std::log10 (peak) : -120.0f;
    return std::clamp ((db + 60.0f) / 60.0f, 0.0f, 1.0f);
}

std::string prop (const yup::DataTree& t, const yup::Identifier& p) { return t.getProperty (p).toString().toStdString(); }
} // namespace

//==============================================================================
/** Block types, one per row; drag one onto the canvas. */
class RigEditor::Palette final : public yup::Component
{
public:
    explicit Palette (RigEditor& o)
        : owner (o)
    {
        for (const auto& e : blockCatalog())
            if (types.empty() || types.back() != e.type)
                types.push_back (e.type);
    }

    void paint (yup::Graphics& g) override
    {
        g.setFillColor (paper);
        g.fillAll();
        const auto font = yup::ApplicationTheme::getGlobalTheme()->getDefaultMonospaceFont().withHeight (12.0f);
        g.setFillColor (ink);
        g.fillFittedText ("blocks", font, { 8.0f, 4.0f, getWidth() - 16.0f, rowHeight }, yup::Justification::centerLeft);
        for (std::size_t i = 0; i < types.size(); ++i)
        {
            const auto r = rowBounds (static_cast<int> (i));
            g.setStrokeColor (ink);
            g.setStrokeWidth (1.0f);
            g.strokeRect (r.reduced (0.5f));
            g.fillFittedText (yup::String (types[i]), font, r.reduced (6.0f, 0.0f), yup::Justification::centerLeft);
        }
        g.setStrokeColor (ink);
        g.strokeLine (getWidth() - 0.5f, 0.0f, getWidth() - 0.5f, getHeight());
    }

    void mouseDown (const yup::MouseEvent& e) override
    {
        dragging = -1;
        for (std::size_t i = 0; i < types.size(); ++i)
            if (rowBounds (static_cast<int> (i)).contains (e.getPosition()))
                dragging = static_cast<int> (i);
    }

    void mouseDrag (const yup::MouseEvent& e) override
    {
        if (dragging < 0)
            return;
        auto& cv = owner.canvas;
        const auto p = cv.getLocalPoint (this, e.getPosition());
        if (cv.getLocalBounds().contains (p))
            cv.setDropPreview (yup::String (types[static_cast<std::size_t> (dragging)]), p);
        else
            cv.setDropPreview (std::nullopt, p);
    }

    void mouseUp (const yup::MouseEvent& e) override
    {
        if (dragging < 0)
            return;
        auto& cv = owner.canvas;
        const auto p = cv.getLocalPoint (this, e.getPosition());
        cv.setDropPreview (std::nullopt, p);
        if (cv.getLocalBounds().contains (p))
            owner.dropFromPalette (types[static_cast<std::size_t> (dragging)], p);
        dragging = -1;
    }

private:
    static constexpr float rowHeight = 22.0f;

    yup::Rectangle<float> rowBounds (int i) const
    {
        return { 8.0f, 30.0f + static_cast<float> (i) * (rowHeight + 6.0f), getWidth() - 16.0f, rowHeight };
    }

    RigEditor& owner;
    std::vector<std::string> types;
    int dragging = -1;
};

//==============================================================================
RigEditor::RigEditor (RigSession& s, Engine& e, MeterBank& m)
    : session (s)
    , meters (m)
    , inspector (s, e)
    , palette (std::make_unique<Palette> (*this))
{
    addAndMakeVisible (*palette);
    addAndMakeVisible (canvas);
    addAndMakeVisible (inspector);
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
        for (const auto& [id, pos] : moved)
            edits::moveBlock (session.getModelForEdit(), id, pos.getX(), pos.getY());
        session.commit (false);  // positions don't change the sound
        shownRevision = session.getRevision();
    };
    canvas.onDroppedOnCord = [this] (const std::string& id, int cord)
    {
        if (edits::insertOnCord (session.getModelForEdit(), id, cord))
            commit();
    };
    canvas.onDelete = [this] (const std::vector<std::string>& ids)
    {
        edits::deleteBlocks (session.getModelForEdit(), ids);
        commit();
    };
    canvas.onVariantClicked = [this] (const std::string& id, yup::Rectangle<float> area) { showVariantMenu (id, area); };
    canvas.onBackgroundMenu = [this] (yup::Point<float> pos, yup::Point<float> screen) { showAddMenu (pos, screen); };
    canvas.paintBoxExtras = [this] (yup::Graphics& g, const CanvasBox& box, yup::Rectangle<float> r) { paintMeters (g, box, r); };
}

RigEditor::~RigEditor() = default;

void RigEditor::resized()
{
    auto area = getLocalBounds();
    palette->setBounds (area.removeFromLeft (120.0f));
    inspector.setBounds (area.removeFromRight (240.0f));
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
    const auto& tree = session.getModel().getTree();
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
            b.variant = yup::String (entry != nullptr ? entry->variant : prop (c, ids::variant));
            b.hasVariants = variantsOf (type).size() > 1;
            b.pos = { static_cast<float> (static_cast<double> (c.getProperty (ids::x))), static_cast<float> (static_cast<double> (c.getProperty (ids::y))) };
            b.numInputs = entry != nullptr ? entry->numInputs : 1;
            b.numOutputs = entry != nullptr ? entry->numOutputs : 1;
            boxes.push_back (std::move (b));
        }
        else if (c.getType() == ids::Cord)
        {
            cords.push_back ({ prop (c, ids::from), static_cast<int> (c.getProperty (ids::fromPort)),
                               prop (c, ids::to), static_cast<int> (c.getProperty (ids::toPort)), true });
        }
    }
    canvas.setContent (std::move (boxes), std::move (cords));
    if (first)
        canvas.centreOnBoxes();
}

void RigEditor::update()
{
    if (session.getRevision() != shownRevision)
        rebuild();
    const auto& sel = canvas.getSelection();
    inspector.show (sel.size() == 1 ? *sel.begin() : std::string());
    canvas.repaint();
}

void RigEditor::undo()
{
    if (session.getModelForEdit().getUndoManager().undo())
        commit();
}

void RigEditor::redo()
{
    if (session.getModelForEdit().getUndoManager().redo())
        commit();
}

bool RigEditor::handleKey (const yup::KeyPress& key)
{
    const auto mods = key.getModifiers();
    if (! mods.isCommandDown())
        return false;
    const int k = key.getKey();
    if (k == yup::KeyPress::textZKey)
        mods.isShiftDown() ? redo() : undo();
    else if (k == yup::KeyPress::textYKey)
        redo();
    else if (k == yup::KeyPress::textCKey || k == yup::KeyPress::textXKey)
    {
        const auto& sel = canvas.getSelection();
        if (sel.empty())
            return true;
        const std::vector<std::string> chosen (sel.begin(), sel.end());
        clipboard = edits::copyBlocks (session.getModel(), chosen);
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
    else if (k == yup::KeyPress::textAKey)
    {
        std::set<std::string> all;
        const auto& tree = session.getModel().getTree();
        for (int i = 0; i < tree.getNumChildren(); ++i)
            if (tree.getChild (i).getType() == ids::Node)
                all.insert (prop (tree.getChild (i), ids::id));
        canvas.setSelection (std::move (all));
    }
    else
        return false;
    return true;
}

void RigEditor::paintMeters (yup::Graphics& g, const CanvasBox& box, yup::Rectangle<float> r)
{
    const auto* m = meters.find (box.id);
    if (m == nullptr)
        return;
    const float z = canvas.getZoom();
    const float w = 3.0f * z, gap = 3.0f * z;
    float x = r.getRight() + gap;
    for (const float v : { m->inPeak, m->outPeak })
    {
        const float h = r.getHeight() * meterFill (v);
        g.setFillColor (m->clipped ? red : ink);
        g.fillRect (x, r.getBottom() - h, w, h);
        x += w + 1.0f;
    }
}

void RigEditor::dropFromPalette (const std::string& type, yup::Point<float> canvasScreen)
{
    auto& model = session.getModelForEdit();
    const auto* entry = findCatalogEntry (type, {});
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

    if (const int cord = canvas.cordAt (canvasScreen); cord >= 0 && ! id.empty())
        edits::insertOnCord (model, id, cord);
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

void RigEditor::showAddMenu (yup::Point<float> canvasPos, yup::Point<float> screen)
{
    std::vector<std::string> types;
    for (const auto& e : blockCatalog())
        if (types.empty() || types.back() != e.type)
            types.push_back (e.type);

    menu = yup::PopupMenu::create (yup::PopupMenu::Options().withParentComponent (&canvas).withPosition (screen));
    for (std::size_t i = 0; i < types.size(); ++i)
        menu->addItem ("Add " + yup::String (types[i]), static_cast<int> (i) + 1);
    menu->show ([this, types, canvasPos] (int chosen)
    {
        if (chosen <= 0)
            return;
        edits::addBlock (session.getModelForEdit(), types[static_cast<std::size_t> (chosen - 1)], {}, std::round (canvasPos.getX()), std::round (canvasPos.getY()));
        commit();
    });
}

} // namespace tubarig
