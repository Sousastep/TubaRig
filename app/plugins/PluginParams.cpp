// SPDX-License-Identifier: GPL-2.0-or-later
#include "PluginParams.h"

#include "app/ui/TextDraw.h"
#include "app/ui/Theme.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
constexpr float rowHeight = 24.0f, margin = 10.0f, nameWidth = 170.0f;
} // namespace

PluginParams::PluginParams (yup::AudioProcessor& plugin)
{
    for (const auto& p : plugin.getParameters())
        if (p != nullptr && ! p->isReadOnly())
            params.push_back (p);
    refresh();
}

yup::Size<int> PluginParams::preferredSize() const
{
    const float rows = static_cast<float> (std::clamp (static_cast<int> (params.size()), 2, 24));
    return { 480, static_cast<int> (rows * rowHeight + 2.0f * margin) };
}

void PluginParams::refresh()
{
    std::vector<float> now;
    for (const auto& p : params)
        now.push_back (p->getNormalizedValue());
    if (now != shown)
    {
        shown = std::move (now);
        repaint();
    }
}

yup::Rectangle<float> PluginParams::barOf (int row) const
{
    return { margin + nameWidth, margin + static_cast<float> (row) * rowHeight - scroll + 3.0f, std::max (20.0f, getWidth() - nameWidth - 2.0f * margin), rowHeight - 6.0f };
}

int PluginParams::rowAt (yup::Point<float> p) const
{
    const int row = static_cast<int> (std::floor ((p.getY() - margin + scroll) / rowHeight));
    return row >= 0 && row < static_cast<int> (params.size()) && p.getX() >= margin + nameWidth ? row : -1;
}

void PluginParams::paint (yup::Graphics& g)
{
    const auto& c = theme::colors;
    g.setFillColor (c.paper);
    g.fillAll();
    const auto font = yup::ApplicationTheme::getGlobalTheme()->getDefaultFont().withHeight (12.0f);
    if (params.empty())
    {
        g.setFillColor (c.dim);
        text::fillLine (g, "This plugin has no window and no parameters.", font, getLocalBounds().reduced (margin), yup::Justification::center);
        return;
    }
    for (int i = 0; i < static_cast<int> (params.size()); ++i)
    {
        const auto bar = barOf (i);
        if (bar.getBottom() < 0.0f || bar.getY() > getHeight())
            continue;
        const auto& p = params[static_cast<std::size_t> (i)];
        g.setFillColor (c.ink);
        text::fillLine (g, p->getName(), font, { margin, bar.getY(), nameWidth - 8.0f, bar.getHeight() }, yup::Justification::centerLeft);
        g.setFillColor (c.fill);
        g.fillRect (bar.withWidth (bar.getWidth() * std::clamp (p->getNormalizedValue(), 0.0f, 1.0f)));
        g.setFillColor (c.ink);
        text::fillLine (g, p->toString(), font, bar.reduced (5.0f, 0.0f), yup::Justification::centerRight);
        g.setStrokeColor (c.ink);
        g.setStrokeWidth (1.0f);
        g.strokeRect (bar);
    }
}

void PluginParams::set (float x)
{
    const auto bar = barOf (dragged);
    auto& p = params[static_cast<std::size_t> (dragged)];
    p->setValueNotifyingHost (p->convertToDenormalizedValue (std::clamp ((x - bar.getX()) / bar.getWidth(), 0.0f, 1.0f)));
    refresh();
}

void PluginParams::mouseDown (const yup::MouseEvent& e)
{
    dragged = rowAt (e.getPosition());
    if (dragged < 0)
        return;
    params[static_cast<std::size_t> (dragged)]->beginChangeGesture();
    set (e.getPosition().getX());
}

void PluginParams::mouseDrag (const yup::MouseEvent& e)
{
    if (dragged >= 0)
        set (e.getPosition().getX());
}

void PluginParams::mouseUp (const yup::MouseEvent&)
{
    if (dragged >= 0)
        params[static_cast<std::size_t> (dragged)]->endChangeGesture();
    dragged = -1;
}

void PluginParams::mouseDoubleClick (const yup::MouseEvent& e)
{
    if (const int row = rowAt (e.getPosition()); row >= 0)
    {
        auto& p = params[static_cast<std::size_t> (row)];
        p->setValueNotifyingHost (p->getDefaultValue());
        refresh();
    }
}

bool PluginParams::mouseWheel (const yup::MouseEvent&, const yup::MouseWheelData& wheel)
{
    const float height = static_cast<float> (params.size()) * rowHeight + 2.0f * margin;
    scroll = std::clamp (scroll - wheel.getDeltaY() * 40.0f, 0.0f, std::max (0.0f, height - getHeight()));
    repaint();
    return true;
}

} // namespace tubarig
