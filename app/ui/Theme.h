// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <yup_gui_widgets/yup_gui_widgets.h>

namespace tubarig::theme
{

/** The app's colours, light (the Pd look: white page, black ink) or dark. Files bind
    references to these members (`const yup::Color& ink = theme::colors.ink;`), so a switch
    recolours everything on the next repaint. */
struct Colors
{
    yup::Color paper, ink;     // page and lines/text
    yup::Color dim, grey;      // secondary text, inactive lines
    yup::Color light;          // idle controller parts
    yup::Color faint, fill;    // bar backgrounds, slider fills
    yup::Color blue, red, green;
    yup::Color mod;            // modulation ports and cords (Rig view)
};

extern Colors colors;

bool isDark() noexcept;

/** Switches the colours and YUP's widget palette and saves the choice; the caller repaints. */
void setDark (bool dark);

/** Applies the saved choice (light if none); call once at startup before showing windows. */
void loadSaved();

} // namespace tubarig::theme
