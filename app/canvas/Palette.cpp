// SPDX-License-Identifier: GPL-2.0-or-later
#include "Palette.h"
#include "app/ui/Theme.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
const yup::Color &ink = theme::colors.ink, &border = theme::colors.line, &paper = theme::colors.surface;
constexpr float rowHeight = 20.0f, rowGap = 5.0f, top = 30.0f;
} // namespace

Palette::Palette (Canvas& c, yup::String t, std::vector<Section> s)
    : canvas (c)
    , title (std::move (t))
    , sections (std::move (s))
{
}

float Palette::getPreferredWidth() const
{
    // JetBrains Mono advances 0.6 em; 12 px text. Items inset 8 + 6 px a side, headers 8.
    constexpr float advance = 0.6f * 12.0f, slack = 4.0f;
    const auto width = [&] (std::size_t chars, float inset) { return static_cast<float> (chars) * advance + 2.0f * inset + slack; };
    float w = width (static_cast<std::size_t> (title.length()), 8.0f);
    for (const auto& section : sections)
    {
        if (section.items.empty())
            continue;
        w = std::max (w, width (section.name.size() + 2, 8.0f));
        for (const auto& item : section.items)
            w = std::max (w, width (item.label.size(), 14.0f));
    }
    return std::ceil (w);
}

std::vector<Palette::Row> Palette::layoutRows() const
{
    std::vector<Row> rows;
    float y = top - scroll;
    const auto add = [&] (int section, int item)
    {
        rows.push_back ({ section, item, { 8.0f, y, getWidth() - 16.0f, rowHeight } });
        y += rowHeight + rowGap;
    };
    for (std::size_t s = 0; s < sections.size(); ++s)
    {
        const auto& section = sections[s];
        if (section.items.empty())
            continue;
        if (! section.name.empty())
            add (static_cast<int> (s), -1);
        if (! section.collapsed || section.name.empty())
            for (std::size_t i = 0; i < section.items.size(); ++i)
                add (static_cast<int> (s), static_cast<int> (i));
    }
    return rows;
}

const Palette::Item* Palette::itemAt (yup::Point<float> p) const
{
    if (p.getY() < top)
        return nullptr;
    for (const auto& row : layoutRows())
        if (row.item >= 0 && row.bounds.contains (p))
            return &sections[static_cast<std::size_t> (row.section)].items[static_cast<std::size_t> (row.item)];
    return nullptr;
}

void Palette::paint (yup::Graphics& g)
{
    g.setFillColor (paper);
    g.fillAll();
    const auto font = yup::ApplicationTheme::getGlobalTheme()->getDefaultMonospaceFont().withHeight (12.0f);
    g.setStrokeWidth (1.0f);
    for (const auto& row : layoutRows())
    {
        if (row.bounds.getBottom() < top || row.bounds.getY() > getHeight())
            continue;
        const auto& section = sections[static_cast<std::size_t> (row.section)];
        g.setFillColor (ink);
        g.setStrokeColor (border);
        if (row.item < 0)
        {
            const yup::String header = yup::String (section.collapsed ? "+ " : "- ") + yup::String (section.name);
            g.fillFittedText (header, font, row.bounds, yup::Justification::centerLeft);
            g.strokeLine (row.bounds.getX(), row.bounds.getBottom() - 0.5f, row.bounds.getRight(), row.bounds.getBottom() - 0.5f);
            continue;
        }
        const auto& item = section.items[static_cast<std::size_t> (row.item)];
        g.strokeRect (row.bounds.reduced (0.5f));
        g.fillFittedText (yup::String (item.label), font, row.bounds.reduced (6.0f, 0.0f), yup::Justification::centerLeft);
    }

    // The title stays put over rows scrolled beneath it
    g.setFillColor (paper);
    g.fillRect (0.0f, 0.0f, getWidth(), top - rowGap);
    g.setFillColor (ink);
    g.fillFittedText (title, font, { 8.0f, 4.0f, getWidth() - 16.0f, rowHeight }, yup::Justification::centerLeft);
    g.setStrokeColor (border);
    g.strokeLine (getWidth() - 0.5f, 0.0f, getWidth() - 0.5f, getHeight());
}

void Palette::mouseDown (const yup::MouseEvent& e)
{
    dragging = itemAt (e.getPosition());
    if (dragging != nullptr || e.getPosition().getY() < top)
        return;
    for (const auto& row : layoutRows())
        if (row.item < 0 && row.bounds.contains (e.getPosition()))
        {
            auto& section = sections[static_cast<std::size_t> (row.section)];
            section.collapsed = ! section.collapsed;
            mouseWheel (e, {});  // re-clamp the scroll to the new length
            return;
        }
}

void Palette::mouseDrag (const yup::MouseEvent& e)
{
    if (dragging == nullptr)
        return;
    const auto p = canvas.getLocalPoint (this, e.getPosition());
    if (canvas.getLocalBounds().contains (p))
    {
        const auto item = *dragging;
        Canvas::DropFilter allowed;
        if (canDropOnCords)
            allowed = [this, item] (const std::vector<int>& touched) { return canDropOnCords (item, touched); };
        canvas.setDropPreview (previewLabel ? previewLabel (item) : yup::String (item.label), p, std::move (allowed));
    }
    else
        canvas.setDropPreview (std::nullopt, p);
}

void Palette::mouseUp (const yup::MouseEvent& e)
{
    if (dragging == nullptr)
        return;
    const auto p = canvas.getLocalPoint (this, e.getPosition());
    // Drop first: the editor reads the highlighted cords (getDropCords) before the preview goes
    if (canvas.getLocalBounds().contains (p) && onDrop)
        onDrop (*dragging, p);
    canvas.setDropPreview (std::nullopt, p);
    dragging = nullptr;
    hoverAt (e.getPosition());
}

bool Palette::mouseWheel (const yup::MouseEvent& e, const yup::MouseWheelData& wheel)
{
    const float before = scroll;
    scroll = 0.0f;
    const auto rows = layoutRows();
    const float content = rows.empty() ? 0.0f : rows.back().bounds.getBottom() - top + rowGap;
    scroll = std::clamp (before - wheel.getDeltaY() * 20.0f, 0.0f, std::max (0.0f, content - (getHeight() - top)));
    repaint();
    if (dragging == nullptr)
        hoverAt (e.getPosition());  // the item now under the pointer
    return true;
}

void Palette::mouseMove (const yup::MouseEvent& e)
{
    hoverAt (e.getPosition());
}

void Palette::mouseExit (const yup::MouseEvent&)
{
    if (dragging == nullptr)  // keep the help up while an item is dragged out onto the canvas
        setHovered (nullptr);
}

void Palette::hoverAt (yup::Point<float> p)
{
    // Inside the palette, the gaps between items, the headers and the space below keep the last
    // item's help up, so sweeping across the items never flashes the "select one block" hint
    if (! getLocalBounds().contains (p))
        setHovered (nullptr);
    else if (const auto* item = itemAt (p))
        setHovered (item);
}

void Palette::setHovered (const Item* item)
{
    if (item == hovered)
        return;
    hovered = item;
    if (onHover)
        onHover (item);
}

} // namespace tubarig
