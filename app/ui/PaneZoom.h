// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <yup_gui/yup_gui.h>

#include <algorithm>
#include <cmath>

namespace tubarig::zoom
{

/** Per-pane zoom (Cmd+= / Cmd+- over a pane). Steps of ~12 %, 50..200 %. */
constexpr float minZoom = 0.5f, maxZoom = 2.0f, step = 1.12f;

inline float stepped (float z, int direction) noexcept
{
    if (direction == 0)
        return 1.0f;
    const float next = z * (direction > 0 ? step : 1.0f / step);
    return std::abs (next - 1.0f) < 0.03f ? 1.0f : std::clamp (next, minZoom, maxZoom);  // land on 100 % exactly
}

/** Lays a component out in `area` (its parent's coordinates) at `scale`: it gets a smaller (or
    larger) local size and a scaling transform, so everything it paints and every mouse position
    it sees is scaled with it (YUP routes input through Component transforms). */
inline void setBounds (yup::Component& c, yup::Rectangle<float> area, float scale)
{
    c.setTransform (std::abs (scale - 1.0f) < 1.0e-4f ? yup::AffineTransform() : yup::AffineTransform::scaling (scale));
    c.setBounds ({ area.getX(), area.getY(), area.getWidth() / scale, area.getHeight() / scale });
}

} // namespace tubarig::zoom
