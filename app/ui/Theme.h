// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/ui/ThemeData.h"

#include <yup_gui_widgets/yup_gui_widgets.h>

#include <functional>

namespace tubarig::theme
{

/** The app's colours: light (the Pd look: white page, black ink), dark, or high contrast
    (matched to oeksound soothe3); with another biome than PD, light and dark take that biome's
    colours (biome::panelPalette). Files bind references to these members
    (`const yup::Color& ink = theme::colors.ink;`), so a switch recolours everything on the
    next repaint. */
struct Colors
{
    yup::Color paper, surface, ink, invertedInk; // page, panel surfaces, primary ink, inverted pill ink
    yup::Color dim, grey;                        // secondary text, inactive lines
    yup::Color light;                            // idle controller parts
    yup::Color faint, fill;                      // bar backgrounds, slider fills
    yup::Color focus;                            // keyboard focus brackets / ring
    yup::Color blue, red, green;                 // selection/active, error/clip, play/low meter
    yup::Color mod;                              // modulation ports and cords (Rig view)
    yup::Color meterYellow, meterOrange;         // GainStrip RMS zones
    yup::Color bell, bellUnlit;                  // the LED bell preview
    yup::Color line;                             // the panels' borders and dividers
};

extern Colors colors;

/** The mode's own colours, whatever the biome: the PD canvas, which the Gallery also shows beside
    the others. */
extern Colors plain;

/** Where `colors` come from for a mode (biome.cpp sets it), applied at once. */
void setPalette (PaletteHex (*paletteOf) (Mode));

/** The active effective theme mode (accounts for followSystemContrast + macOS Increase Contrast). */
Mode mode() noexcept;

/** The user's explicitly saved theme mode. */
Mode savedMode() noexcept;

/** True in dark and high-contrast modes (both have dark backgrounds). */
bool isDark() noexcept;

/** True when the soothe3 high-contrast palette is active. */
bool isHighContrast() noexcept;

/** True when non-color visual cues should be reinforced (High Contrast or macOS Differentiate Without Color). */
bool differentiateWithoutColor() noexcept;

/** True when macOS Reduce Motion is enabled. */
bool reduceMotion() noexcept;

/** True when macOS Increase Contrast automatically switches TubaRig into High Contrast mode. */
bool followSystemContrast() noexcept;

/** Switches to an explicit theme mode and saves to accessibility.json; the caller repaints. */
void setMode (Mode newMode);

/** Process-only CLI choice. Ignore Increase Contrast and suppress preference writes this run. */
void setTransientMode (Mode newMode);

/** Cycles Light -> Dark -> High Contrast -> Light and saves; the caller repaints. */
void cycleMode();

/** Toggles whether macOS Increase Contrast automatically enables High Contrast mode. */
void setFollowSystemContrast (bool follow);

/** Legacy helper: switches between light and dark. */
void setDark (bool dark);

/** Applies the saved choice (migrating legacy appearance.txt if present) and current OS
    accessibility display preferences; call once at startup before showing windows. */
void loadSaved();

/** Observes macOS accessibility display option changes (Increase Contrast, Differentiate
    Without Color, Reduce Motion) and invokes onChanged on the main thread after updating colors. */
void startSystemObserver (std::function<void()> onChanged);

/** Stops observing OS accessibility display option changes. */
void stopSystemObserver();

} // namespace tubarig::theme
