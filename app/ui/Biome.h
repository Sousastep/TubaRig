// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/ui/BiomeData.h"
#include <yup_gui_widgets/yup_gui_widgets.h>
#include <functional>

namespace tubarig::biome
{
// Main thread only. A revision covers both biome and effective accessibility changes.
struct BiomeColors
{
    yup::Color paper, face, ink, detail, outline;
    yup::Color audio, control, mod, faded;
    yup::Color selection, focus, error, valid;
    yup::Color grid, recess, socket, idle;
    yup::Color meterLow, meterYellow, meterOrange;
};

Id active() noexcept;
Id saved() noexcept;
const BiomeColors& colors() noexcept;
/** The palette `id` would have in `mode`, without touching the active biome or its revision (the
    Gallery's previews). Pure: any id, available or not, gets its own palette. */
BiomeColors colorsFor (Id, theme::Mode);
std::uint64_t appearanceRevision() noexcept;

void loadSaved();
bool setActive (Id); // Applies immediately. False if persistence failed.
void setTransient (Id); // Suppress writes for the rest of this process.
void setChangeCallback (std::function<void()>);
void clearChangeCallback();
void themeChanged();
} // namespace tubarig::biome
