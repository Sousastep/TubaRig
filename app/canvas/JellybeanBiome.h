// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// Jellybean (build/biome-evidence/step6-codex-glass-specs.md §10): squat raspberry-gel lentils with
// domed ends, bonded socket ears, candy centres and a mint-and-apricot glow, and gravity-sagging
// candy ropes. Faces: `JellybeanFace` in app/ui/yui/jellybean.yui.

#include "app/canvas/GlassBiome.h"

namespace tubarig
{

class JellybeanBiome final : public GlassBiome
{
public:
    JellybeanBiome();
    static const GlassLook& lookOf() noexcept;

protected:
    yup::Path silhouette (yup::Rectangle<float> r, float z, float grow) const override;
    void paintFloor (const BiomeFrame&, const CanvasViewport&) const override;
    void paintOpticsNative (const BiomeFrame&, yup::Rectangle<float> r, int lod) const override;
    void paintSocketBonds (const BiomeFrame&, const BoxPaintState&, const BoxPorts&) const override;
    void paintCableDetail (const BiomeFrame&, const CordGeometry&, int, const std::vector<CordGeometry::Interval>&, float, float, float, yup::Color) const override;
    void addSocket (const BiomeFrame&, const BoxPorts::Port&, bool input, float limit, SocketPaths&) const override;
    yup::Path keyCapShape (yup::Rectangle<float> r) const override;
};

} // namespace tubarig
