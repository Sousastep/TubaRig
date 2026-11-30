// SPDX-License-Identifier: GPL-2.0-or-later
#include "Palette.h"

namespace tubarig
{

namespace
{
const yup::Color ink (0xff000000), paper (0xffffffff);
constexpr float rowHeight = 20.0f, rowGap = 5.0f;
} // namespace

Palette::Palette (Canvas& c, yup::String t, std::vector<std::string> ts)
    : canvas (c)
    , title (std::move (t))
    , types (std::move (ts))
{
}

yup::Rectangle<float> Palette::rowBounds (int i) const
{
    return { 8.0f, 30.0f + static_cast<float> (i) * (rowHeight + rowGap), getWidth() - 16.0f, rowHeight };
}

void Palette::paint (yup::Graphics& g)
{
    g.setFillColor (paper);
    g.fillAll();
    const auto font = yup::ApplicationTheme::getGlobalTheme()->getDefaultMonospaceFont().withHeight (12.0f);
    g.setFillColor (ink);
    g.fillFittedText (title, font, { 8.0f, 4.0f, getWidth() - 16.0f, rowHeight }, yup::Justification::centerLeft);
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

void Palette::mouseDown (const yup::MouseEvent& e)
{
    dragging = -1;
    for (std::size_t i = 0; i < types.size(); ++i)
        if (rowBounds (static_cast<int> (i)).contains (e.getPosition()))
            dragging = static_cast<int> (i);
}

void Palette::mouseDrag (const yup::MouseEvent& e)
{
    if (dragging < 0)
        return;
    const auto p = canvas.getLocalPoint (this, e.getPosition());
    if (canvas.getLocalBounds().contains (p))
        canvas.setDropPreview (yup::String (types[static_cast<std::size_t> (dragging)]), p);
    else
        canvas.setDropPreview (std::nullopt, p);
}

void Palette::mouseUp (const yup::MouseEvent& e)
{
    if (dragging < 0)
        return;
    const auto p = canvas.getLocalPoint (this, e.getPosition());
    canvas.setDropPreview (std::nullopt, p);
    if (canvas.getLocalBounds().contains (p) && onDrop)
        onDrop (types[static_cast<std::size_t> (dragging)], p);
    dragging = -1;
}

} // namespace tubarig
