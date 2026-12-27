// SPDX-License-Identifier: GPL-2.0-or-later
#include "CanvasBiome.h"
#include "Canvas.h"

namespace tubarig
{
CordGeometry::Box geometryBox (const Canvas& canvas, const CanvasBox& box)
{
    static_assert (Canvas::portWidth == 9.0f, "Keep CordGeometry::port aligned with Canvas");
    const auto b = canvas.boxBounds (box);
    return { box.id, { b.getX(), b.getY(), b.getWidth(), b.getHeight() }, box.numInputs, box.numOutputs };
}

CordGeometry::Cord geometryCord (const CanvasCord& cord)
{
    using Style = CordGeometry::Style;
    const auto style = [] (CordStyle s)
    {
        switch (s)
        {
            case CordStyle::audio: return Style::audio;
            case CordStyle::control: return Style::control;
            case CordStyle::dotted: return Style::dotted;
            case CordStyle::dashed: return Style::dashed;
            case CordStyle::doubled: return Style::doubled;
            case CordStyle::mod: return Style::mod;
        }
        return Style::audio;
    };
    return { cord.from, cord.fromPort, cord.to, cord.toPort, style (cord.style), cord.uncompensated, cord.faded };
}
} // namespace tubarig
