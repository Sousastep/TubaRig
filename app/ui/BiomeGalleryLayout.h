// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// The Biome Gallery's pure parts (build/biome-evidence/step3-codex-review-and-specs.md §6): its
// cards' text, its responsive layout, grid navigation and its chrome colours. No yup_gui, so
// tests/AccessibilityTests.cpp checks them headless; BiomeGalleryWindow uses them.

#include "app/ui/BiomeData.h"

#include <algorithm>
#include <cmath>

namespace tubarig::gallery
{
/** A card's one-line caption, in registry order. */
inline constexpr const char* caption (biome::Id id) noexcept
{
    switch (id)
    {
        case biome::Id::pd: return "Classic straight-line patching";
        case biome::Id::drafting: return "Precise schematic crossings";
        case biome::Id::underpass: return "Raised blocks and recessed cables";
        case biome::Id::cutPaper: return "Shapes reveal block roles";
        case biome::Id::nightGarden: return "Botanical sockets and stems";
        case biome::Id::loom: return "Trace individual cable strands";
        case biome::Id::mechaHud: return "Follow cockpit cable banks";
        case biome::Id::cyberdeck: return "Trace cuts through armor";
        case biome::Id::callout: return "Pinpoint signal endpoints";
        case biome::Id::blackTide: return "Follow light through smoked glass";
        case biome::Id::jellybean: return "Swing along candy cords";
        case biome::Id::ionKiln: return "Trace hot glass around bends";
        case biome::Id::mossgrove: return "Grow vines through mossy bark";
        case biome::Id::sporeglow: return "Follow spores along living hyphae";
        case biome::Id::clearwater: return "Flow along sunlit liquid currents";
    }
    return "";
}

inline constexpr float headerHeight = 76.0f, footerHeight = 60.0f, cardGap = 16.0f, cardBody = 58.0f;
inline constexpr float previewAspect = 1.7f;
/** A card or button component is this much larger than what it draws on every side: the 2 px
    focus outline and its 2 px gap fit inside it (biome_gallery.yui). */
inline constexpr float focusMargin = 4.0f;

/** The window's size on a screen whose work area is `availW` x `availH` (logical px). */
inline std::pair<int, int> windowSizeFor (int availW, int availH) noexcept
{
    return { std::max (320, std::min (1040, availW - 48)), std::max (360, std::min (760, availH - 48)) };
}

/** Columns for the card area's content width (after padding). */
inline constexpr int columnsFor (float contentWidth) noexcept
{
    return contentWidth >= 840.0f ? 3 : (contentWidth >= 552.0f ? 2 : 1);
}

struct Layout
{
    float pad = 24.0f, contentWidth = 0.0f;
    int columns = 1;
    float cardWidth = 0.0f, previewHeight = 0.0f, cardHeight = 0.0f;  // the drawn card, without focusMargin
    int rows (int count) const noexcept { return (count + columns - 1) / columns; }
    /** The card area's scrollable height for `count` cards. */
    float contentHeight (int count) const noexcept
    {
        const int r = rows (count);
        return 2.0f * pad + static_cast<float> (r) * cardHeight + static_cast<float> (std::max (0, r - 1)) * cardGap;
    }
    /** Where card `i` sits in the card area (unscrolled), without focusMargin. */
    float cardX (int i) const noexcept { return pad + static_cast<float> (i % columns) * (cardWidth + cardGap); }
    float cardY (int i) const noexcept { return pad + static_cast<float> (i / columns) * (cardHeight + cardGap); }
};

/** The layout for a window `width` logical px wide: 24 px padding (16 when narrow), 16 px gaps,
    previews about 1.7:1 with a 58 px body under them (2 px well inset at the top). */
inline Layout layoutFor (float width) noexcept
{
    Layout l;
    l.pad = width < 600.0f ? 16.0f : 24.0f;
    l.contentWidth = std::max (1.0f, width - 2.0f * l.pad);
    l.columns = columnsFor (l.contentWidth);
    l.cardWidth = std::floor ((l.contentWidth - cardGap * static_cast<float> (l.columns - 1)) / static_cast<float> (l.columns));
    l.previewHeight = std::round ((l.cardWidth - 4.0f) / previewAspect);
    l.cardHeight = 2.0f + l.previewHeight + cardBody;
    return l;
}

/** Arrow keys, Home and End over a grid of `count` cards in `columns` columns: never wraps, and
    a move off the grid keeps the index. */
enum class Move { left, right, up, down, home, end };
inline constexpr int navigate (int index, Move move, int columns, int count) noexcept
{
    if (count <= 0)
        return 0;
    index = std::clamp (index, 0, count - 1);
    switch (move)
    {
        case Move::left: return index % columns > 0 ? index - 1 : index;
        case Move::right: return index % columns < columns - 1 && index + 1 < count ? index + 1 : index;
        case Move::up: return index - columns >= 0 ? index - columns : index;
        case Move::down: return index + columns < count ? index + columns : index;
        case Move::home: return 0;
        case Move::end: return count - 1;
    }
    return index;
}

/** The chrome's colours (custom palette roles of biome_gallery.yui; its tool palettes mirror
    these). High Contrast: white titles and the tested #b8c4d0 detail for captions. */
struct ChromeHex
{
    std::uint32_t paper, surface, ink, detail, edge, selection, focus, onSelection, hover;
};

inline constexpr ChromeHex chromeFor (theme::Mode mode) noexcept
{
    switch (mode)
    {
        case theme::Mode::light:
            return { 0xffffffffu, 0xfff7f7f7u, 0xff000000u, 0xff4d4d4du, 0xff767676u, 0xff0000ffu, 0xff0050d8u, 0xffffffffu, 0xfff0f3f8u };
        case theme::Mode::dark:
            return { 0xff1c1c1eu, 0xff222225u, 0xffe6e6e6u, 0xffb4b4b4u, 0xff8c8c8cu, 0xff5c9dffu, 0xff5c9dffu, 0xff1c1c1eu, 0xff2a2a2eu };
        case theme::Mode::highContrast:
            return { 0xff070c12u, 0xff0b131du, 0xffffffffu, 0xffb8c4d0u, 0xffffffffu, 0xff1fa4ffu, 0xffffffffu, 0xff070c12u, 0xff0b131du };
    }
    return chromeFor (theme::Mode::light);
}

inline constexpr const char* themeName (theme::Mode mode) noexcept
{
    return mode == theme::Mode::light ? "Light" : (mode == theme::Mode::dark ? "Dark" : "High Contrast");
}
} // namespace tubarig::gallery
