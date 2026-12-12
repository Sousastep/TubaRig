// SPDX-License-Identifier: GPL-2.0-or-later
#include "app/ui/ThemeData.h"

#include <gtest/gtest.h>

namespace tubarig::theme
{

TEST (Accessibility, HighContrastPaletteMeetsWcagTargets)
{
    const auto& hc = highContrastPalette;

    // Primary text/ink and inverted pills: WCAG AAA (>= 7.0:1)
    EXPECT_GE (contrastRatio (hc.ink, hc.paper), 7.0);
    EXPECT_GE (contrastRatio (hc.ink, hc.surface), 7.0);
    EXPECT_GE (contrastRatio (hc.invertedInk, hc.ink), 7.0);
    EXPECT_GE (contrastRatio (hc.dim, hc.paper), 7.0);
    EXPECT_GE (contrastRatio (hc.focus, hc.paper), 7.0);

    // Secondary borders and soothe3 vivid accents: WCAG AA text (>= 4.5:1) on canvas
    EXPECT_GE (contrastRatio (hc.grey, hc.paper), 4.5);
    EXPECT_GE (contrastRatio (hc.blue, hc.paper), 4.5);
    EXPECT_GE (contrastRatio (hc.red, hc.paper), 4.5);
    EXPECT_GE (contrastRatio (hc.green, hc.paper), 4.5);
    EXPECT_GE (contrastRatio (hc.mod, hc.paper), 4.5);
    EXPECT_GE (contrastRatio (hc.meterYellow, hc.paper), 4.5);
    EXPECT_GE (contrastRatio (hc.meterOrange, hc.paper), 4.5);

    // Non-text UI graphics (idle controller parts): WCAG AA UI (>= 3.0:1)
    EXPECT_GE (contrastRatio (hc.light, hc.paper), 3.0);
}

TEST (Accessibility, EffectiveModeFollowsSystemContrast)
{
    AccessibilitySettings s;
    s.theme = Mode::light;
    s.followSystemContrast = true;

    EXPECT_EQ (effectiveMode (s, false), Mode::light);
    EXPECT_EQ (effectiveMode (s, true), Mode::highContrast);

    s.theme = Mode::dark;
    EXPECT_EQ (effectiveMode (s, false), Mode::dark);
    EXPECT_EQ (effectiveMode (s, true), Mode::highContrast);

    s.followSystemContrast = false;
    EXPECT_EQ (effectiveMode (s, true), Mode::dark);
}

TEST (Accessibility, SettingsJsonRoundTripAndLegacyMigration)
{
    const auto dir = yup::File::getSpecialLocation (yup::File::tempDirectory)
                         .getChildFile ("tubarig-a11y-test-" + yup::String (yup::Time::getHighResolutionTicks()));
    dir.createDirectory();

    // 1. Legacy appearance.txt migration ("dark")
    dir.getChildFile ("appearance.txt").replaceWithText ("dark");
    const auto migrated = loadSettingsFromDir (dir);
    EXPECT_EQ (migrated.theme, Mode::dark);
    EXPECT_TRUE (migrated.followSystemContrast);
    EXPECT_EQ (migrated.keyNavigation, "auto");

    // 2. Save accessibility.json and round-trip
    AccessibilitySettings saved;
    saved.theme = Mode::highContrast;
    saved.followSystemContrast = false;
    saved.keyNavigation = "on";
    saveSettingsToDir (dir, saved);

    const auto loaded = loadSettingsFromDir (dir);
    EXPECT_EQ (loaded.theme, Mode::highContrast);
    EXPECT_FALSE (loaded.followSystemContrast);
    EXPECT_EQ (loaded.keyNavigation, "on");

    // 3. Invalid JSON falls back safely to defaults
    const auto fallback = settingsFromJson ("not valid json");
    EXPECT_EQ (fallback.theme, Mode::light);
    EXPECT_TRUE (fallback.followSystemContrast);
    EXPECT_EQ (fallback.keyNavigation, "auto");

    dir.deleteRecursively();
}

} // namespace tubarig::theme
