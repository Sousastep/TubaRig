// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "CordGeometry.h"

namespace tubarig
{
// One per geometry. Topology and fan order stay fixed during a box drag.
class CurveRouter final : public CordRouteProvider
{
public:
    using Box = CordGeometry::Box;
    using Cord = CordGeometry::Cord;
    enum class Mode { rope, liquidGlass, pipe };
    static constexpr int maxSegments = 15;

    explicit CurveRouter (Mode modeIn) : mode (modeIn) {}
    // Average across a join for tick normals without moving the hit-tested center.
    static RouteSample tickSample (const CordGeometry&, int cord, float distance) noexcept;
    void rebuild (std::span<const Box>, std::span<const Cord>, std::span<CordRoute>) override;
    void updateBoxes (std::span<const Box>, std::span<const Cord>, std::span<const int>,
                      std::span<CordRoute>) override;
    void preview (std::span<const Box>, std::span<const Cord>, const PendingWire&, CordRoute&) const override;

private:
    using Index = std::size_t;
    struct Link { Index from, to; float spread = 0; };
    void draw (Index, std::span<const Box>, std::span<const Cord>, CordRoute&) const;
    Mode mode;
    std::vector<Link> links;
    std::vector<std::vector<Index>> incident;
};
} // namespace tubarig
