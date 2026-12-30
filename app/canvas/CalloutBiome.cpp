// SPDX-License-Identifier: GPL-2.0-or-later
#include "CalloutBiome.h"
#include "BiomePaint.h"
#include "Canvas.h"
#include "RoutePaint.h"
#include "app/ui/Theme.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

using namespace biomepaint;

namespace
{

struct TabLayout
{
    bool hasTab = false;
    bool splitTab = false;
    bool singleTab = false;
    float fL1 = 0.0f, tL1 = 0.0f, tR1 = 0.0f, fR1 = 0.0f;
    float fLA = 0.0f, tLA = 0.0f, tRA = 0.0f, fRA = 0.0f;
    float fLB = 0.0f, tLB = 0.0f, tRB = 0.0f, fRB = 0.0f;
    float plat1 = 0.0f, platS = 0.0f;
};

/** inset: from the box's sides to its outer ports, screen px. */
TabLayout computeTabLayout (float w, float z, float inset, int numInputs, bool visuals) noexcept
{
    TabLayout t;
    const float span = w - 2.0f * inset;
    const float end = inset + 5.5f * z;  // kept free at an occupied end
    const float pitchIn = numInputs <= 1 ? w : span / static_cast<float> (numInputs - 1);
    const float gapW = numInputs == 0 ? (w - 8.0f * z)
                     : (numInputs == 1 ? (w - end - 4.0f * z)
                     : (numInputs == 2 ? (w - 2.0f * end)
                     : (pitchIn - 11.0f * z)));
    t.hasTab = gapW >= 10.0f * z;
    t.splitTab = t.hasTab && numInputs >= 3 && (numInputs % 2 == 1);
    t.singleTab = t.hasTab && ! t.splitTab;

    const float cx1 = numInputs == 1 ? (end + w - 4.0f * z) * 0.5f : w * 0.5f;
    const float land1 = visuals ? 0.0f : std::min (3.0f * z, std::max (0.0f, (gapW - 4.0f * z) * 0.5f));
    t.plat1 = std::max (4.0f * z, std::min (16.0f * z, gapW - 2.0f * land1));
    t.tL1 = cx1 - t.plat1 * 0.5f;
    t.tR1 = cx1 + t.plat1 * 0.5f;
    t.fL1 = t.tL1 - land1;
    t.fR1 = t.tR1 + land1;

    const float cxA = w * 0.5f - pitchIn * 0.5f;
    const float cxB = w * 0.5f + pitchIn * 0.5f;
    const float landS = visuals ? 0.0f : std::min (3.0f * z, std::max (0.0f, (gapW - 4.0f * z) * 0.5f));
    t.platS = std::max (4.0f * z, std::min (12.0f * z, gapW - 2.0f * landS));
    t.tLA = cxA - t.platS * 0.5f;
    t.tRA = cxA + t.platS * 0.5f;
    t.fLA = t.tLA - landS;
    t.fRA = t.tRA + landS;
    t.tLB = cxB - t.platS * 0.5f;
    t.tRB = cxB + t.platS * 0.5f;
    t.fLB = t.tLB - landS;
    t.fRB = t.tRB + landS;
    return t;
}

yup::Path buildSilhouette (yup::Rectangle<float> r, float z, const TabLayout& t, bool visuals, float bottomY)
{
    const float x0 = r.getX(), y0 = r.getY(), w = r.getWidth();
    const float tabRise = 4.0f * z, stepH = 2.0f * z;
    yup::Path p;
    p.moveTo (x0, y0);
    if (t.singleTab)
    {
        if (visuals)
        {
            p.lineTo (x0 + t.tL1, y0);
            p.lineTo (x0 + t.tL1, y0 - tabRise);
            p.lineTo (x0 + t.tR1, y0 - tabRise);
            p.lineTo (x0 + t.tR1, y0);
        }
        else
        {
            p.lineTo (x0 + t.fL1, y0);
            p.lineTo (x0 + t.fL1, y0 - stepH);
            p.lineTo (x0 + t.tL1, y0 - stepH);
            p.lineTo (x0 + t.tL1, y0 - tabRise);
            p.lineTo (x0 + t.tR1, y0 - tabRise);
            p.lineTo (x0 + t.tR1, y0 - stepH);
            p.lineTo (x0 + t.fR1, y0 - stepH);
            p.lineTo (x0 + t.fR1, y0);
        }
    }
    else if (t.splitTab)
    {
        if (visuals)
        {
            p.lineTo (x0 + t.tLA, y0);
            p.lineTo (x0 + t.tLA, y0 - tabRise);
            p.lineTo (x0 + t.tRA, y0 - tabRise);
            p.lineTo (x0 + t.tRA, y0);
            p.lineTo (x0 + t.tLB, y0);
            p.lineTo (x0 + t.tLB, y0 - tabRise);
            p.lineTo (x0 + t.tRB, y0 - tabRise);
            p.lineTo (x0 + t.tRB, y0);
        }
        else
        {
            p.lineTo (x0 + t.fLA, y0);
            p.lineTo (x0 + t.fLA, y0 - stepH);
            p.lineTo (x0 + t.tLA, y0 - stepH);
            p.lineTo (x0 + t.tLA, y0 - tabRise);
            p.lineTo (x0 + t.tRA, y0 - tabRise);
            p.lineTo (x0 + t.tRA, y0 - stepH);
            p.lineTo (x0 + t.fRA, y0 - stepH);
            p.lineTo (x0 + t.fRA, y0);
            p.lineTo (x0 + t.fLB, y0);
            p.lineTo (x0 + t.fLB, y0 - stepH);
            p.lineTo (x0 + t.tLB, y0 - stepH);
            p.lineTo (x0 + t.tLB, y0 - tabRise);
            p.lineTo (x0 + t.tRB, y0 - tabRise);
            p.lineTo (x0 + t.tRB, y0 - stepH);
            p.lineTo (x0 + t.fRB, y0 - stepH);
            p.lineTo (x0 + t.fRB, y0);
        }
    }
    p.lineTo (x0 + w, y0);
    p.lineTo (x0 + w, bottomY);
    p.lineTo (x0, bottomY);
    p.closeSubPath();
    return p;
}

void addLockArcs (yup::Path& p, float cx, float cy, float r)
{
    // yup::Path::quadTo takes (endX, endY, ctrlX, ctrlY)
    p.moveTo (cx + 0.342f * r, cy - 0.940f * r);
    p.quadTo (cx + 0.940f * r, cy - 0.342f * r, cx + 0.780f * r, cy - 0.780f * r);
    p.moveTo (cx + 0.940f * r, cy + 0.342f * r);
    p.quadTo (cx + 0.342f * r, cy + 0.940f * r, cx + 0.780f * r, cy + 0.780f * r);
    p.moveTo (cx - 0.342f * r, cy + 0.940f * r);
    p.quadTo (cx - 0.940f * r, cy + 0.342f * r, cx - 0.780f * r, cy + 0.780f * r);
    p.moveTo (cx - 0.940f * r, cy - 0.342f * r);
    p.quadTo (cx - 0.342f * r, cy - 0.940f * r, cx - 0.780f * r, cy - 0.780f * r);
}

} // namespace

//==============================================================================
CalloutBiome::CalloutBiome()
    : faces (YuiStampCache::shared ("callout.yui", "CalloutFace"))
    , font (yup::ApplicationTheme::getGlobalTheme()->getDefaultFont())
{
}

yup::ThemePalette CalloutBiome::paletteFor (const biome::BiomeColors& c, bool dark)
{
    yup::Color sources[] = { c.paper, c.selection, c.ink };
    yup::ThemePalette p (yup::Span<const yup::Color> (sources, 3), dark ? yup::ThemePalette::Mode::dark : yup::ThemePalette::Mode::light);
    using R = yup::ThemePalette::Role;
    p.setColor (R::background, c.paper);
    p.setColor (R::surface, c.face);
    p.setColor (R::surfaceRaised, c.face);
    p.setColor (R::outline, c.outline);
    p.setColor (R::text, c.ink);
    p.setColor (R::textMuted, c.detail);
    p.setColor (R::accent, c.selection);
    p.setColor (R::onAccent, c.paper);
    // Keep in step with the list at the top of callout.yui (a misspelt name reads transparent)
    p.setCustomColor ("paper", c.paper);
    p.setCustomColor ("face", c.face);
    p.setCustomColor ("ink", c.ink);
    p.setCustomColor ("detail", c.detail);
    p.setCustomColor ("edge", c.outline);
    p.setCustomColor ("selection", c.selection);
    p.setCustomColor ("focus", c.focus);
    p.setCustomColor ("error", c.error);
    p.setCustomColor ("mod", c.mod);
    p.setCustomColor ("socket", c.socket);
    p.setCustomColor ("recess", c.recess);
    p.setCustomColor ("valid", c.valid);
    return p;
}

void CalloutBiome::syncAppearance (const BiomeFrame& f) const
{
    if (faces->getRevision() != biome::appearanceRevision())
        faces->setAppearance (biome::appearanceRevision(), paletteFor (f.colors, theme::mode() != theme::Mode::light));
}

//==============================================================================
void CalloutBiome::paintSurface (const BiomeFrame& f, const CanvasViewport& view) const
{
    critter.viewport = view.bounds;  // before any early return
    syncAppearance (f);
    auto& g = f.g;
    g.setFillColor (f.colors.paper);
    g.fillAll();

    // Clean light-room / holo-bridge precision backing: subtle coordinate reticles every 40 u,
    // major every 160 u. HC collapses grid/recess into paper; overview and Visuals stay quiet.
    const float z = f.zoom;
    if (f.highContrast || z < 0.6f || (f.visuals && z < 0.75f))
        return;

    const bool minor = z >= 0.85f && ! f.visuals;
    constexpr float period = 160.0f, step = 40.0f, inset = 20.0f;
    const float zb = YuiStampCache::bucketFor (z);
    const int kb = YuiStampCache::bucketIndex (z);
    const float scale = YuiStampCache::scaleOf (g);
    const auto majorCol = mix (f.colors.grid, f.colors.detail, 0.25f);
    const auto minorCol = f.colors.grid;
    const YuiStampCache::Key key { { YuiStampCache::tileKind, kb, minor ? 1 : 0,
                                     static_cast<std::int64_t> (std::lround (scale * 4.0f)),
                                     static_cast<std::int64_t> (majorCol.getARGB()) } };

    const auto toCanvas = [&] (float sx, float sy) { return yup::Point<float> ((sx - f.offset.getX()) / z, (sy - f.offset.getY()) / z); };
    const auto lo = toCanvas (view.bounds.getX(), view.bounds.getY());
    const auto hi = toCanvas (view.bounds.getRight(), view.bounds.getBottom());
    const int x0 = static_cast<int> (std::floor ((lo.getX() + inset) / period));
    const int x1 = static_cast<int> (std::floor ((hi.getX() + inset) / period));
    const int y0 = static_cast<int> (std::floor ((lo.getY() + inset) / period));
    const int y1 = static_cast<int> (std::floor ((hi.getY() + inset) / period));

    const auto paintTile = [zb, minor, majorCol, minorCol] (yup::Graphics& tg)
    {
        tg.setStrokeWidth (0.75f);
        yup::Path majorPath, minorPath;
        for (int i = 0; i < 4; ++i)
        {
            for (int j = 0; j < 4; ++j)
            {
                const bool isMajor = (i == 0 && j == 0);
                if (! isMajor && ! minor)
                    continue;
                const float cx = (inset + step * static_cast<float> (i)) * zb;
                const float cy = (inset + step * static_cast<float> (j)) * zb;
                if (isMajor)
                {
                    constexpr float arm = 3.5f, gap = 1.25f;
                    majorPath.moveTo (cx - arm, cy); majorPath.lineTo (cx - gap, cy);
                    majorPath.moveTo (cx + gap, cy); majorPath.lineTo (cx + arm, cy);
                    majorPath.moveTo (cx, cy - arm); majorPath.lineTo (cx, cy - gap);
                    majorPath.moveTo (cx, cy + gap); majorPath.lineTo (cx, cy + arm);
                }
                else
                {
                    constexpr float tick = 1.25f;
                    minorPath.moveTo (cx - tick, cy); minorPath.lineTo (cx + tick, cy);
                }
            }
        }
        if (! minorPath.isEmpty())
        {
            tg.setStrokeColor (minorCol);
            tg.strokePath (minorPath);
        }
        if (! majorPath.isEmpty())
        {
            tg.setStrokeColor (majorCol);
            tg.strokePath (majorPath);
        }
    };

    for (int ty = y0; ty <= y1; ++ty)
        for (int tx = x0; tx <= x1; ++tx)
        {
            const float cx = static_cast<float> (tx) * period - inset;
            const float cy = static_cast<float> (ty) * period - inset;
            const yup::Rectangle<float> dest (cx * z + f.offset.getX(), cy * z + f.offset.getY(), period * z, period * z);
            faces->stampNative (g, key, { period * zb, period * zb }, 0.0f, dest, paintTile);
        }
}

//==============================================================================
void CalloutBiome::paintCords (const BiomeFrame& f, const CordGeometry& geo, const CordFeedback& fb) const
{
    auto& g = f.g;
    critter.paint (f, geo);  // under every cable, even with none
    const auto& runs = geo.runs();
    const auto& wires = geo.cords();
    const float z = f.zoom, s = strokeScale (z);
    const float px = 1.0f / std::max (0.5f, f.displayScale);
    const float clearance = crossingClearance (z, f.highContrast);
    const auto& c = f.colors;
    const bool patternMode = f.nonColor || f.highContrast;

    // Precision leaders: 2 u audio, 1 u control, 1.25 u mod, 1 u doubled rails, 1.15 u dotted
    pass.prepare (geo, fb, s, Widths {});
    const std::size_t n = pass.count;

    g.setStrokeCap (yup::StrokeCap::Butt);
    g.setStrokeJoin (yup::StrokeJoin::Round);
    for (const auto i : pass.order)
    {
        const auto& run = runs[i];
        const auto& wire = wires[i];
        const auto* route = geo.route (static_cast<int> (i));
        const float L = run.length, len = L * z;
        if (route == nullptr || route->points.size() < 2 || L <= 0.0f || len < 0.5f)
            continue;

        const bool selected = static_cast<int> (i) == fb.selected;
        const bool traced = static_cast<int> (i) == fb.traced;
        const bool hovered = contains (fb.hoverCords, i);
        const bool allowed = hovered && contains (fb.dropCords, i);
        const bool strong = selected || traced || hovered;
        const float cap = route->bundle >= 0 ? laneCap (z, px) : 1.0e6f;  // parallel lanes never fuse
        const float width = std::min (pass.width[i], cap), env = pass.env[i];
        const auto base = wire.style == Style::mod ? c.mod : (wire.style == Style::audio ? c.audio : c.control);
        const auto colour = hovered ? (allowed ? c.selection : c.error)
                          : selected ? c.selection
                          : (wire.faded && ! traced ? c.faded : base);
        const auto ticks = ticksOf (len, z);

        // Clip cleanly at occlusions. At crossings the lower line is clipped along the upper
        // leader (a white-space cut parallel to it, no arc bends that move the hit path); markers
        // keep clear of those crossings (`visible`). Where the upper leader passes over a lower
        // leader's latency ticks (which keep no cut) it gets a short paper casing instead.
        hidden.clear();
        casings.clear();
        clip.clear();
        const float pad = 1.5f / len;
        for (const auto& oc : run.occlusions)
        {
            hidden.push_back ({ oc.enter - pad, oc.exit + pad });
            clip.strokeHidden.push_back ({ oc.enter - pad, oc.exit + pad });
        }
        for (const auto& cross : run.crossings)
        {
            if (cross.other >= n || runs[cross.other].length <= 0.0f)
                continue;
            if (pass.rank (geo, cross.other) < pass.rank (geo, i))
            {
                if (! strong && crossesTicksRouted (geo, i, cross, z))
                {
                    const float half = std::min ((0.5f * pass.env[cross.other] + clearance) / std::max (std::abs (cross.sinAngle), 0.25f), 10.0f) / len;
                    casings.push_back ({ cross.t - half, cross.t + half });
                }
                continue;
            }
            if (wire.uncompensated && cross.t >= ticks.lo && cross.t <= ticks.hi)
                continue;
            const float half = CordGeometry::halfGap (pass.env[cross.other], env, clearance, cross.sinAngle) / len;
            hidden.push_back ({ cross.t - half, cross.t + half });
            addUpperCrossingCutout (f, geo, cross.other, cross.otherT, pass.env[cross.other], env, clearance, cross.sinAngle, false, clip.cutouts);
        }
        CordGeometry::visibleSegments (hidden, visible);
        clip.finish (f, geo, i);
        const auto& drawn = clip.strokeVisible;
        if (drawn.empty())
            continue;

        vertexNormals (*route, normals);
        const RouteWalk centre { *route, normals, 0.0f, f };

        {
            const ScopedCrossingClip clipped (g, clip.masks);

            // Paper white-space casing on lifted leaders and where an upper leader crosses ticks
            strokes.clear();
            if (strong)
            {
                for (const auto v : drawn)
                    if ((v.exit - v.enter) * len >= 0.75f)
                        centre.run (strokes, v.enter * L, v.exit * L, nullptr, 0);
            }
            else
            {
                for (const auto k : casings)
                    for (const auto v : drawn)
                    {
                        const float lo = std::max (k.enter, v.enter) * len;
                        const float hi = std::min (k.exit, v.exit) * len;
                        if (hi - lo >= 0.75f)
                            centre.run (strokes, lo / z, hi / z, nullptr, 0);
                    }
            }
            if (! strokes.isEmpty())
            {
                g.setStrokeColor (c.paper);
                // A lifted lane's casing stays inside its own lane, so its neighbours keep their edges
                const float casing = env + 2.0f * clearance;
                g.setStrokeWidth (route->bundle >= 0 ? std::min (casing, std::max (width + px, LoomRouter::lanePitch * z)) : casing);
                g.strokePath (strokes);
            }

            // Main leader stroke
            float pattern[4];
            const int count = patternOf (wire.style, s, patternMode, pattern);
            strokes.clear();
            for (const auto v : drawn)
            {
                if ((v.exit - v.enter) * len < 0.75f)
                    continue;
                if (wire.style == Style::doubled)
                {
                    const float rail = std::min (1.5f * s, std::max (0.5f * px, 0.5f * (cap - width))) / z;
                    RouteWalk { *route, normals, rail, f }.run (strokes, v.enter * L, v.exit * L, nullptr, 0);
                    RouteWalk { *route, normals, -rail, f }.run (strokes, v.enter * L, v.exit * L, nullptr, 0);
                }
                else
                {
                    centre.run (strokes, v.enter * L, v.exit * L, pattern, count);
                }
            }
            if (! strokes.isEmpty())
            {
                g.setStrokeColor (colour);
                g.setStrokeWidth (width);
                g.strokePath (strokes);
            }
        }

        // Endpoint locks only on actual unoccluded sockets (never on clipped box edges)
        const float lockDist = 5.0f * z;
        const float lockHalf = 2.0f * s;
        const auto lockCol = strong ? colour : (f.highContrast ? c.ink : (wire.style == Style::mod ? c.mod : c.socket));
        if (len > 2.5f * lockDist && ! visible.empty())
        {
            g.setStrokeColor (lockCol);
            g.setStrokeWidth (std::max (1.0f, 0.9f * s));
            if (visible.front().enter <= 1.0e-4f && visible.front().exit * len >= lockDist + 1.0f)
            {
                const auto p = placeOn (f, geo, i, lockDist);
                g.strokeLine (p.at + p.normal * lockHalf, p.at - p.normal * lockHalf);
            }
            if (visible.back().exit >= 1.0f - 1.0e-4f && visible.back().enter * len <= len - lockDist - 1.0f)
            {
                const auto p = placeOn (f, geo, i, len - lockDist);
                g.strokeLine (p.at + p.normal * lockHalf, p.at - p.normal * lockHalf);
            }
        }

        // Uncompensated latency ticks (clipped to visible intervals)
        if (wire.uncompensated)
        {
            g.setStrokeColor (colour);
            g.setStrokeWidth (std::max (1.0f, s));
            for (const float k : { -ticks.gap, ticks.gap })
            {
                const float dist = len - (ticks.back + k);
                if (dist > 0.0f && dist < len && visibleAt (visible, dist / len))
                {
                    const auto p = placeOn (f, geo, i, dist);
                    g.strokeLine (p.at + p.normal * ticks.half, p.at - p.normal * ticks.half);
                }
            }
        }

        // Faded marker (static, non-color & HC) and drop check/cross
        paintRouteMarkers (f, geo, fb, i, *route, visible, len, s, colour, wire.faded && ! strong && patternMode, hovered, allowed);
    }
    g.setStrokeJoin (yup::StrokeJoin::Miter);
}

//==============================================================================
void CalloutBiome::paintBox (const BiomeFrame& f, const BoxPaintState& st) const
{
    lastStamped = false;
    if (st.ports != nullptr && masksFit (*st.ports) && faces->isReady())
    {
        const float z = f.zoom, zb = YuiStampCache::bucketFor (z);
        const int kb = YuiStampCache::bucketIndex (z);
        const int lod = lodOf (z);
        const float scale = YuiStampCache::scaleOf (f.g);
        const float canvasW = st.bounds.getWidth() / z, canvasH = st.bounds.getHeight() / z;
        const int connIn = maskOf (st.ports->inputs, true), connOut = maskOf (st.ports->outputs, true);
        const int modIn = maskOf (st.ports->inputs, false), modOut = maskOf (st.ports->outputs, false);
        const int stateBits = (st.marked ? 1 : 0) | (st.awaitingKey ? 2 : 0);
        const auto key = YuiStampCache::faceKey (canvasW, canvasH, st.box.numInputs, st.box.numOutputs, modIn, modOut, connIn, connOut,
                                                 YuiStampCache::faceFlags (st.selected, st.box.error, stateBits, lod, f.visuals), kb, scale);
        const float margin = std::ceil (12.0f * std::max (1.0f, zb) + 2.0f / scale);
        lastStamped = faces->stamp (f.g, key, { canvasW * zb, canvasH * zb }, margin, st.bounds, [&] (yup::Component& comp)
        {
            comp.setProperty ("z", static_cast<double> (zb));
            comp.setProperty ("px", static_cast<double> (1.0f / std::max (0.5f, scale)));
            comp.setProperty ("portInset", static_cast<double> (boxMetrics().portInset));
            comp.setProperty ("selected", st.selected);
            comp.setProperty ("error", st.box.error);
            comp.setProperty ("marked", st.marked);
            comp.setProperty ("awaitingKey", st.awaitingKey);
            comp.setProperty ("highContrast", f.highContrast);
            comp.setProperty ("nonColor", f.nonColor);
            comp.setProperty ("visuals", f.visuals);
            comp.setProperty ("lod", lod);
            comp.setProperty ("numInputs", st.box.numInputs);
            comp.setProperty ("numOutputs", st.box.numOutputs);
            comp.setProperty ("modInMask", modIn);
            comp.setProperty ("modOutMask", modOut);
            comp.setProperty ("connInMask", connIn);
            comp.setProperty ("connOutMask", connOut);
        });
    }
    if (! lastStamped)
    {
        ++nativeFaces;
        paintFaceNative (f, st);
    }
}

void CalloutBiome::paintPorts (const BiomeFrame& f, const BoxPaintState& st, const BoxPorts& ports) const
{
    if (! lastStamped)
        paintPortsNative (f, st, ports);
}

//==============================================================================
void CalloutBiome::paintFaceNative (const BiomeFrame& f, const BoxPaintState& st) const
{
    auto& g = f.g;
    const auto& c = f.colors;
    const auto r = st.bounds;
    const float z = f.zoom, s = std::max (1.0f, z);
    const float px = 1.0f / std::max (0.5f, f.displayScale);
    const float x0 = r.getX(), y0 = r.getY(), w = r.getWidth(), h = r.getHeight();
    const bool hc = f.highContrast;
    const int lod = lodOf (z);
    const float inset = boxMetrics().portInset * z;
    const float headerH = 5.0f * z;
    const float tabRise = 4.0f * z;
    const float outerW = hc ? 1.25f : ((st.selected || st.box.error) ? 1.75f : 1.5f);
    const auto outerColor = hc ? c.ink : (st.selected ? c.selection : (st.box.error ? c.error : c.outline));
    const float thinW = hc ? 1.25f : std::max (px, 0.75f);

    const TabLayout tab = computeTabLayout (w, z, inset, st.box.numInputs, f.visuals);
    const auto bodyShape = buildSilhouette (r, z, tab, f.visuals, r.getBottom());

    // 1. Opaque face
    g.setFillColor (c.face);
    g.fillPath (bodyShape);

    // 2. Header band (opaque tint in light/dark, clean divider line)
    if (! hc && ! f.visuals)
    {
        g.setFillColor (c.paper);
        g.fillPath (buildSilhouette (r, z, tab, f.visuals, y0 + headerH));
    }
    if (! f.visuals && lod >= 1)
    {
        g.setStrokeColor (hc ? c.detail : c.outline);
        g.setStrokeWidth (thinW);
        g.strokeLine (x0 + 2.5f * z, y0 + headerH, r.getRight() - 2.5f * z, y0 + headerH);
    }

    // 3. Notch strip or inset notch
    const float notchH = std::max (px, 1.0f * z);
    if (tab.singleTab && ! f.visuals && lod >= 1)
    {
        const float notchIn = std::min (2.5f * z, tab.plat1 * 0.2f);
        if (tab.plat1 - 2.0f * notchIn > 2.0f * px)
        {
            g.setFillColor (c.detail);
            g.fillRect (x0 + tab.tL1 + notchIn, y0 - tabRise + 1.5f * z, tab.plat1 - 2.0f * notchIn, notchH);
        }
    }
    else if (tab.splitTab && ! f.visuals && lod >= 1)
    {
        const float notchIn = std::min (2.0f * z, tab.platS * 0.2f);
        if (tab.platS - 2.0f * notchIn > 2.0f * px)
        {
            g.setFillColor (c.detail);
            g.fillRect (x0 + tab.tLA + notchIn, y0 - tabRise + 1.5f * z, tab.platS - 2.0f * notchIn, notchH);
            g.fillRect (x0 + tab.tLB + notchIn, y0 - tabRise + 1.5f * z, tab.platS - 2.0f * notchIn, notchH);
        }
    }
    else if (! tab.hasTab)
    {
        const float insetW = std::max (6.0f * z, std::min (14.0f * z, w - 2.0f * (inset + 5.5f * z)));
        const yup::Rectangle<float> nr (x0 + w * 0.5f - insetW * 0.5f, y0 + 1.25f * z, insetW, 2.5f * z);
        g.setFillColor (hc ? c.face : c.recess);
        g.fillRect (nr);
        g.setStrokeColor (hc ? c.detail : c.outline);
        g.setStrokeWidth (thinW);
        g.strokeRect (nr.reduced (thinW * 0.5f));
    }

    // 4. Inner stepped frame (inset 2.5 u; omitted at overview and in Visuals)
    if (! f.visuals && lod >= 1)
    {
        const float insetD = 2.5f * z;
        g.setStrokeColor (c.detail);
        g.setStrokeWidth (thinW);
        g.strokeRect (r.reduced (insetD));
    }

    // 5. Outer stepped contour
    g.setStrokeColor (outerColor);
    g.setStrokeWidth (outerW);
    g.setStrokeJoin (yup::StrokeJoin::Miter);
    g.strokePath (bodyShape);

    // 6. Close-zoom registration rule
    const float regLen = std::min (12.0f * z, std::max (0.0f, w - 22.0f * z));
    if (lod >= 2 && ! f.visuals && regLen >= 6.0f * z)
    {
        const float regY = r.getBottom() - 5.5f * z;
        const float regX1 = r.getRight() - 4.5f * z;
        const float regX0 = regX1 - regLen;
        yup::Path reg;
        reg.moveTo (regX0, regY); reg.lineTo (regX1, regY);
        reg.moveTo (regX0, regY - 1.25f * z); reg.lineTo (regX0, regY + 1.25f * z);
        reg.moveTo ((regX0 + regX1) * 0.5f, regY - 0.85f * z); reg.lineTo ((regX0 + regX1) * 0.5f, regY + 0.85f * z);
        reg.moveTo (regX1, regY - 1.25f * z); reg.lineTo (regX1, regY + 1.25f * z);
        g.setStrokeColor (c.detail);
        g.setStrokeWidth (thinW);
        g.strokePath (reg);
    }

    // 7. Lock corners (open at rest, closed when selected)
    const float o = 2.0f * z;
    const float arm = std::min (4.5f * s, std::min (w, h) * 0.25f);
    const float lx0 = x0 - o, ly0 = y0 - o, lx1 = r.getRight() + o, ly1 = r.getBottom() + o;
    const auto lockColor = hc ? c.ink : (st.selected ? c.selection : c.detail);
    const float lockW = st.selected ? 1.5f : (hc ? 1.25f : std::max (px, 1.0f));
    if (! st.selected && ! f.visuals && lod >= 1)
    {
        yup::Path lc;
        lc.moveTo (lx0, ly0 + arm); lc.lineTo (lx0, ly0); lc.lineTo (lx0 + arm, ly0);
        lc.moveTo (lx1 - arm, ly0); lc.lineTo (lx1, ly0); lc.lineTo (lx1, ly0 + arm);
        lc.moveTo (lx1, ly1 - arm); lc.lineTo (lx1, ly1); lc.lineTo (lx1 - arm, ly1);
        lc.moveTo (lx0 + arm, ly1); lc.lineTo (lx0, ly1); lc.lineTo (lx0, ly1 - arm);
        g.setStrokeColor (lockColor);
        g.setStrokeWidth (lockW);
        g.setStrokeCap (yup::StrokeCap::Square);
        g.strokePath (lc);
        g.setStrokeCap (yup::StrokeCap::Butt);
    }
    else if (st.selected)
    {
        yup::Path lc;
        lc.moveTo (lx0, ly0);
        if (tab.singleTab)
        {
            lc.lineTo (x0 + tab.fL1 - o, ly0);
            lc.lineTo (x0 + tab.fL1 - o, y0 - tabRise - o);
            lc.lineTo (x0 + tab.fR1 + o, y0 - tabRise - o);
            lc.lineTo (x0 + tab.fR1 + o, ly0);
        }
        else if (tab.splitTab)
        {
            lc.lineTo (x0 + tab.fLA - o, ly0);
            lc.lineTo (x0 + tab.fLA - o, y0 - tabRise - o);
            lc.lineTo (x0 + tab.fRA + o, y0 - tabRise - o);
            lc.lineTo (x0 + tab.fRA + o, ly0);
            lc.lineTo (x0 + tab.fLB - o, ly0);
            lc.lineTo (x0 + tab.fLB - o, y0 - tabRise - o);
            lc.lineTo (x0 + tab.fRB + o, y0 - tabRise - o);
            lc.lineTo (x0 + tab.fRB + o, ly0);
        }
        lc.lineTo (lx1, ly0);
        lc.lineTo (lx1, ly1);
        lc.lineTo (lx0, ly1);
        lc.closeSubPath();
        g.setStrokeColor (lockColor);
        g.setStrokeWidth (lockW);
        g.strokePath (lc);
        if (hc)
        {
            const float pip = 2.5f * s;
            g.setFillColor (c.ink);
            g.fillRect (lx0 - pip * 0.5f, ly0 - pip * 0.5f, pip, pip);
            g.fillRect (lx1 - pip * 0.5f, ly0 - pip * 0.5f, pip, pip);
            g.fillRect (lx1 - pip * 0.5f, ly1 - pip * 0.5f, pip, pip);
            g.fillRect (lx0 - pip * 0.5f, ly1 - pip * 0.5f, pip, pip);
        }
    }

    // 8. Marked: pennant in upper 5 u header
    if (st.marked)
    {
        const float penX0 = x0 + inset + 6.0f * z;
        const float penX1 = std::min (x0 + inset + 12.0f * z, r.getRight() - inset - 6.0f * z);
        if (penX1 - penX0 >= 3.0f * z)
        {
            const float penY0 = y0 + 1.0f * z, penY1 = y0 + 4.2f * z, penMid = (penY0 + penY1) * 0.5f;
            yup::Path pen;
            pen.moveTo (penX0, penY0);
            pen.lineTo (penX1, penY0);
            pen.lineTo (penX1 - 1.8f * z, penMid);
            pen.lineTo (penX1, penY1);
            pen.lineTo (penX0, penY1);
            pen.closeSubPath();
            g.setFillColor (hc ? c.ink : c.selection);
            g.fillPath (pen);
        }
    }

    // 9. Error: right-rail exclamation
    if (st.box.error)
    {
        const float errW = 6.0f * z, errH = 12.0f * z;
        const float errX = r.getRight() - 9.0f * z, errY = y0 + 11.0f * z;
        g.setFillColor (hc ? c.ink : c.error);
        g.fillRect (errX, errY, errW, errH);
        g.setFillColor (c.face);
        g.fillRect (errX + errW * 0.5f - 0.75f * z, errY + 1.75f * z, 1.5f * z, 5.25f * z);
        g.fillRect (errX + errW * 0.5f - 0.75f * z, errY + 8.5f * z, 1.5f * z, 1.75f * z);
    }

    // 10. Awaiting key: open left bracket jaws
    if (st.awaitingKey)
    {
        yup::Path jaws;
        jaws.moveTo (x0 + 2.0f * z, y0 + 7.5f * z);
        jaws.lineTo (lx0, y0 + 7.5f * z);
        jaws.lineTo (lx0, y0 + 12.5f * z);
        jaws.moveTo (lx0, y0 + 19.5f * z);
        jaws.lineTo (lx0, y0 + 24.5f * z);
        jaws.lineTo (x0 + 2.0f * z, y0 + 24.5f * z);
        g.setStrokeColor (hc ? c.ink : c.selection);
        g.setStrokeWidth (1.5f);
        g.setStrokeCap (yup::StrokeCap::Square);
        g.strokePath (jaws);
        g.setStrokeCap (yup::StrokeCap::Butt);
    }
}

void CalloutBiome::paintPortsNative (const BiomeFrame& f, const BoxPaintState& st, const BoxPorts& ports) const
{
    auto& g = f.g;
    const auto& c = f.colors;
    const float z = f.zoom, px = 1.0f / std::max (0.5f, f.displayScale);
    const float span = st.bounds.getWidth() - 2.0f * boxMetrics().portInset * z;
    const float ringW = f.highContrast ? 1.25f : std::max (px, std::min (1.25f, 0.9f * z));
    const float arcW = f.highContrast ? 1.25f : std::max (px, 0.75f);
    const auto portColor = f.highContrast ? c.ink : c.socket;
    const auto modColor = f.highContrast ? c.ink : c.mod;
    const bool showArcs = lodOf (z) >= 2 && ! f.visuals;

    for (const bool input : { true, false })
    {
        const auto list = input ? ports.inputs : ports.outputs;
        const float pitch = list.size() <= 1 ? Canvas::portWidth * z : span / static_cast<float> (list.size() - 1);
        const float rRing = std::max (px, std::min (4.0f * z, (pitch - px) * 0.5f));
        const float rHub = std::max (px, rRing * 0.45f);
        const float rArc = rRing + 1.35f * z;
        const bool arcsFit = showArcs && (list.size() <= 1 || pitch >= 10.0f * z);

        for (const auto& p : list)
        {
            const float cx = p.center.getX(), cy = p.center.getY();
            if (p.modulation)
            {
                yup::Path d;
                d.moveTo (cx, cy - rRing);
                d.lineTo (cx + rRing, cy);
                d.lineTo (cx, cy + rRing);
                d.lineTo (cx - rRing, cy);
                d.closeSubPath();
                g.setFillColor (p.connected ? modColor : c.face);
                g.fillPath (d);
                if (! p.connected)
                {
                    g.setStrokeColor (modColor);
                    g.setStrokeWidth (ringW);
                    g.strokePath (d);
                }
            }
            else
            {
                g.setFillColor (c.face);
                g.fillEllipse (cx - rRing, cy - rRing, 2.0f * rRing, 2.0f * rRing);
                g.setStrokeColor (portColor);
                g.setStrokeWidth (ringW);
                const float rIn = std::max (px * 0.5f, rRing - ringW * 0.5f);
                g.strokeEllipse (cx - rIn, cy - rIn, 2.0f * rIn, 2.0f * rIn);
                if (p.connected)
                {
                    g.setFillColor (portColor);
                    g.fillEllipse (cx - rHub, cy - rHub, 2.0f * rHub, 2.0f * rHub);
                }
            }

            if (arcsFit)
            {
                yup::Path arcs;
                addLockArcs (arcs, cx, cy, rArc);
                g.setStrokeColor (p.modulation ? modColor : (p.connected ? portColor : c.detail));
                g.setStrokeWidth (arcW);
                g.setStrokeCap (yup::StrokeCap::Butt);
                g.strokePath (arcs);
            }
        }
    }
}

//==============================================================================
void CalloutBiome::paintKeyCap (const BiomeFrame& f, const KeyCapState& k) const
{
    auto& g = f.g;
    const auto r = k.bounds;
    const float step = std::min (2.5f * f.zoom, r.getWidth() * 0.25f);
    yup::Path p;
    p.moveTo (r.getX(), r.getY());
    p.lineTo (r.getRight() - step, r.getY());
    p.lineTo (r.getRight(), r.getY() + step);
    p.lineTo (r.getRight(), r.getBottom());
    p.lineTo (r.getX(), r.getBottom());
    p.closeSubPath();
    g.setFillColor (k.key == '?' ? (f.highContrast ? f.colors.ink : f.colors.selection) : f.colors.ink);
    g.fillPath (p);
    g.setFillColor (f.colors.paper);
    g.fillFittedText (yup::String (std::string (1, k.key)), font.withHeight (11.0f * f.zoom), r, yup::Justification::center);
}

void CalloutBiome::paintOverlayFeedback (const BiomeFrame& f, const OverlayState& o) const
{
    const float s = strokeScale (f.zoom);
    paintOverlay (f, o, font, 14.0f, 0.0f, [&] (yup::Point<float> p)
    {
        auto& g = f.g;
        const float r = 4.5f * s, tick = 2.0f * s;
        g.setStrokeColor (f.highContrast ? f.colors.ink : f.colors.selection);
        g.setStrokeWidth (1.5f);
        g.strokeEllipse (p.getX() - r, p.getY() - r, 2.0f * r, 2.0f * r);
        yup::Path ticks;
        ticks.moveTo (p.getX() - r - tick, p.getY()); ticks.lineTo (p.getX() - r, p.getY());
        ticks.moveTo (p.getX() + r, p.getY()); ticks.lineTo (p.getX() + r + tick, p.getY());
        ticks.moveTo (p.getX(), p.getY() - r - tick); ticks.lineTo (p.getX(), p.getY() - r);
        ticks.moveTo (p.getX(), p.getY() + r); ticks.lineTo (p.getX(), p.getY() + r + tick);
        g.strokePath (ticks);
    });
}

yup::String CalloutBiome::describe() const
{
    const auto& st = faces->getStats();
    yup::String line;
    line << "yui=" << (faces->isReady() ? "ok" : "fallback") << " load=" << yup::String (faces->getLoadMs(), 1) << "ms"
         << " stamps: hits=" << yup::String (static_cast<yup::int64> (st.hits)) << " misses=" << yup::String (static_cast<yup::int64> (st.misses))
         << " entries=" << yup::String (static_cast<int> (st.entries)) << " mb=" << yup::String (static_cast<double> (st.bytes) / (1024.0 * 1024.0), 1)
         << " evicted=" << yup::String (static_cast<yup::int64> (st.evictions)) << " render=" << yup::String (st.renderMs, 1) << "ms"
         << " native-faces=" << yup::String (static_cast<yup::int64> (nativeFaces));
    if (! faces->isReady())
        line << " (" << faces->getError() << ")";
    return line;
}

void CalloutBiome::resetStats()
{
    faces->resetStats();
    nativeFaces = 0;
}

} // namespace tubarig
