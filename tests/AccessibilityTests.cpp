// SPDX-License-Identifier: GPL-2.0-or-later
#include "app/ui/BiomeData.h"
#include "app/ui/BiomeGalleryLayout.h"
#include "app/ui/ThemeData.h"

#include <set>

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

namespace tubarig::biome
{
TEST (Biome, Registry)
{
    std::set<Id> ids;
    std::set<std::string> keys;
    EXPECT_EQ (descriptors().size(), 9u);
    EXPECT_EQ (descriptors().front().id, Id::pd);
    for (const auto& d : descriptors())
    {
        EXPECT_TRUE (ids.insert (d.id).second);
        EXPECT_TRUE (keys.insert (d.key).second);
        EXPECT_STREQ (toString (d.id), d.key);
        EXPECT_EQ (fromString (d.key), d.id);
        EXPECT_TRUE (available (d.id)) << d.key;
        EXPECT_EQ (resolveAvailable (d.id), d.available ? d.id : Id::pd);
        EXPECT_STRNE (gallery::caption (d.id), "") << d.key;
    }
    EXPECT_EQ (keys, (std::set<std::string> { "pd", "drafting", "underpass", "cut-paper", "night-garden", "loom",
                                              "mecha-hud", "cyberdeck", "callout" }));
    EXPECT_EQ (fromString ("other"), Id::pd);
    for (const auto* key : { "pd", "drafting", "underpass", "cut-paper", "night-garden", "loom",
                             "mecha-hud", "cyberdeck", "callout" })
        EXPECT_TRUE (available (fromString (key))) << key;
    for (auto id : { Id::loom, Id::mechaHud, Id::cyberdeck, Id::callout })
        EXPECT_EQ (resolveAvailable (id), id);
    EXPECT_FALSE (available (static_cast<Id> (99)));
    EXPECT_EQ (resolveAvailable (static_cast<Id> (99)), Id::pd);
}

TEST (Biome, IndependentPreferenceAndReadOnlyFallback)
{
    const auto dir = yup::File::getSpecialLocation (yup::File::tempDirectory)
                         .getChildFile ("tubarig-biome-test-" + yup::String (yup::Time::getHighResolutionTicks()));
    dir.createDirectory();
    const auto prefs = dir.getChildFile ("accessibility.json");
    const auto file = dir.getChildFile ("biome.json");
    const auto original = theme::settingsToJson ({ theme::Mode::highContrast, false, "on" });
    ASSERT_TRUE (prefs.replaceWithText (original));
    EXPECT_EQ (loadSettingsFromDir (dir).id, Id::pd);
    EXPECT_FALSE (file.existsAsFile());
    for (auto id : { Id::drafting, Id::underpass, Id::cutPaper, Id::nightGarden, Id::loom,
                     Id::mechaHud, Id::cyberdeck, Id::callout, Id::pd })
    {
        EXPECT_TRUE (saveSettingsToDir (dir, { id }));
        EXPECT_EQ (loadSettingsFromDir (dir).id, id);
    }
    for (const auto* bad : { "broken", "[]", "{}", R"({"biome":"drafting"})",
                             R"({"schemaVersion":1,"biome":"drafting"}junk)",
                             R"({"schemaVersion":1,"biome":"drafting"}{})",
                             R"({"schemaVersion":1,"biome":"drafting",})",
                             R"({"schemaVersion":1,"biome":"unknown"})",
                             R"({"schemaVersion":1,"biome":"no-such-biome"})",
                             R"({"schemaVersion":2,"biome":"loom"})",
                             R"({"schemaVersion":2,"biome":"mecha-hud"})",
                             R"({"schemaVersion":2,"biome":"drafting"})",
                             R"({"schemaVersion":"1","biome":"drafting"})",
                             R"({"schemaVersion":true,"biome":"drafting"})" })
    {
        ASSERT_TRUE (file.replaceWithText (bad));
        EXPECT_EQ (loadSettingsFromDir (dir).id, Id::pd) << bad;
        EXPECT_EQ (file.loadFileAsString(), yup::String (bad));
    }
    EXPECT_EQ (prefs.loadFileAsString(), original);
    dir.deleteRecursively();
}

TEST (Biome, HighContrastOnPaperAndFace)
{
    for (const auto& d : descriptors())
    {
        const auto p = paletteFor (d.id, theme::Mode::highContrast);
        EXPECT_EQ (p.paper, 0xff070c12u) << d.key;
        EXPECT_EQ (p.face, 0xff0b131du) << d.key;
        EXPECT_EQ (p.ink, 0xffffffffu) << d.key;
        for (auto bg : { p.paper, p.face })
        {
            for (auto fg : { p.ink, p.detail, p.focus })
                EXPECT_GE (theme::contrastRatio (fg, bg), 7.0) << d.key;
            for (auto fg : { p.audio, p.control, p.mod, p.faded, p.selection, p.error, p.valid,
                             p.outline, p.socket, p.meterLow, p.meterYellow, p.meterOrange })
                EXPECT_GE (theme::contrastRatio (fg, bg), 4.5) << d.key;
            EXPECT_GE (theme::contrastRatio (p.idle, bg), 3.0) << d.key;
        }
    }
}
TEST (Biome, OrdinaryPalettesReadable)
{
    // step3-codex-review-and-specs.md §2.1 & step5-codex-hud-specs.md: ink, detail and error
    // >= 4.5:1 on paper and face in Light and Dark (HUD ink >= 7:1), and on Cut Paper's fills
    for (auto id : { Id::cutPaper, Id::nightGarden, Id::loom, Id::mechaHud, Id::cyberdeck, Id::callout })
        for (auto mode : { theme::Mode::light, theme::Mode::dark })
        {
            const auto p = paletteFor (id, mode);
            EXPECT_EQ (p.focus, p.ink) << toString (id);
            for (auto bg : { p.paper, p.face })
            {
                for (auto fg : { p.ink, p.detail, p.error })
                    EXPECT_GE (theme::contrastRatio (fg, bg), 4.5) << toString (id);
                if (id == Id::mechaHud || id == Id::cyberdeck || id == Id::callout)
                    EXPECT_GE (theme::contrastRatio (p.ink, bg), 7.0) << toString (id);
            }
        }
    for (auto mode : { theme::Mode::light, theme::Mode::dark })
    {
        const auto p = paletteFor (Id::cutPaper, mode);
        EXPECT_EQ (paperCategoryFill (PaperCategory::processor, mode), p.face);
        for (auto cat : { PaperCategory::source, PaperCategory::target, PaperCategory::modulator, PaperCategory::io })
            for (auto fg : { p.ink, p.detail, p.error })
                EXPECT_GE (theme::contrastRatio (fg, paperCategoryFill (cat, mode)), 4.5);
    }
    for (auto cat : { PaperCategory::processor, PaperCategory::source, PaperCategory::target, PaperCategory::modulator, PaperCategory::io })
        EXPECT_EQ (paperCategoryFill (cat, theme::Mode::highContrast), 0xff0b131du);
}

TEST (Biome, PaperCategoryFromTypeAndPorts)
{
    using P = PaperCategory;
    EXPECT_EQ (paperCategory ("Input", 0, 2, {}), P::io);
    EXPECT_EQ (paperCategory ("Output", 2, 0, {}), P::io);
    EXPECT_EQ (paperCategory ("Target", 1, 0, {}), P::target);
    EXPECT_EQ (paperCategory ("LFO", 0, 2, { true, true }), P::modulator);    // all-mod outputs, no inputs
    EXPECT_EQ (paperCategory ("LFO", 1, 1, { true }), P::modulator);
    EXPECT_EQ (paperCategory ("Compressor", 2, 2, { false, true }), P::processor);  // an auxiliary mod outlet
    EXPECT_EQ (paperCategory ("Stick", 0, 4, {}), P::source);
    EXPECT_EQ (paperCategory ("Button", 0, 3, { false, false, false }), P::source);
    EXPECT_EQ (paperCategory ("SplitAxes", 1, 6, {}), P::processor);
    EXPECT_EQ (paperCategory ("Deadzone", 1, 2, {}), P::processor);
    EXPECT_EQ (paperCategory ("VFX Send", 2, 0, {}), P::target);
    EXPECT_EQ (paperCategory ("Mystery", 0, 0, {}), P::processor);
    EXPECT_EQ (paperCategory ("LFO", 0, 2, { true }), P::source);  // fewer flags than outlets: not all-mod
}
} // namespace tubarig::biome

namespace tubarig::gallery
{
TEST (BiomeGallery, WindowSizeAndResponsiveGrid)
{
    constexpr int count = static_cast<int> (biome::registry.size());
    EXPECT_EQ (count, 9);

    EXPECT_EQ (windowSizeFor (300, 350), std::make_pair (320, 360));
    EXPECT_EQ (windowSizeFor (900, 720), std::make_pair (852, 672));
    EXPECT_EQ (windowSizeFor (1920, 1080), std::make_pair (1040, 760));

    // Breakpoints apply to the content left after both side margins.
    EXPECT_EQ (columnsFor (551.0f), 1);
    EXPECT_EQ (columnsFor (552.0f), 2);
    EXPECT_EQ (columnsFor (839.0f), 2);
    EXPECT_EQ (columnsFor (840.0f), 3);

    const auto l1 = layoutFor (583.0f);  // contentWidth = 551
    const auto l2 = layoutFor (584.0f);  // contentWidth = 552
    const auto l2Max = layoutFor (887.0f);  // contentWidth = 839
    const auto l3 = layoutFor (888.0f);  // contentWidth = 840

    EXPECT_EQ (l1.columns, 1);
    EXPECT_EQ (l2.columns, 2);
    EXPECT_EQ (l2Max.columns, 2);
    EXPECT_EQ (l3.columns, 3);

    EXPECT_EQ (l1.rows (count), 9);
    EXPECT_EQ (l2.rows (count), 5);
    EXPECT_EQ (l3.rows (count), 3);

    // Last card: orphan in column 0 on row 4 for 2 columns, bottom-right for 3 columns.
    EXPECT_FLOAT_EQ (l2.cardX (count - 1), l2.pad);
    EXPECT_FLOAT_EQ (l2.cardY (count - 1), l2.pad + 4.0f * (l2.cardHeight + cardGap));
    EXPECT_FLOAT_EQ (l3.cardX (count - 1), l3.pad + 2.0f * (l3.cardWidth + cardGap));
    EXPECT_FLOAT_EQ (l3.cardY (count - 1), l3.pad + 2.0f * (l3.cardHeight + cardGap));

    EXPECT_FLOAT_EQ (l1.contentHeight (count), 2.0f * l1.pad + 9.0f * l1.cardHeight + 8.0f * cardGap);
    EXPECT_FLOAT_EQ (l2.contentHeight (count), 2.0f * l2.pad + 5.0f * l2.cardHeight + 4.0f * cardGap);
    EXPECT_FLOAT_EQ (l3.contentHeight (count), 2.0f * l3.pad + 3.0f * l3.cardHeight + 2.0f * cardGap);

    // Home, End and non-wrapping directional navigation across 9 cards.
    for (int cols : { 1, 2, 3 })
    {
        EXPECT_EQ (navigate (5, Move::home, cols, count), 0);
        EXPECT_EQ (navigate (0, Move::end, cols, count), count - 1);
        EXPECT_EQ (navigate (0, Move::left, cols, count), 0);
        EXPECT_EQ (navigate (0, Move::up, cols, count), 0);
        EXPECT_EQ (navigate (count - 1, Move::right, cols, count), count - 1);
        EXPECT_EQ (navigate (count - 1, Move::down, cols, count), count - 1);
    }

    // 3x3 grid: edges never wrap.
    EXPECT_EQ (navigate (2, Move::right, 3, count), 2);
    EXPECT_EQ (navigate (3, Move::left, 3, count), 3);
    EXPECT_EQ (navigate (4, Move::left, 3, count), 3);
    EXPECT_EQ (navigate (4, Move::right, 3, count), 5);
    EXPECT_EQ (navigate (4, Move::up, 3, count), 1);
    EXPECT_EQ (navigate (4, Move::down, 3, count), 7);

    // 2-column grid with orphan card 8 on row 4, col 0.
    EXPECT_EQ (navigate (7, Move::down, 2, count), 7);
    EXPECT_EQ (navigate (6, Move::down, 2, count), 8);
    EXPECT_EQ (navigate (8, Move::left, 2, count), 8);
    EXPECT_EQ (navigate (8, Move::right, 2, count), 8);
    EXPECT_EQ (navigate (8, Move::up, 2, count), 6);
}
} // namespace tubarig::gallery
