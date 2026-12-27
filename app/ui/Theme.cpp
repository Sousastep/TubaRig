// SPDX-License-Identifier: GPL-2.0-or-later
#include "Theme.h"

#include "app/a11y/SystemPrefs.h"
#include "app/audio/AudioEngine.h"

#include <optional>

namespace tubarig::theme
{

namespace
{
Colors fromHex (const PaletteHex& p) noexcept
{
    return {
        yup::Color (p.paper),
        yup::Color (p.surface),
        yup::Color (p.ink),
        yup::Color (p.invertedInk),
        yup::Color (p.dim),
        yup::Color (p.grey),
        yup::Color (p.light),
        yup::Color (p.faint),
        yup::Color (p.fill),
        yup::Color (p.focus),
        yup::Color (p.blue),
        yup::Color (p.red),
        yup::Color (p.green),
        yup::Color (p.mod),
        yup::Color (p.meterYellow),
        yup::Color (p.meterOrange),
        yup::Color (p.bell),
        yup::Color (p.bellUnlit),
    };
}

AccessibilitySettings settings;
a11y::SystemPrefs systemPrefs;
std::optional<Mode> transient;
Mode activeMode = Mode::light;

void apply()
{
    activeMode = transient.value_or (effectiveMode (settings, systemPrefs.increaseContrast));
    colors = fromHex (paletteFor (activeMode));

    // YUP's own widgets (toolbar buttons, menus, the audio settings window) from the same colours
    const yup::Color sources[] = { colors.paper, colors.ink, colors.blue };
    const auto paletteMode = activeMode == Mode::light ? yup::ThemePalette::Mode::light : yup::ThemePalette::Mode::dark;
    yup::ThemePalette palette (yup::Span<const yup::Color> (sources, 3), paletteMode);
    // High Contrast: crisp ink (white) outlines on YUP's stock buttons, which draw their border
    // from the palette's outline role (otherwise derived as a dim mix of text and background)
    if (activeMode == Mode::highContrast)
        palette.setColor (yup::ThemePalette::Role::outline, colors.ink);
    if (auto theme = yup::ApplicationTheme::getGlobalTheme())
        theme->setPalette (palette);
}

void save()
{
    if (! transient)
        saveSettingsToDir (AudioEngine::getSettingsDirectory(), settings);
}
} // namespace

Colors colors = fromHex (lightPalette);

Mode mode() noexcept { return activeMode; }
Mode savedMode() noexcept { return settings.theme; }
bool isDark() noexcept { return activeMode != Mode::light; }
bool isHighContrast() noexcept { return activeMode == Mode::highContrast; }
bool differentiateWithoutColor() noexcept { return isHighContrast() || systemPrefs.differentiateWithoutColor; }
bool reduceMotion() noexcept { return systemPrefs.reduceMotion; }
bool followSystemContrast() noexcept { return ! transient && settings.followSystemContrast; }

void setMode (Mode newMode)
{
    if (transient)
        return setTransientMode (newMode);
    settings.theme = newMode;
    // If the user explicitly chooses light or dark while macOS Increase Contrast is active,
    // stop overriding their explicit choice until they re-enable "Follow system contrast".
    if (systemPrefs.increaseContrast && newMode != Mode::highContrast)
        settings.followSystemContrast = false;
    apply();
    save();
}

void setTransientMode (Mode newMode)
{
    transient = newMode;
    apply();
}

void cycleMode()
{
    switch (activeMode)
    {
        case Mode::light: setMode (Mode::dark); break;
        case Mode::dark: setMode (Mode::highContrast); break;
        case Mode::highContrast: setMode (Mode::light); break;
    }
}

void setFollowSystemContrast (bool follow)
{
    settings.followSystemContrast = follow;
    apply();
    save();
}

void setDark (bool shouldBeDark)
{
    setMode (shouldBeDark ? Mode::dark : Mode::light);
}

void loadSaved()
{
    settings = loadSettingsFromDir (AudioEngine::getSettingsDirectory());
    systemPrefs = a11y::getSystemPrefs();
    apply();
}

void startSystemObserver (std::function<void()> onChanged)
{
    a11y::startObservingSystemPrefs ([cb = std::move (onChanged)] (a11y::SystemPrefs next)
    {
        if (next == systemPrefs)
            return;
        systemPrefs = next;
        apply();
        if (cb)
            cb();
    });
}

void stopSystemObserver()
{
    a11y::stopObservingSystemPrefs();
}

} // namespace tubarig::theme
