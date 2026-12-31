// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <yup_core/yup_core.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

namespace tubarig::theme
{

enum class Mode
{
    light,
    dark,
    highContrast
};

/** Pure ARGB palette values (no yup_gui dependency) so headless tests can verify WCAG
    contrast ratios and Theme.cpp uses the exact same single source of truth. */
struct PaletteHex
{
    std::uint32_t paper;       // canvas / main page background
    std::uint32_t surface;     // sidebar / panel background
    std::uint32_t ink;         // primary text, borders, dividers
    std::uint32_t invertedInk; // text/marks drawn over inverted ink-filled pills
    std::uint32_t dim;         // secondary text, inactive labels
    std::uint32_t grey;        // inactive lines, tracks, grid
    std::uint32_t light;       // idle controller parts
    std::uint32_t faint;       // bar backgrounds, subtle grid
    std::uint32_t fill;        // slider fills
    std::uint32_t focus;       // keyboard focus brackets / ring
    std::uint32_t blue;        // selection, active indicator
    std::uint32_t red;         // errors, clip latch
    std::uint32_t green;       // playing, valid wire, meter low zone
    std::uint32_t mod;         // modulation ports and cords (Rig view)
    std::uint32_t meterYellow; // GainStrip -18..-6 dBFS zone
    std::uint32_t meterOrange; // GainStrip -6..-1 dBFS zone
    std::uint32_t bell;        // the LED bell preview: dark in every mode, as the stage is
    std::uint32_t bellUnlit;   // ... its LEDs that are off
    std::uint32_t line;        // the panels' borders and dividers
};

inline constexpr PaletteHex lightPalette {
    0xffffffffu, // paper
    0xfff7f7f7u, // surface
    0xff000000u, // ink
    0xffffffffu, // invertedInk
    0xff808080u, // dim
    0xff909090u, // grey
    0xffb0b0b0u, // light
    0xffeeeeeeu, // faint
    0xffd8d8d8u, // fill
    0xff0050d8u, // focus
    0xff0000ffu, // blue
    0xffd02020u, // red
    0xff3aa845u, // green
    0xffe07000u, // mod
    0xffe0c020u, // meterYellow
    0xffeb8a1eu, // meterOrange
    0xff0b0b0du, // bell
    0xff333338u, // bellUnlit
    0xff000000u, // line
};

inline constexpr PaletteHex darkPalette {
    0xff1c1c1eu, // paper
    0xff222225u, // surface
    0xffe6e6e6u, // ink
    0xff1c1c1eu, // invertedInk
    0xff8c8c8cu, // dim
    0xff7a7a7au, // grey
    0xff5a5a5au, // light
    0xff2a2a2cu, // faint
    0xff3e3e42u, // fill
    0xff5c9dffu, // focus
    0xff5c9dffu, // blue
    0xffff5c5cu, // red
    0xff3cc060u, // green
    0xffffa040u, // mod
    0xffe0c020u, // meterYellow
    0xffeb8a1eu, // meterOrange
    0xff0b0b0du, // bell
    0xff333338u, // bellUnlit
    0xffe6e6e6u, // line
};

/** High-contrast palette matched to oeksound soothe3 (PLAN_ACCESSIBILITY.md §2.1):
    deep cool near-black canvas (#070c12), dark navy panels (#0b131d), pure white ink/borders
    (#ffffff), inverted white active pills, and soothe3's vivid 4-color accents. */
inline constexpr PaletteHex highContrastPalette {
    0xff070c12u, // paper
    0xff0b131du, // surface
    0xffffffffu, // ink
    0xff070c12u, // invertedInk
    0xffb8c4d0u, // dim
    0xff7d8994u, // grey
    0xff556473u, // light (>= 3.0:1 UI contrast on #070c12)
    0xff1a2430u, // faint
    0xff243447u, // fill
    0xffffffffu, // focus
    0xff1fa4ffu, // blue (soothe3 node 3)
    0xffff3b5cu, // red (soothe3 node 1)
    0xff18c964u, // green (soothe3 node 4)
    0xffc06effu, // mod (soothe3 node 2 violet)
    0xffffd60au, // meterYellow
    0xffff9500u, // meterOrange
    0xff0b0b0du, // bell
    0xff333338u, // bellUnlit
    0xffffffffu, // line
};

inline constexpr const PaletteHex& paletteFor (Mode mode) noexcept
{
    switch (mode)
    {
        case Mode::light: return lightPalette;
        case Mode::dark: return darkPalette;
        case Mode::highContrast: return highContrastPalette;
    }
    return lightPalette;
}

inline const char* modeToString (Mode mode) noexcept
{
    switch (mode)
    {
        case Mode::light: return "light";
        case Mode::dark: return "dark";
        case Mode::highContrast: return "highContrast";
    }
    return "light";
}

inline Mode modeFromString (const yup::String& s) noexcept
{
    const auto trimmed = s.trim();
    if (trimmed == "dark")
        return Mode::dark;
    if (trimmed == "highContrast" || trimmed == "high-contrast" || trimmed == "hc")
        return Mode::highContrast;
    return Mode::light;
}

/** WCAG 2.1 relative luminance for an 0xAARRGGBB color (ignoring alpha). */
inline double relativeLuminance (std::uint32_t argb) noexcept
{
    const auto channel = [] (std::uint32_t c) noexcept -> double
    {
        const double s = static_cast<double> (c & 0xffu) / 255.0;
        return s <= 0.03928 ? s / 12.92 : std::pow ((s + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * channel (argb >> 16) + 0.7152 * channel (argb >> 8) + 0.0722 * channel (argb);
}

/** WCAG 2.1 contrast ratio (>= 1.0; AA text >= 4.5, AAA text >= 7.0, AA UI >= 3.0). */
inline double contrastRatio (std::uint32_t a, std::uint32_t b) noexcept
{
    const double la = relativeLuminance (a);
    const double lb = relativeLuminance (b);
    const double hi = std::max (la, lb);
    const double lo = std::min (la, lb);
    return (hi + 0.05) / (lo + 0.05);
}

/** Persisted accessibility & appearance preferences (accessibility.json). */
struct AccessibilitySettings
{
    static constexpr int currentSchemaVersion = 1;

    Mode theme = Mode::light;
    bool followSystemContrast = true;
    std::string keyNavigation = "auto"; // "off", "on", "auto" (used in 9d+)
};

inline Mode effectiveMode (const AccessibilitySettings& settings, bool systemIncreaseContrast) noexcept
{
    if (settings.followSystemContrast && systemIncreaseContrast)
        return Mode::highContrast;
    return settings.theme;
}

inline yup::String settingsToJson (const AccessibilitySettings& settings)
{
    auto obj = std::make_unique<yup::DynamicObject>();
    obj->setProperty ("schemaVersion", AccessibilitySettings::currentSchemaVersion);
    obj->setProperty ("theme", yup::String (modeToString (settings.theme)));
    obj->setProperty ("followSystemContrast", settings.followSystemContrast);
    obj->setProperty ("keyNavigation", yup::String (settings.keyNavigation));
    return yup::JSON::toString (yup::var (obj.release()), false);
}

inline AccessibilitySettings settingsFromJson (const yup::String& text)
{
    AccessibilitySettings out;
    const auto parsed = yup::JSON::parse (text);
    const auto* obj = parsed.getDynamicObject();
    if (obj == nullptr)
        return out;

    if (obj->hasProperty ("theme"))
        out.theme = modeFromString (obj->getProperty ("theme").toString());
    if (obj->hasProperty ("followSystemContrast"))
        out.followSystemContrast = static_cast<bool> (obj->getProperty ("followSystemContrast"));
    if (obj->hasProperty ("keyNavigation"))
    {
        const auto kn = obj->getProperty ("keyNavigation").toString().trim();
        if (kn == "off" || kn == "on" || kn == "auto")
            out.keyNavigation = kn.toStdString();
    }
    return out;
}

/** Loads accessibility.json from settingsDir; if absent, migrates legacy appearance.txt. */
inline AccessibilitySettings loadSettingsFromDir (const yup::File& settingsDir)
{
    const auto jsonFile = settingsDir.getChildFile ("accessibility.json");
    if (jsonFile.existsAsFile())
        return settingsFromJson (jsonFile.loadFileAsString());

    AccessibilitySettings out;
    const auto legacyFile = settingsDir.getChildFile ("appearance.txt");
    if (legacyFile.existsAsFile())
        out.theme = modeFromString (legacyFile.loadFileAsString());
    return out;
}

inline void saveSettingsToDir (const yup::File& settingsDir, const AccessibilitySettings& settings)
{
    settingsDir.createDirectory();
    settingsDir.getChildFile ("accessibility.json").replaceWithText (settingsToJson (settings));
}

} // namespace tubarig::theme
