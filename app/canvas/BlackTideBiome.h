// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// Black Tide (build/biome-evidence/step6-codex-glass-specs.md §9): smoked optical slides with two
// soft diagonal corners over midnight water, a cyan rim and a violet crescent, round bezels with
// a hollow iris, and liquid-glass cubic cables. Faces: `BlackTideFace` in app/ui/yui/black_tide.yui.

#include "app/canvas/GlassBiome.h"

namespace tubarig
{

class BlackTideBiome final : public GlassBiome
{
public:
    BlackTideBiome();
    static const GlassLook& lookOf() noexcept;

protected:
    yup::Path silhouette (yup::Rectangle<float> r, float z, float grow) const override;
    void paintFloor (const BiomeFrame&, const CanvasViewport&) const override;
    void paintOpticsNative (const BiomeFrame&, yup::Rectangle<float> r, int lod) const override;
    void paintLiveOptics (const BiomeFrame&, yup::Rectangle<float>, int) const override;
    void addSocket (const BiomeFrame&, const BoxPorts::Port&, bool input, float limit, SocketPaths&) const override;
    yup::Path keyCapShape (yup::Rectangle<float> r) const override;
};

} // namespace tubarig
