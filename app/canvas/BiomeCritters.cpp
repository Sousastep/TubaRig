// SPDX-License-Identifier: GPL-2.0-or-later
#include "BiomeCritters.h"
#include "app/canvas/LivingBiome.h"
#include "app/ui/Theme.h"

#include <algorithm>
#include <cmath>
#include <span>

namespace tubarig
{

namespace
{
using ecology::Affine;
using ecology::CritterKind;
using living::rgb;

constexpr float tau = ecology::tau, deg = ecology::degrees;
// Stroke widths (local units) and the role opacities of the spec
constexpr float rim = 0.8f, interior = 0.45f, macro = 0.28f;
constexpr float aBody = 0.72f, aContour = 0.80f, aEye = 0.96f, aGlow = 0.84f, aHigh = 0.76f;

/** B (x) = sin^2 (pi x) on [0, 1], zero outside. */
float bumpIn (float x) noexcept { return x > 0.0f && x < 1.0f ? ecology::bump (x) : 0.0f; }

/** Builds a path in local units under an affine map to screen px (YUP's quadTo: end first). */
struct Pen
{
    yup::Path& p;
    Affine m;

    void move (float x, float y) const { const auto q = m (x, y); p.moveTo (q.x, q.y); }
    void line (float x, float y) const { const auto q = m (x, y); p.lineTo (q.x, q.y); }
    void cubic (float c1x, float c1y, float c2x, float c2y, float ex, float ey) const
    {
        const auto a = m (c1x, c1y), b = m (c2x, c2y), e = m (ex, ey);
        p.cubicTo (a.x, a.y, b.x, b.y, e.x, e.y);
    }
    void quad (float ex, float ey, float cx, float cy) const
    {
        const auto e = m (ex, ey), c = m (cx, cy);
        p.quadTo (e.x, e.y, c.x, c.y);
    }
    void close() const { p.closeSubPath(); }
    void segment (float x0, float y0, float x1, float y1) const { move (x0, y0); line (x1, y1); }
    void ellipse (float cx, float cy, float rx, float ry) const { living::addCircle (p, m * Affine::translation (cx, cy) * Affine::scaling (rx, ry)); }
    void disk (float cx, float cy, float r) const { ellipse (cx, cy, r, r); }
    void roundRect (float x0, float y0, float x1, float y1, float r) const
    {
        constexpr float c = 1.0f - 0.5522848f;
        move (x0 + r, y0);
        line (x1 - r, y0);
        cubic (x1 - r * c, y0, x1, y0 + r * c, x1, y0 + r);
        line (x1, y1 - r);
        cubic (x1, y1 - r * c, x1 - r * c, y1, x1 - r, y1);
        line (x0 + r, y1);
        cubic (x0 + r * c, y1, x0, y1 - r * c, x0, y1 - r);
        line (x0, y0 + r);
        cubic (x0, y0 + r * c, x0 + r * c, y0, x0 + r, y0);
        close();
    }
    /** An open arc (radians, +y down), as short chords. */
    void arc (float cx, float cy, float r, float a0, float a1) const
    {
        const int n = std::clamp (static_cast<int> (std::ceil (std::abs (a1 - a0) / 0.15f)), 2, 48);
        for (int i = 0; i <= n; ++i)
        {
            const float a = a0 + (a1 - a0) * static_cast<float> (i) / static_cast<float> (n);
            if (i == 0)
                move (cx + r * std::cos (a), cy + r * std::sin (a));
            else
                line (cx + r * std::cos (a), cy + r * std::sin (a));
        }
    }
};

void fillWith (yup::Graphics& g, const yup::Path& p, std::uint32_t hex, float alpha)
{
    if (p.isEmpty() || alpha <= 0.002f)
        return;
    g.setFillColor (rgb (hex, alpha));
    g.fillPath (p);
}

void strokeWith (yup::Graphics& g, const yup::Path& p, std::uint32_t hex, float alpha, float width)
{
    if (p.isEmpty() || alpha <= 0.002f || width <= 0.0f)
        return;
    g.setStrokeColor (rgb (hex, alpha));
    g.setStrokeWidth (width);
    g.strokePath (p);
}

/** A side view's x mirror, never quite flat. */
float mirrorOf (float facing) noexcept { return std::abs (facing) < 0.05f ? (facing < 0.0f ? -0.05f : 0.05f) : facing; }

struct ShadowSpec
{
    float y, rx, ry;
};

ShadowSpec shadowOf (CritterKind k) noexcept
{
    switch (k)
    {
        case CritterKind::jellyfish: return { 8.0f, 6.0f, 1.4f };
        case CritterKind::guineaPig: return { 5.9f, 7.0f, 1.4f };
        case CritterKind::inchworm: return { 2.6f, 7.0f, 1.0f };
        case CritterKind::scoutRobot: return { 6.6f, 6.0f, 1.2f };
        case CritterKind::cyberLadybug: return { 3.5f, 6.0f, 2.0f };
        case CritterKind::surveyDrone: return { 7.0f, 5.8f, 1.25f };
        case CritterKind::squirrel:
        case CritterKind::moth:
        case CritterKind::koi: break;
    }
    return { 6.0f, 6.0f, 1.2f };
}
} // namespace

BiomeCritterLayer::Palette BiomeCritterLayer::paletteOf (CritterKind k, bool dark) noexcept
{
    //                    B         S         T         EYE       G         H         SH        P0        P1
    switch (k)
    {
        case CritterKind::jellyfish:
            return dark ? Palette { 0x59C3D1, 0x947BD5, 0x6BB1BD, 0x10243E, 0xA4F7EC, 0xCFEFF7, 0x000516, 0x75EBDD, 0xB69BF3 }
                        : Palette { 0x278BA0, 0x7759B1, 0x205A72, 0x10243E, 0x087586, 0xD6FCFF, 0x193657, 0x218D9E, 0x856BBD };
        case CritterKind::guineaPig:
            return dark ? Palette { 0xDD9153, 0xAF486C, 0xD19978, 0x311625, 0xFF98B0, 0xFFE8C3, 0x100015, 0xFFACCD, 0xFFDB98 }
                        : Palette { 0xCC773A, 0xA63960, 0x763352, 0x311625, 0xE25E85, 0xFFE3B2, 0x702345, 0xD56D98, 0xC68749 };
        case CritterKind::inchworm:
            return dark ? Palette { 0xB1D949, 0xEDA250, 0x9DB566, 0x192519, 0xE4FF87, 0xFFF6C6, 0x030907, 0xF5AC51, 0xFFD089 }
                        : Palette { 0x91B72B, 0xD77922, 0x435D28, 0x192519, 0xC8E551, 0xFFFACD, 0x33412C, 0xC56E22, 0xB88229 };
        case CritterKind::scoutRobot:
            return dark ? Palette { 0x67AFA0, 0x38505A, 0x7BC1AB, 0x0B2630, 0x80E8E9, 0xCBFAE1, 0x041417, 0x61DBDB, 0x90DDAD }
                        : Palette { 0x429982, 0x456170, 0x184D47, 0x092833, 0x59DFE4, 0xDBFFF1, 0x203C38, 0x087484, 0x278063 };
        case CritterKind::cyberLadybug:
            return dark ? Palette { 0x382641, 0xBD427F, 0xD18AB3, 0x160F21, 0x63E5F1, 0xFEE6F4, 0x090410, 0x70D6E9, 0xE7B957 }
                        : Palette { 0x37283F, 0xC53C7C, 0x612952, 0x160F21, 0x56DAEB, 0xFFEAF9, 0x351938, 0x087D99, 0xB78424 };
        case CritterKind::surveyDrone:
            return dark ? Palette { 0xD4E4EE, 0x509BBF, 0x89C3DE, 0x132F48, 0x65DAF4, 0xF2FBFF, 0x021125, 0x65D5EE, 0xA4E4F6 }
                        : Palette { 0xF8FDFF, 0x55AAC7, 0x1C5071, 0x15354E, 0x5AD9F1, 0xFFFFFF, 0x1A4464, 0x087DA5, 0x418BA9 };
        case CritterKind::squirrel:
        case CritterKind::moth:
        case CritterKind::koi: break;
    }
    return { 0x808080, 0x808080, 0x404040, 0x101010, 0xffffff, 0xffffff, 0x000000, 0xffffff, 0xffffff };
}

struct BiomeCritterLayer::Ctx
{
    const BiomeFrame& f;
    yup::Graphics& g;
    const living::Field& field;
    const ecology::CritterPose& pose;
    Palette c;
    bool dark;
    float k, m, glow, f2, f3;

    /** A stroke width in local units, as screen px. */
    float w (float units) const noexcept { return field.line (k * units); }
};

yup::Path& BiomeCritterLayer::scratch (std::size_t i)
{
    auto& p = paths[std::min (i, paths.size() - 1)];
    p.clear();
    return p;
}

void BiomeCritterLayer::paint (const BiomeFrame& f, const CordGeometry& geo)
{
    if (f.highContrast || ! std::isfinite (f.zoom) || f.zoom <= 0.55f || viewport.isEmpty() || ! std::isfinite (viewport.getX())
        || ! std::isfinite (viewport.getY()) || ! std::isfinite (viewport.getWidth()) || ! std::isfinite (viewport.getHeight()))
        return;
    const living::Field field (f, viewport);
    const living::Clock clock (f);
    const auto tiers = living::Tiers::of (f);

    ecology::CritterInput in;
    in.kind = kind;
    in.t = clock.t;
    in.view = { field.x0, field.y0, field.x1 - field.x0, field.y1 - field.y0 };
    in.zoom = f.zoom;
    in.geo = &geo;
    in.signature = ecology::geometrySignature (geo);
    in.ornaments = false;
    in.motion = clock.motion;
    ecology::updateCritter (st, in, {});
    const auto& pose = st.pose;
    if (! pose.visible)
        return;
    const float A = pose.alpha * living::smoothstep (0.55f, 0.75f, f.zoom);
    if (A <= 0.002f)
        return;

    auto& g = f.g;
    const bool dark = theme::mode() != theme::Mode::light;
    const Ctx x { f, g, field, pose, paletteOf (kind, dark), dark, pose.scale, clock.motion, clock.glow, tiers.f2, tiers.f3 };
    {
        const auto saved = g.saveState();
        g.setClipPath (viewport);
        g.setOpacity (g.getOpacity() * A);
        g.setStrokeCap (yup::StrokeCap::Round);
        g.setStrokeJoin (yup::StrokeJoin::Round);

        // The animal (and its shadow) within R of its pivot, effects culled on their own
        const float R = ecology::critterReach (kind, x.k) + 4.0f * x.k;
        const bool seen = field.sees (pose.at.x, pose.at.y, R);
        if (seen)
            paintShadow (x);
        paintEffects (x);
        if (seen)
        {
            switch (kind)
            {
                case CritterKind::jellyfish: paintJellyfish (x); break;
                case CritterKind::guineaPig: paintGuineaPig (x); break;
                case CritterKind::inchworm: paintInchworm (x); break;
                case CritterKind::scoutRobot: paintScoutRobot (x); break;
                case CritterKind::cyberLadybug: paintCyberLadybug (x); break;
                case CritterKind::surveyDrone: paintSurveyDrone (x); break;
                case CritterKind::squirrel:
                case CritterKind::moth:
                case CritterKind::koi: break;
            }
        }
        g.setFeather (0.0f);
    }
    g.setFeather (0.0f);
    g.setStrokeCap (yup::StrokeCap::Butt);
    g.setStrokeJoin (yup::StrokeJoin::Miter);
}

void BiomeCritterLayer::paintShadow (const Ctx& x)
{
    const auto s = shadowOf (kind);
    auto& p = scratch (0);
    const auto c = x.f.project ({ x.pose.at.x, x.pose.at.y + s.y * x.k });
    const float u = x.k * x.f.zoom;
    p.addCenteredEllipse (c.getX(), c.getY(), s.rx * u, s.ry * u);
    x.g.setFeather (1.2f * u);
    fillWith (x.g, p, x.c.shadow, x.dark ? 0.16f : 0.12f);
    x.g.setFeather (0.0f);
}

void BiomeCritterLayer::paintEffects (const Ctx& x)
{
    auto& g = x.g;
    const auto& pose = x.pose;
    const float z = x.f.zoom;

    // Scans: continuous arcs about the unbobbed pivot
    if (pose.scanPhase >= 0.0f && (kind == CritterKind::scoutRobot || kind == CritterKind::surveyDrone))
    {
        const float p = std::clamp (pose.scanPhase, 0.0f, 1.0f);
        const auto c = x.f.project (pose.at);
        auto& arcs = scratch (1);
        if (kind == CritterKind::scoutRobot)
        {
            const float r = x.k * (8.0f + 9.0f * x.m * p) * z;
            arcs.addCenteredArc (c.getX(), c.getY(), r, r, 0.0f, pose.lookAngle - 32.0f * deg, pose.lookAngle + 32.0f * deg, true);
            strokeWith (g, arcs, x.c.effect0, 0.32f * x.glow * bumpIn (p), x.w (0.55f));
        }
        else
        {
            const float r = x.k * (10.0f + 7.0f * x.m * p) * z;
            for (int i = 0; i < 4; ++i)
            {
                const float mid = (45.0f + 90.0f * static_cast<float> (i)) * deg;
                arcs.addCenteredArc (c.getX(), c.getY(), r, r, 0.0f, mid - 23.0f * deg, mid + 23.0f * deg, true);
            }
            strokeWith (g, arcs, x.c.effect0, 0.28f * x.glow * bumpIn (p), x.w (0.5f));
        }
    }

    // Particles, by tone, batched while their opacity holds
    const std::span<const ecology::CritterParticle> parts { st.particles.data(), static_cast<std::size_t> (std::clamp (st.particleCount, 0, static_cast<int> (st.particles.size()))) };
    if (parts.empty())
        return;
    for (int tone = 0; tone < 2; ++tone)
    {
        const std::uint32_t hex = tone == 0 ? x.c.effect0 : x.c.effect1;
        auto& batch = scratch (2);
        float batchAlpha = -1.0f;
        const auto flush = [&]
        {
            if (batch.isEmpty())
                return;
            if (kind == CritterKind::surveyDrone)
                strokeWith (g, batch, hex, batchAlpha, x.w (0.5f));
            else
                fillWith (g, batch, hex, batchAlpha);
            batch.clear();
        };
        for (const auto& q : parts)
        {
            if (q.tone != tone || q.alpha <= 0.002f || ! ecology::finite (q.at) || ! x.field.sees (q.at.x, q.at.y, 2.0f * q.radius + 1.0f))
                continue;
            const float alpha = x.glow * q.alpha;
            if (std::abs (alpha - batchAlpha) > 1.0e-3f)
            {
                flush();
                batchAlpha = alpha;
            }
            const auto c = x.f.project (q.at);
            const float r = q.radius * z;
            switch (kind)
            {
                case CritterKind::guineaPig:
                {
                    // A four-point sugar diamond, its inner points at .35 of the outer
                    const float ca = std::cos (q.angle), sa = std::sin (q.angle);
                    for (int i = 0; i < 8; ++i)
                    {
                        const float a = 0.125f * tau * static_cast<float> (i);
                        const float rr = i % 2 == 0 ? r : 0.35f * r;
                        const float px = rr * std::cos (a), py = rr * std::sin (a);
                        const float sx = c.getX() + ca * px - sa * py, sy = c.getY() + sa * px + ca * py;
                        if (i == 0)
                            batch.moveTo (sx, sy);
                        else
                            batch.lineTo (sx, sy);
                    }
                    batch.closeSubPath();
                    break;
                }
                case CritterKind::cyberLadybug:
                    batch.addRectangle (c.getX() - r, c.getY() - r, 2.0f * r, 2.0f * r);  // screen-aligned, radius = half side
                    break;
                case CritterKind::surveyDrone:
                {
                    // A radial tick, two radii long
                    const float ca = std::cos (q.angle), sa = std::sin (q.angle);
                    batch.moveTo (c.getX() - ca * r, c.getY() - sa * r);
                    batch.lineTo (c.getX() + ca * r, c.getY() + sa * r);
                    break;
                }
                case CritterKind::jellyfish:
                case CritterKind::inchworm:
                case CritterKind::scoutRobot:
                case CritterKind::squirrel:
                case CritterKind::moth:
                case CritterKind::koi:
                    batch.addCenteredEllipse (c.getX(), c.getY(), r, r);
                    break;
            }
        }
        flush();
    }
}

//==============================================================================
void BiomeCritterLayer::paintJellyfish (const Ctx& x)
{
    auto& g = x.g;
    const auto& pose = x.pose;
    const auto& c = x.c;
    const float ang = pose.heading + pose.bank, pulse = pose.pulse;
    const Affine M = living::toScreen (x.f, pose.at) * Affine::rotation (ang) * Affine::scaling (x.k);
    const Affine Mb = M * Affine::translation (1.0f, 0.0f) * Affine::scaling (1.0f + 0.10f * pulse, 1.0f - 0.22f * pulse) * Affine::translation (-1.0f, 0.0f);

    // Four hanging threads through the spine stations
    auto& threads = scratch (0);
    const CordPoint across { -std::sin (ang), std::cos (ang) };
    for (const float y0 : { -5.8f, -3.5f, 3.5f, 5.8f })
        for (std::size_t j = 0; j < pose.spine.size(); ++j)
        {
            const float r = static_cast<float> (j) / 7.0f;
            const float off = y0 * (1.0f - 0.18f * r - 0.22f * pulse * (1.0f - r)) * x.k;
            const auto s = x.f.project ({ pose.spine[j].x + across.x * off, pose.spine[j].y + across.y * off });
            if (j == 0)
                threads.moveTo (s);
            else
                threads.lineTo (s);
        }
    strokeWith (g, threads, c.contour, aContour, x.w (interior));

    // Two oral ribbons, mirrored in y
    auto& ribbons = scratch (1);
    for (const float s : { 1.0f, -1.0f })
    {
        const Pen pen { ribbons, M * Affine::scaling (1.0f, s) };
        pen.move (1.0f, 1.5f);
        pen.cubic (-2.0f, 4.0f, -5.0f, 0.0f, -8.0f, 1.6f);
    }
    strokeWith (g, ribbons, c.secondary, 0.55f, x.w (1.15f));

    // The bell, its lip and its canals
    auto& bell = scratch (2);
    {
        const Pen pen { bell, Mb };
        pen.move (1.0f, -7.0f);
        pen.cubic (13.0f, -7.0f, 13.0f, 7.0f, 1.0f, 7.0f);
        pen.quad (1.0f, -7.0f, -1.0f, 0.0f);
        pen.close();
    }
    strokeWith (g, bell, c.contour, aContour, x.w (rim));
    fillWith (g, bell, c.body, 0.52f);
    auto& lip = scratch (3);
    Pen { lip, Mb }.ellipse (1.0f, 0.0f, 1.0f, 6.9f);
    fillWith (g, lip, c.secondary, 0.46f);
    if (x.f2 > 0.0f)
    {
        auto& canals = scratch (4);
        const Pen pen { canals, Mb };
        for (int i = 0; i < 8; ++i)
        {
            // Midpoints of the eighths of the bell's cubic (1,-7) (13,-7) (13,7) (1,7)
            const float t = (static_cast<float> (i) + 0.5f) / 8.0f, u = 1.0f - t;
            const float bx = u * u * u * 1.0f + 3.0f * u * u * t * 13.0f + 3.0f * u * t * t * 13.0f + t * t * t * 1.0f;
            const float by = u * u * u * -7.0f + 3.0f * u * u * t * -7.0f + 3.0f * u * t * t * 7.0f + t * t * t * 7.0f;
            pen.segment (4.4f, 0.0f, 4.4f + 0.9f * (bx - 4.4f), 0.9f * by);
        }
        strokeWith (g, canals, c.highlight, 0.42f * x.f2, x.w (interior));
    }
    // One diffuse pool of light (the only one in Step 7D), then the four lobes
    const auto centre = Mb (4.4f, 0.0f);
    living::pool (g, { centre.x, centre.y }, 5.0f * x.k * x.f.zoom, rgb (c.glow, x.glow * (0.07f + 0.08f * pulse)));
    auto& lobes = scratch (5);
    auto& hollows = scratch (6);
    const float dirs[4][2] { { 1.0f, 0.0f }, { 0.0f, 1.0f }, { -1.0f, 0.0f }, { 0.0f, -1.0f } };
    for (const auto& d : dirs)
    {
        Pen { lobes, Mb }.disk (4.4f + 1.5f * d[0], 1.5f * d[1], 1.0f);
        if (x.f3 > 0.0f)
            Pen { hollows, Mb }.disk (4.4f + 1.5f * d[0], 1.5f * d[1], 0.42f);
    }
    fillWith (g, lobes, c.glow, aGlow);
    if (x.f3 > 0.0f)
    {
        fillWith (g, hollows, c.secondary, aBody * x.f3);
        auto& pins = scratch (7);
        for (int i = 0; i < 9; ++i)
            Pen { pins, Mb }.disk (1.0f, -5.0f + 1.25f * static_cast<float> (i), 0.18f);
        fillWith (g, pins, c.highlight, aHigh * x.f3);
    }
}

//==============================================================================
void BiomeCritterLayer::paintGuineaPig (const Ctx& x)
{
    auto& g = x.g;
    const auto& pose = x.pose;
    const auto& c = x.c;
    const float facing = mirrorOf (pose.facing), hop = pose.hop;
    const Affine lifted = Affine::translation (0.0f, -3.8f * hop) * Affine::rotation (pose.bank);
    const Affine base = living::toScreen (x.f, pose.at) * Affine::scaling (facing * x.k, x.k);
    const Affine feet = base * lifted;
    const Affine torso = base * Affine::translation (0.0f, pose.bob) * lifted;
    const float d = x.m * (1.0f - pose.rest) * std::sin (tau * pose.stride);

    auto& paws = scratch (0);
    {
        const Pen pen { paws, feet };
        pen.ellipse (-4.0f - d, 5.3f - std::max (0.0f, d), 1.4f, 0.8f);
        pen.ellipse (5.0f + d, 5.3f - std::max (0.0f, -d), 1.4f, 0.8f);
    }
    auto& body = scratch (1);
    {
        const Pen pen { body, torso };
        pen.move (-9.0f, 0.0f);
        pen.cubic (-9.0f, -7.0f, -1.0f, -6.5f, 4.0f, -5.0f);
        pen.cubic (10.0f, -4.0f, 12.0f, 4.0f, 5.0f, 5.0f);
        pen.cubic (0.0f, 6.0f, -9.0f, 6.0f, -9.0f, 0.0f);
        pen.close();
    }
    auto& ear = scratch (2);
    {
        const Pen pen { ear, torso };
        pen.move (0.0f, -4.0f);
        pen.cubic (1.0f, -8.0f, 6.0f, -6.0f, 3.0f, -2.0f);
        pen.quad (0.0f, -4.0f, 1.0f, 0.0f);
        pen.close();
    }
    // The silhouette under the fills
    for (const auto* p : { &paws, &body, &ear })
        strokeWith (g, *p, c.contour, aContour, x.w (rim));
    fillWith (g, paws, c.glow, aGlow);
    fillWith (g, body, c.body, aBody);
    const Pen pen { scratch (3), torso };
    pen.ellipse (-5.0f, 0.0f, 3.4f, 4.2f);
    fillWith (g, pen.p, c.secondary, aBody);
    const Pen cheek { scratch (4), torso };
    cheek.ellipse (5.5f, 2.0f, 3.4f, 2.4f);
    fillWith (g, cheek.p, c.highlight, aHigh);
    fillWith (g, ear, c.secondary, aBody);
    if (x.f2 > 0.0f)
    {
        const Pen fold { scratch (5), torso };
        fold.ellipse (2.0f, -4.0f, 1.0f, 0.65f);
        fillWith (g, fold.p, c.glow, aGlow * x.f2);
    }
    const Pen eye { scratch (5), torso };
    eye.ellipse (6.0f, -1.0f, 1.0f, 1.2f);
    fillWith (g, eye.p, c.eye, aEye);
    const Pen catchlight { scratch (6), torso };
    catchlight.disk (5.7f, -1.4f, 0.30f);
    fillWith (g, catchlight.p, c.highlight, aHigh);
    // The nose twitches forward at the visit
    const float twitch = 0.38f * x.m * pose.attention;
    const Pen nose { scratch (7), torso };
    nose.ellipse (9.0f + twitch, 1.2f, 1.0f, 0.7f);
    strokeWith (g, nose.p, c.eye, aEye, x.w (0.4f));
    fillWith (g, nose.p, c.glow, aGlow);
    if (x.f2 > 0.0f)
    {
        const Pen whiskers { scratch (8), torso };
        whiskers.segment (7.0f, 2.0f, 10.0f, 1.8f);
        whiskers.segment (7.0f, 2.0f, 10.0f, 3.0f);
        strokeWith (g, whiskers.p, c.contour, aContour * x.f2, x.w (0.35f));
    }
    if (x.f3 > 0.0f)
    {
        const Pen flicks { scratch (8), torso };
        for (const auto& at : { CordPoint { -3.0f, -2.0f }, CordPoint { -2.0f, -1.0f }, CordPoint { -3.0f, 0.0f } })
        {
            const Pen fl { flicks.p, torso * Affine::translation (at) };
            fl.move (0.0f, 0.0f);
            fl.quad (1.0f, -0.6f, 0.6f, 0.0f);
        }
        strokeWith (g, flicks.p, c.highlight, aHigh * x.f3, x.w (macro));
        const Pen seams { scratch (9), feet };
        for (const auto& centre : { CordPoint { -4.0f - d, 5.3f - std::max (0.0f, d) }, CordPoint { 5.0f + d, 5.3f - std::max (0.0f, -d) } })
            for (const float dx : { -0.4f, 0.4f })
                seams.segment (centre.x + dx, centre.y - 0.25f, centre.x + dx, centre.y + 0.25f);
        strokeWith (g, seams.p, c.secondary, aBody * x.f3, x.w (0.3f));
    }
}

//==============================================================================
void BiomeCritterLayer::paintInchworm (const Ctx& x)
{
    auto& g = x.g;
    const auto& pose = x.pose;
    const auto& c = x.c;
    const float z = x.f.zoom, u = x.k * z;
    const float mirror = pose.facing < 0.0f ? -1.0f : 1.0f;
    const yup::Point<float> along (std::cos (pose.heading), std::sin (pose.heading));

    // Seven overlapping glass rings, tail to head
    for (std::size_t j = 0; j < 7; ++j)
    {
        auto& ring = scratch (0);
        const bool head = j == 6;
        living::addTurnedEllipse (ring, x.f.project (pose.spine[j]), (head ? 2.6f : 1.65f) * u, (head ? 2.6f : 2.0f) * u, along);
        strokeWith (g, ring, c.contour, aContour, x.w (0.5f));
        fillWith (g, ring, j % 2 == 0 ? c.body : c.secondary, 0.65f);
    }
    // The head: eyes, feelers leaning toward the landmark, a bright nose
    const Affine Mh = living::toScreen (x.f, pose.spine[6]) * Affine::rotation (pose.heading) * Affine::scaling (x.k, x.k * mirror);
    const Affine Mf = Mh * Affine::rotation (mirror * pose.bank);
    const Pen feelers { scratch (1), Mf };
    const Pen tips { scratch (2), Mf };
    for (const float s : { 1.0f, -1.0f })
    {
        feelers.move (1.4f, 1.7f * s);
        feelers.quad (4.0f, 3.6f * s, 3.4f, 2.0f * s);
        tips.disk (4.0f, 3.6f * s, 0.4f);
    }
    strokeWith (g, feelers.p, c.contour, aContour, x.w (interior));
    fillWith (g, tips.p, c.glow, aGlow);
    const Pen eyes { scratch (3), Mh };
    eyes.ellipse (0.85f, 1.0f, 0.62f, 0.72f);
    eyes.ellipse (0.85f, -1.0f, 0.62f, 0.72f);
    fillWith (g, eyes.p, c.eye, aEye);
    const Pen nose { scratch (4), living::toScreen (x.f, pose.spine[7]) * Affine::scaling (x.k) };
    nose.disk (0.0f, 0.0f, 0.55f);
    fillWith (g, nose.p, c.glow, aGlow);

    // Close up: lit crescents (light from the upper left of the screen), eye catches; macro facets
    if (x.f2 > 0.0f)
    {
        auto& crescents = scratch (5);
        for (std::size_t j = 0; j < 7; ++j)
            Pen { crescents, living::toScreen (x.f, pose.spine[j]) * Affine::scaling (x.k) }.arc (0.0f, 0.0f, 1.2f, 200.0f * deg, 290.0f * deg);
        strokeWith (g, crescents, c.highlight, aHigh * x.f2, x.w (interior));
        const Pen catches { scratch (6), Mh };
        catches.disk (1.0f, 0.8f, 0.2f);
        catches.disk (1.0f, -1.2f, 0.2f);
        fillWith (g, catches.p, c.glow, aGlow * x.f2);
    }
    if (x.f3 > 0.0f)
    {
        auto& facets = scratch (7);
        auto& bubbles = scratch (8);
        for (std::size_t j = 0; j < 6; ++j)
        {
            const Affine Mr = living::toScreen (x.f, pose.spine[j]) * Affine::scaling (x.k);
            const Pen fp { facets, Mr };
            fp.move (-0.6f, 0.9f);
            fp.line (0.55f, 1.0f);
            fp.line (0.1f, 1.65f);
            fp.close();
            Pen { bubbles, Mr }.disk (-0.5f, -0.35f, 0.18f);
        }
        fillWith (g, facets, c.secondary, aBody * x.f3);
        fillWith (g, bubbles, c.highlight, aHigh * x.f3);
    }
}

//==============================================================================
void BiomeCritterLayer::paintScoutRobot (const Ctx& x)
{
    auto& g = x.g;
    const auto& pose = x.pose;
    const auto& c = x.c;
    const float facing = mirrorOf (pose.facing);
    const float d = x.m * (1.0f - pose.rest) * std::sin (tau * pose.stride);
    const Affine lower = living::toScreen (x.f, pose.at) * Affine::scaling (facing * x.k, x.k);
    const Affine upper = lower * Affine::translation (0.0f, pose.bob);
    const auto skid = [d] (float s) { return CordPoint { s * (4.0f + d), 6.0f - std::max (0.0f, s * d) }; };

    auto& struts = scratch (0);
    auto& skids = scratch (1);
    for (const float s : { 1.0f, -1.0f })
    {
        const auto top = upper (4.0f * s, 2.0f), foot = skid (s), bottom = lower (foot);
        struts.moveTo (top.x, top.y);
        struts.lineTo (bottom.x, bottom.y);
        Pen { skids, lower }.ellipse (foot.x, foot.y, 2.0f, 1.0f);
    }
    auto& chassis = scratch (2);
    Pen { chassis, upper }.roundRect (-6.0f, 0.0f, 6.0f, 4.0f, 1.0f);
    auto& helmet = scratch (3);
    {
        const Pen pen { helmet, upper };
        pen.move (-7.0f, -3.0f);
        for (const auto& q : { CordPoint { -5.0f, -5.0f }, CordPoint { 5.0f, -5.0f }, CordPoint { 7.0f, -3.0f }, CordPoint { 7.0f, 1.0f },
                               CordPoint { 5.0f, 2.0f }, CordPoint { -5.0f, 2.0f }, CordPoint { -7.0f, 1.0f } })
            pen.line (q.x, q.y);
        pen.close();
    }
    for (const auto* p : { &skids, &chassis, &helmet })
        strokeWith (g, *p, c.contour, aContour, x.w (rim));
    strokeWith (g, struts, c.secondary, aBody, x.w (1.5f));
    fillWith (g, skids, c.secondary, aBody);
    fillWith (g, chassis, c.secondary, aBody);
    fillWith (g, helmet, c.body, aBody);
    if (x.f2 > 0.0f)
    {
        const Pen plate { scratch (4), upper };
        plate.ellipse (-5.5f, -1.4f, 0.7f, 1.0f);
        fillWith (g, plate.p, c.secondary, aBody * x.f2);
    }
    const Pen visor { scratch (4), upper };
    visor.roundRect (-4.0f, -3.4f, 6.0f, 0.4f, 1.0f);
    fillWith (g, visor.p, c.eye, aEye);
    // The slit glances toward the landmark along canvas axes, after the mirror
    const float look = 0.65f * x.m * pose.attention;
    const Affine slitFrame = living::toScreen (x.f, pose.at) * Affine::scaling (x.k)
                           * Affine::translation (look * std::cos (pose.lookAngle), pose.bob + look * std::sin (pose.lookAngle)) * Affine::scaling (facing, 1.0f);
    const Pen slit { scratch (5), slitFrame };
    slit.segment (-2.0f, -1.5f, 5.0f, -1.5f);
    strokeWith (g, slit.p, c.glow, aGlow, x.w (1.25f));
    const Pen antenna { scratch (6), upper };
    antenna.segment (-4.0f, -4.0f, -5.0f, -8.0f);
    strokeWith (g, antenna.p, c.contour, aContour, x.w (rim));
    const Pen tip { scratch (7), upper };
    tip.disk (-5.0f, -8.0f, 0.8f);
    fillWith (g, tip.p, c.glow, 0.35f + 0.45f * x.glow * pose.blink);
    if (x.f2 > 0.0f)
    {
        const Pen ticks { scratch (8), upper };
        for (const float tx : { -3.0f, -1.0f, 1.0f })
            ticks.segment (tx, 3.0f, tx, 3.65f);
        strokeWith (g, ticks.p, c.highlight, aHigh * x.f2, x.w (interior));
    }
    if (x.f3 > 0.0f)
    {
        const Pen rivets { scratch (8), lower };
        for (const float s : { 1.0f, -1.0f })
        {
            const auto foot = skid (s);
            rivets.disk (foot.x - 1.0f, foot.y, 0.25f);
            rivets.disk (foot.x + 1.0f, foot.y, 0.25f);
        }
        fillWith (g, rivets.p, c.highlight, aHigh * x.f3);
        // An inset line along the upper-left chamfer, .6 inward
        constexpr float in = 0.6f * 0.70710678f;
        const Pen chamfer { scratch (9), upper };
        chamfer.segment (-7.0f + in, -3.0f + in, -5.0f + in, -5.0f + in);
        strokeWith (g, chamfer.p, c.highlight, aHigh * x.f3, x.w (macro));
    }
}

//==============================================================================
void BiomeCritterLayer::paintCyberLadybug (const Ctx& x)
{
    auto& g = x.g;
    const auto& pose = x.pose;
    const auto& c = x.c;
    const Affine M = living::toScreen (x.f, pose.at) * Affine::rotation (pose.heading) * Affine::scaling (x.k);
    const Affine head = M * Affine::translation (4.0f, 0.0f) * Affine::rotation (pose.bank) * Affine::translation (-4.0f, 0.0f);
    const float moving = 1.0f - pose.rest, stride = std::sin (tau * pose.stride);

    // Six legs behind the shell, tripods alternating
    const Pen legs { scratch (0), M };
    const Pen knees { scratch (1), M };
    for (const float s : { 1.0f, -1.0f })
        for (int j = -1; j <= 1; ++j)
        {
            const float fj = static_cast<float> (j);
            const float d = 0.9f * x.m * moving * s * (j == 0 ? -1.0f : 1.0f) * stride;
            legs.move (3.0f * fj, 3.0f * s);
            legs.line (4.0f * fj + 0.5f * d, 6.0f * s);
            legs.line (5.5f * fj + d, 7.0f * s);
            knees.disk (4.0f * fj + 0.5f * d, 6.0f * s, 0.22f);
        }
    strokeWith (g, legs.p, c.contour, aContour, x.w (0.6f));

    auto& abdomen = scratch (2);
    Pen { abdomen, M }.ellipse (-1.6f, 0.0f, 6.6f, 5.6f);
    auto& skull = scratch (3);
    Pen { skull, head }.disk (5.0f, 0.0f, 3.0f);
    auto& antennae = scratch (4);
    for (const float s : { 1.0f, -1.0f })
    {
        const Pen pen { antennae, head * Affine::scaling (1.0f, s) };
        pen.move (6.0f, 1.0f);
        pen.quad (10.0f, 4.0f, 9.0f, 2.0f);
    }
    // The two armored halves, lifting about their hinges at the visit
    auto& halves = scratch (5);
    auto& leds = scratch (6);
    auto& gloss = scratch (7);
    auto& catches = scratch (8);
    const CordPoint ledAt[] { { -5.0f, 1.7f }, { -1.6f, 3.1f }, { 1.4f, 1.55f } };
    for (const float s : { 1.0f, -1.0f })
    {
        const Affine wing = M * Affine::translation (4.0f, 0.35f * s) * Affine::rotation (-s * 12.0f * deg * pose.wingOpen) * Affine::translation (-4.0f, -0.35f * s)
                          * Affine::scaling (1.0f, s);
        const Pen half { halves, wing };
        half.move (4.0f, 0.35f);
        half.line (-7.6f, 0.35f);
        half.cubic (-6.0f, 7.0f, 2.0f, 7.0f, 4.0f, 0.35f);
        half.close();
        for (const auto& l : ledAt)
        {
            Pen { leds, wing }.disk (l.x, l.y, 0.75f);
            if (x.f3 > 0.0f)
                Pen { catches, wing }.disk (l.x - 0.18f, l.y - 0.18f * s, 0.16f);  // up-left in the body's frame
        }
        if (x.f2 > 0.0f)
        {
            const Pen gl { gloss, wing };
            gl.move (-4.0f, 3.0f);
            gl.quad (-0.5f, 4.3f, -2.5f, 4.5f);
        }
    }
    for (const auto* p : { &abdomen, &skull, &halves })
        strokeWith (g, *p, c.contour, aContour, x.w (rim));
    strokeWith (g, antennae, c.contour, aContour, x.w (interior));
    fillWith (g, abdomen, c.body, aBody);
    fillWith (g, skull, c.body, aBody);
    fillWith (g, halves, c.secondary, 0.88f);  // the obsidian seam between them stays open
    strokeWith (g, leds, c.eye, aEye, x.w (0.28f));
    fillWith (g, leds, c.glow, aGlow);
    if (x.f2 > 0.0f)
    {
        strokeWith (g, gloss, c.highlight, 0.46f * x.f2, x.w (interior));
        auto& tips = scratch (9);
        for (const float s : { 1.0f, -1.0f })
            Pen { tips, head * Affine::scaling (1.0f, s) }.disk (10.0f, 4.0f, 0.42f);
        fillWith (g, tips, c.secondary, aBody * x.f2);
    }
    if (x.f3 > 0.0f)
    {
        fillWith (g, catches, c.highlight, aHigh * x.f3);
        fillWith (g, knees.p, c.effect1, aHigh * x.f3);
    }
}

//==============================================================================
void BiomeCritterLayer::paintSurveyDrone (const Ctx& x)
{
    auto& g = x.g;
    const auto& pose = x.pose;
    const auto& c = x.c;
    // Screen upright: the orb never turns; only the iris looks
    const Affine orb = living::toScreen (x.f, pose.at) * Affine::scaling (x.k) * Affine::translation (0.0f, pose.bob);
    const Affine fins = orb * Affine::rotation (pose.bank);
    const float D = std::remainder (pose.lookAngle - pose.heading, tau);
    const float va = pose.heading + x.m * pose.attention * D;
    const CordPoint v { std::cos (va), std::sin (va) };

    auto& calipers = scratch (0);
    for (const float s : { 1.0f, -1.0f })
    {
        const Pen pen { calipers, fins * Affine::scaling (s, 1.0f) };
        pen.move (7.0f, -5.0f);
        pen.quad (7.0f, 5.0f, 11.0f, 0.0f);
    }
    strokeWith (g, calipers, c.contour, aContour, x.w (1.2f));
    if (x.f2 > 0.0f)
    {
        const Pen hooks { scratch (1), fins };
        for (const float s : { 1.0f, -1.0f })
        {
            hooks.segment (7.0f * s, -5.0f, 6.0f * s, -5.0f);
            hooks.segment (7.0f * s, 5.0f, 6.0f * s, 5.0f);
        }
        strokeWith (g, hooks.p, c.secondary, aBody * x.f2, x.w (interior));
    }
    auto& shell = scratch (2);
    Pen { shell, orb }.disk (0.0f, 0.0f, 6.0f);
    strokeWith (g, shell, c.contour, aContour, x.w (rim));
    fillWith (g, shell, c.body, 0.58f);
    const Pen lens { scratch (3), orb };
    lens.disk (0.8f * v.x, 0.8f * v.y, 4.3f);
    fillWith (g, lens.p, c.eye, aEye);
    const Pen iris { scratch (4), orb };
    iris.disk (1.4f * v.x, 1.4f * v.y, 2.8f);
    fillWith (g, iris.p, c.glow, aGlow);
    if (x.f3 > 0.0f)
    {
        const Pen blades { scratch (5), orb * Affine::translation (1.4f * v.x, 1.4f * v.y) };
        for (int i = 0; i < 6; ++i)
        {
            const float a = 60.0f * deg * static_cast<float> (i), b = a + 14.0f * deg;
            blades.segment (2.1f * std::cos (a), 2.1f * std::sin (a), 2.65f * std::cos (b), 2.65f * std::sin (b));
        }
        strokeWith (g, blades.p, c.secondary, aBody * x.f3, x.w (macro));
    }
    const Pen pupil { scratch (6), orb * Affine::translation (1.6f * v.x, 1.6f * v.y) * Affine::rotation (15.0f * deg * v.y) };
    pupil.ellipse (0.0f, 0.0f, 1.7f, 2.0f);
    fillWith (g, pupil.p, c.eye, aEye);
    const Pen glint { scratch (7), orb };
    glint.disk (1.6f * v.x - 1.0f, 1.6f * v.y - 1.1f, 0.7f);
    fillWith (g, glint.p, c.highlight, aHigh);
    if (x.f3 > 0.0f)
    {
        const Pen pins { scratch (9), orb };
        pins.disk (-3.0f, -4.0f, 0.18f);
        pins.disk (-2.3f, -4.5f, 0.18f);
        fillWith (g, pins.p, c.highlight, aHigh * x.f3);
    }
    if (x.f2 > 0.0f)
    {
        const Pen arc { scratch (8), orb };
        arc.arc (0.8f * v.x, 0.8f * v.y, 3.65f, 215.0f * deg, 260.0f * deg);
        strokeWith (g, arc.p, c.highlight, aHigh * x.f2, x.w (interior));
    }
}

} // namespace tubarig
