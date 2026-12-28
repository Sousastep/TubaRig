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

CordPoint operator+ (CordPoint a, CordPoint b) noexcept { return { a.x + b.x, a.y + b.y }; }
CordPoint operator- (CordPoint a, CordPoint b) noexcept { return { a.x - b.x, a.y - b.y }; }
CordPoint operator* (CordPoint a, float k) noexcept { return { a.x * k, a.y * k }; }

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

//==============================================================================
// Step 7E: shared by all nine animals
namespace critterfx
{
namespace
{
float S (float a, float b, float x) noexcept { return ecology::smooth (a, b, x); }
float fract (float x) noexcept { return x - std::floor (x); }
/** h (x) = .5 + .5 cos (tau x). */
float hc (float x) noexcept { return 0.5f + 0.5f * std::cos (tau * x); }
constexpr float aInk = 0.96f;

enum class Glyph : std::uint8_t { disk, star, diamond, bubble, pixel, streak, tick, crumb, ripple };

/** Spec §6: the glyph of a particle born of this action (a sprint's trail lingers into the meal). */
Glyph glyphOf (CritterKind kind, ecology::CritterAction action, bool trail) noexcept
{
    using A = ecology::CritterAction;
    if (action == A::sprintToFood || (action == A::eatFood && trail))
    {
        switch (kind)
        {
            case CritterKind::squirrel: return Glyph::star;     // gold stars
            case CritterKind::koi: return Glyph::bubble;        // hollow bubbles
            case CritterKind::guineaPig: return Glyph::diamond; // sugar diamonds
            case CritterKind::inchworm: return Glyph::star;     // amber sparks
            case CritterKind::scoutRobot:
            case CritterKind::surveyDrone: return Glyph::streak;
            case CritterKind::cyberLadybug: return Glyph::pixel;
            case CritterKind::moth:
            case CritterKind::jellyfish: return Glyph::disk;    // dust, plankton
        }
    }
    if (action == A::eatFood)
    {
        switch (kind)
        {
            case CritterKind::squirrel:
            case CritterKind::guineaPig: return Glyph::crumb;
            case CritterKind::moth:
            case CritterKind::jellyfish:
            case CritterKind::inchworm: return Glyph::star;    // spore stars, bio-sparkles, ember sparks
            case CritterKind::koi: return Glyph::bubble;
            case CritterKind::scoutRobot: return Glyph::streak; // charge streaks
            case CritterKind::cyberLadybug: return Glyph::pixel; // data pixels
            case CritterKind::surveyDrone: return Glyph::tick;  // radial ticks
        }
    }
    if (action == A::inspectBox)
        return kind == CritterKind::koi ? Glyph::ripple : (kind == CritterKind::squirrel ? Glyph::star : Glyph::disk);
    if (action == A::inspectCable)
    {
        switch (kind)
        {
            case CritterKind::squirrel:
            case CritterKind::jellyfish: return Glyph::star;
            case CritterKind::koi: return Glyph::bubble;
            case CritterKind::cyberLadybug: return Glyph::pixel;
            case CritterKind::moth:
            case CritterKind::guineaPig:
            case CritterKind::inchworm:
            case CritterKind::scoutRobot:
            case CritterKind::surveyDrone: return Glyph::disk;
        }
    }
    // Roaming: the Step 7B / 7D marks
    switch (kind)
    {
        case CritterKind::squirrel: return Glyph::star;
        case CritterKind::koi: return Glyph::bubble;
        case CritterKind::guineaPig: return Glyph::diamond;
        case CritterKind::cyberLadybug: return Glyph::pixel;
        case CritterKind::surveyDrone: return Glyph::tick;
        case CritterKind::moth:
        case CritterKind::jellyfish:
        case CritterKind::inchworm:
        case CritterKind::scoutRobot: break;
    }
    return Glyph::disk;
}

/** A four-point star (axis aligned) or, turned by `angle`, the pig's sugar diamond. */
void addStar (yup::Path& p, yup::Point<float> c, float r, float inner, float angle)
{
    const float ca = std::cos (angle), sa = std::sin (angle);
    for (int i = 0; i < 8; ++i)
    {
        const float a = 0.125f * tau * static_cast<float> (i);
        const float rr = i % 2 == 0 ? r : inner * r;
        const float px = rr * std::cos (a), py = rr * std::sin (a);
        const float sx = c.getX() + ca * px - sa * py, sy = c.getY() + sa * px + ca * py;
        if (i == 0)
            p.moveTo (sx, sy);
        else
            p.lineTo (sx, sy);
    }
    p.closeSubPath();
}

void paintFood (const BiomeFrame& f, const living::Field& field, CritterKind kind, const FoodPalette& c, bool dark, CordPoint centre, float age, float e,
                float m, float glow, Scratch& s)
{
    auto& g = f.g;
    // The drop: a fall from 3 u with one small rebound, a squash on impact
    const float zf = std::clamp (age / 0.30f, 0.0f, 1.0f);
    const float lift = m * (3.0f * (1.0f - S (0.0f, 0.55f, zf)) + 0.75f * bumpIn ((zf - 0.55f) / 0.45f));
    const float j = m * bumpIn ((zf - 0.43f) / 0.24f);
    // The meal: three shrinking stages, then a fade
    const float sc = 1.0f - 0.22f * S (0.12f, 0.39f, e) - 0.36f * S (0.39f, 0.72f, e) - 0.42f * S (0.72f, 1.0f, e);
    const float A = 1.0f - S (0.82f, 1.0f, e);
    if (A <= 0.002f || sc <= 0.01f)
        return;
    const auto fade = [e] (float b) { return 1.0f - S (b - 0.06f, b + 0.06f, e); };
    const float u = f.zoom * sc;
    const auto lw = [&] (float w) { return field.line (w * sc); };
    const auto saved = g.saveState();
    g.setOpacity (g.getOpacity() * A);

    // Ground shadow (no lift), then a glow for the luminous ones
    {
        auto& p = s[0];
        const auto sh = f.project ({ centre.x, centre.y + 2.5f * sc });
        p.addCenteredEllipse (sh.getX(), sh.getY(), 3.5f * u, 1.1f * u);
        g.setFeather (1.1f * u);
        fillWith (g, p, c.shadow, (dark ? 0.19f : 0.14f) * std::max (0.0f, 1.0f - lift / 6.0f));
        g.setFeather (0.0f);
    }
    const Affine M = living::toScreen (f, { centre.x, centre.y - lift }) * Affine::scaling (sc) * Affine::scaling (1.0f + 0.10f * j, 1.0f - 0.12f * j);
    if (kind == CritterKind::moth || kind == CritterKind::jellyfish || kind == CritterKind::inchworm)
    {
        auto& p = s[0];
        Pen { p, M }.disk (0.0f, 0.0f, 5.0f);
        g.setFeather (2.0f * u);
        fillWith (g, p, c.body, glow * (0.12f + 0.05f * m * std::sin (tau * 2.0f * age)));
        g.setFeather (0.0f);
    }

    switch (kind)
    {
        case CritterKind::squirrel:  // golden-oak acorn
        {
            const float capA = fade (0.52f);
            auto& body = s[1];
            {
                const Pen pen { body, M };
                pen.move (-2.8f, -1.0f);
                pen.quad (0.0f, 3.9f, -3.0f, 2.5f);
                pen.quad (2.8f, -1.0f, 3.0f, 2.5f);
                pen.close();
            }
            auto& cap = s[2];
            {
                const Pen pen { cap, M };
                pen.move (-3.3f, -0.8f);
                pen.cubic (-3.2f, -4.1f, 3.2f, -4.1f, 3.3f, -0.8f);
                pen.quad (-3.3f, -0.8f, 0.0f, 0.3f);
                pen.close();
            }
            strokeWith (g, body, c.rim, aInk, lw (1.1f));
            strokeWith (g, cap, c.rim, aInk * capA, lw (1.1f));
            auto& stem = s[3];
            Pen { stem, M }.segment (0.0f, -2.4f, 0.7f, -4.0f);
            strokeWith (g, stem, c.rim, aInk * capA, lw (0.75f));
            fillWith (g, body, c.body, aInk);
            fillWith (g, cap, c.accent, aInk * capA);
            auto& hatch = s[4];
            for (const float x : { -1.6f, 0.0f, 1.6f })
                Pen { hatch, M }.segment (x - 0.4f, -1.1f, x + 0.4f, -2.1f);
            strokeWith (g, hatch, c.highlight, aInk * capA, lw (0.48f));
            break;
        }
        case CritterKind::moth:  // nectar spore-drop
        {
            auto& body = s[1];
            {
                const Pen pen { body, M };
                pen.move (0.0f, -4.0f);
                pen.cubic (-1.0f, -2.0f, -3.2f, -0.8f, -3.2f, 1.0f);
                pen.cubic (-3.2f, 4.7f, 3.2f, 4.7f, 3.2f, 1.0f);
                pen.cubic (3.2f, -0.8f, 1.0f, -2.0f, 0.0f, -4.0f);
                pen.close();
            }
            strokeWith (g, body, c.rim, aInk, lw (1.1f));
            fillWith (g, body, c.body, aInk);
            auto& core = s[2];
            Pen { core, M }.disk (0.0f, 1.0f, 1.65f * fade (0.68f));
            fillWith (g, core, c.accent, aInk);
            auto& hi = s[3];
            Pen { hi, M }.disk (-1.2f, -0.4f, 0.6f);
            fillWith (g, hi, c.highlight, aInk);
            break;
        }
        case CritterKind::koi:  // pellet on two spreading rings
        {
            for (int i = 0; i < 2; ++i)
            {
                auto& r = s[1];
                const float p = fract (age / 1.5f + 0.5f * static_cast<float> (i)), rad = 3.0f + 4.0f * m * p;
                Pen { r, M }.ellipse (0.0f, 1.0f, rad, 0.45f * rad);
                strokeWith (g, r, dark ? c.highlight : c.rim, 0.42f * glow * bumpIn (p) * fade (0.55f), lw (0.38f));
            }
            auto& body = s[2];
            Pen { body, M }.disk (0.0f, 0.0f, 3.1f);
            strokeWith (g, body, c.rim, aInk, lw (1.1f));
            fillWith (g, body, c.body, aInk);
            auto& pores = s[3];
            Pen { pores, M }.disk (1.0f, 0.7f, 0.65f);
            Pen { pores, M }.disk (-0.8f, 1.6f, 0.38f);
            fillWith (g, pores, c.accent, aInk);
            auto& hi = s[4];
            Pen { hi, M }.ellipse (-1.0f, -1.2f, 1.0f, 0.55f);
            fillWith (g, hi, c.highlight, aInk);
            break;
        }
        case CritterKind::jellyfish:  // bioluminescent plankton cluster
        {
            auto& body = s[1];
            Pen { body, M }.disk (0.0f, 0.0f, 2.0f);
            strokeWith (g, body, c.rim, aInk, lw (1.1f));
            fillWith (g, body, c.body, aInk);
            auto& acc = s[2];
            Pen { acc, M }.disk (0.4f, 0.2f, 1.0f);
            fillWith (g, acc, c.accent, aInk);
            auto& hi = s[3];
            Pen { hi, M }.disk (-0.7f, -0.6f, 0.45f);
            fillWith (g, hi, c.highlight, aInk);
            auto& specksB = s[4];
            auto& specksC = s[5];
            const float orbit = f.visuals ? 6.0f : 3.0f;
            for (int i = 0; i < 4; ++i)
            {
                const float fi = static_cast<float> (i);
                const float a = tau * (0.25f * fi + age / orbit);
                const float in = 1.0f - S (0.12f + 0.1f * fi, 0.36f + 0.1f * fi, e);
                Pen { i % 2 == 0 ? specksB : specksC, M }.disk (3.45f * std::cos (a) * in, 3.45f * std::sin (a) * in, 0.61f);
            }
            strokeWith (g, specksB, c.rim, aInk, lw (0.35f));
            strokeWith (g, specksC, c.rim, aInk, lw (0.35f));
            fillWith (g, specksB, c.body, aInk);
            fillWith (g, specksC, c.accent, aInk);
            break;
        }
        case CritterKind::guineaPig:  // mini baby carrot with mint fronds
        {
            const float greens = fade (0.65f);
            auto& body = s[1];
            {
                const Pen pen { body, M };
                pen.move (-2.6f, -1.5f);
                pen.quad (2.6f, -1.5f, 0.0f, -3.2f);
                pen.quad (0.0f, 4.0f, 2.0f, 1.7f);
                pen.quad (-2.6f, -1.5f, -2.0f, 1.7f);
                pen.close();
            }
            auto& fronds = s[2];
            auto& forks = s[3];
            for (int i = -1; i <= 1; ++i)
            {
                const float fi = static_cast<float> (i);
                const CordPoint a { 0.0f, -1.8f }, b { 2.0f * fi, -4.0f + 0.65f * std::abs (fi) };
                Pen { fronds, M }.segment (a.x, a.y, b.x, b.y);
                const CordPoint mid { 0.5f * (a.x + b.x), 0.5f * (a.y + b.y) };
                for (const float sx : { -0.55f, 0.55f })
                    Pen { forks, M }.segment (mid.x, mid.y, mid.x + sx, mid.y - 0.65f);
            }
            strokeWith (g, body, c.rim, aInk, lw (1.1f));
            strokeWith (g, fronds, c.rim, aInk * greens, lw (1.65f));
            strokeWith (g, fronds, c.accent, aInk * greens, lw (1.0f));
            strokeWith (g, forks, c.accent, aInk * greens, lw (0.48f));
            fillWith (g, body, c.body, aInk);
            auto& cuts = s[4];
            Pen { cuts, M }.segment (-1.9f, -0.4f, -0.4f, -0.1f);
            Pen { cuts, M }.segment (0.3f, 1.0f, 1.4f, 0.7f);
            strokeWith (g, cuts, c.highlight, aInk, lw (0.48f));
            break;
        }
        case CritterKind::inchworm:  // molten glass ember bead
        {
            auto& body = s[1];
            Pen { body, M }.disk (0.0f, 0.0f, 3.45f);
            strokeWith (g, body, c.rim, aInk, lw (1.1f));
            fillWith (g, body, c.body, aInk);
            auto& crescent = s[2];
            {
                const Pen pen { crescent, M };
                pen.move (-3.0f, 0.0f);
                pen.quad (3.0f, 0.0f, 0.0f, 5.9f);
                pen.quad (-3.0f, 0.0f, 0.0f, 2.5f);
                pen.close();
            }
            fillWith (g, crescent, c.accent, aInk);
            const float height = (1.0f + 0.16f * m * std::sin (tau * 4.0f * age)) * fade (0.74f);
            if (height > 0.01f)
            {
                auto& flame = s[3];
                const Pen pen { flame, M * Affine::translation (0.0f, 1.6f) * Affine::scaling (1.0f, height) * Affine::translation (0.0f, -1.6f) };
                pen.move (0.0f, -2.6f);
                pen.quad (0.0f, 1.6f, -2.8f, 1.0f);
                pen.quad (0.0f, -2.6f, 2.0f, 1.3f);
                pen.close();
                fillWith (g, flame, c.highlight, aInk);
            }
            auto& hi = s[4];
            Pen { hi, M }.disk (-1.9f, -1.55f, 0.44f);
            fillWith (g, hi, c.highlight, aInk);
            break;
        }
        case CritterKind::scoutRobot:  // micro energy cell
        {
            auto& terminal = s[1];
            Pen { terminal, M }.roundRect (-1.3f, -4.0f, 1.3f, -2.6f, 0.3f);
            auto& casing = s[2];
            Pen { casing, M }.roundRect (-2.9f, -3.0f, 2.9f, 3.7f, 0.9f);
            strokeWith (g, terminal, c.rim, aInk, lw (1.1f));
            strokeWith (g, casing, c.rim, aInk, lw (1.1f));
            fillWith (g, terminal, c.accent, aInk);
            fillWith (g, casing, c.body, aInk);
            for (int i = 0; i < 3; ++i)
            {
                auto& bar = s[3];
                const float y = -2.0f + 1.75f * static_cast<float> (i);
                Pen { bar, M }.roundRect (-1.9f, y, 1.9f, y + 1.0f, 0.22f);
                fillWith (g, bar, c.accent, aInk * fade (0.26f + 0.25f * static_cast<float> (i)));  // drains top down
            }
            auto& hi = s[4];
            Pen { hi, M }.segment (-2.25f, -2.1f, -2.25f, 2.8f);
            strokeWith (g, hi, c.highlight, aInk, lw (0.48f));
            break;
        }
        case CritterKind::cyberLadybug:  // micro data-chip wafer
        {
            const float pinsA = fade (0.48f);
            auto& pins = s[1];
            for (const float y : { -2.0f, 0.0f, 2.0f })
            {
                Pen { pins, M }.segment (3.0f, y, 4.0f, y);
                Pen { pins, M }.segment (-3.0f, y, -4.0f, y);
            }
            strokeWith (g, pins, c.rim, aInk * pinsA, lw (1.4f));
            strokeWith (g, pins, c.body, aInk * pinsA, lw (0.72f));
            auto& body = s[2];
            Pen { body, M }.roundRect (-3.2f, -3.0f, 3.2f, 3.0f, 0.55f);
            strokeWith (g, body, c.rim, aInk, lw (1.1f));
            fillWith (g, body, c.body, aInk);
            auto& die = s[3];
            Pen { die, M }.roundRect (-2.25f, -2.0f, 2.25f, 2.0f, 0.32f);
            fillWith (g, die, c.accent, aInk);
            auto& trace = s[4];
            {
                const Pen pen { trace, M };
                pen.move (-2.0f, 1.0f);
                pen.line (0.0f, 1.0f);
                pen.line (0.0f, -0.8f);
                pen.line (1.0f, -0.8f);
            }
            strokeWith (g, trace, c.body, aInk, lw (0.48f));
            auto& led = s[5];
            Pen { led, M }.disk (1.0f, -0.8f, 0.74f);
            fillWith (g, led, c.highlight, (0.9f - 0.55f * m * hc (3.0f * age)) * fade (0.81f));
            break;
        }
        case CritterKind::surveyDrone:  // calibration prism
        {
            auto& halo = s[1];
            Pen { halo, M }.disk (0.0f, 0.0f, 4.5f);
            strokeWith (g, halo, c.rim, 0.55f * glow * fade (0.6f), lw (0.32f));
            const Affine Mx = M * Affine::scaling (1.0f - 0.65f * S (0.44f, 0.85f, e), 1.0f);
            auto& gem = s[2];
            {
                const Pen pen { gem, Mx };
                pen.move (0.0f, -3.8f);
                pen.line (3.3f, 0.0f);
                pen.line (0.0f, 3.8f);
                pen.line (-3.3f, 0.0f);
                pen.close();
            }
            strokeWith (g, gem, c.rim, aInk, lw (1.1f));
            fillWith (g, gem, c.body, aInk);
            auto& half = s[3];
            {
                const Pen pen { half, Mx };
                pen.move (0.0f, -3.8f);
                pen.line (3.3f, 0.0f);
                pen.line (0.0f, 3.8f);
                pen.close();
            }
            fillWith (g, half, c.accent, aInk);
            auto& eq = s[4];
            Pen { eq, Mx }.segment (-3.3f, 0.0f, 3.3f, 0.0f);
            strokeWith (g, eq, c.rim, aInk, lw (0.48f));
            auto& hi = s[5];
            Pen { hi, Mx }.segment (0.0f, -3.0f, 0.0f, 2.7f);
            strokeWith (g, hi, c.highlight, aInk, lw (0.48f));
            break;
        }
    }
}
} // namespace

FoodPalette foodPalette (CritterKind k, bool dark) noexcept
{
    //                          B         C         T         H         SH
    switch (k)
    {
        case CritterKind::squirrel: return dark ? FoodPalette { 0xFFBD42, 0x994C20, 0xFFE4A0, 0xFFF1CC, 0x241804 } : FoodPalette { 0xE49A28, 0x86401B, 0x54290F, 0xFFF0B3, 0x492909 };
        case CritterKind::moth: return dark ? FoodPalette { 0x5BFFF7, 0xFF61CA, 0xFFB9ED, 0xFFF4FD, 0x20062E } : FoodPalette { 0x00ACB9, 0xC22886, 0x532066, 0xFFF6E3, 0x532066 };
        case CritterKind::koi: return dark ? FoodPalette { 0xE9A64C, 0xA96329, 0xFFE2A0, 0xBAFFFC, 0x001825 } : FoodPalette { 0xE19E42, 0x99511C, 0x603713, 0xEEFFFF, 0x003B58 };
        case CritterKind::jellyfish: return dark ? FoodPalette { 0x75EBDD, 0xB69BF3, 0xA4F7EC, 0xD6FCFF, 0x000516 } : FoodPalette { 0x218D9E, 0x7759B1, 0x174F69, 0xD6FCFF, 0x193657 };
        case CritterKind::guineaPig: return dark ? FoodPalette { 0xFF8528, 0x72FFBF, 0xFFF0AD, 0xFFF4CE, 0x100015 } : FoodPalette { 0xFA721A, 0x16AE78, 0x522039, 0xFFF0AF, 0x702345 };
        case CritterKind::inchworm: return dark ? FoodPalette { 0xF5AC51, 0xE76517, 0xFFE495, 0xFFFACD, 0x030907 } : FoodPalette { 0xED9026, 0xC44B10, 0x67390D, 0xFFFACD, 0x33412C };
        case CritterKind::scoutRobot: return dark ? FoodPalette { 0x38505A, 0x80E8E9, 0x90DDAD, 0xCBFAE1, 0x041417 } : FoodPalette { 0x244954, 0x59DFE4, 0x184D47, 0xA2FFD2, 0x203C38 };
        case CritterKind::cyberLadybug: return dark ? FoodPalette { 0xE7B957, 0x382641, 0xFFE49A, 0x63E5F1, 0x090410 } : FoodPalette { 0xD89A28, 0x37283F, 0x52264A, 0x56DAEB, 0x351938 };
        case CritterKind::surveyDrone: return dark ? FoodPalette { 0xF2FBFF, 0x65DAF4, 0x89DDF9, 0xFFFFFF, 0x021125 } : FoodPalette { 0xF8FDFF, 0x28AECE, 0x164766, 0xFFFFFF, 0x1A4464 };
    }
    return { 0x808080, 0x808080, 0x404040, 0xffffff, 0x000000 };
}

Act actOf (const ecology::CritterState& st, CritterKind kind, float motion) noexcept
{
    using A = ecology::CritterAction;
    Act a;
    const auto& pose = st.pose;
    if (! pose.visible)
        return a;
    a.type = pose.action;
    a.T = pose.actionTarget;
    a.U = pose.actionTangent;
    const auto tune = ecology::critterTuning (kind);
    switch (a.type)
    {
        case A::sprintToFood:
        {
            a.run = st.feedSpeed > 1.0e-3f ? std::clamp (pose.speed / st.feedSpeed, 0.0f, 1.0f) : 1.0f - pose.rest;
            const float P = kind == CritterKind::inchworm && st.feedPeriod > 0.0f ? st.feedPeriod : tune.period;
            a.q = pose.actionAge / std::max (1.0e-3f, P);
            break;
        }
        case A::eatFood:
        {
            a.e = std::clamp (pose.actionPhase, 0.0f, 1.0f);
            a.We = S (0.0f, 0.10f, a.e) * (1.0f - S (0.86f, 1.0f, a.e));
            const auto n = static_cast<float> (tune.bites);
            a.q = n * (a.e - 0.12f) / 0.72f;
            a.J = a.q >= 0.0f && a.q < n ? ecology::bump (fract (a.q)) : 0.0f;
            a.food = st.feedIndex >= 0 ? ecology::foodCentre (st, kind, st.feedIndex, motion) : a.T;
            break;
        }
        case A::inspectBox:
        case A::inspectCable:
        {
            a.p = std::clamp (pose.actionPhase, 0.0f, 1.0f);
            a.W = pose.attention;
            a.b = hc (3.0f * a.p);
            a.w = std::sin (tau * 2.0f * a.p);
            const float len = std::hypot (a.U.x, a.U.y);
            a.U = len > 1.0e-4f ? CordPoint { a.U.x / len, a.U.y / len } : CordPoint { 1.0f, 0.0f };
            a.N = a.type == A::inspectBox ? a.U : CordPoint { -a.U.y * pose.actionCordSide, a.U.x * pose.actionCordSide };
            a.L = { -a.N.y, a.N.x };
            break;
        }
        case A::roam: break;
    }
    return a;
}

CordPoint alongCable (const CordGeometry& geo, const ecology::CritterPose& pose, float t, float n) noexcept
{
    const auto fallback = [&]
    {
        const CordPoint U = pose.actionTangent;
        const CordPoint N { -U.y * pose.actionCordSide, U.x * pose.actionCordSide };
        return CordPoint { pose.actionTarget.x + U.x * t + N.x * n, pose.actionTarget.y + U.y * t + N.y * n };
    };
    if (pose.actionCordIndex < 0 || static_cast<std::size_t> (pose.actionCordIndex) >= geo.runs().size())
        return fallback();
    const auto s = geo.sampleAtDistance (pose.actionCordIndex, pose.actionCordDist + t);
    const float len = std::hypot (s.tangent.x, s.tangent.y);
    if (! (len > 1.0e-4f) || ! ecology::finite (s.position))
        return fallback();
    const CordPoint N { -s.tangent.y / len * pose.actionCordSide, s.tangent.x / len * pose.actionCordSide };
    return { s.position.x + N.x * n, s.position.y + N.y * n };
}

void paintFoods (const BiomeFrame& f, const living::Field& field, const ecology::CritterState& st, CritterKind kind, bool dark, float motion, float glow, Scratch& s)
{
    if (f.highContrast || f.timeSeconds == 0.0 || ! std::isfinite (f.timeSeconds))
        return;
    const auto pal = foodPalette (kind, dark);
    const float m = std::clamp (std::isfinite (motion) ? motion : 1.0f, 0.0f, 1.0f);
    for (int i = 0; i < ecology::CritterState::maxFood; ++i)
    {
        const auto& food = st.foods[static_cast<std::size_t> (i)];
        if (! food.active || ! ecology::finite (food.at) || ! (food.eaten < 1.0f))
            continue;
        const CordPoint c = ecology::foodCentre (st, kind, i, m);
        if (! ecology::finite (c) || ! field.sees (c.x, c.y, 12.0f))
            continue;
        paintFood (f, field, kind, pal, dark, c, ecology::foodAge (food, f.timeSeconds), std::clamp (food.eaten, 0.0f, 1.0f), m, glow, s);
    }
}

void paintParticles (const BiomeFrame& f, const living::Field& field, const ecology::CritterState& st, CritterKind kind, bool dark, std::uint32_t tone0,
                     std::uint32_t tone1, float glow, Scratch& s)
{
    using A = ecology::CritterAction;
    const auto& pose = st.pose;
    const int count = std::clamp (st.particleCount, 0, static_cast<int> (st.particles.size()));
    if (count == 0 || f.highContrast)
        return;
    auto& g = f.g;
    const auto food = foodPalette (kind, dark);
    const float k = pose.scale, z = f.zoom;
    for (int i = 0; i < count; ++i)
    {
        const auto& q = st.particles[static_cast<std::size_t> (i)];
        const float alpha = glow * q.alpha;
        if (alpha <= 0.002f || ! ecology::finite (q.at) || ! field.sees (q.at.x, q.at.y, 2.0f * q.radius + 1.0f))
            continue;
        // A sprint's trail (radius .48 k) can still show in the meal's first moments
        const bool trail = pose.action == A::eatFood && q.radius < 0.53f * k;
        const Glyph glyph = glyphOf (kind, pose.action, trail);
        std::uint32_t hex = q.tone == 0 ? tone0 : tone1;
        if (glyph == Glyph::crumb)
            hex = q.tone == 0 ? food.body : food.accent;
        else if (pose.action == A::eatFood && ! trail && kind == CritterKind::scoutRobot)
            hex = q.tone == 0 ? food.highlight : food.accent;  // charge
        else if (pose.action == A::eatFood && ! trail && kind == CritterKind::cyberLadybug)
            hex = q.tone == 0 ? food.body : food.highlight;    // data
        const auto c = f.project (q.at);
        const float r = q.radius * z;
        const yup::Point<float> d (std::cos (q.angle), std::sin (q.angle));
        auto& p = s[0];
        switch (glyph)
        {
            case Glyph::disk:
                p.addCenteredEllipse (c.getX(), c.getY(), r, r);
                fillWith (g, p, hex, alpha);
                break;
            case Glyph::star:
                addStar (p, c, 1.4f * r, 0.32f, 0.0f);
                fillWith (g, p, hex, alpha);
                break;
            case Glyph::diamond:
                addStar (p, c, r, 0.35f, q.angle);
                fillWith (g, p, hex, alpha);
                break;
            case Glyph::crumb:
            {
                const float ca = std::cos (q.angle), sa = std::sin (q.angle);
                const float radii[4] { 1.0f, 0.7f, 0.9f, 0.6f }, angles[4] { 0.0f, 1.7f, 3.3f, 4.6f };
                for (int v = 0; v < 4; ++v)
                {
                    const float px = radii[v] * r * std::cos (angles[v]), py = radii[v] * r * std::sin (angles[v]);
                    const float sx = c.getX() + ca * px - sa * py, sy = c.getY() + sa * px + ca * py;
                    if (v == 0)
                        p.moveTo (sx, sy);
                    else
                        p.lineTo (sx, sy);
                }
                p.closeSubPath();
                fillWith (g, p, hex, alpha);
                break;
            }
            case Glyph::bubble:
            {
                p.addCenteredEllipse (c.getX(), c.getY(), r, r);
                strokeWith (g, p, hex, alpha, field.line (0.3f));
                auto& pin = s[1];
                pin.addCenteredEllipse (c.getX() - 0.35f * r, c.getY() - 0.4f * r, 0.22f * z, 0.22f * z);
                fillWith (g, pin, 0xffffff, alpha);
                break;
            }
            case Glyph::pixel:
                p.addRectangle (c.getX() - r, c.getY() - r, 2.0f * r, 2.0f * r);
                fillWith (g, p, hex, alpha);
                break;
            case Glyph::streak:
                p.moveTo (c - d * (2.0f * r));
                p.lineTo (c + d * (2.0f * r));
                strokeWith (g, p, hex, alpha, std::max (field.line (0.3f), 0.8f * r));
                break;
            case Glyph::tick:
                p.moveTo (c - d * r);
                p.lineTo (c + d * r);
                strokeWith (g, p, hex, alpha, field.line (0.5f));
                break;
            case Glyph::ripple:
                // A semicircle centred at its birth, opening out through +N (q.angle)
                p.addCenteredArc (c.getX(), c.getY(), r, r, 0.0f, q.angle - 0.25f * tau, q.angle + 0.25f * tau, true);
                strokeWith (g, p, hex, alpha, field.line (0.5f));
                break;
        }
    }
}
} // namespace critterfx

struct BiomeCritterLayer::Ctx
{
    const BiomeFrame& f;
    yup::Graphics& g;
    const living::Field& field;
    const ecology::CritterPose& pose;
    const CordGeometry& geo;
    Palette c;
    bool dark;
    float k, m, glow, f2, f3;
    critterfx::Act act;

    /** A stroke width in local units, as screen px. */
    float w (float units) const noexcept { return field.line (k * units); }
    /** A stroke width in canvas units, as screen px. */
    float wu (float units) const noexcept { return field.line (units); }
    /** Y (t, n): the inspected cable's frame (canvas units). */
    CordPoint Y (float t, float n) const noexcept { return critterfx::alongCable (geo, pose, t, n); }
    yup::Point<float> at (CordPoint p) const { return f.project (p); }
};

yup::Path& BiomeCritterLayer::scratch (std::size_t i)
{
    auto& p = paths[std::min (i, paths.size() - 1)];
    p.clear();
    return p;
}

std::optional<CritterSnapshot> BiomeCritterLayer::snapshotOf (const ecology::CritterState& state) noexcept
{
    const auto& pose = state.pose;
    if (! pose.visible || ! ecology::finite (pose.at))
        return std::nullopt;
    CritterSnapshot snap;
    snap.position = pose.at;
    snap.heading = std::isfinite (pose.heading) ? pose.heading : 0.0f;
    for (const auto& food : state.foods)
        if (food.active && snap.foodCount < static_cast<int> (snap.foods.size()))
            snap.foods[static_cast<std::size_t> (snap.foodCount++)] = food.at;
    return snap;
}

void BiomeCritterLayer::placeInto (ecology::CritterState& state, const CritterSnapshot& snap)
{
    ecology::seedCritter (state, snap.position, snap.heading);
    for (int i = 0; i < std::clamp (snap.foodCount, 0, static_cast<int> (snap.foods.size())); ++i)
        ecology::dropCritterFood (state, snap.foods[static_cast<std::size_t> (i)], -1.0);  // already landed
}

std::optional<CritterSnapshot> BiomeCritterLayer::snapshot() const noexcept
{
    if (lastHighContrast || ! (lastZoom > 0.55f))
        return std::nullopt;
    return snapshotOf (st);
}

void BiomeCritterLayer::placeAt (const CritterSnapshot& snap) { placeInto (st, snap); }

bool BiomeCritterLayer::dropFood (CordGeometry::Vec2 canvasPos, double timeSeconds) { return ecology::dropCritterFood (st, canvasPos, timeSeconds); }

void BiomeCritterLayer::paint (const BiomeFrame& f, const CordGeometry& geo)
{
    lastZoom = f.zoom;
    lastHighContrast = f.highContrast;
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
    const float Z = living::smoothstep (0.55f, 0.75f, f.zoom);
    if (Z <= 0.002f)
        return;

    auto& g = f.g;
    const bool dark = theme::mode() != theme::Mode::light;
    const Ctx x { f, g, field, pose, geo, paletteOf (kind, dark), dark, pose.scale, clock.motion, clock.glow, tiers.f2, tiers.f3,
                  critterfx::actOf (st, kind, clock.motion) };
    {
        const auto saved = g.saveState();
        g.setClipPath (viewport);
        const float base = g.getOpacity();
        g.setOpacity (base * Z);
        g.setStrokeCap (yup::StrokeCap::Round);
        g.setStrokeJoin (yup::StrokeJoin::Round);

        // The animal (and its shadow) within R of its pivot, effects and food culled on their own
        const bool shows = pose.visible && pose.alpha > 0.002f;
        const float R = ecology::critterReach (kind, x.k) + 6.0f * x.k;
        const bool seen = shows && field.sees (pose.at.x, pose.at.y, R);
        if (seen)
        {
            g.setOpacity (base * Z * pose.alpha);
            paintShadow (x);
            g.setOpacity (base * Z);
        }
        critterfx::paintFoods (f, field, st, kind, dark, clock.motion, clock.glow, shared);
        if (shows)
        {
            g.setOpacity (base * Z * pose.alpha);
            paintEffects (x);
            paintOverlays (x);
        }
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

    // Particles: each glyph by its action (trails, bite bursts, inspection marks)
    critterfx::paintParticles (x.f, x.field, st, kind, x.dark, x.c.effect0, x.c.effect1, x.glow, shared);
}

//==============================================================================
namespace
{
CordPoint lerpP (CordPoint a, CordPoint b, float t) noexcept { return { a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t }; }
yup::Point<float> lerpS (yup::Point<float> a, yup::Point<float> b, float t) noexcept { return a + (b - a) * t; }
CordPoint rotatedBy (CordPoint v, float a) noexcept
{
    const float c = std::cos (a), s = std::sin (a);
    return { v.x * c - v.y * s, v.x * s + v.y * c };
}
CordPoint unitOr (CordPoint v, CordPoint fallback) noexcept
{
    const float len = std::hypot (v.x, v.y);
    return len > 1.0e-4f && std::isfinite (len) ? CordPoint { v.x / len, v.y / len } : fallback;
}
float hcos (float x) noexcept { return 0.5f + 0.5f * std::cos (tau * x); }
float frac (float x) noexcept { return x - std::floor (x); }
float sinT (float x) noexcept { return std::sin (tau * x); }
/** The signed shortest turn from one angle to another. */
float turnTo (float from, float to) noexcept { return std::remainder (to - from, tau); }

/** The scout robot's frames: lower (skids, mirrored), upper (chassis and helmet: bob, meal dip,
    sprint lean) and its slit's (glancing along canvas axes). */
struct RobotFrames
{
    Affine lower, upper, slit;
    std::array<CordPoint, 2> skids {};  // s = +1, -1 (lower frame)
};

RobotFrames robotFrames (const BiomeFrame& f, const ecology::CritterPose& pose, const critterfx::Act& a, float k, float m)
{
    RobotFrames r;
    const float facing = mirrorOf (pose.facing);
    const float amp = a.sprinting() ? 1.45f : 1.0f;
    const float d = amp * m * (1.0f - pose.rest) * std::sin (tau * pose.stride);
    const float lean = a.sprinting() ? 9.0f * deg * a.run * m : 0.0f;
    const float dip = a.eating() ? 0.9f * a.J * a.We * m : 0.0f;
    const Affine raise = Affine::translation (0.0f, pose.bob + dip) * Affine::translation (0.0f, 3.0f) * Affine::rotation (lean) * Affine::translation (0.0f, -3.0f);
    r.lower = living::toScreen (f, pose.at) * Affine::scaling (facing * k, k);
    r.upper = r.lower * raise;
    // The slit glances (canvas axes, after the mirror): at its landmark, the inspected edge, the cable
    float look = 0.65f * m * pose.attention, lookAngle = pose.lookAngle;
    if (a.box())
    {
        const CordPoint aim = a.X (5.0f * a.w, 0.0f);
        lookAngle = std::atan2 (aim.y - pose.at.y, aim.x - pose.at.x);
    }
    r.slit = living::toScreen (f, pose.at) * Affine::scaling (k) * Affine::translation (look * std::cos (lookAngle), look * std::sin (lookAngle))
           * Affine::scaling (facing, 1.0f) * raise;
    for (std::size_t i = 0; i < 2; ++i)
    {
        const float s = i == 0 ? 1.0f : -1.0f;
        const CordPoint walk { s * (4.0f + d), 6.0f - std::max (0.0f, s * d) };
        r.skids[i] = a.box() ? lerpP (walk, { 5.0f * s, 6.0f }, a.W) : walk;  // squared up to inspect
    }
    return r;
}

/** The nearest corner of the box whose edge holds T (T itself when none does). */
CordPoint nearestCorner (const CordGeometry& geo, CordPoint T, CordPoint from) noexcept
{
    for (const auto& b : geo.boxes())
    {
        const auto& r = b.bounds;
        if (ecology::rectDistance (T, r) > 0.75f)
            continue;
        CordPoint best = T;
        float bestD = 1.0e30f;
        for (const CordPoint c : { CordPoint { r.x, r.y }, CordPoint { r.x + r.width, r.y }, CordPoint { r.x, r.y + r.height }, CordPoint { r.x + r.width, r.y + r.height } })
        {
            const float dd = std::hypot (c.x - from.x, c.y - from.y);
            if (dd < bestD)
            {
                bestD = dd;
                best = c;
            }
        }
        return best;
    }
    return T;
}

/** The survey drone's frames: the upright orb, the fin pair (banked, swept back, aligned to a cable),
    the iris direction and radius, and how far the fins close in to eat. */
struct DroneFrames
{
    Affine orb, fins;
    CordPoint v { 1.0f, 0.0f };
    float close = 0.0f, iris = 2.8f;
};

DroneFrames droneFrames (const BiomeFrame& f, const CordGeometry& geo, const ecology::CritterPose& pose, const critterfx::Act& a, float k, float m)
{
    DroneFrames r;
    r.orb = living::toScreen (f, pose.at) * Affine::scaling (k) * Affine::translation (0.0f, pose.bob);
    float bank = pose.bank;
    if (a.cable())
    {
        // The fin pair's axis onto the cable's tangent, modulo pi
        float axis = std::atan2 (a.U.y, a.U.x);
        axis = std::remainder (axis, 0.5f * tau);
        bank += a.W * turnTo (bank, axis);
    }
    const CordPoint back = a.sprinting() ? CordPoint { -std::cos (pose.heading), -std::sin (pose.heading) } * (1.5f * pose.sweep) : CordPoint {};
    r.fins = r.orb * Affine::translation (back.x, back.y) * Affine::rotation (bank);
    float va = pose.heading + m * pose.attention * std::remainder (pose.lookAngle - pose.heading, tau);
    if (a.sprinting())
        va = pose.lookAngle;  // locked to D
    else if (a.eating())
        va = std::atan2 (a.food.y - pose.at.y, a.food.x - pose.at.x);
    else if (a.box())
    {
        const CordPoint c = nearestCorner (geo, a.T, pose.at);
        va = pose.heading + a.W * turnTo (pose.heading, std::atan2 (c.y - pose.at.y, c.x - pose.at.x));
    }
    if (! std::isfinite (va))
        va = 0.0f;
    r.v = { std::cos (va), std::sin (va) };
    if (a.eating())
    {
        r.close = 0.95f * a.J * a.We * m;
        r.iris = 2.8f - 0.8f * a.J * a.We * m;
    }
    return r;
}
} // namespace

//==============================================================================
void BiomeCritterLayer::paintOverlays (const Ctx& x)
{
    auto& g = x.g;
    const auto& pose = x.pose;
    const auto& a = x.act;
    const auto& c = x.c;
    const float ov = 0.58f * x.glow;  // the default overlay: first effect colour, .5 u
    const auto P = [&x] (CordPoint p) { return x.at (p); };
    switch (kind)
    {
        case CritterKind::jellyfish:
            if (a.box() && a.W > 0.002f && x.field.sees (a.T.x, a.T.y, 12.0f))
            {
                // A cyan ellipse cast on the edge
                auto& light = scratch (10);
                const CordPoint o = a.X (3.0f * a.w, 1.0f);
                living::addCircle (light, living::basis (P (o), living::point (a.L) * (5.0f * x.f.zoom), living::point (a.N) * (2.0f * x.f.zoom)));
                g.setFeather (1.5f * x.f.zoom);
                fillWith (g, light, c.effect0, 0.24f * x.glow * a.b * a.W);
                g.setFeather (0.0f);
            }
            break;
        case CritterKind::inchworm:
            if (a.cable() && a.W > 0.002f)
            {
                // Amber shimmer along the cable
                auto& shimmer = scratch (10);
                constexpr float cm = ecology::inspectCableMargin;
                for (int i = -8; i <= 8; ++i)
                {
                    const auto fi = static_cast<float> (i);
                    const auto p = P (x.Y (fi, cm + 1.0f + 0.7f * x.m * sinT (4.0f * a.p - fi / 9.0f)));
                    if (i == -8)
                        shimmer.moveTo (p);
                    else
                        shimmer.lineTo (p);
                }
                strokeWith (g, shimmer, c.effect0, ov * a.W, x.wu (0.5f));
            }
            break;
        case CritterKind::scoutRobot:
        {
            const auto fr = robotFrames (x.f, pose, a, x.k, x.m);
            auto& beams = scratch (10);
            auto& marks = scratch (11);
            if (a.eating() && a.We > 0.002f)
            {
                // Twin beams from the slit's end converge on the cell; a mint packet rides them in
                const auto end = fr.slit (5.0f, -1.5f);
                const auto food = P (a.food);
                for (const float dy : { -0.65f, 0.65f })
                {
                    const auto from = fr.slit (5.0f, -1.5f + dy);
                    beams.moveTo (from.x, from.y);
                    beams.lineTo (food);
                }
                strokeWith (g, beams, c.glow, ov * a.We, x.wu (0.5f));
                const float u = frac (a.q);
                const auto at = lerpS (food, { end.x, end.y }, u);
                const float h = 0.6f * x.k * x.f.zoom;
                marks.addRoundedRectangle (at.getX() - h, at.getY() - 0.7f * h, 2.0f * h, 1.4f * h, 0.3f * h);
                fillWith (g, marks, c.effect1, 0.9f * x.glow * a.We * bumpIn (u));
            }
            else if (a.box() && a.W > 0.002f)
            {
                // Two angled beams from the slit's ends to the edge, caliper ticks out at their ends
                const auto e0 = fr.slit (-2.0f, -1.5f), e1 = fr.slit (5.0f, -1.5f);
                const CordPoint q0 = a.X (5.0f * a.w - 2.0f, 0.0f), q1 = a.X (5.0f * a.w + 2.0f, 0.0f);
                const auto Lv = living::point (a.L);
                const bool swap = (yup::Point<float> (e0.x, e0.y) - P (a.T)).dotProduct (Lv) > (yup::Point<float> (e1.x, e1.y) - P (a.T)).dotProduct (Lv);
                const auto t0 = P (swap ? q1 : q0), t1 = P (swap ? q0 : q1);
                beams.moveTo (e0.x, e0.y);
                beams.lineTo (t0);
                beams.moveTo (e1.x, e1.y);
                beams.lineTo (t1);
                strokeWith (g, beams, c.glow, ov * a.W, x.wu (0.5f));
                for (const auto& q : { q0, q1 })
                {
                    marks.moveTo (P (q));
                    marks.lineTo (P ({ q.x + 2.5f * a.N.x, q.y + 2.5f * a.N.y }));
                }
                strokeWith (g, marks, c.effect0, ov * a.W, x.wu (0.5f));
            }
            else if (a.cable() && a.W > 0.002f)
            {
                // A beam to the cable's edge and a ping spreading where it lands
                constexpr float cm = ecology::inspectCableMargin;
                const auto from = fr.slit (5.0f, -1.5f);
                const CordPoint hit = x.Y (0.0f, cm);
                beams.moveTo (from.x, from.y);
                beams.lineTo (P (hit));
                strokeWith (g, beams, c.glow, ov * a.W, x.wu (0.5f));
                const float u = frac (3.0f * a.p), r = (1.0f + 3.0f * x.m * u) * x.f.zoom;
                const auto h = P (hit);
                marks.addCenteredEllipse (h.getX(), h.getY(), r, r);
                strokeWith (g, marks, c.effect0, ov * a.W * bumpIn (u), x.wu (0.5f));
            }
            break;
        }
        case CritterKind::surveyDrone:
        {
            const auto fr = droneFrames (x.f, x.geo, pose, a, x.k, x.m);
            auto& lines = scratch (10);
            auto& ticks = scratch (11);
            if (a.eating() && a.We > 0.002f)
            {
                // A tractor beam from the intake to the prism, three bands stepping in along it
                const CordPoint intake { pose.at.x + 6.0f * x.k * fr.v.x, pose.at.y + 6.0f * x.k * fr.v.y };
                const CordPoint D = unitOr (intake - a.food, { 1.0f, 0.0f }), across { -D.y, D.x };
                lines.moveTo (P (intake));
                lines.lineTo (P (a.food));
                strokeWith (g, lines, c.effect0, ov * a.We, x.wu (0.5f));
                const float half = std::max (0.0f, 1.8f - a.J);
                for (int i = 0; i < 3; ++i)
                {
                    const float u = frac (a.q + static_cast<float> (i) / 3.0f);
                    const CordPoint mid = lerpP (a.food, intake, u);
                    ticks.moveTo (P (mid + across * half));
                    ticks.lineTo (P (mid - across * half));
                }
                strokeWith (g, ticks, c.effect1, ov * a.We, x.wu (0.5f));
            }
            else if (a.box() && a.W > 0.002f)
            {
                // Projection lines from the fin tips to the edge, hooked ticks there, a centre tick
                for (const float s : { 1.0f, -1.0f })
                {
                    const auto tip = fr.fins (s * (9.0f - fr.close), 0.0f);
                    const CordPoint q = a.X (5.0f * s, 0.0f), out = a.X (5.0f * s, 3.0f), hook = a.X (3.0f * s, 3.0f);
                    lines.moveTo (tip.x, tip.y);
                    lines.lineTo (P (q));
                    ticks.moveTo (P (q));
                    ticks.lineTo (P (out));
                    ticks.lineTo (P (hook));
                }
                ticks.moveTo (P (a.T));
                ticks.lineTo (P (a.X (0.0f, 1.5f + a.b)));
                strokeWith (g, lines, c.effect0, 0.5f * ov * a.W, x.wu (0.4f));
                strokeWith (g, ticks, c.effect0, ov * a.W, x.wu (0.5f));
            }
            else if (a.cable() && a.W > 0.002f)
            {
                // Projection to the cable, a signal-lock ring, ticks off both of its edges
                constexpr float cm = ecology::inspectCableMargin;
                {
                    // Each fin to one of the two projection points, uncrossed
                    const auto t0 = fr.fins (9.0f, 0.0f), t1 = fr.fins (-9.0f, 0.0f);
                    const yup::Point<float> f0 (t0.x, t0.y), f1 (t1.x, t1.y);
                    auto pa = P (x.Y (6.0f, cm)), pb = P (x.Y (-6.0f, cm));
                    if (f0.distanceTo (pa) + f1.distanceTo (pb) > f0.distanceTo (pb) + f1.distanceTo (pa))
                        std::swap (pa, pb);
                    lines.moveTo (f0);
                    lines.lineTo (pa);
                    lines.moveTo (f1);
                    lines.lineTo (pb);
                }
                for (const float t : { -6.0f, 6.0f })
                    for (const float side : { 1.0f, -1.0f })
                    {
                        ticks.moveTo (P (x.Y (t, side * cm)));
                        ticks.lineTo (P (x.Y (t, side * (cm + 2.0f))));
                    }
                const auto centre = P (a.T);
                const float r = (cm + 2.0f + 0.65f * a.b) * x.f.zoom;
                ticks.addCenteredEllipse (centre.getX(), centre.getY(), r, r);
                strokeWith (g, lines, c.effect0, 0.5f * ov * a.W, x.wu (0.4f));
                strokeWith (g, ticks, c.effect0, ov * a.W, x.wu (0.5f));
            }
            break;
        }
        case CritterKind::guineaPig:
        case CritterKind::cyberLadybug:
        case CritterKind::squirrel:
        case CritterKind::moth:
        case CritterKind::koi: break;
    }
}

//==============================================================================
void BiomeCritterLayer::paintJellyfish (const Ctx& x)
{
    auto& g = x.g;
    const auto& pose = x.pose;
    const auto& c = x.c;
    const auto& a = x.act;
    const float ang = pose.heading + pose.bank;
    const float pulse = a.box() ? pose.pulse + a.W * (x.m * a.b - pose.pulse) : pose.pulse;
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

    // Two oral ribbons, mirrored in y: they reach for the food while eating, sweep a cable inspected
    auto& ribbons = scratch (1);
    for (const float s : { 1.0f, -1.0f })
    {
        const auto S = [] (CordPoint p) { return yup::Point<float> (p.x, p.y); };
        const auto root = S (M (1.0f, 1.5f * s));
        auto c1 = S (M (-2.0f, 4.0f * s)), c2 = S (M (-5.0f, 0.0f)), end = S (M (-8.0f, 1.6f * s));
        if (a.eating() && a.We > 0.0f)
        {
            const float J = a.J * x.m;
            const auto foodEnd = x.at ({ a.food.x + across.x * s * (1.0f - J) * x.k, a.food.y + across.y * s * (1.0f - J) * x.k });
            c1 = lerpS (c1, S (M (-3.0f, 6.0f * s)), a.We);
            c2 = lerpS (c2, S (M (8.0f, s * (10.0f - 3.0f * J))), a.We);
            end = lerpS (end, foodEnd, a.We);
        }
        else if (a.cable() && a.W > 0.0f)
        {
            c1 = lerpS (c1, x.at (x.Y (5.0f * s, 10.0f)), a.W);
            c2 = lerpS (c2, x.at (x.Y (5.0f * a.w - 3.0f * s, 5.0f)), a.W);
            end = lerpS (end, x.at (x.Y (5.0f * a.w + 2.0f * s, -2.0f * a.b)), a.W);
        }
        ribbons.moveTo (root);
        ribbons.cubicTo (c1, c2.getX(), c2.getY(), end.getX(), end.getY());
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
    const float canals = 0.42f * x.f2 + (a.box() ? 0.28f * x.glow * a.b * a.W : 0.0f);
    if (canals > 0.002f)
    {
        auto& lines = scratch (4);
        const Pen pen { lines, Mb };
        for (int i = 0; i < 8; ++i)
        {
            // Midpoints of the eighths of the bell's cubic (1,-7) (13,-7) (13,7) (1,7)
            const float t = (static_cast<float> (i) + 0.5f) / 8.0f, u = 1.0f - t;
            const float bx = u * u * u * 1.0f + 3.0f * u * u * t * 13.0f + 3.0f * u * t * t * 13.0f + t * t * t * 1.0f;
            const float by = u * u * u * -7.0f + 3.0f * u * u * t * -7.0f + 3.0f * u * t * t * 7.0f + t * t * t * 7.0f;
            pen.segment (4.4f, 0.0f, 4.4f + 0.9f * (bx - 4.4f), 0.9f * by);
        }
        strokeWith (g, lines, c.highlight, std::min (1.0f, canals), x.w (interior));
    }
    // One diffuse pool of light, then the four lobes (flashing in turn while it eats)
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
    if (a.eating() && a.We > 0.002f)
        for (int i = 0; i < 4; ++i)
        {
            auto& flash = scratch (7);
            const auto& d = dirs[static_cast<std::size_t> (i)];
            Pen { flash, Mb }.disk (4.4f + 1.5f * d[0], 1.5f * d[1], 1.0f);
            fillWith (g, flash, c.highlight, 0.7f * x.glow * a.We * hcos (a.q - 0.25f * static_cast<float> (i)));
        }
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
    const auto& a = x.act;
    const float facing = mirrorOf (pose.facing), hop = pose.hop;
    const Affine lifted = Affine::translation (0.0f, -3.8f * hop) * Affine::rotation (pose.bank);
    const Affine base = living::toScreen (x.f, pose.at) * Affine::scaling (facing * x.k, x.k);
    const Affine feet = base * lifted;
    // The prairie-dog peek rises about the planted rear paw; the cable loaf settles low
    const float peek = a.box() ? a.W * x.m : 0.0f, loaf = a.cable() ? a.W * x.m : 0.0f;
    Affine stance;
    if (peek > 0.0f)
        stance = Affine::translation (-4.0f, 5.3f) * Affine::scaling (1.0f - 0.12f * peek, 1.0f + 0.45f * peek) * Affine::translation (4.0f, -5.3f);
    else if (loaf > 0.0f)
        stance = Affine::translation (0.0f, 5.9f) * Affine::scaling (1.0f, 1.0f - 0.17f * loaf) * Affine::translation (0.0f, -5.9f);
    const Affine torso = base * Affine::translation (0.0f, pose.bob) * lifted * stance;
    // The snout pitches toward a cable (+ is down in both mirrors)
    const float pitch = loaf > 0.0f ? 22.0f * deg * loaf * (a.T.y >= pose.at.y ? 1.0f : -1.0f) : 0.0f;
    const Affine head = torso * Affine::translation (4.0f, 0.0f) * Affine::rotation (pitch) * Affine::translation (-4.0f, 0.0f);
    const float amp = a.sprinting() ? 1.55f : 1.0f;
    const float d = amp * x.m * (1.0f - pose.rest) * std::sin (tau * pose.stride);
    const float bite = a.eating() ? a.J * a.We * x.m : 0.0f;

    auto& paws = scratch (0);
    {
        const Pen pen { paws, feet };
        pen.ellipse (-4.0f - d, 5.3f - std::max (0.0f, d), 1.4f, 0.8f);
        CordPoint front { 5.0f + d, 5.3f - std::max (0.0f, -d) };
        if (a.eating())
            front = lerpP (front, { 7.0f, 3.0f - a.J * x.m }, a.We);  // holds the food up
        else if (a.box())
            front = lerpP (front, { 4.0f, 1.8f }, a.W);  // tucked
        pen.ellipse (front.x, front.y, 1.4f, 0.8f);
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
    // The ear folds back on a sprint, flicks while it chews, twitches at a box
    float earTurn = 0.0f;
    if (a.sprinting())
        earTurn = -22.0f * deg * a.run * x.m;
    else if (a.eating())
        earTurn = 12.0f * deg * std::sin (tau * a.q) * a.We * x.m;
    else if (a.box())
        earTurn = -15.0f * deg * a.b * peek;
    auto& ear = scratch (2);
    {
        const Pen pen { ear, torso * Affine::translation (1.0f, -4.0f) * Affine::rotation (earTurn) * Affine::translation (-1.0f, 4.0f) };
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
    const Pen cheek { scratch (4), head };
    cheek.ellipse (5.5f, 2.0f, 3.4f + 0.45f * bite, 2.4f + 0.6f * bite);
    fillWith (g, cheek.p, c.highlight, aHigh);
    fillWith (g, ear, c.secondary, aBody);
    if (x.f2 > 0.0f)
    {
        const Pen fold { scratch (5), torso };
        fold.ellipse (2.0f, -4.0f, 1.0f, 0.65f);
        fillWith (g, fold.p, c.glow, aGlow * x.f2);
    }
    const Pen eye { scratch (5), head };
    eye.ellipse (6.0f, -1.0f, 1.0f, 1.2f);
    fillWith (g, eye.p, c.eye, aEye);
    const Pen catchlight { scratch (6), head };
    catchlight.disk (5.7f, -1.4f, 0.30f);
    fillWith (g, catchlight.p, c.highlight, aHigh);
    // The nose: nibbling, wiggling at a box, reaching toward a cable
    CordPoint nosePos { 9.0f + 0.65f * bite, 1.2f + 0.4f * bite };
    if (a.box())
        nosePos = nosePos + CordPoint { 0.55f * std::sin (tau * 8.0f * a.p), 0.32f * std::sin (tau * 12.0f * a.p) } * peek;
    else if (a.cable())
        nosePos.x += 0.6f * hcos (9.0f * a.p) * loaf;
    const Pen nose { scratch (7), head };
    nose.ellipse (nosePos.x, nosePos.y, 1.0f, 0.7f);
    strokeWith (g, nose.p, c.eye, aEye, x.w (0.4f));
    fillWith (g, nose.p, c.glow, aGlow);
    if (x.f2 > 0.0f)
    {
        const Pen whiskers { scratch (8), head };
        const float spread = 18.0f * deg * bite, twitch = a.cable() ? 0.9f * std::sin (tau * 12.0f * a.p) * loaf : 0.0f;
        for (const float s : { -1.0f, 1.0f })
        {
            // About their root (7, 2): the upper whisker up, the lower down
            const CordPoint end = s < 0.0f ? CordPoint { 10.0f, 1.8f } : CordPoint { 10.0f, 3.0f };
            const CordPoint r = rotatedBy ({ end.x - 7.0f, end.y - 2.0f }, s * spread);
            whiskers.segment (7.0f, 2.0f, 7.0f + r.x, 2.0f + r.y + s * twitch);
        }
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
    const auto& a = x.act;
    const float z = x.f.zoom, u = x.k * z;
    const float mirror = pose.facing < 0.0f ? -1.0f : 1.0f;
    auto sp = pose.spine;
    float headAngle = pose.heading, feelerBank = pose.bank, pinch = 0.0f;
    const CordPoint fwd { std::cos (pose.heading), std::sin (pose.heading) };
    const CordPoint up { mirror * std::sin (pose.heading), -mirror * std::cos (pose.heading) };  // the arch's side

    if (a.eating() && a.We > 0.0f)
    {
        // Rings rise in a wave as the head reaches in; feelers close on the bead
        const float J = a.J * a.We * x.m;
        for (std::size_t j = 0; j < 7; ++j)
            sp[j] = sp[j] + up * (1.3f * std::sin (0.5f * tau * static_cast<float> (j) / 6.0f) * J * x.k);
        sp[6] = sp[6] + fwd * (0.4f * J * x.k);
        sp[7] = sp[7] + fwd * (0.4f * J * x.k);
        pinch = 18.0f * deg * J;
    }
    else if (a.box() && a.W > 0.0f)
    {
        // Rings 0..3 planted; three links reach for the edge, turning up the screen; the head turns
        // back to the edge
        const float aw = a.W * x.m;
        const CordPoint toward { -a.N.x, -a.N.y };
        const CordPoint aim = std::abs (toward.x) < 0.1f ? a.L : CordPoint { 0.0f, -1.0f };
        const float between = std::acos (std::clamp (toward.x * aim.x + toward.y * aim.y, -1.0f, 1.0f));
        const float sign = toward.x * aim.y - toward.y * aim.x >= 0.0f ? 1.0f : -1.0f;
        std::array<CordPoint, 8> reach = sp;
        CordPoint p = sp[3];
        const float angles[3] { 32.0f * deg, 56.0f * deg, 68.0f * deg };
        for (std::size_t i = 0; i < 3; ++i)
        {
            p = p + rotatedBy (toward, sign * std::min (angles[i], between)) * (2.2f * x.k);
            reach[4 + i] = p;
        }
        const CordPoint headDir = unitOr (a.T - reach[6], toward);
        reach[7] = reach[6] + headDir * (3.0f * x.k);
        for (std::size_t j = 4; j < 8; ++j)
            sp[j] = lerpP (sp[j], reach[j], aw);
        headAngle += aw * turnTo (headAngle, std::atan2 (headDir.y, headDir.x));
        feelerBank += 20.0f * deg * std::sin (tau * 5.0f * a.p) * aw;
    }

    // Seven overlapping glass rings, tail to head: plumper, their rims stroked first
    const std::uint32_t ringRim = x.dark ? 0xB9D977 : 0x354D1B;
    for (std::size_t j = 0; j < 7; ++j)
    {
        auto& ring = scratch (0);
        const bool isHead = j == 6;
        const float along = isHead ? headAngle : pose.heading;
        living::addTurnedEllipse (ring, x.f.project (sp[j]), (isHead ? 3.0f : 1.95f) * u, (isHead ? 3.0f : 2.55f) * u, { std::cos (along), std::sin (along) });
        strokeWith (g, ring, ringRim, 0.90f, x.w (0.75f));
        fillWith (g, ring, j % 2 == 0 ? c.body : c.secondary, 0.65f);
    }
    if (a.eating() && a.We > 0.002f)
    {
        // An amber core swallowed down the rings
        for (std::size_t j = 0; j < 7; ++j)
        {
            auto& core = scratch (9);
            Pen { core, living::toScreen (x.f, sp[j]) * Affine::scaling (x.k) }.disk (0.0f, 0.0f, 1.2f);
            fillWith (g, core, c.effect0, 0.8f * x.glow * a.We * bumpIn ((frac (a.q) - 0.10f * (6.0f - static_cast<float> (j))) / 0.4f));
        }
    }
    // The head: eyes, feelers leaning toward the landmark, a bright nose
    const Affine Mh = living::toScreen (x.f, sp[6]) * Affine::rotation (headAngle) * Affine::scaling (x.k, x.k * mirror);
    const Affine Mf = Mh * Affine::rotation (mirror * feelerBank);
    const Pen feelers { scratch (1), Mf };
    const Pen tips { scratch (2), Mf };
    for (const float s : { 1.0f, -1.0f })
    {
        const Affine inward = Affine::translation (1.4f, 1.7f * s) * Affine::rotation (-s * pinch) * Affine::translation (-1.4f, -1.7f * s);
        const Pen fp { feelers.p, Mf * inward };
        fp.move (1.4f, 1.7f * s);
        fp.quad (4.0f, 3.6f * s, 3.4f, 2.0f * s);
        Pen { tips.p, Mf * inward }.disk (4.0f, 3.6f * s, 0.4f);
    }
    strokeWith (g, feelers.p, c.contour, aContour, x.w (interior));
    fillWith (g, tips.p, c.glow, aGlow);
    const Pen eyes { scratch (3), Mh };
    eyes.ellipse (0.85f, 1.0f, 0.62f, 0.72f);
    eyes.ellipse (0.85f, -1.0f, 0.62f, 0.72f);
    fillWith (g, eyes.p, c.eye, aEye);
    const Pen nose { scratch (4), living::toScreen (x.f, sp[7]) * Affine::scaling (x.k) };
    nose.disk (0.0f, 0.0f, 0.55f);
    fillWith (g, nose.p, c.glow, aGlow);

    // Close up: lit crescents (light from the upper left of the screen), eye catches; macro facets
    if (x.f2 > 0.0f)
    {
        auto& crescents = scratch (5);
        for (std::size_t j = 0; j < 7; ++j)
            Pen { crescents, living::toScreen (x.f, sp[j]) * Affine::scaling (x.k) }.arc (0.0f, 0.0f, 1.2f, 200.0f * deg, 290.0f * deg);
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
            const Affine Mr = living::toScreen (x.f, sp[j]) * Affine::scaling (x.k);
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
    const auto& a = x.act;
    const auto fr = robotFrames (x.f, pose, a, x.k, x.m);
    const Affine& lower = fr.lower;
    const Affine& upper = fr.upper;

    auto& struts = scratch (0);
    auto& skids = scratch (1);
    for (std::size_t i = 0; i < 2; ++i)
    {
        const float s = i == 0 ? 1.0f : -1.0f;
        const auto top = upper (4.0f * s, 2.0f), foot = fr.skids[i], bottom = lower (foot);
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
    // The slit glances toward what it looks at (wider on a sprint)
    const Pen slit { scratch (5), fr.slit };
    slit.segment (-2.0f, -1.5f, 5.0f, -1.5f);
    strokeWith (g, slit.p, c.glow, aGlow, x.w (1.25f + (a.sprinting() ? 0.35f * a.run : 0.0f)));
    const Pen antenna { scratch (6), upper };
    antenna.segment (-4.0f, -4.0f, -5.0f, -8.0f);
    strokeWith (g, antenna.p, c.contour, aContour, x.w (rim));
    const Pen tip { scratch (7), upper };
    tip.disk (-5.0f, -8.0f, 0.8f);
    fillWith (g, tip.p, c.glow, 0.35f + 0.45f * x.glow * pose.blink);
    // Chassis ticks: lit left to right as the cell drains
    const float lit[3] { 0.26f, 0.51f, 0.76f };
    if (x.f2 > 0.0f || (a.eating() && a.We > 0.0f))
    {
        const Pen ticks { scratch (8), upper };
        const Pen bright { scratch (9), upper };
        for (int i = 0; i < 3; ++i)
        {
            const float tx = -3.0f + 2.0f * static_cast<float> (i);
            const bool on = a.eating() && a.e >= lit[i];
            (on ? bright : ticks).segment (tx, 3.0f, tx, 3.65f);
        }
        strokeWith (g, ticks.p, c.highlight, aHigh * x.f2, x.w (interior));
        strokeWith (g, bright.p, c.glow, aGlow * x.glow * a.We, x.w (0.6f));
    }
    if (x.f3 > 0.0f)
    {
        const Pen rivets { scratch (8), lower };
        for (const auto& foot : fr.skids)
        {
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
    const auto& a = x.act;
    const Affine M = living::toScreen (x.f, pose.at) * Affine::rotation (pose.heading) * Affine::scaling (x.k);
    const Affine head = M * Affine::translation (4.0f, 0.0f) * Affine::rotation (pose.bank) * Affine::translation (-4.0f, 0.0f);
    const float moving = 1.0f - pose.rest, stride = std::sin (tau * pose.stride);
    const float swing = a.sprinting() ? 0.9f + 0.45f * a.run : 0.9f;
    const float wingOpen = a.cable() ? pose.wingOpen + a.W * (0.48f + 0.25f * x.m * a.b - pose.wingOpen) : pose.wingOpen;

    // Six legs behind the shell, tripods alternating
    const Pen legs { scratch (0), M };
    const Pen knees { scratch (1), M };
    for (const float s : { 1.0f, -1.0f })
        for (int j = -1; j <= 1; ++j)
        {
            const float fj = static_cast<float> (j);
            const float d = swing * x.m * moving * s * (j == 0 ? -1.0f : 1.0f) * stride;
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

    // Antennae: pinched while eating; probing the edge or tapping the cable while inspecting
    std::array<yup::Point<float>, 2> roots {}, ctrls {}, tipsAt {};
    const float pinch = a.eating() ? 14.0f * deg * a.J * a.We * x.m : 0.0f;
    for (std::size_t i = 0; i < 2; ++i)
    {
        const float s = i == 0 ? 1.0f : -1.0f;
        const Affine frame = head * Affine::scaling (1.0f, s) * Affine::translation (6.0f, 1.0f) * Affine::rotation (-pinch) * Affine::translation (-6.0f, -1.0f);
        const auto r = frame (6.0f, 1.0f), cc = frame (9.0f, 2.0f), t = frame (10.0f, 4.0f);
        roots[i] = { r.x, r.y };
        ctrls[i] = { cc.x, cc.y };
        tipsAt[i] = { t.x, t.y };
    }
    if (a.box() && a.W > 0.0f)
    {
        // Alternate tips probe X (+-2, 0), bowing outward along +-L
        std::array<CordPoint, 2> goal { a.X (2.0f, 0.0f), a.X (-2.0f, 0.0f) };
        std::array<float, 2> bows { 1.5f, -1.5f };  // outward along +L / -L
        const auto pg0 = x.at (goal[0]), pg1 = x.at (goal[1]);
        if (tipsAt[0].distanceTo (pg0) + tipsAt[1].distanceTo (pg1) > tipsAt[0].distanceTo (pg1) + tipsAt[1].distanceTo (pg0))
        {
            std::swap (goal[0], goal[1]);
            std::swap (bows[0], bows[1]);
        }
        for (std::size_t i = 0; i < 2; ++i)
        {
            const float amt = hcos (8.0f * a.p + 0.5f * static_cast<float> (i)) * a.W;
            const auto target = x.at (goal[i]);
            const float bow = bows[i];
            const auto mid = (roots[i] + target) * 0.5f + living::point (a.L) * (bow * x.f.zoom);
            tipsAt[i] = lerpS (tipsAt[i], target, amt);
            ctrls[i] = lerpS (ctrls[i], mid, amt);
        }
    }
    else if (a.cable() && a.W > 0.0f)
    {
        const auto target = x.at (x.Y (5.0f, ecology::inspectCableMargin));
        const std::size_t near = tipsAt[0].distanceTo (target) <= tipsAt[1].distanceTo (target) ? 0 : 1;
        const float amt = hcos (6.0f * a.p) * a.W;
        ctrls[near] = lerpS (ctrls[near], (roots[near] + target) * 0.5f, amt);
        tipsAt[near] = lerpS (tipsAt[near], target, amt);
    }
    auto& antennae = scratch (4);
    for (std::size_t i = 0; i < 2; ++i)
    {
        antennae.moveTo (roots[i]);
        antennae.quadTo (tipsAt[i].getX(), tipsAt[i].getY(), ctrls[i].getX(), ctrls[i].getY());
    }
    // The two armored halves, lifting about their hinges
    auto& halves = scratch (5);
    auto& ledRims = scratch (6);
    auto& gloss = scratch (7);
    auto& catches = scratch (8);
    const CordPoint ledAt[] { { -5.0f, 1.7f }, { -1.6f, 3.1f }, { 1.4f, 1.55f } };  // rear to front
    std::array<Affine, 2> wings {};
    for (std::size_t wi = 0; wi < 2; ++wi)
    {
        const float s = wi == 0 ? 1.0f : -1.0f;
        const Affine wing = M * Affine::translation (4.0f, 0.35f * s) * Affine::rotation (-s * 12.0f * deg * wingOpen) * Affine::translation (-4.0f, -0.35f * s)
                          * Affine::scaling (1.0f, s);
        wings[wi] = wing;
        const Pen half { halves, wing };
        half.move (4.0f, 0.35f);
        half.line (-7.6f, 0.35f);
        half.cubic (-6.0f, 7.0f, 2.0f, 7.0f, 4.0f, 0.35f);
        half.close();
        for (const auto& l : ledAt)
        {
            Pen { ledRims, wing }.disk (l.x, l.y, 0.75f);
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
    strokeWith (g, ledRims, c.eye, aEye, x.w (0.28f));
    // The LEDs: chasing rear to front on a sprint, front to back while eating, banks opposing at a box
    for (std::size_t wi = 0; wi < 2; ++wi)
        for (std::size_t i = 0; i < 3; ++i)
        {
            const auto fi = static_cast<float> (i);
            float level = 1.0f;
            if (a.sprinting())
                level += a.run * (0.35f + 0.65f * hcos (0.5f * a.q - fi / 3.0f) - 1.0f);
            else if (a.eating())
                level += a.We * (0.35f + 0.65f * hcos (a.q + (2.0f - fi) / 3.0f) - 1.0f);
            else if (a.box())
            {
                const float bank = wi == 0 ? hcos (8.0f * a.p) : 1.0f - hcos (8.0f * a.p);
                level += a.W * (0.3f + 0.7f * bank - 1.0f);
            }
            auto& led = scratch (9);
            Pen { led, wings[wi] }.disk (ledAt[i].x, ledAt[i].y, 0.75f);
            fillWith (g, led, c.glow, aGlow * level);
        }
    if (a.eating() && a.We > 0.002f)
    {
        // Gold jaws working at the wafer
        auto& jaws = scratch (10);
        for (const float s : { 1.0f, -1.0f })
            Pen { jaws, head }.segment (7.0f, 1.4f * s, 9.0f, s * (1.1f - 0.95f * a.J * x.m));
        strokeWith (g, jaws, c.effect1, aContour * a.We, x.w (0.55f));
    }
    if (x.f2 > 0.0f)
    {
        strokeWith (g, gloss, c.highlight, 0.46f * x.f2, x.w (interior));
        auto& tips = scratch (11);
        const float r = 0.42f * x.k * x.f.zoom;
        for (const auto& t : tipsAt)
            tips.addCenteredEllipse (t.getX(), t.getY(), r, r);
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
    const auto& a = x.act;
    // Screen upright: the orb never turns; only the iris looks
    const auto fr = droneFrames (x.f, x.geo, pose, a, x.k, x.m);
    const Affine& orb = fr.orb;
    const Affine& fins = fr.fins;
    const CordPoint v = fr.v;

    auto& calipers = scratch (0);
    for (const float s : { 1.0f, -1.0f })
    {
        const Pen pen { calipers, fins * Affine::scaling (s, 1.0f) * Affine::translation (-fr.close, 0.0f) };
        pen.move (7.0f, -5.0f);
        pen.quad (7.0f, 5.0f, 11.0f, 0.0f);
    }
    strokeWith (g, calipers, c.contour, aContour, x.w (1.2f));
    if (x.f2 > 0.0f)
    {
        const Pen hooks { scratch (1), fins };
        for (const float s : { 1.0f, -1.0f })
        {
            const float o = s * fr.close;
            hooks.segment (7.0f * s - o, -5.0f, 6.0f * s - o, -5.0f);
            hooks.segment (7.0f * s - o, 5.0f, 6.0f * s - o, 5.0f);
        }
        strokeWith (g, hooks.p, c.secondary, aBody * x.f2, x.w (interior));
    }
    // The telemetry mast, offset to the right: under the shell
    const Pen mast { scratch (10), orb };
    mast.move (3.1f, -4.6f);
    mast.line (4.3f, -6.5f);
    mast.line (4.65f, -8.1f);
    strokeWith (g, mast.p, c.contour, 0.94f, x.w (0.72f));
    if (x.f2 > 0.0f)
    {
        const Pen strut { scratch (11), orb };
        strut.segment (2.1f, -5.4f, 4.3f, -6.5f);
        strut.segment (3.68f, -6.64f, 4.92f, -6.36f);  // the collar
        strokeWith (g, strut.p, c.contour, 0.72f * x.f2, x.w (0.42f));
    }
    auto& shell = scratch (2);
    Pen { shell, orb }.disk (0.0f, 0.0f, 6.0f);
    strokeWith (g, shell, c.contour, aContour, x.w (rim));
    fillWith (g, shell, c.body, 0.58f);
    const Pen lens { scratch (3), orb };
    lens.disk (0.8f * v.x, 0.8f * v.y, 4.3f);
    fillWith (g, lens.p, c.eye, aEye);
    const Pen iris { scratch (4), orb };
    iris.disk (1.4f * v.x, 1.4f * v.y, fr.iris);
    fillWith (g, iris.p, c.glow, aGlow);
    if (x.f3 > 0.0f)
    {
        const float sr = fr.iris / 2.8f;
        const Pen blades { scratch (5), orb * Affine::translation (1.4f * v.x, 1.4f * v.y) * Affine::scaling (sr) };
        for (int i = 0; i < 6; ++i)
        {
            const float an = 60.0f * deg * static_cast<float> (i), b = an + 14.0f * deg;
            blades.segment (2.1f * std::cos (an), 2.1f * std::sin (an), 2.65f * std::cos (b), 2.65f * std::sin (b));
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
    // The beacon on the mast's tip: steady at rest, throbbing on a sprint, flashing at each bite
    float beacon = 1.0f, flare = 0.0f;
    if (a.sprinting())
        beacon = 1.0f - 0.55f * a.run * (1.0f - hcos (2.0f * a.q));
    else if (a.eating())
        flare = a.J * a.We;
    const Pen halo { scratch (10), orb };
    halo.disk (4.65f, -8.1f, 1.5f);
    fillWith (g, halo.p, c.glow, x.glow * (0.14f * beacon + 0.3f * flare));
    const Pen bulb { scratch (11), orb };
    bulb.disk (4.65f, -8.1f, 0.78f);
    fillWith (g, bulb.p, c.glow, aGlow * beacon + (1.0f - aGlow) * flare);
    const Pen shine { scratch (12), orb };
    shine.disk (4.65f - 0.18f, -8.1f - 0.2f, 0.25f);
    fillWith (g, shine.p, c.highlight, aHigh);
}

} // namespace tubarig
