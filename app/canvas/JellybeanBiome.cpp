// SPDX-License-Identifier: GPL-2.0-or-later
#include "JellybeanBiome.h"
#include "Canvas.h"
#include "app/ui/Theme.h"

#include <cmath>

namespace tubarig
{

using namespace biomepaint;

const GlassLook& JellybeanBiome::lookOf() noexcept
{
    static const GlassLook look {
        "jellybean.yui", "JellybeanFace", CurveRouter::Mode::rope,
        BoxMetrics { 34.0f, 18.0f, 0.5f, 1.5f, 6.0f },
        BoxTypography { "Avenir Next", "Demi Bold", "Gill Sans", "Bold", 15.0f, false },
        0xff100015u, 0xff702345u,
        GlassLook::Shadow { 8.0f, 15.0f, 20.0f, 32.0f, 0.29f, 0.14f },
        GlassLook::Shadow { 14.0f, 24.0f, 16.0f, 22.0f, 0.62f, 0.32f },
        5.5f, 3.8f, 1.0f, 8.0f, 0.12f,
        0xff4a1840u, 0xff5e1c44u,
        0.58f, 1.15f, 6.0f, 4.0f,
        0.0f, 2,
        ecology::CritterKind::guineaPig
    };
    return look;
}

JellybeanBiome::JellybeanBiome() : GlassBiome (lookOf()) {}

yup::Path JellybeanBiome::silhouette (yup::Rectangle<float> r, float, float grow) const
{
    const auto b = r.enlarged (grow);
    yup::Path p;
    p.addRoundedRectangle (b, 0.5f * std::min (b.getWidth(), b.getHeight()));
    return p;
}

void JellybeanBiome::paintFloor (const BiomeFrame& f, const CanvasViewport& view) const
{
    // A sparse field of paired tiny sugar dots, 56 u pitch, in one cached 112 u tile
    constexpr float period = 112.0f, pitch = 56.0f;
    paintTiles (f, view, period, mix (f.colors.paper, f.colors.detail, 0.14f), [] (yup::Graphics& tg, float zb)
    {
        yup::Path dots;
        for (int i = 0; i < 2; ++i)
            for (int j = 0; j < 2; ++j)
            {
                const float cx = (20.0f + pitch * static_cast<float> (i)) * zb, cy = (24.0f + pitch * static_cast<float> (j)) * zb;
                const float r = 0.85f * zb;
                dots.addCenteredEllipse (cx, cy, r, r);
                dots.addCenteredEllipse (cx + 2.6f * zb, cy + 0.9f * zb, r, r);
            }
        tg.fillPath (dots);
    });
}

void JellybeanBiome::paintOpticsNative (const BiomeFrame& f, yup::Rectangle<float> r, int lod) const
{
    // Native copy of jellybean.yui: the top reflection (4 u), the gloss on the left dome, the raspberry
    // meniscus, the apricot foot and, close up, the pinprick
    auto& g = f.g;
    const auto& c = f.colors;
    const bool dark = theme::mode() != theme::Mode::light;
    const float z = f.zoom, h = r.getHeight();
    const auto shape = silhouette (r, z, 0.0f);
    const auto saved = g.saveState();
    g.setClipPath (shape);
    g.setFillColorGradient (yup::ColorGradient (yup::Color (0xffffffffu).withAlpha (dark ? 0.42f : 0.7f), r.getX(), r.getY(),
                                                yup::Color (0xffffffffu).withAlpha (0.0f), r.getX(), r.getY() + 4.0f * z));
    g.fillRect (r.getX(), r.getY(), r.getWidth(), 4.0f * z);
    if (lod >= 1)
    {
        g.setFeather (2.5f * z);
        g.setFillColor (c.audio.withAlpha (dark ? 0.55f : 0.32f));
        g.fillRect (r.getX() + 0.5f * h, r.getBottom() - 3.5f * z, r.getWidth() - h, 3.0f * z);
        g.setFeather (0.0f);
        g.setFillColorGradient (yup::ColorGradient (yup::Color (0xffffb054u).withAlpha (dark ? 0.3f : 0.26f), r.getRight() - 4.0f * z, r.getBottom() - 7.0f * z,
                                                    yup::Color (0xffffb054u).withAlpha (0.0f), r.getRight() + 10.0f * z, r.getBottom() - 7.0f * z,
                                                    yup::ColorGradient::Radial));
        g.fillRect (r.getRight() - 18.0f * z, r.getY(), 18.0f * z, h);
    }
    yup::Path gloss;
    gloss.moveTo (r.getX() + 5.2f * z, r.getY() + 13.0f * z);
    gloss.quadTo (r.getX() + 14.0f * z, r.getY() + 4.6f * z, r.getX() + 6.9f * z, r.getY() + 6.3f * z);  // end, then control
    g.setFeather (0.6f * z);
    g.setStrokeColor (yup::Color (0xffffffffu).withAlpha (dark ? 0.7f : 0.95f));
    g.setStrokeWidth (2.0f * z);
    g.setStrokeCap (yup::StrokeCap::Round);
    g.strokePath (gloss);
}

void JellybeanBiome::addSocket (const BiomeFrame& f, const BoxPorts::Port& p, bool, float limit, SocketPaths& out) const
{
    // Connected: a candy centre r 2.4 u with a white glint; empty: an open bore; modulation: a tiny
    // four-point star
    const float z = f.zoom, px = 1.0f / std::max (0.5f, f.displayScale);
    const float r = std::max (px, std::min (2.4f * z, 0.55f * limit));
    const float cx = p.center.getX(), cy = p.center.getY();
    if (p.modulation)
    {
        const float o = 1.35f * r, i = 0.38f * r;
        auto& star = p.connected ? out.modFill : out.modLine;
        if (! p.connected)
            out.base.addCenteredEllipse (cx, cy, 0.6f * r, 0.6f * r);
        star.moveTo (cx, cy - o);
        star.lineTo (cx + i, cy - i);
        star.lineTo (cx + o, cy);
        star.lineTo (cx + i, cy + i);
        star.lineTo (cx, cy + o);
        star.lineTo (cx - i, cy + i);
        star.lineTo (cx - o, cy);
        star.lineTo (cx - i, cy - i);
        star.closeSubPath();
        return;
    }
    if (p.connected)
    {
        out.socketFill.addCenteredEllipse (cx, cy, r, r);
        if (! f.highContrast && lodOf (z) >= 1)
            out.glint.addCenteredEllipse (cx - 0.35f * r, cy - 0.45f * r, 0.25f * r, 0.2f * r);
        return;
    }
    out.base.addCenteredEllipse (cx, cy, r, r);
    out.socketLine.addCenteredEllipse (cx, cy, r, r);
}

void JellybeanBiome::paintSocketBonds (const BiomeFrame& f, const BoxPaintState& st, const BoxPorts& ports) const
{
    // A terminal beyond the dome (x 4.5 u lies outside a mathematical pill): a bonded round ear
    // r 4.5 u on the real terminal, with a 3 u neck into the dome
    auto& g = f.g;
    const auto& c = f.colors;
    const auto r = st.bounds;
    const float z = f.zoom, h = r.getHeight(), rad = 0.5f * h, px = 1.0f / std::max (0.5f, f.displayScale);
    const bool dark = theme::mode() != theme::Mode::light, hc = f.highContrast;
    const float span = r.getWidth() - Canvas::portWidth * z;
    yup::Path fill, rim;
    for (const bool input : { true, false })
    {
        const auto list = input ? ports.inputs : ports.outputs;
        const float pitch = list.size() <= 1 ? 1.0e6f : span / static_cast<float> (list.size() - 1);
        const float ear = std::max (px, std::min (4.5f * z, 0.5f * (pitch - px)));
        for (const auto& p : list)
        {
            const float cx = p.center.getX(), cy = p.center.getY();
            const float dx = cx < r.getX() + rad ? r.getX() + rad - cx : (cx > r.getRight() - rad ? cx - (r.getRight() - rad) : 0.0f);
            if (dx <= 0.0f)
                continue;
            const float drop = rad - std::sqrt (std::max (0.0f, rad * rad - dx * dx)) + 0.75f * z;  // to the dome, plus a bond
            const float neck = std::min (3.0f * z, 1.4f * ear);
            const float y0 = input ? cy : cy - drop, y1 = input ? cy + drop : cy;
            fill.addRectangle (cx - 0.5f * neck, y0, neck, y1 - y0);
            fill.addCenteredEllipse (cx, cy, ear, ear);
            rim.addCenteredEllipse (cx, cy, ear, ear);
        }
    }
    if (fill.isEmpty())
        return;
    g.setFillColor (hc ? c.face : mix (c.paper, c.face, coatAlpha (dark)));
    g.fillPath (fill);
    g.setStrokeColor (hc ? c.ink : c.outline);
    g.setStrokeWidth (hc ? 1.25f : std::max (px, std::min (1.0f, 0.6f * z)));
    g.strokePath (rim);
}

void JellybeanBiome::paintCableDetail (const BiomeFrame& f, const CordGeometry& geo, int cord, const std::vector<CordGeometry::Interval>& exposedRuns,
                                       float, float coreW, float s, yup::Color colour) const
{
    // Twisted candy, close up: a slanted S-shaped stripe every 9 u (never near the latency ticks)
    const float z = f.zoom;
    const float L = geo.runs()[static_cast<std::size_t> (cord)].length;
    yup::Path marks;
    for (float d = 9.0f; d < L - 9.0f; d += 9.0f)
    {
        const float t = d / L;
        if (! std::any_of (exposedRuns.begin(), exposedRuns.end(), [t, L] (CordGeometry::Interval v) { return t - 1.5f / L >= v.enter && t + 1.5f / L <= v.exit; })
            || ! clearOfTicks (geo, cord, t, z, 1.5f * z))
            continue;
        const auto sm = CurveRouter::tickSample (geo, cord, d);
        const yup::Point<float> at = f.project (sm.position), tan (sm.tangent.x, sm.tangent.y), nrm (-tan.getY(), tan.getX());
        const auto a = nrm * (0.5f * coreW), b = tan * (1.5f * z);
        marks.moveTo (at - a - b);
        const auto c0 = at - a + b * 0.2f, c1 = at + a - b * 0.2f;
        marks.cubicTo (c0, c1.getX(), c1.getY(), (at + a + b).getX(), (at + a + b).getY());
    }
    if (marks.isEmpty())
        return;
    const bool dark = theme::mode() != theme::Mode::light;
    emit (marks, mix (colour, yup::Color (dark ? lookOf().jacketDark : lookOf().jacketLight), 0.4f),
          std::max (1.0f / std::max (0.5f, f.displayScale), 1.1f * s), yup::StrokeCap::Butt);
}

yup::Path JellybeanBiome::keyCapShape (yup::Rectangle<float> r) const
{
    yup::Path p;
    p.addEllipse (r);
    return p;
}

} // namespace tubarig
