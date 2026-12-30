// SPDX-License-Identifier: GPL-2.0-or-later
#include "IonKilnBiome.h"
#include "app/ui/Theme.h"

#include <cmath>

namespace tubarig
{

using namespace biomepaint;

const GlassLook& IonKilnBiome::lookOf() noexcept
{
    static const GlassLook look {
        "ion_kiln.yui", "IonKilnFace", CurveRouter::Mode::pipe,
        BoxMetrics { 32.0f, 13.0f, 0.0f, 2.0f, 5.0f, 11.0f },  // ports inset: clear of the chamfers
        BoxTypography { "DIN Alternate", "Bold", "Avenir Next Condensed", "Bold", 16.0f, false },
        0xff030907u, 0xff33412cu,
        GlassLook::Shadow { 13.0f, 12.0f, 7.0f, 25.0f, 0.24f, 0.14f },
        GlassLook::Shadow { 24.0f, 20.0f, 4.0f, 13.0f, 0.66f, 0.31f },
        7.0f, 4.5f, 0.8f, 10.0f, 0.13f,
        0xff2a312au, 0xff38433au,
        0.52f, 1.0f, 6.0f, 0.0f,
        0.0f, 2,
        ecology::CritterKind::inchworm
    };
    return look;
}

IonKilnBiome::IonKilnBiome() : GlassBiome (lookOf()) {}

yup::Path IonKilnBiome::silhouette (yup::Rectangle<float> r, float z, float grow) const
{
    // Eight sides: 6 u chamfers (an outward offset keeps the chamfer's 45 degrees)
    const auto b = r.enlarged (grow);
    const float c = std::clamp (6.0f * z + grow * 0.41421356f, 0.0f, 0.5f * std::min (b.getWidth(), b.getHeight()));
    const float x0 = b.getX(), y0 = b.getY(), x1 = b.getRight(), y1 = b.getBottom();
    yup::Path p;
    p.moveTo (x0 + c, y0);
    p.lineTo (x1 - c, y0);
    p.lineTo (x1, y0 + c);
    p.lineTo (x1, y1 - c);
    p.lineTo (x1 - c, y1);
    p.lineTo (x0 + c, y1);
    p.lineTo (x0, y1 - c);
    p.lineTo (x0, y0 + c);
    p.closeSubPath();
    return p;
}

void IonKilnBiome::paintFloor (const BiomeFrame& f, const CanvasViewport& view) const
{
    // Two thin registration lines every 96 u: channels milled into the refractory floor
    const float z = f.zoom;
    if (z < 0.4f)
        return;
    auto& g = f.g;
    const auto v = view.bounds;
    const float top = (v.getY() - f.offset.getY()) / z, bottom = (v.getBottom() - f.offset.getY()) / z;
    yup::Path lines;
    for (int k = static_cast<int> (std::floor (top / 96.0f)); static_cast<float> (k) * 96.0f <= bottom; ++k)
        for (const float dy : { 0.0f, 3.0f })
        {
            const float y = (static_cast<float> (k) * 96.0f + dy) * z + f.offset.getY();
            lines.moveTo (v.getX(), y);
            lines.lineTo (v.getRight(), y);
        }
    g.setStrokeColor (f.colors.grid);
    g.setStrokeWidth (0.75f);
    g.strokePath (lines);
}

void IonKilnBiome::paintOpticsNative (const BiomeFrame& f, yup::Rectangle<float> r, int lod) const
{
    // Native copy of ion_kiln.yui: the inner contour (inset 3 u, stopping at each chamfer), the
    // lime cut ends, the upper-left specular, the amber furnace edge and, close up, the prism facet
    auto& g = f.g;
    const auto& c = f.colors;
    const bool dark = theme::mode() != theme::Mode::light;
    const float z = f.zoom, ch = 6.0f * z;
    const float x0 = r.getX(), y0 = r.getY(), x1 = r.getRight(), y1 = r.getBottom();
    const float px = 1.0f / std::max (0.5f, f.displayScale);
    {
        const auto saved = g.saveState();
        g.setClipPath (silhouette (r, z, 0.0f));
        g.setFillColor (c.audio.withAlpha (dark ? 0.24f : 0.2f));
        g.fillRect (x0, y0, 3.0f * z, r.getHeight());
        g.fillRect (x1 - 3.0f * z, y0, 3.0f * z, r.getHeight());
    }
    if (lod >= 1)
    {
        yup::Path inner;
        const float i = 3.0f * z;
        inner.moveTo (x0 + ch, y0 + i); inner.lineTo (x1 - ch, y0 + i);
        inner.moveTo (x0 + ch, y1 - i); inner.lineTo (x1 - ch, y1 - i);
        inner.moveTo (x0 + i, y0 + ch); inner.lineTo (x0 + i, y1 - ch);
        inner.moveTo (x1 - i, y0 + ch); inner.lineTo (x1 - i, y1 - ch);
        g.setStrokeColor (c.outline.withAlpha (0.5f));
        g.setStrokeWidth (std::max (px, 0.5f * z));
        g.strokePath (inner);
    }
    yup::Path spec;
    spec.moveTo (x0 + 2.8f * z, y0 + ch + 5.0f * z);
    spec.lineTo (x0 + 2.8f * z, y0 + ch + 1.0f * z);
    spec.lineTo (x0 + ch + 1.0f * z, y0 + 2.8f * z);
    spec.lineTo (x0 + ch + 11.0f * z, y0 + 2.8f * z);
    g.setStrokeColor (yup::Color (0xffffffffu).withAlpha (dark ? 0.7f : 0.9f));
    g.setStrokeWidth (1.0f * z);
    g.strokePath (spec);
    {
        const auto saved = g.saveState();
        g.setClipPath (silhouette (r, z, 0.0f));
        const float top = y1 - 7.0f * z;
        g.setFillColorGradient (yup::ColorGradient (c.mod.withAlpha (0.0f), x0, top, c.mod.withAlpha (dark ? 0.6f : 0.34f), x0, y1 - 1.5f * z));
        g.fillRect (x0, top, r.getWidth(), 7.0f * z);
    }
    if (lod >= 2)
    {
        yup::Path prism;
        prism.moveTo (x1 - 9.0f * z, y0);
        prism.lineTo (x1 - 6.5f * z, y0);
        prism.lineTo (x1 - 3.5f * z, y1);
        prism.lineTo (x1 - 6.0f * z, y1);
        prism.closeSubPath();
        const auto saved = g.saveState();
        g.setClipPath (silhouette (r, z, 0.0f));
        g.setFillColor (yup::Color (0xffffffffu).withAlpha (dark ? 0.16f : 0.35f));
        g.fillPath (prism);
    }
}

void IonKilnBiome::addSocket (const BiomeFrame& f, const BoxPorts::Port& p, bool, float limit, SocketPaths& out) const
{
    // A rectangular 7 x 5 u collar with a square bore; connected adds a 3 u hot square, modulation
    // a diagonally split bore
    const float z = f.zoom, px = 1.0f / std::max (0.5f, f.displayScale);
    const float hw = std::max (px, std::min (3.5f * z, limit)), hh = std::min (2.5f * z, hw);
    const float cx = p.center.getX(), cy = p.center.getY();
    out.base.addRectangle (cx - hw, cy - hh, 2.0f * hw, 2.0f * hh);
    out.rim.addRectangle (cx - hw, cy - hh, 2.0f * hw, 2.0f * hh);
    const float b = std::max (px, std::min (1.5f * z, 0.75f * hh));
    if (p.modulation)
    {
        out.modLine.addRectangle (cx - b, cy - b, 2.0f * b, 2.0f * b);
        if (p.connected)
        {
            out.modFill.moveTo (cx + b, cy - b);
            out.modFill.lineTo (cx + b, cy + b);
            out.modFill.lineTo (cx - b, cy + b);
            out.modFill.closeSubPath();
        }
        else
        {
            out.modLine.moveTo (cx - b, cy + b);
            out.modLine.lineTo (cx + b, cy - b);
        }
        return;
    }
    (p.connected ? out.socketFill : out.socketLine).addRectangle (cx - b, cy - b, 2.0f * b, 2.0f * b);
}

void IonKilnBiome::paintCableDetail (const BiomeFrame& f, const CordGeometry& geo, int cord, const std::vector<CordGeometry::Interval>& exposedRuns,
                                     float jacketW, float, float s, yup::Color) const
{
    // A transverse ferrule at each end of a long straight crossbar (never on short bends or beside
    // the latency ticks)
    const auto* route = geo.route (cord);
    if (route == nullptr)
        return;
    const float z = f.zoom, L = geo.runs()[static_cast<std::size_t> (cord)].length;
    yup::Path bands;
    const auto& pts = route->points;
    for (std::size_t k = 0; k + 1 < pts.size(); ++k)
    {
        const auto a = pts[k].position, b = pts[k + 1].position;
        if (std::abs (a.y - b.y) > 0.01f || std::abs (b.x - a.x) < 40.0f)
            continue;
        for (const float d : { pts[k].distance + 4.0f, pts[k + 1].distance - 4.0f })
        {
            const float t = d / L;
            if (! std::any_of (exposedRuns.begin(), exposedRuns.end(), [t, L] (CordGeometry::Interval v) { return t - 2.0f / L >= v.enter && t + 2.0f / L <= v.exit; })
                || ! clearOfTicks (geo, cord, t, z, 3.0f * z))
                continue;
            const auto sm = CurveRouter::tickSample (geo, cord, d);
            const yup::Point<float> at = f.project (sm.position), nrm (-sm.tangent.y, sm.tangent.x);
            const float half = 0.5f * jacketW + 1.0f;
            bands.moveTo (at - nrm * half);
            bands.lineTo (at + nrm * half);
        }
    }
    if (bands.isEmpty())
        return;
    const bool dark = theme::mode() != theme::Mode::light;
    emit (bands, mix (yup::Color (dark ? lookOf().jacketDark : lookOf().jacketLight), f.colors.ink, 0.35f), 2.0f * s, yup::StrokeCap::Butt);
}

yup::Path IonKilnBiome::keyCapShape (yup::Rectangle<float> r) const
{
    const float c = 0.22f * r.getWidth();
    yup::Path p;
    p.moveTo (r.getX() + c, r.getY());
    p.lineTo (r.getRight() - c, r.getY());
    p.lineTo (r.getRight(), r.getY() + c);
    p.lineTo (r.getRight(), r.getBottom() - c);
    p.lineTo (r.getRight() - c, r.getBottom());
    p.lineTo (r.getX() + c, r.getBottom());
    p.lineTo (r.getX(), r.getBottom() - c);
    p.lineTo (r.getX(), r.getY() + c);
    p.closeSubPath();
    return p;
}

} // namespace tubarig
