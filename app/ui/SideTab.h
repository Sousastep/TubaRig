// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/ui/Theme.h"

#include <yup_gui/yup_gui.h>

#include <functional>
#include <numbers>

namespace tubarig
{

/** The strip along a sidebar's canvas side: a click collapses the sidebar or brings it back. An
    arrow shows which way it goes. Open, the strip takes no room: it lies over the canvas's edge and
    shows only while pointed at. Collapsed, it stays in the sidebar's place, with its name. */
class SideTab final : public yup::Component
{
public:
    static constexpr float width = 14.0f;      // collapsed
    static constexpr float openWidth = 10.0f;  // narrower than the margin of what it lies over

    SideTab (yup::String sidebarName, bool isLeftSidebar)
        : name (std::move (sidebarName))
        , leftSidebar (isLeftSidebar)
    {
        setMouseCursor (yup::MouseCursor::Hand);
        setAlwaysOnTop (true);
    }

    /** Places it along the canvas side of its sidebar, which has already been taken from `area`;
        collapsed, it takes its own width from `area` too. */
    void layout (yup::Rectangle<float>& area)
    {
        auto over = area;
        auto& from = collapsed ? area : over;
        const float w = collapsed ? width : openWidth;
        setBounds (leftSidebar ? from.removeFromLeft (w) : from.removeFromRight (w));
    }

    std::function<void()> onClick;

    void setCollapsed (bool isCollapsed)
    {
        collapsed = isCollapsed;
        repaint();
    }

    void setName (yup::String sidebarName)
    {
        name = std::move (sidebarName);
        repaint();
    }

    void paint (yup::Graphics& g) override
    {
        const auto& c = theme::colors;
        const auto r = getLocalBounds();
        if (! collapsed && ! hovered)
        {
            // Only the sidebar's edge
            const float edge = leftSidebar ? 0.5f : r.getWidth() - 0.5f;
            g.setStrokeColor (c.line);
            g.setStrokeWidth (1.0f);
            g.strokeLine (edge, 0.0f, edge, r.getHeight());
            return;
        }
        g.setFillColor (hovered ? c.blue : c.surface);
        g.fillAll();
        g.setStrokeColor (c.line);
        g.setStrokeWidth (1.0f);
        g.strokeLine (0.5f, 0.0f, 0.5f, r.getHeight());
        g.strokeLine (r.getWidth() - 0.5f, 0.0f, r.getWidth() - 0.5f, r.getHeight());

        // The arrow: the way the sidebar's edge goes on a click
        const float d = leftSidebar == collapsed ? 1.0f : -1.0f;
        const float x = r.getCenterX(), y = r.getCenterY();
        const auto front = hovered ? c.paper : c.ink;
        g.setStrokeColor (front);
        g.setStrokeWidth (1.5f);
        g.strokeLine (x - 2.0f * d, y - 5.0f, x + 2.0f * d, y);
        g.strokeLine (x + 2.0f * d, y, x - 2.0f * d, y + 5.0f);

        if (! collapsed)
            return;
        // The name, reading upwards, above the arrow
        const auto saved = g.saveState();
        const float length = 160.0f;
        g.addTransform (yup::AffineTransform::rotation (-0.5f * std::numbers::pi_v<float>).translated (0.0f, y - 14.0f));
        g.setFillColor (front);
        g.fillFittedText (name, yup::ApplicationTheme::getGlobalTheme()->getDefaultFont().withHeight (11.0f),
                          { 0.0f, 0.0f, length, r.getWidth() }, yup::Justification::centerLeft);
    }

    void mouseEnter (const yup::MouseEvent&) override { setHovered (true); }
    void mouseExit (const yup::MouseEvent&) override { setHovered (false); }
    void mouseDown (const yup::MouseEvent& e) override
    {
        if (! e.isLeftButtonDown() || ! onClick)
            return;
        setHovered (false);  // it moves away from the pointer
        onClick();
    }

private:
    void setHovered (bool h)
    {
        hovered = h;
        repaint();
    }

    yup::String name;
    bool leftSidebar, collapsed = false, hovered = false;
};

} // namespace tubarig
