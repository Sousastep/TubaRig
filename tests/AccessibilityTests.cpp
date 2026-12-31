// SPDX-License-Identifier: GPL-2.0-or-later
#include "app/ui/BiomeData.h"
#include "app/ui/BiomeGalleryLayout.h"
#include "app/ui/ThemeData.h"

#include <cmath>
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
    EXPECT_EQ (descriptors().size(), 15u);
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
                                              "mecha-hud", "cyberdeck", "callout", "black-tide", "jellybean", "ion-kiln",
                                              "mossgrove", "sporeglow", "clearwater" }));
    // The first nine keep their places; the glass biomes are 9, 10 and 11, the living ones 12 to 14
    EXPECT_EQ (descriptors()[8].id, Id::callout);
    EXPECT_EQ (descriptors()[9].id, Id::blackTide);
    EXPECT_EQ (descriptors()[10].id, Id::jellybean);
    EXPECT_EQ (descriptors()[11].id, Id::ionKiln);
    EXPECT_STREQ (descriptors()[9].name, "Black Tide");
    EXPECT_STREQ (descriptors()[10].name, "Jellybean");
    EXPECT_STREQ (descriptors()[11].name, "Ion Kiln");
    EXPECT_EQ (descriptors()[12].id, Id::mossgrove);
    EXPECT_EQ (descriptors()[13].id, Id::sporeglow);
    EXPECT_EQ (descriptors()[14].id, Id::clearwater);
    EXPECT_STREQ (descriptors()[12].name, "Mossgrove");
    EXPECT_STREQ (descriptors()[13].name, "Sporeglow");
    EXPECT_STREQ (descriptors()[14].name, "Clearwater");
    EXPECT_STREQ (gallery::caption (Id::mossgrove), "Grow vines through mossy bark");
    EXPECT_STREQ (gallery::caption (Id::sporeglow), "Follow spores along living hyphae");
    EXPECT_STREQ (gallery::caption (Id::clearwater), "Flow along sunlit liquid currents");
    EXPECT_STREQ (gallery::caption (Id::blackTide), "Follow light through smoked glass");
    EXPECT_STREQ (gallery::caption (Id::jellybean), "Swing along candy cords");
    EXPECT_STREQ (gallery::caption (Id::ionKiln), "Trace hot glass around bends");
    for (const auto& d : descriptors())
    {
        const bool glass = d.id == Id::blackTide || d.id == Id::jellybean || d.id == Id::ionKiln || d.id == Id::clearwater;
        const bool living = d.id == Id::mossgrove || d.id == Id::sporeglow || d.id == Id::clearwater;
        EXPECT_EQ (isGlass (d.id), glass) << d.key;
        EXPECT_EQ (isLiving (d.id), living) << d.key;
        EXPECT_EQ (solidHcFlashes (d.id), glass || living) << d.key;
    }
    EXPECT_EQ (fromString ("other"), Id::pd);
    for (const auto* key : { "pd", "drafting", "underpass", "cut-paper", "night-garden", "loom",
                             "mecha-hud", "cyberdeck", "callout", "black-tide", "jellybean", "ion-kiln",
                             "mossgrove", "sporeglow", "clearwater" })
        EXPECT_TRUE (available (fromString (key))) << key;
    for (auto id : { Id::loom, Id::mechaHud, Id::cyberdeck, Id::callout, Id::blackTide, Id::jellybean, Id::ionKiln,
                     Id::mossgrove, Id::sporeglow, Id::clearwater })
        EXPECT_EQ (resolveAvailable (id), id);
    EXPECT_FALSE (available (static_cast<Id> (99)));
    EXPECT_EQ (resolveAvailable (static_cast<Id> (99)), Id::pd);
}

TEST (Biome, NeighbourVisitsEveryAvailableBiomeAndWraps)
{
    using namespace biome;
    int available = 0;
    for (const auto& d : descriptors())
        available += d.available ? 1 : 0;
    for (const int step : { 1, -1 })
    {
        std::set<Id> seen;
        auto id = Id::pd;
        for (int i = 0; i < available; ++i)
        {
            EXPECT_EQ (neighbour (neighbour (id, step), -step), id);
            id = neighbour (id, step);
            seen.insert (id);
        }
        EXPECT_EQ (id, Id::pd);
        EXPECT_EQ (static_cast<int> (seen.size()), available);
    }
    EXPECT_EQ (neighbour (Id::clearwater, 1), Id::pd);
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
                     Id::mechaHud, Id::cyberdeck, Id::callout, Id::blackTide, Id::jellybean, Id::ionKiln,
                     Id::mossgrove, Id::sporeglow, Id::clearwater, Id::pd })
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
TEST (Biome, PanelsReadableInEveryBiome)
{
    for (const auto& d : descriptors())
        for (auto mode : { theme::Mode::light, theme::Mode::dark })
        {
            if (d.id == Id::pd)
                continue;
            SCOPED_TRACE (std::string (d.key) + (mode == theme::Mode::light ? " light" : " dark"));
            const auto c = panelPalette (d.id, mode);
            EXPECT_NE (c.surface, c.paper);  // panels stand apart from the canvas
            for (auto bg : { c.surface, c.paper })
            {
                EXPECT_GE (theme::contrastRatio (c.ink, bg), 7.0);
                for (auto text : { c.dim, c.red, c.blue })
                    EXPECT_GE (theme::contrastRatio (text, bg), 4.5);
                for (auto mark : { c.line, c.grey, c.green, c.mod })
                    EXPECT_GE (theme::contrastRatio (mark, bg), 3.0);
            }
            // Text on buttons, bars and the slider fill; and what is drawn on filled marks
            EXPECT_GE (theme::contrastRatio (c.ink, c.faint), 7.0);
            EXPECT_GE (theme::contrastRatio (c.ink, c.fill), 4.5);
            EXPECT_GE (theme::contrastRatio (c.dim, c.fill), 3.0);
            for (auto under : { c.ink, c.blue, c.red })
                EXPECT_GE (theme::contrastRatio (c.invertedInk, under), 4.5);
        }
    // PD and High Contrast keep the theme's own colours
    for (const auto& d : descriptors())
        EXPECT_EQ (panelPalette (d.id, theme::Mode::highContrast).surface, theme::highContrastPalette.surface);
    EXPECT_EQ (panelPalette (Id::pd, theme::Mode::dark).surface, theme::darkPalette.surface);
    EXPECT_EQ (panelPalette (Id::pd, theme::Mode::light).line, theme::lightPalette.ink);
}
TEST (Biome, OrdinaryPalettesReadable)
{
    // step3-codex-review-and-specs.md §2.1 & step5-codex-hud-specs.md: ink, detail and error
    // >= 4.5:1 on paper and face in Light and Dark (HUD ink >= 7:1), and on Cut Paper's fills
    for (auto id : { Id::cutPaper, Id::nightGarden, Id::loom, Id::mechaHud, Id::cyberdeck, Id::callout,
                     Id::blackTide, Id::jellybean, Id::ionKiln, Id::mossgrove, Id::sporeglow, Id::clearwater })
        for (auto mode : { theme::Mode::light, theme::Mode::dark })
        {
            const auto p = paletteFor (id, mode);
            EXPECT_EQ (p.focus, p.ink) << toString (id);
            for (auto bg : { p.paper, p.face })
            {
                for (auto fg : { p.ink, p.detail, p.error })
                    EXPECT_GE (theme::contrastRatio (fg, bg), 4.5) << toString (id);
                if (id == Id::mechaHud || id == Id::cyberdeck || id == Id::callout || isGlass (id) || isLiving (id))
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

namespace
{
/** The face coat (alpha over a background) in sRGB, per channel, as the GPU blends it. */
std::uint32_t coatOver (std::uint32_t face, std::uint32_t background, double alpha)
{
    std::uint32_t out = 0xff000000u;
    for (int shift : { 16, 8, 0 })
    {
        const double f = static_cast<double> ((face >> shift) & 0xffu), b = static_cast<double> ((background >> shift) & 0xffu);
        out |= static_cast<std::uint32_t> (std::lround (alpha * f + (1.0 - alpha) * b)) << shift;
    }
    return out;
}

double luminance (std::uint32_t c)
{
    const auto lin = [] (double v) { v /= 255.0; return v < 0.04045 ? v / 12.92 : std::pow ((v + 0.055) / 1.055, 2.4); };
    return 0.2126 * lin (static_cast<double> ((c >> 16) & 0xffu)) + 0.7152 * lin (static_cast<double> ((c >> 8) & 0xffu))
         + 0.0722 * lin (static_cast<double> (c & 0xffu));
}

double ratio (double a, double b) { return (std::max (a, b) + 0.05) / (std::min (a, b) + 0.05); }
} // namespace

TEST (Biome, GlassCoatKeepsLabelsReadable)
{
    // step6-codex-glass-specs.md "Transmission and contrast": the coat under the text is 0.84
    // (Light) or 0.94 (Dark) of the face over whatever lies behind: paper, the brightest cable
    // (white) or the darkest line or shadow (black). Ink >= 7:1, detail and error >= 4.5:1, focus
    // is ink; also blended linearly (Y = a Yface + (1 - a) Ybackground) at the adverse extreme.
    for (auto id : { Id::blackTide, Id::jellybean, Id::ionKiln, Id::clearwater })
        for (auto mode : { theme::Mode::light, theme::Mode::dark })
        {
            const auto p = paletteFor (id, mode);
            const double alpha = mode == theme::Mode::light ? 0.84 : 0.94;
            EXPECT_EQ (p.focus, p.ink) << toString (id);
            for (auto behind : { p.paper, 0xffffffffu, 0xff000000u })
            {
                const auto coat = coatOver (p.face, behind, alpha);
                EXPECT_GE (theme::contrastRatio (p.ink, coat), 7.0) << toString (id) << std::hex << behind;
                for (auto fg : { p.detail, p.error })
                    EXPECT_GE (theme::contrastRatio (fg, coat), 4.5) << toString (id) << std::hex << behind;
            }
            const bool light = mode == theme::Mode::light;
            const double worst = alpha * luminance (p.face) + (1.0 - alpha) * (light ? 0.0 : 1.0);
            EXPECT_GE (ratio (luminance (p.ink), worst), 7.0) << toString (id);
            EXPECT_GE (ratio (luminance (p.detail), worst), 4.5) << toString (id);
            EXPECT_GE (ratio (luminance (p.error), worst), 4.5) << toString (id);
        }
    // High Contrast stays opaque: white on the shared #0B131D face is 18.66:1
    EXPECT_NEAR (theme::contrastRatio (0xffffffffu, 0xff0b131du), 18.66, 0.01);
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
    EXPECT_EQ (count, 15);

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

    EXPECT_EQ (l1.rows (count), 15);
    EXPECT_EQ (l2.rows (count), 8);
    EXPECT_EQ (l3.rows (count), 5);

    // Last card (index 14): column 0 of row 7 in two columns, column 2 of row 4 in three (zero-based)
    EXPECT_FLOAT_EQ (l2.cardX (count - 1), l2.pad + 0.0f * (l2.cardWidth + cardGap));
    EXPECT_FLOAT_EQ (l2.cardY (count - 1), l2.pad + 7.0f * (l2.cardHeight + cardGap));
    EXPECT_FLOAT_EQ (l3.cardX (count - 1), l3.pad + 2.0f * (l3.cardWidth + cardGap));
    EXPECT_FLOAT_EQ (l3.cardY (count - 1), l3.pad + 4.0f * (l3.cardHeight + cardGap));

    EXPECT_FLOAT_EQ (l1.contentHeight (count), 2.0f * l1.pad + 15.0f * l1.cardHeight + 14.0f * cardGap);
    EXPECT_FLOAT_EQ (l2.contentHeight (count), 2.0f * l2.pad + 8.0f * l2.cardHeight + 7.0f * cardGap);
    EXPECT_FLOAT_EQ (l3.contentHeight (count), 2.0f * l3.pad + 5.0f * l3.cardHeight + 4.0f * cardGap);

    // The default 1040 x 760 window: 3 columns of 320 px cards, 246 px tall, rows at 24, 286, 548,
    // 810 and 1072 in a 1342 px scroll; the lower rows scroll into view under the 624 px area
    const auto def = layoutFor (1040.0f);
    EXPECT_EQ (def.columns, 3);
    EXPECT_FLOAT_EQ (def.cardWidth, 320.0f);
    EXPECT_FLOAT_EQ (def.previewHeight, 186.0f);
    EXPECT_FLOAT_EQ (def.cardHeight, 246.0f);
    for (int row = 0; row < 5; ++row)
        EXPECT_FLOAT_EQ (def.cardY (row * 3), 24.0f + 262.0f * static_cast<float> (row));
    EXPECT_FLOAT_EQ (def.contentHeight (count), 1342.0f);
    EXPECT_GT (def.contentHeight (count), 760.0f - headerHeight - footerHeight);

    // Home, End and non-wrapping directional navigation across 15 cards.
    for (int cols : { 1, 2, 3 })
    {
        EXPECT_EQ (navigate (5, Move::home, cols, count), 0);
        EXPECT_EQ (navigate (0, Move::end, cols, count), count - 1);
        EXPECT_EQ (navigate (0, Move::left, cols, count), 0);
        EXPECT_EQ (navigate (0, Move::up, cols, count), 0);
        EXPECT_EQ (navigate (count - 1, Move::right, cols, count), count - 1);
        EXPECT_EQ (navigate (count - 1, Move::down, cols, count), count - 1);
    }

    // 3 x 5 grid: edges never wrap.
    EXPECT_EQ (navigate (2, Move::right, 3, count), 2);
    EXPECT_EQ (navigate (3, Move::left, 3, count), 3);
    EXPECT_EQ (navigate (4, Move::left, 3, count), 3);
    EXPECT_EQ (navigate (4, Move::right, 3, count), 5);
    EXPECT_EQ (navigate (4, Move::up, 3, count), 1);
    EXPECT_EQ (navigate (4, Move::down, 3, count), 7);
    EXPECT_EQ (navigate (8, Move::down, 3, count), 11);
    EXPECT_EQ (navigate (11, Move::down, 3, count), 14);
    EXPECT_EQ (navigate (14, Move::down, 3, count), 14);
    EXPECT_EQ (navigate (9, Move::up, 3, count), 6);

    // 2 columns: the eighth row holds only card 14.
    EXPECT_EQ (navigate (7, Move::down, 2, count), 9);
    EXPECT_EQ (navigate (8, Move::right, 2, count), 9);
    EXPECT_EQ (navigate (9, Move::right, 2, count), 9);
    EXPECT_EQ (navigate (12, Move::down, 2, count), 14);
    EXPECT_EQ (navigate (13, Move::down, 2, count), 13);
    EXPECT_EQ (navigate (14, Move::right, 2, count), 14);
    EXPECT_EQ (navigate (14, Move::up, 2, count), 12);
}
} // namespace tubarig::gallery
