// SPDX-License-Identifier: GPL-2.0-or-later
#include "Inspector.h"

#include "engine/graph/RigEdits.h"

#include <cmath>

namespace tubarig
{

namespace
{
const yup::Color ink (0xff000000), paper (0xffffffff), fill (0xffd8d8d8), dim (0xff808080);
constexpr float rowHeight = 20.0f, headerHeight = 44.0f, labelWidth = 92.0f;

std::string prop (const yup::DataTree& t, const yup::Identifier& p) { return t.getProperty (p).toString().toStdString(); }

float toNorm (const ParamSpec& s, float v)
{
    if (s.max <= s.min)
        return 0.0f;
    if (s.taper == Taper::logarithmic && s.min > 0.0f)
        return std::log (v / s.min) / std::log (s.max / s.min);
    return (v - s.min) / (s.max - s.min);
}

float fromNorm (const ParamSpec& s, float t)
{
    t = std::clamp (t, 0.0f, 1.0f);
    switch (s.taper)
    {
        case Taper::logarithmic: return s.min > 0.0f ? s.min * std::pow (s.max / s.min, t) : s.min + t * (s.max - s.min);
        case Taper::integer: return std::round (s.min + t * (s.max - s.min));
        case Taper::toggle: return t >= 0.5f ? s.max : s.min;
        case Taper::linear:
        case Taper::decibels: break;
    }
    return s.min + t * (s.max - s.min);
}

yup::String format (const ParamSpec& s, float v)
{
    if (s.taper == Taper::toggle)
        return v >= 0.5f ? "on" : "off";
    const float a = std::abs (v);
    const int decimals = s.taper == Taper::integer || a >= 100.0f ? 0 : (a >= 10.0f ? 1 : 2);
    return yup::String (v, decimals) + (*s.unit != 0 ? " " + yup::String (s.unit) : yup::String());
}
} // namespace

Inspector::Inspector (RigSession& s, Engine& e)
    : session (s)
    , engine (e)
{
}

void Inspector::show (const std::string& blockId)
{
    if (blockId != id)
    {
        id = blockId;
        scroll = 0.0f;
        dragRow = -1;
        repaint();
    }
    else if (session.getRevision() != shownRevision)
    {
        repaint();
    }
    shownRevision = session.getRevision();
}

const std::vector<ParamSpec>* Inspector::specs() const
{
    const auto node = session.getModel().findNode (yup::String (id));
    if (! node.isValid())
        return nullptr;
    const auto* entry = findCatalogEntry (prop (node, ids::type), prop (node, ids::variant));
    return entry != nullptr ? &entry->params : nullptr;
}

float Inspector::valueOf (const ParamSpec& spec) const
{
    const auto node = session.getModel().findNode (yup::String (id));
    const auto p = node.findChild ([&] (const yup::DataTree& c)
    {
        return c.getType() == ids::Param && c.getProperty (ids::id).toString() == spec.id;
    });
    return p.isValid() ? static_cast<float> (static_cast<double> (p.getProperty (ids::value))) : spec.def;
}

void Inspector::write (const ParamSpec& spec, float value, bool newTransaction)
{
    edits::setParam (session.getModelForEdit(), id, spec.id, value, newTransaction);
    // Sound now; the commit on mouse-up recompiles (reusing this node) and saves
    if (engine.isPowered())
        for (const auto& n : engine.getNodes())
            if (n.id == id)
                if (const int i = n.node->findParam (spec.id); i >= 0)
                    n.node->setParam (i, value);
    repaint();
}

yup::Rectangle<float> Inspector::rowBounds (int row) const
{
    return { 0.0f, headerHeight + static_cast<float> (row) * rowHeight - scroll, getWidth(), rowHeight };
}

int Inspector::rowAt (yup::Point<float> p) const
{
    const auto* s = specs();
    if (s == nullptr || p.getY() < headerHeight)
        return -1;
    const int row = static_cast<int> ((p.getY() - headerHeight + scroll) / rowHeight);
    return row >= 0 && row < static_cast<int> (s->size()) ? row : -1;
}

void Inspector::paint (yup::Graphics& g)
{
    g.setFillColor (paper);
    g.fillAll();
    g.setStrokeColor (ink);
    g.setStrokeWidth (1.0f);
    g.strokeLine (0.5f, 0.0f, 0.5f, getHeight());

    const auto font = yup::ApplicationTheme::getGlobalTheme()->getDefaultMonospaceFont().withHeight (11.0f);
    const auto* s = specs();
    g.setFillColor (ink);
    if (s == nullptr)
    {
        g.fillFittedText ("select one block", font, { 10.0f, 6.0f, getWidth() - 20.0f, 18.0f }, yup::Justification::centerLeft);
        return;
    }

    const auto node = session.getModel().findNode (yup::String (id));
    g.fillFittedText (yup::String (id), font.withHeight (12.0f), { 10.0f, 4.0f, getWidth() - 20.0f, 18.0f }, yup::Justification::centerLeft);
    g.setFillColor (dim);
    g.fillFittedText (yup::String (prop (node, ids::type) + " " + prop (node, ids::variant)), font, { 10.0f, 22.0f, getWidth() - 20.0f, 16.0f },
                      yup::Justification::centerLeft);

    for (std::size_t i = 0; i < s->size(); ++i)
    {
        const auto r = rowBounds (static_cast<int> (i));
        if (r.getBottom() < headerHeight || r.getY() > getHeight())
            continue;
        const auto& spec = (*s)[i];
        const float v = valueOf (spec);

        g.setFillColor (ink);
        g.fillFittedText (yup::String (spec.name), font, { 10.0f, r.getY(), labelWidth - 12.0f, rowHeight }, yup::Justification::centerLeft);

        auto bar = yup::Rectangle<float> (labelWidth, r.getY() + 3.0f, getWidth() - labelWidth - 10.0f, rowHeight - 6.0f);
        if (spec.taper == Taper::toggle)
            bar = bar.withWidth (rowHeight - 6.0f);
        const float t = std::clamp (toNorm (spec, v), 0.0f, 1.0f);
        g.setFillColor (fill);
        if (spec.taper == Taper::toggle)
        {
            if (v >= 0.5f)
            {
                g.setStrokeColor (ink);
                g.strokeLine (bar.getX() + 2.0f, bar.getY() + 2.0f, bar.getRight() - 2.0f, bar.getBottom() - 2.0f);
                g.strokeLine (bar.getRight() - 2.0f, bar.getY() + 2.0f, bar.getX() + 2.0f, bar.getBottom() - 2.0f);
            }
        }
        else
        {
            g.fillRect (bar.withWidth (bar.getWidth() * t));
            g.setStrokeColor (ink);
            g.strokeLine (bar.getX() + bar.getWidth() * t, bar.getY(), bar.getX() + bar.getWidth() * t, bar.getBottom());
            g.setFillColor (static_cast<int> (i) == dragRow ? ink : (std::abs (v - spec.def) > 1.0e-6f ? ink : dim));
            g.fillFittedText (format (spec, v), font, bar.reduced (4.0f, 0.0f), yup::Justification::centerRight);
        }
        g.setStrokeColor (ink);
        g.strokeRect (bar);
    }
}

void Inspector::mouseDown (const yup::MouseEvent& e)
{
    dragRow = rowAt (e.getPosition());
    dragged = false;
    const auto* s = specs();
    if (dragRow < 0 || s == nullptr)
        return;
    const auto& spec = (*s)[static_cast<std::size_t> (dragRow)];
    if (spec.taper == Taper::toggle)
    {
        write (spec, valueOf (spec) >= 0.5f ? spec.min : spec.max, true);
        session.commit();
        dragRow = -1;
        if (onCommitted)
            onCommitted();
        return;
    }
    dragStartX = e.getPosition().getX();
    dragStartNorm = toNorm (spec, valueOf (spec));
    session.getModelForEdit().getUndoManager().beginNewTransaction (yup::String ("Change ") + spec.name);
}

void Inspector::mouseDrag (const yup::MouseEvent& e)
{
    const auto* s = specs();
    if (dragRow < 0 || s == nullptr)
        return;
    const auto& spec = (*s)[static_cast<std::size_t> (dragRow)];
    const float width = std::max (40.0f, getWidth() - labelWidth - 10.0f);
    const float scale = e.getModifiers().isShiftDown() ? 0.1f : 1.0f;
    const float v = fromNorm (spec, dragStartNorm + (e.getPosition().getX() - dragStartX) / width * scale);
    if (std::abs (v - valueOf (spec)) > 0.0f)
    {
        write (spec, v, false);
        dragged = true;
    }
}

void Inspector::mouseUp (const yup::MouseEvent&)
{
    if (dragRow >= 0 && dragged)
    {
        session.getModelForEdit().getUndoManager().beginNewTransaction();  // closes this drag's step
        session.commit();
        if (onCommitted)
            onCommitted();
    }
    dragRow = -1;
    repaint();
}

void Inspector::mouseDoubleClick (const yup::MouseEvent& e)
{
    const auto* s = specs();
    const int row = rowAt (e.getPosition());
    if (s == nullptr || row < 0)
        return;
    const auto& spec = (*s)[static_cast<std::size_t> (row)];
    if (spec.taper == Taper::toggle || valueOf (spec) == spec.def)
        return;
    write (spec, spec.def, true);
    session.commit();
    if (onCommitted)
        onCommitted();
}

bool Inspector::mouseWheel (const yup::MouseEvent&, const yup::MouseWheelData& wheel)
{
    const auto* s = specs();
    const float content = s != nullptr ? static_cast<float> (s->size()) * rowHeight : 0.0f;
    scroll = std::clamp (scroll - wheel.getDeltaY() * 20.0f, 0.0f, std::max (0.0f, content - (getHeight() - headerHeight)));
    repaint();
    return true;
}

} // namespace tubarig
