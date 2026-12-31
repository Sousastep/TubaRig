// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <yup_gui/yup_gui.h>

namespace tubarig
{

/** Options for a popup menu under `area` of a side panel (in the panel's coordinates). The menu
    belongs to the whole window, not the panel: inside a narrow panel its long names are cut off
    at the panel's edge. */
inline yup::PopupMenu::Options panelMenuOptions (yup::Component& panel, yup::Rectangle<float> area)
{
    auto* window = panel.getTopLevelComponent();
    return yup::PopupMenu::Options().withParentComponent (window).withTargetArea (panel.getRelativeArea (window, area));
}

} // namespace tubarig
