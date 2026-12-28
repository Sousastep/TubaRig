// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// Ion Kiln (build/biome-evidence/step6-codex-glass-specs.md §11): chamfered borosilicate bus bars
// with a molten amber furnace line, rectangular collars with square bores, and rounded industrial
// neon pipes. Faces: `IonKilnFace` in app/ui/yui/ion_kiln.yui.

#include "app/canvas/GlassBiome.h"

namespace tubarig
{

class IonKilnBiome final : public GlassBiome
{
public:
    IonKilnBiome();
    static const GlassLook& lookOf() noexcept;

protected:
    yup::Path silhouette (yup::Rectangle<float> r, float z, float grow) const override;
    void paintFloor (const BiomeFrame&, const CanvasViewport&) const override;
    void paintOpticsNative (const BiomeFrame&, yup::Rectangle<float> r, int lod) const override;
    void paintCableDetail (const BiomeFrame&, const CordGeometry&, int, const std::vector<CordGeometry::Interval>&, float, float, float, yup::Color) const override;
    void addSocket (const BiomeFrame&, const BoxPorts::Port&, bool input, float limit, SocketPaths&) const override;
    yup::Path keyCapShape (yup::Rectangle<float> r) const override;
};

} // namespace tubarig
