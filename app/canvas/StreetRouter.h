// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "CordGeometry.h"

namespace tubarig
{
// Right-angle cables, like the streets of a map. A cable leaves its outlet downwards, runs along at
// most one street, one avenue and another street, and enters its inlet from above. The cables of one
// outlet are drawn as a tree: they share the way until each turns off. Cables of different outlets
// never lie on top of each other where there is any room: they keep a lane apart. Boxes in the way
// are gone around when the way round is short, else passed underneath.
//
// The idea (right-angle runs, trying other heights and side channels around boxes, junctions where a
// cable branches) is from Hydridae (MIT, Nikolay Golikov); the lanes and trees are ours.
//
// In the finished routes a bend is a rounded corner: two points with tangents (RouteCurve.h). A corner
// without a tangent is a junction, where another cable of the same outlet or inlet goes another way.
class StreetRouter final : public CordRouteProvider
{
public:
    using Box = CordGeometry::Box;
    using Cord = CordGeometry::Cord;
    static constexpr float pitch = 8;   // between the lanes of different outlets
    static constexpr float stub = 6;    // straight out of an outlet and into an inlet
    static constexpr float beside = 8;  // from an avenue to the box it passes
    static constexpr float airAbove = 16;  // from a street down to the box under it, where there is room
    static constexpr float airBelow = 12;  // and up to the box over it
    static constexpr float radius = 3;  // of a bend

    void rebuild (std::span<const Box>, std::span<const Cord>, std::span<CordRoute>) override;
    void updateBoxes (std::span<const Box>, std::span<const Cord>, std::span<const int>,
                      std::span<CordRoute>) override;
    void preview (std::span<const Box>, std::span<const Cord>, const PendingWire&, CordRoute&) const override;
};
} // namespace tubarig
