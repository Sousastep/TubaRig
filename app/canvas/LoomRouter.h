// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "CordGeometry.h"

namespace tubarig
{
// Cords that share an outlet and head down run as parallel lanes that branch off
// near their inlets, ordered by direction so that they cross as little as possible:
// higher and farther inlets get the outer lanes. A cord whose inlet is well above its
// outlet wraps around: down out of the outlet, up beside the boxes, and down into the
// inlet from above.
// Use one router per geometry. Pending positions are
// in signal order (outlet to inlet), including when dragging from an inlet.
class LoomRouter final : public CordRouteProvider
{
public:
    using Box = CordGeometry::Box;
    using Cord = CordGeometry::Cord;
    static constexpr float lanePitch = 6, bundleGutter = 10, escape = 8, maxTrunk = 160;
    /** Wraparounds: how far they run clear of an outlet or inlet, and beside a box. */
    static constexpr float wrapDrop = 12, wrapMargin = 14;
    static constexpr float clearanceX = 10, clearanceY = 6, maxOffset = 48;

    /** How the lanes are drawn. The defaults are Loom's. */
    struct Style
    {
        float pitch = lanePitch, gutter = bundleGutter;  // between lanes, and between the bundles of one box
        float leave = 8, arrive = 8;  // radii of the bends out of the trunk and into the inlet
        float share = 0.4f;    // the most of a strand's drop that each bend may take
        float landing = 16;    // the least drop from the trunk to the inlet
        bool smooth = false;   // points carry tangents (RouteCurve.h), and a cord on its own bends too
    };

    LoomRouter() = default;
    explicit LoomRouter (const Style& styleIn) : style (styleIn) {}

    void rebuild (std::span<const Box>, std::span<const Cord>, std::span<CordRoute>) override;
    void updateBoxes (std::span<const Box>, std::span<const Cord>, std::span<const int>,
                      std::span<CordRoute>) override;
    void preview (std::span<const Box>, std::span<const Cord>, const PendingWire&, CordRoute&) const override;

private:
    Style style;
    std::vector<CordRect> previous;
};

/** The living biomes' bundles: wide bends out of the trunk, tightened where they would tangle. */
namespace bundles
{
inline constexpr LoomRouter::Style vines { 9, 14, 24, 8, 0.4f, 40, true };      // Mossgrove: boughs off a trunk
inline constexpr LoomRouter::Style mycelium { 7, 14, 12, 8, 0.4f, 40, true };   // Sporeglow: close, with short forks
inline constexpr LoomRouter::Style river { 8, 12, 44, 8, 0.4f, 40, true };      // Clearwater: a delta of long bends
}
}
