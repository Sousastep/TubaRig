// SPDX-License-Identifier: GPL-2.0-or-later
#include "Biome.h"
#include "app/audio/AudioEngine.h"
#include "app/ui/Theme.h"

namespace tubarig::biome
{
namespace
{
BiomeColors fromHex (const PaletteHex& p)
{
    using yup::Color;
    return { Color (p.paper), Color (p.face), Color (p.ink), Color (p.detail), Color (p.outline),
             Color (p.audio), Color (p.control), Color (p.mod), Color (p.faded),
             Color (p.selection), Color (p.focus), Color (p.error), Color (p.valid),
             Color (p.grid), Color (p.recess), Color (p.socket), Color (p.idle),
             Color (p.meterLow), Color (p.meterYellow), Color (p.meterOrange) };
}

Id current = Id::pd, persisted = Id::pd;
bool transient = false;
BiomeColors resolved = fromHex (paletteFor (Id::pd, theme::Mode::light));
std::uint64_t revision = 0;
std::function<void()> onChange;
} // namespace

Id active() noexcept { return current; }
Id saved() noexcept { return persisted; }
const BiomeColors& colors() noexcept { return resolved; }
BiomeColors colorsFor (Id id, theme::Mode mode) { return fromHex (paletteFor (id, mode)); }
std::uint64_t appearanceRevision() noexcept { return revision; }
void setChangeCallback (std::function<void()> cb) { onChange = std::move (cb); }
void clearChangeCallback() { onChange = {}; }

void themeChanged()
{
    theme::setPalette ([] (theme::Mode mode) { return panelPalette (current, mode); });
    resolved = colorsFor (current, theme::mode());
    ++revision;
    if (onChange)
        onChange();
}

void loadSaved()
{
    persisted = loadSettingsFromDir (AudioEngine::getSettingsDirectory()).id;
    if (! transient)
        current = persisted;
    themeChanged();
}

bool setActive (Id id)
{
    current = resolveAvailable (id);
    const bool ok = transient || saveSettingsToDir (AudioEngine::getSettingsDirectory(), { current });
    if (! transient && ok)
        persisted = current;
    themeChanged();
    return ok;
}

void setTransient (Id id)
{
    transient = true;
    setActive (id);
}
} // namespace tubarig::biome
