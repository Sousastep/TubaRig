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
    static constexpr float lanePitch = 6, bundleGutter = 10, escape = 8, branchRadius = 8, maxTrunk = 160;
    /** Wraparounds: how far they run clear of an outlet or inlet, and beside a box. */
    static constexpr float wrapDrop = 12, wrapMargin = 14;
    static constexpr float clearanceX = 10, clearanceY = 6, maxOffset = 48;

    void rebuild (std::span<const Box>, std::span<const Cord>, std::span<CordRoute>) override;
    void updateBoxes (std::span<const Box>, std::span<const Cord>, std::span<const int>,
                      std::span<CordRoute>) override;
    void preview (std::span<const Box>, std::span<const Cord>, const PendingWire&, CordRoute&) const override;

private:
    std::vector<CordRect> previous;
};
}
