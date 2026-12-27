// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/ui/Theme.h"

#include <yup_gui/yup_gui.h>

#include <functional>
#include <numbers>

namespace tubarig
{

/** The strip along a sidebar's canvas side: a click collapses the sidebar or brings it back. An
    arrow shows which way it goes; collapsed, only the strip stays, with the sidebar's name. */
class SideTab final : public yup::Component
{
public:
    static constexpr float width = 14.0f;

    SideTab (yup::String sidebarName, bool isLeftSidebar)
        : name (std::move (sidebarName))
        , leftSidebar (isLeftSidebar)
    {
        setMouseCursor (yup::MouseCursor::Hand);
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
        g.setFillColor (hovered ? c.blue : c.surface);
        g.fillAll();
        g.setStrokeColor (c.ink);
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
        if (e.isLeftButtonDown() && onClick)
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
