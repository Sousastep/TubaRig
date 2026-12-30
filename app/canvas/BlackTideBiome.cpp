// SPDX-License-Identifier: GPL-2.0-or-later
#include "BlackTideBiome.h"
#include "app/ui/Theme.h"

namespace tubarig
{

using namespace biomepaint;

const GlassLook& BlackTideBiome::lookOf() noexcept
{
    static const GlassLook look {
        "black_tide.yui", "BlackTideFace", CurveRouter::Mode::liquidGlass,
        BoxMetrics { 30.0f, 12.0f, 0.0f, 1.0f, 5.0f, 13.0f },  // ports inset: clear of the big round corners
        BoxTypography { "Optima", "Bold", "Gill Sans", "SemiBold", 15.0f, false },
        0xff000516u, 0xff193657u,
        GlassLook::Shadow { 9.0f, 13.0f, 12.0f, 29.0f, 0.26f, 0.13f },
        GlassLook::Shadow { 18.0f, 22.0f, 8.0f, 18.0f, 0.58f, 0.30f },
        6.0f, 3.6f, 0.85f, 9.0f, 0.15f,
        0xff03101eu, 0xff12384bu,
        0.62f, 1.0f, 5.0f, 3.0f,
        0.24f, 1,
        ecology::CritterKind::jellyfish
    };
    return look;
}

BlackTideBiome::BlackTideBiome() : GlassBiome (lookOf()) {}

yup::Path BlackTideBiome::silhouette (yup::Rectangle<float> r, float z, float grow) const
{
    // Top-left and bottom-right radius 9 u, the other corners 2 u
    const auto b = r.enlarged (grow);
    const float cap = 0.5f * std::min (b.getWidth(), b.getHeight());
    const float big = std::clamp (9.0f * z + grow, 0.0f, cap), small = std::clamp (2.0f * z + grow, 0.0f, cap);
    yup::Path p;
    p.addRoundedRectangle (b, big, small, small, big);
    return p;
}

void BlackTideBiome::paintFloor (const BiomeFrame& f, const CanvasViewport& view) const
{
    // One very low-contrast radial wash of grid at the upper left, and a little marine snow
    auto& g = f.g;
    const auto& c = f.colors;
    const auto v = view.bounds;
    const float reach = 0.62f * std::max (v.getWidth(), v.getHeight());
    g.setFillColorGradient (yup::ColorGradient (c.grid, v.getX() + 0.12f * v.getWidth(), v.getY() + 0.1f * v.getHeight(),
                                                c.grid.withAlpha (0.0f), v.getX() + 0.12f * v.getWidth() + reach, v.getY() + 0.1f * v.getHeight(),
                                                yup::ColorGradient::Radial));
    g.fillRect (v);
    paintTiles (f, view, 224.0f, mix (c.paper, c.detail, 0.2f), [] (yup::Graphics& tg, float zb)
    {
        // x, y and radius of each flake (canvas units), clear of the tile's edges
        static constexpr float flakes[][3] = { { 21, 38, 0.6f }, { 63, 151, 1.0f }, { 88, 17, 0.5f }, { 104, 92, 0.7f }, { 139, 203, 0.5f },
                                               { 157, 58, 1.1f }, { 183, 129, 0.6f }, { 207, 23, 0.7f }, { 38, 209, 0.5f }, { 212, 187, 0.8f } };
        yup::Path snow;
        for (const auto& k : flakes)
            snow.addCenteredEllipse (k[0] * zb, k[1] * zb, k[2] * zb, k[2] * zb);
        tg.fillPath (snow);
    });
}

void BlackTideBiome::paintOpticsNative (const BiomeFrame& f, yup::Rectangle<float> r, int lod) const
{
    // Native copy of black_tide.yui's optical body: a thin bevel, the bounce welling up from the
    // belly, one long soft specular and, close up, the violet crescent
    auto& g = f.g;
    const auto& c = f.colors;
    const bool dark = theme::mode() != theme::Mode::light;
    const float z = f.zoom;
    g.setStrokeColor (yup::Color (0xffffffffu).withAlpha (dark ? 0.1f : 0.4f));
    g.setStrokeWidth (std::max (1.0f, 1.0f * z));
    g.strokePath (silhouette (r, z, -1.5f * z));
    if (lod >= 1)
    {
        const auto saved = g.saveState();
        g.setClipPath (silhouette (r, z, 0.0f));
        const float y0 = r.getBottom() - 7.0f * z;
        g.setFillColorGradient (yup::ColorGradient (c.audio.withAlpha (0.0f), r.getX(), y0, c.audio.withAlpha (dark ? 0.4f : 0.26f), r.getX(), r.getBottom()));
        g.fillRect (r.getX(), y0, r.getWidth(), 7.0f * z);
    }
    {
        const auto saved = g.saveState();
        g.setFeather (1.4f * z);
        g.setFillColor (yup::Color (0xffffffffu).withAlpha (dark ? 0.32f : 0.7f));
        g.fillEllipse (r.getX() + 5.0f * z, r.getY() + 2.0f * z, 12.0f * z, 1.6f * z);
    }
    if (lod >= 2)
    {
        yup::Path crescent;
        const float x = r.getRight() - 1.4f * z, y0 = r.getY() + 7.0f * z, y1 = r.getBottom() - 9.0f * z;
        crescent.moveTo (x, y0);
        crescent.quadTo (x, y1, x - 2.4f * z, 0.5f * (y0 + y1));
        crescent.quadTo (x, y0, x - 1.0f * z, 0.5f * (y0 + y1));
        g.setFillColor (c.mod.withAlpha (dark ? 0.6f : 0.45f));
        g.fillPath (crescent);
    }
}

void BlackTideBiome::paintLiveOptics (const BiomeFrame& f, yup::Rectangle<float> r, int) const
{
    // The top rim: white into audio, brightest over the first 35 %
    auto& g = f.g;
    const float z = f.zoom;
    const float x0 = r.getX() + 7.0f * z, x1 = r.getRight() - 2.0f * z, y = r.getY() + 0.9f * z;
    if (x1 - x0 < 4.0f * z)
        return;
    const auto white = yup::Color (0xffffffffu).withAlpha (0.95f);
    yup::ColorGradient grad (yup::ColorGradient::Linear, { yup::ColorGradient::ColorStop (white, x0, y, 0.0f), yup::ColorGradient::ColorStop (white.withAlpha (0.85f), x0 + 0.35f * (x1 - x0), y, 0.35f),
                                                           yup::ColorGradient::ColorStop (f.colors.audio, x1, y, 1.0f) });
    g.setStrokeColorGradient (grad);
    g.setStrokeWidth (std::max (1.0f, 1.0f * z));
    yup::Path rim;
    rim.moveTo (x0, y);
    rim.lineTo (x1, y);
    g.strokePath (rim);
}

void BlackTideBiome::addSocket (const BiomeFrame& f, const BoxPorts::Port& p, bool, float limit, SocketPaths& out) const
{
    // A round 3.5 u bezel with a hollow 2 u iris (filled when connected); modulation a diamond cut
    const float z = f.zoom, px = 1.0f / std::max (0.5f, f.displayScale);
    const float r = std::max (px, std::min (3.5f * z, limit)), iris = std::max (px, 0.57f * r);
    const float cx = p.center.getX(), cy = p.center.getY();
    out.base.addCenteredEllipse (cx, cy, r, r);
    out.rim.addCenteredEllipse (cx, cy, r, r);
    if (p.modulation)
    {
        const float d = 1.2f * iris;
        auto& cut = p.connected ? out.modFill : out.modLine;
        cut.moveTo (cx, cy - d);
        cut.lineTo (cx + d, cy);
        cut.lineTo (cx, cy + d);
        cut.lineTo (cx - d, cy);
        cut.closeSubPath();
    }
    else
    {
        (p.connected ? out.socketFill : out.socketLine).addCenteredEllipse (cx, cy, iris, iris);
    }
    if (! f.highContrast && lodOf (z) >= 2 && r >= 2.5f * z)
        out.glint.addCenteredEllipse (cx - 0.47f * r, cy - 0.47f * r, 0.15f * r, 0.15f * r);
}

yup::Path BlackTideBiome::keyCapShape (yup::Rectangle<float> r) const
{
    // The slide's diagonal corners, carried to the key cap
    const float big = 0.38f * r.getWidth(), small = 0.1f * r.getWidth();
    yup::Path p;
    p.addRoundedRectangle (r, big, small, small, big);
    return p;
}

void BlackTideBiome::paintCableDetail (const BiomeFrame& f, const CordGeometry& geo, int cord, const std::vector<CordGeometry::Interval>& exposedRuns,
                                       float, float coreW, float s, yup::Color colour) const
{
    // Photophores: glow beads strung along the cable, closest near the outlet (never near the ends
    // or the latency ticks)
    const auto* route = geo.route (cord);
    if (route == nullptr)
        return;
    const float z = f.zoom, L = route->length;
    yup::Path aura, bead;
    float gap = 38.0f;
    for (float d = 30.0f; d < L - 24.0f; d += gap, gap = std::min (96.0f, gap * 1.25f))
    {
        const float t = d / L, reach = 4.0f / L;
        if (! std::any_of (exposedRuns.begin(), exposedRuns.end(), [t, reach] (CordGeometry::Interval v) { return t - reach >= v.enter && t + reach <= v.exit; })
            || ! clearOfTicks (geo, cord, t, z, 4.0f * z))
            continue;
        const auto at = f.project (routeSample (*route, d).position);
        aura.addCenteredEllipse (at.getX(), at.getY(), 0.5f * coreW + 1.3f * s, 0.5f * coreW + 1.3f * s);
        bead.addCenteredEllipse (at.getX(), at.getY(), 1.1f * s, 1.1f * s);
    }
    const bool dark = theme::mode() != theme::Mode::light;
    emit (aura, colour.withAlpha (dark ? 0.35f : 0.3f), 0.0f, yup::StrokeCap::Butt, true);
    emit (bead, yup::Color (0xffffffffu).withAlpha (0.95f), 0.0f, yup::StrokeCap::Butt, true);
}

} // namespace tubarig
