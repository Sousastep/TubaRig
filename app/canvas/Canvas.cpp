// SPDX-License-Identifier: GPL-2.0-or-later
//
// Zoom/pan maths, hit tests and the wire-drag state machine are adapted from YUP's
// AudioGraphComponent (modules/yup_audio_gui/graph, ISC licence, (c) kunitoki).
#include "Canvas.h"
#include "app/canvas/CopyText.h"
#include "app/canvas/LivingEcology.h"
#include "app/ui/TextDraw.h"
#include "app/ui/Theme.h"
#include "engine/graph/Arrange.h"
#include "engine/graph/Layout.h"

#include <algorithm>
#include <cmath>
#include <tuple>
#include <utility>

namespace tubarig
{

namespace
{
const yup::Color &paper = theme::colors.paper, &surface = theme::colors.surface, &ink = theme::colors.ink, &blue = theme::colors.blue, &grey = theme::colors.grey, &red = theme::colors.red, &green = theme::colors.green, &modColor = theme::colors.mod, &dim = theme::colors.dim;

/** Dotted, dashed or doubled straight line (Pd-style control cords). */
void strokeStyled (yup::Graphics& g, yup::Point<float> a, yup::Point<float> b, CordStyle style, float zoom)
{
    const auto d = b - a;
    const float len = std::sqrt (d.getX() * d.getX() + d.getY() * d.getY());
    const bool dashMod = style == CordStyle::mod && theme::differentiateWithoutColor();
    if (len < 1.0f || style == CordStyle::audio || style == CordStyle::control || (style == CordStyle::mod && ! dashMod))
    {
        g.strokeLine (a, b);
        return;
    }
    const auto u = d / len;
    if (style == CordStyle::doubled)
    {
        const yup::Point<float> n (-u.getY() * 1.5f * zoom, u.getX() * 1.5f * zoom);
        g.strokeLine (a + n, b + n);
        g.strokeLine (a - n, b - n);
        return;
    }
    const float on = (style == CordStyle::dotted ? 2.0f : 6.0f) * zoom, off = (style == CordStyle::dotted ? 3.0f : 4.0f) * zoom;
    for (float t = 0.0f; t < len; t += on + off)
        g.strokeLine (a + u * t, a + u * std::min (len, t + on));
}
constexpr float portHitRadius = 7.0f;  // screen px
constexpr float cordHitDistance = 5.0f;
constexpr float dragThreshold = 3.0f;

float distanceToSegment (yup::Point<float> p, yup::Point<float> a, yup::Point<float> b) noexcept
{
    const auto ab = b - a;
    const float len2 = ab.getX() * ab.getX() + ab.getY() * ab.getY();
    if (len2 <= 0.0f)
        return p.distanceTo (a);
    const auto ap = p - a;
    const float t = std::clamp ((ap.getX() * ab.getX() + ap.getY() * ab.getY()) / len2, 0.0f, 1.0f);
    return p.distanceTo (a + ab * t);
}

/** Liang-Barsky: does segment a-b cross or lie inside r? */
bool segmentTouchesRect (yup::Point<float> a, yup::Point<float> b, const yup::Rectangle<float>& r) noexcept
{
    const float dx = b.getX() - a.getX(), dy = b.getY() - a.getY();
    const float p[4] = { -dx, dx, -dy, dy };
    const float q[4] = { a.getX() - r.getX(), r.getRight() - a.getX(), a.getY() - r.getY(), r.getBottom() - a.getY() };
    float t0 = 0.0f, t1 = 1.0f;
    for (int k = 0; k < 4; ++k)
    {
        if (p[k] == 0.0f)
        {
            if (q[k] < 0.0f)
                return false;
            continue;
        }
        const float t = q[k] / p[k];
        if (p[k] < 0.0f)
        {
            if (t > t1)
                return false;
            t0 = std::max (t0, t);
        }
        else
        {
            if (t < t0)
                return false;
            t1 = std::min (t1, t);
        }
    }
    return true;
}
} // namespace

Canvas::Canvas()
{
    setOpaque (true);
    setWantsKeyboardFocus (true);
    font = yup::ApplicationTheme::getGlobalTheme()->getDefaultMonospaceFont();
}

void Canvas::setContent (std::vector<CanvasBox> newBoxes, std::vector<CanvasCord> newCords)
{
    // Mid-drag (an extract, or an edit from elsewhere): keep dragged boxes under the mouse
    std::vector<std::tuple<std::string, yup::Point<float>, yup::Point<float>>> dragged;  // id, start, now
    if (interaction == Interaction::draggingBoxes)
        for (const auto& [i, start] : dragStart)
            dragged.emplace_back (boxes[static_cast<std::size_t> (i)].id, start, boxes[static_cast<std::size_t> (i)].pos);

    boxes = std::move (newBoxes);
    cords = std::move (newCords);
    boxLayouts.clear();
    setTooltipPort (std::nullopt, {});  // it names a box by index
    pointedCord = -1;  // until the pointer moves again, so a cord just faded shows it
    tracedCord = -1;
    geometryDirty = true;

    dragStart.clear();
    for (const auto& [id, start, now] : dragged)
        if (const int i = findBox (id); i >= 0)
        {
            boxes[static_cast<std::size_t> (i)].pos = now;
            dragStart.emplace_back (i, start);
        }
    const auto outOfRange = [n = static_cast<int> (cords.size())] (int c) { return c >= n; };
    hoverCords.erase (std::remove_if (hoverCords.begin(), hoverCords.end(), outOfRange), hoverCords.end());
    dropCords.erase (std::remove_if (dropCords.begin(), dropCords.end(), outOfRange), dropCords.end());
    for (auto it = selection.begin(); it != selection.end();)
        it = findBox (*it) < 0 ? selection.erase (it) : std::next (it);
    if (selectedCord >= static_cast<int> (cords.size()))
        selectedCord = -1;
    repaint();
}

void Canvas::clearSelection()
{
    selection.clear();
    selectedCord = -1;
    repaint();
}

//==============================================================================
float Canvas::getBoxHeight() const
{
    syncBiomeIfNeeded();
    return biomeRenderer != nullptr ? biomeRenderer->boxMetrics().height : boxHeight;
}

float Canvas::getPortInset() const
{
    syncBiomeIfNeeded();
    return biomeRenderer != nullptr ? biomeRenderer->boxMetrics().portInset : portWidth * 0.5f;
}

yup::Rectangle<float> Canvas::boxBounds (const CanvasBox& box) const
{
    syncBiomeIfNeeded();
    if (biomeRenderer != nullptr)
    {
        if (const auto typo = biomeRenderer->boxTypography(); typo.has_value())
        {
            const auto layout = hudBoxLayout (box, *typo);
            return { box.pos.getX(), box.pos.getY(), layout.width, layout.metrics.height };
        }
    }
    // The tidy layout sizes boxes the same way (engine/graph/Layout.h)
    const auto chars = static_cast<std::size_t> (box.heading().length() + (box.variant.isEmpty() ? 0 : box.variant.length() + 1));
    return { box.pos.getX(), box.pos.getY(), layout::boxWidth (chars, box.numInputs, box.numOutputs), boxHeight };
}

yup::Rectangle<float> Canvas::boxScreenBounds (const CanvasBox& box) const
{
    const auto b = boxBounds (box);
    const auto tl = canvasToScreen (b.getPosition());
    return { tl.getX(), tl.getY(), b.getWidth() * zoom, b.getHeight() * zoom };
}

yup::Rectangle<float> Canvas::variantBounds (const CanvasBox& box) const
{
    syncBiomeIfNeeded();
    if (! box.hasVariants)
        return {};
    const auto r = boxScreenBounds (box);
    if (biomeRenderer != nullptr)
    {
        if (const auto typo = biomeRenderer->boxTypography(); typo.has_value())
        {
            const auto layout = hudBoxLayout (box, *typo);
            if (layout.variant.text.isEmpty() || layout.variant.width <= 0.0f)
                return {};
            return { r.getX() + layout.variant.x * zoom, r.getY(), layout.variant.width * zoom, r.getHeight() };
        }
    }
    const float x0 = r.getX() + (5.0f + static_cast<float> (box.heading().length() + 1) * fontHeight * 0.6f) * zoom;
    if (x0 >= r.getRight())
        return {};
    return { x0, r.getY(), r.getRight() - x0, r.getHeight() };
}

// Pd places ports at the edges, spread evenly: first at the left, last at the right. A biome may
// inset them (as CordGeometry::port)
static float portX (const yup::Rectangle<float>& b, int port, int count, float inset)
{
    if (count <= 1)
        return b.getX() + inset;
    const float span = b.getWidth() - 2.0f * inset;
    return b.getX() + inset + span * static_cast<float> (port) / static_cast<float> (count - 1);
}

yup::Point<float> Canvas::inletPos (const CanvasBox& box, int port) const
{
    const auto b = boxBounds (box);
    return { portX (b, port, box.numInputs, getPortInset()), b.getY() };
}

yup::Point<float> Canvas::outletPos (const CanvasBox& box, int port) const
{
    const auto b = boxBounds (box);
    return { portX (b, port, box.numOutputs, getPortInset()), b.getBottom() };
}

int Canvas::findBox (const std::string& id) const
{
    for (std::size_t i = 0; i < boxes.size(); ++i)
        if (boxes[i].id == id)
            return static_cast<int> (i);
    return -1;
}

bool Canvas::boxHasCords (const std::string& id) const
{
    return std::any_of (cords.begin(), cords.end(), [&] (const CanvasCord& c) { return c.from == id || c.to == id; });
}

int Canvas::boxAt (yup::Point<float> screen) const
{
    for (int i = static_cast<int> (boxes.size()); --i >= 0;)
        if (boxScreenBounds (boxes[static_cast<std::size_t> (i)]).contains (screen))
            return i;
    return -1;
}

std::optional<Canvas::PortHit> Canvas::portAt (yup::Point<float> screen) const
{
    std::optional<PortHit> best;
    float bestDist = portHitRadius;
    for (std::size_t i = 0; i < boxes.size(); ++i)
    {
        const auto& b = boxes[i];
        for (int dir = 0; dir < 2; ++dir)
        {
            const int count = dir == 0 ? b.numInputs : b.numOutputs;
            for (int p = 0; p < count; ++p)
            {
                const auto pos = canvasToScreen (dir == 0 ? inletPos (b, p) : outletPos (b, p));
                if (const float d = pos.distanceTo (screen); d < bestDist)
                {
                    bestDist = d;
                    best = PortHit { static_cast<int> (i), p, dir == 0 };
                }
            }
        }
    }
    return best;
}

yup::Point<float> Canvas::portScreenPos (const PortHit& p) const
{
    const auto& b = boxes[static_cast<std::size_t> (p.box)];
    return canvasToScreen (p.isInput ? inletPos (b, p.port) : outletPos (b, p.port));
}

int Canvas::cordAt (yup::Point<float> screen) const
{
    if (routing() != nullptr)
    {
        // The geometry is built lazily (content may have changed since the last paint); building
        // it doesn't change what the canvas shows, only what it has prepared
        const_cast<Canvas*> (this)->ensureBiomeGeometry();
        return routedCordAt (screen, nullptr);
    }
    int best = -1;
    float bestDist = cordHitDistance;
    for (std::size_t i = 0; i < cords.size(); ++i)
    {
        const int a = findBox (cords[i].from), b = findBox (cords[i].to);
        if (a < 0 || b < 0)
            continue;
        const auto p0 = canvasToScreen (outletPos (boxes[static_cast<std::size_t> (a)], cords[i].fromPort));
        const auto p1 = canvasToScreen (inletPos (boxes[static_cast<std::size_t> (b)], cords[i].toPort));
        if (const float d = distanceToSegment (screen, p0, p1); d < bestDist)
        {
            bestDist = d;
            best = static_cast<int> (i);
        }
    }
    return best;
}

int Canvas::routedCordAt (yup::Point<float> screen, std::vector<int>* tied) const
{
    // Nearest visible strand within 5 px; within 0.35 px of it the one already traced (or
    // selected) stays, so a pointer between two lanes doesn't flicker (step3 spec §5.5)
    const auto p = screenToCanvas (screen);
    const int preferred = tracedCord >= 0 ? tracedCord : selectedCord;
    return geometry.nearestCord ({ p.getX(), p.getY() }, cordHitDistance / zoom, 0.35f / zoom, preferred, tied);
}

std::vector<int> Canvas::oneStrandPerRibbon (std::vector<int> touched) const
{
    std::set<int> bundles;
    std::erase_if (touched, [&] (int c)
    {
        const auto* r = geometry.route (c);
        return r != nullptr && r->bundle >= 0 && ! bundles.insert (r->bundle).second;
    });
    return touched;
}

std::vector<int> Canvas::cordsTouching (yup::Rectangle<float> screen, const std::string& ignoreBox) const
{
    const auto area = screen.enlarged (2.0f);
    if (routing() != nullptr)
    {
        // The routed strands themselves, nearest the centre first (the same order as below)
        const_cast<Canvas*> (this)->ensureBiomeGeometry();
        const auto tl = screenToCanvas (area.getTopLeft());
        return oneStrandPerRibbon (geometry.cordsTouching ({ tl.getX(), tl.getY(), area.getWidth() / zoom, area.getHeight() / zoom }, ignoreBox));
    }
    std::vector<std::pair<float, int>> touched;
    for (std::size_t i = 0; i < cords.size(); ++i)
    {
        if (! ignoreBox.empty() && (cords[i].from == ignoreBox || cords[i].to == ignoreBox))
            continue;  // a box's own cords always touch it
        const int a = findBox (cords[i].from), b = findBox (cords[i].to);
        if (a < 0 || b < 0)
            continue;
        const auto p0 = canvasToScreen (outletPos (boxes[static_cast<std::size_t> (a)], cords[i].fromPort));
        const auto p1 = canvasToScreen (inletPos (boxes[static_cast<std::size_t> (b)], cords[i].toPort));
        if (segmentTouchesRect (p0, p1, area))
            touched.emplace_back (distanceToSegment (area.getCenter(), p0, p1), static_cast<int> (i));
    }
    // Nearest the box's centre first: the editor picks greedily in this order
    std::sort (touched.begin(), touched.end());
    std::vector<int> result;
    for (const auto& t : touched)
        result.push_back (t.second);
    return result;
}

yup::Rectangle<float> Canvas::previewBounds() const
{
    CanvasBox probe;
    probe.label = previewLabel.value_or (yup::String());
    const auto b = boxBounds (probe);
    const float w = b.getWidth() * zoom, h = b.getHeight() * zoom;
    return { previewScreen.getX() - w * 0.5f, previewScreen.getY() - h * 0.5f, w, h };
}

void Canvas::setDropPreview (std::optional<yup::String> label, yup::Point<float> screen, DropFilter allowed)
{
    previewLabel = std::move (label);
    previewScreen = screen;
    hoverCords = previewLabel.has_value() && onDroppedOnCords ? cordsTouching (previewBounds()) : std::vector<int> {};
    dropCords = hoverCords.empty() ? std::vector<int> {} : (allowed ? allowed (hoverCords) : std::vector<int> { hoverCords.front() });
    repaint();
}

void Canvas::clampOffset (yup::Point<float> previous)
{
    if (boxes.empty())
        return;
    auto content = boxScreenBounds (boxes.front());
    for (const auto& b : boxes)
        content = content.unionWith (boxScreenBounds (b));
    content = content.enlarged (scrollMargin);

    // Per axis: the content (plus margin) may move until its far edge meets the view's
    // edge (or, if it fits, until it touches either edge). A view already outside that
    // range (blocks deleted, zoomed) may come back but not go further out.
    const auto limit = [] (float pos, float size, float view, float shift)
    {
        const float prev = pos - shift;
        const float lo = std::min ({ 0.0f, view - size, prev });
        const float hi = std::max ({ 0.0f, view - size, prev });
        return std::clamp (pos, lo, hi) - pos;
    };
    const auto shift = offset - previous;
    offset = offset + yup::Point<float> (limit (content.getX(), content.getWidth(), getWidth(), shift.getX()),
                                         limit (content.getY(), content.getHeight(), getHeight(), shift.getY()));
}

void Canvas::centreOnBoxes()
{
    if (boxes.empty())
        return;
    auto bounds = boxBounds (boxes.front());
    for (const auto& b : boxes)
        bounds = bounds.unionWith (boxBounds (b));
    stopGlide();
    offset = getLocalBounds().getCenter() - bounds.getCenter() * zoom;
    pauseCritterFollow();
    repaint();
}

void Canvas::reveal (const std::set<std::string>& ids)
{
    if (getWidth() <= 0.0f || getHeight() <= 0.0f)
        return;
    std::optional<yup::Rectangle<float>> area;
    for (const auto& b : boxes)
        if (ids.count (b.id) != 0)
            area = area ? area->unionWith (boxScreenBounds (b)) : boxScreenBounds (b);
    if (! area)
        return;
    const auto shift = arrange::revealShift ({ area->getX(), area->getY(), area->getWidth(), area->getHeight() },
                                             { 0.0f, 0.0f, getWidth(), getHeight() }, 30.0f);
    if (shift.x != 0.0f || shift.y != 0.0f)
    {
        stopGlide();
        offset = offset + yup::Point<float> (shift.x, shift.y);
        pauseCritterFollow();
        setTooltipPort (std::nullopt, {});
        repaint();
    }
}

void Canvas::focusOn (const std::string& id)
{
    const int i = findBox (id);
    if (i < 0 || getWidth() <= 0.0f || getHeight() <= 0.0f)
        return;
    const auto r = boxScreenBounds (boxes[static_cast<std::size_t> (i)]);
    if (r.getX() >= 30.0f && r.getY() >= 30.0f && r.getRight() <= getWidth() - 30.0f && r.getBottom() <= getHeight() - 30.0f)
        return;
    stopGlide();
    offset = offset + (getLocalBounds().getCenter() - r.getCenter());
    pauseCritterFollow();
    setTooltipPort (std::nullopt, {});
    repaint();
}

void Canvas::glideAlongCord (int cord, yup::Point<float> click)
{
    if (cord < 0 || static_cast<std::size_t> (cord) >= cords.size() || getWidth() <= 0.0f || getHeight() <= 0.0f)
        return;
    const auto& c = cords[static_cast<std::size_t> (cord)];
    const int a = findBox (c.from), b = findBox (c.to);
    if (a < 0 || b < 0)
        return;
    const auto from = canvasToScreen (outletPos (boxes[static_cast<std::size_t> (a)], c.fromPort));
    const auto to = canvasToScreen (inletPos (boxes[static_cast<std::size_t> (b)], c.toPort));
    const auto end = arrange::endToShow ({ click.getX(), click.getY() }, { from.getX(), from.getY() }, { to.getX(), to.getY() },
                                         { 0.0f, 0.0f, getWidth(), getHeight() }, 20.0f);
    if (end == arrange::CordEnd::none)
        return;

    // That socket in the middle, or as near to it as scrolling by hand could bring it
    const auto start = offset;
    offset = start + getLocalBounds().getCenter() - (end == arrange::CordEnd::from ? from : to);
    clampOffset (start);
    const auto target = std::exchange (offset, start);
    if (theme::reduceMotion())
    {
        setOffset (target);
        pauseCritterFollow();
        return;
    }

    // Along the cord as it is drawn: the biome's route, else the straight line
    ensureBiomeGeometry();
    std::vector<CordPoint> route;
    if (const auto* r = routing() != nullptr ? geometry.route (cord) : nullptr; r != nullptr && r->points.size() > 1)
    {
        for (const auto& p : r->points)
            route.push_back (p.position);
    }
    else
    {
        for (const auto& p : { screenToCanvas (from), screenToCanvas (to) })
            route.push_back ({ p.getX(), p.getY() });
    }
    const bool outlet = end == arrange::CordEnd::from;
    const auto lands = (outlet ? from : to) + target - start;
    glide.emplace (std::move (route), CordPoint { click.getX(), click.getY() }, outlet, CordPoint { offset.getX(), offset.getY() }, zoom,
                   CordPoint { getWidth(), getHeight() }, CordPoint { lands.getX(), lands.getY() });
    glideAt = yup::Time::getMillisecondCounterHiRes();
    glideFrames.setActive (true);
}

void Canvas::tickGlide()
{
    if (! glide.has_value())
    {
        glideFrames.setActive (false);
        return;
    }
    const double now = yup::Time::getMillisecondCounterHiRes();
    const auto seconds = static_cast<float> (std::clamp ((now - glideAt) * 0.001, 0.0, 0.05));  // a stall doesn't leap
    glideAt = now;
    const auto next = glide->step (seconds);
    offset = { next.x, next.y };
    if (glide->finished())
        stopGlide();
    pauseCritterFollow();
    repaint();
}

void Canvas::stopGlide()
{
    glide.reset();
    glideFrames.setActive (false);
}

void Canvas::flash (const std::set<std::string>& ids)
{
    const double now = yup::Time::getMillisecondCounterHiRes();
    for (const auto& id : ids)
        if (findBox (id) >= 0)
            flashes[id] = now;
    if (! flashes.empty())
    {
        flashFrames.setActive (true);
        repaint();
    }
}

std::set<std::string> Canvas::getFlashing() const
{
    const double now = yup::Time::getMillisecondCounterHiRes();
    std::set<std::string> ids;
    for (const auto& [id, start] : flashes)
        if (now - start < flashSeconds * 1000.0)
            ids.insert (id);
    return ids;
}

void Canvas::tickFlashes()
{
    const double now = yup::Time::getMillisecondCounterHiRes();
    for (auto it = flashes.begin(); it != flashes.end();)
        it = now - it->second >= flashSeconds * 1000.0 || findBox (it->first) < 0 ? flashes.erase (it) : std::next (it);
    if (flashes.empty())
        flashFrames.setActive (false);
    repaint();  // the last one: the ring goes
}

void Canvas::paintFlashes (yup::Graphics& g) const
{
    // Marked boxes: a steady, thinner ring
    for (const auto& id : marked)
        if (const int i = findBox (id); i >= 0)
        {
            const float gap = 3.0f * std::max (1.0f, zoom), width = 2.0f * std::max (1.0f, zoom);
            g.setStrokeColor (theme::colors.focus);
            g.setStrokeWidth (width);
            g.strokeRoundedRect (boxScreenBounds (boxes[static_cast<std::size_t> (i)]).enlarged (gap + width * 0.5f), 3.0f + gap);
        }
    const double now = yup::Time::getMillisecondCounterHiRes();
    const bool still = theme::reduceMotion();
    const float scale = std::max (1.0f, zoom);
    for (const auto& [id, start] : flashes)
    {
        const int i = findBox (id);
        const double s = (now - start) * 0.001;
        const float level = flash::level (s, still);
        if (i < 0 || level <= 0.0f)
            continue;
        const auto r = boxScreenBounds (boxes[static_cast<std::size_t> (i)]);
        const float gap = 3.0f * scale, width = 5.0f * scale;
        g.setStrokeColor (theme::colors.focus.withAlpha (level));
        g.setStrokeWidth (width);
        g.strokeRoundedRect (r.enlarged (gap + width * 0.5f), 3.0f + gap);
        if (const float d = flash::ringDistance (s, still); d >= 0.0f)
        {
            const float out = gap + width + 80.0f * d;  // screen px, whatever the zoom
            g.setStrokeColor (theme::colors.focus.withAlpha (0.9f * (1.0f - d)));
            g.setStrokeWidth (4.0f);
            g.strokeRoundedRect (r.enlarged (out), 3.0f + out);
        }
    }
}

void Canvas::paintSolidFlashes (yup::Graphics& g) const
{
    // The same steady marked ring as paintFlashes, then, while a flash lasts (same expiry), an
    // opaque square-corner outline: no fade, no expanding ring
    for (const auto& id : marked)
        if (const int i = findBox (id); i >= 0)
        {
            const float gap = 3.0f * std::max (1.0f, zoom), width = 2.0f * std::max (1.0f, zoom);
            g.setStrokeColor (theme::colors.focus);
            g.setStrokeWidth (width);
            g.strokeRoundedRect (boxScreenBounds (boxes[static_cast<std::size_t> (i)]).enlarged (gap + width * 0.5f), 3.0f + gap);
        }
    const double now = yup::Time::getMillisecondCounterHiRes();
    const float scale = std::max (1.0f, zoom);
    for (const auto& [id, start] : flashes)
    {
        const int i = findBox (id);
        if (i < 0 || now - start >= flashSeconds * 1000.0)
            continue;
        const auto r = boxScreenBounds (boxes[static_cast<std::size_t> (i)]);
        const float gap = 7.0f * scale, width = 3.0f * scale;
        g.setStrokeColor (theme::colors.focus);
        g.setStrokeWidth (width);
        g.setStrokeJoin (yup::StrokeJoin::Miter);
        g.strokeRect (r.enlarged (gap + width * 0.5f));
    }
}

void Canvas::paintGlows (yup::Graphics& g) const
{
    const double now = yup::Time::getMillisecondCounterHiRes();
    const bool still = theme::reduceMotion();
    for (const auto& [id, start] : flashes)
        if (const int i = findBox (id); i >= 0)
        {
            const float out = 18.0f * std::max (1.0f, zoom);
            g.setFillColor (theme::colors.focus.withAlpha (0.4f * flash::level ((now - start) * 0.001, still)));
            g.fillRoundedRect (boxScreenBounds (boxes[static_cast<std::size_t> (i)]).enlarged (out), out);
        }
}

void Canvas::zoomBy (float factor, yup::Point<float> about)
{
    stopGlide();
    const auto anchor = screenToCanvas (about);
    zoom = std::clamp (zoom * factor, 0.25f, 4.0f);
    offset = about - anchor * zoom;
    if (zoom < ecology::followZoom)
        pauseCritterFollow();  // zoomed out below the deepest zoom
    setTooltipPort (std::nullopt, {});
    repaint();
}

void Canvas::setZoom (float newZoom)
{
    zoomBy (newZoom / zoom, getLocalBounds().getCenter());
}

std::vector<std::pair<std::string, yup::Rectangle<float>>> Canvas::getSelectedBounds() const
{
    std::vector<std::pair<std::string, yup::Rectangle<float>>> r;
    for (const auto& b : boxes)
        if (selection.count (b.id) != 0)
            r.emplace_back (b.id, boxBounds (b));
    return r;
}

yup::String Canvas::getSelectionText() const
{
    std::vector<const CanvasBox*> chosen;
    for (const auto& b : boxes)
        if (selection.count (b.id) != 0)
            chosen.push_back (&b);
    std::stable_sort (chosen.begin(), chosen.end(), [] (const CanvasBox* a, const CanvasBox* b)
    {
        return a->pos.getY() != b->pos.getY() ? a->pos.getY() < b->pos.getY() : a->pos.getX() < b->pos.getX();
    });
    std::vector<yup::String> names;
    for (const auto* b : chosen)
        names.push_back (b->heading() + (b->variant.isEmpty() ? yup::String() : " " + b->variant));
    return copytext::markdown (names);
}

void Canvas::setTooltipPort (std::optional<PortHit> port, yup::Point<float> at)
{
    const bool same = port.has_value() == tipPort.has_value()
                   && (! port.has_value() || (port->box == tipPort->box && port->port == tipPort->port && port->isInput == tipPort->isInput));
    if (same)
    {
        // Same port: the tooltip keeps clear of the pointer as it moves over the port
        if (tipPort.has_value() && tipAt != at)
        {
            tipAt = at;
            if (tipShown)
                repaint();
        }
        return;
    }
    tipPort = port;
    tipAt = at;
    tipSince = yup::Time::getMillisecondCounterHiRes();
    tipShown = false;
    // The canvas only repaints when something changes: wake once when the tooltip is due
    if (port.has_value())
        startTimer (static_cast<int> (tooltipDelayMs) + 5);
    else
        stopTimer();
    repaint();
}

void Canvas::timerCallback()
{
    stopTimer();
    repaint();
}

std::string Canvas::getPointedBox() const
{
    // Hit-tested now, not at the last move: the page may have scrolled, or the box gone
    if (! pointer.has_value() || ! selection.empty() || interaction != Interaction::idle || previewLabel.has_value())
        return {};
    const int i = boxAt (*pointer);
    return i >= 0 ? boxes[static_cast<std::size_t> (i)].id : std::string();
}

void Canvas::mouseMove (const yup::MouseEvent& e)
{
    ensureBiomeGeometry();
    pointer = e.getPosition();
    setTooltipPort (portAt (e.getPosition()), e.getPosition());
    const int c = boxAt (e.getPosition()) < 0 ? cordAt (e.getPosition()) : -1;
    setPointedCord (c >= 0 && cords[static_cast<std::size_t> (c)].faded ? c : -1);
    if (shownBiome() != biome::Id::pd)
        setTracedCord (c);  // a biome traces any cord pointed at; PD only lifts faded ones
}

void Canvas::setTracedCord (int cord)
{
    if (cord == tracedCord)
        return;
    tracedCord = cord;
    repaint();
}

void Canvas::setPointedCord (int cord)
{
    if (cord == pointedCord)
        return;
    pointedCord = cord;
    repaint();
}

void Canvas::mouseExit (const yup::MouseEvent&)
{
    pointer.reset();
    setPointedCord (-1);
    setTracedCord (-1);
    setTooltipPort (std::nullopt, {});
}

void Canvas::paintTooltip (yup::Graphics& g)
{
    tipShown = false;
    if (! tipPort.has_value() || (interaction != Interaction::idle && interaction != Interaction::draggingWire) || ! portHelp
        || yup::Time::getMillisecondCounterHiRes() - tipSince < tooltipDelayMs
        || tipPort->box < 0 || tipPort->box >= static_cast<int> (boxes.size()))
        return;
    const auto [title, body] = portHelp (boxes[static_cast<std::size_t> (tipPort->box)].id, tipPort->isInput, tipPort->port);
    if (title.isEmpty())
        return;

    // A box beside the port: below an outlet, above an inlet; kept inside the view and clear
    // of the pointer (the arrow hangs down and right of its tip, ~20 px at the default size)
    const float width = std::min (260.0f, getWidth() - 16.0f), pad = 6.0f;
    const auto bodyFont = font.withHeight (11.0f), titleFont = font.withHeight (12.0f);
    const float line = text::lineHeight (bodyFont);
    const int lines = body.isEmpty() ? 0 : std::min (8, text::numLines (body, bodyFont, width - 2.0f * pad));
    const float height = pad * 2.0f + text::lineHeight (titleFont) + (lines > 0 ? 3.0f + static_cast<float> (lines) * line : 0.0f);
    const auto port = portScreenPos (*tipPort);
    constexpr float pointerBelow = 26.0f, pointerAbove = 8.0f;
    const float below = std::max (port.getY() + 10.0f, tipAt.getY() + pointerBelow);
    const float above = std::min (port.getY() - 10.0f, tipAt.getY() - pointerAbove) - height;
    float x = std::clamp (std::min (port.getX(), tipAt.getX()) - 12.0f, 8.0f, std::max (8.0f, getWidth() - width - 8.0f));
    float y = tipPort->isInput ? above : below;
    if (y < 4.0f)
        y = below;
    if (y + height > getHeight() - 4.0f)
        y = above >= 4.0f ? above : std::max (4.0f, getHeight() - height - 4.0f);
    if (y < tipAt.getY() + pointerBelow && y + height > tipAt.getY() - pointerAbove)
        x = std::clamp (tipAt.getX() + 20.0f, 8.0f, std::max (8.0f, getWidth() - width - 8.0f));  // no room: beside the arrow
    tipShown = true;
    const yup::Rectangle<float> r (x, y, width, height);
    g.setFillColor (paper);
    g.fillRect (r);
    g.setStrokeColor (ink);
    g.setStrokeWidth (1.0f);
    g.strokeRect (r.reduced (0.5f));
    auto area = r.reduced (pad);
    g.setFillColor (ink);
    text::fillLine (g, title, titleFont, area.removeFromTop (text::lineHeight (titleFont)), yup::Justification::topLeft);
    if (lines > 0)
    {
        area.removeFromTop (3.0f);
        g.setFillColor (dim);
        text::fillLines (g, body, bodyFont, area, yup::Justification::topLeft, lines);
    }
}

//==============================================================================
void Canvas::paintBox (yup::Graphics& g, const CanvasBox& box, bool selected) const
{
    const auto r = boxScreenBounds (box);
    const auto colour = selected ? blue : (box.error ? red : ink);
    const bool hc = theme::isHighContrast();
    const bool nonColor = theme::differentiateWithoutColor();

    g.setFillColor (hc && selected ? surface : paper);
    g.fillRect (r);
    g.setStrokeColor (colour);
    g.setStrokeWidth (hc && (selected || box.error) ? 1.5f : 1.0f);
    g.strokeRect (r.reduced (0.5f));
    if (box.error && nonColor)
    {
        g.setStrokeWidth (1.0f);
        g.strokeRect (r.reduced (2.5f));
    }

    g.setFillColor (colour);
    const auto f = font.withHeight (fontHeight * zoom);
    auto text = r.reduced (5.0f * zoom, 0.0f);
    const yup::String displayLabel = (box.error && nonColor) ? ("! " + box.heading()) : box.heading();
    const auto detail = box.name.isEmpty() || hc || nonColor ? colour : colour.withAlpha (0.7f);  // after a name
    const auto paintHeading = [&] (yup::Rectangle<float> area)
    {
        if (box.name.isEmpty() || box.nameSaysType)
        {
            g.fillFittedText (displayLabel, f, area, yup::Justification::centerLeft);
            return;
        }
        // The user's name, then the type, dimmer
        const float labelW = static_cast<float> (box.label.length()) * fontHeight * 0.6f * zoom;
        const float nameW = static_cast<float> (displayLabel.length()) * fontHeight * 0.6f * zoom - labelW;
        g.fillFittedText (displayLabel.dropLastCharacters (box.label.length() + 1), f, area.removeFromLeft (nameW), yup::Justification::centerLeft);
        g.setFillColor (detail);
        g.fillFittedText (box.label, f, area, yup::Justification::centerLeft);
    };
    if (box.variant.isEmpty())
    {
        paintHeading (text);
    }
    else
    {
        const float labelW = static_cast<float> (displayLabel.length() + 1) * fontHeight * 0.6f * zoom;
        paintHeading (text.removeFromLeft (labelW));
        g.setFillColor (detail);
        // The variant reads like a Pd message argument; underlined when it opens a menu
        g.fillFittedText (box.variant, f, text, yup::Justification::centerLeft);
        if (box.hasVariants)
        {
            const float w = static_cast<float> (box.variant.length()) * fontHeight * 0.6f * zoom;
            g.fillRect (text.getX(), r.getBottom() - 4.0f * zoom, w, 1.0f);
        }
    }

    // Inlets and outlets: filled tabs on the edges; modulation ports in the mod colour
    // (and drawn as rounded pills/ellipses when Differentiate Without Color / High Contrast is on)
    const auto isMod = [] (const std::vector<bool>& v, int p) { return p < static_cast<int> (v.size()) && v[static_cast<std::size_t> (p)]; };
    for (int p = 0; p < box.numInputs; ++p)
    {
        const auto c = canvasToScreen (inletPos (box, p));
        const bool mod = isMod (box.modInputs, p);
        g.setFillColor (mod ? modColor : ink);
        if (mod && nonColor)
        {
            const float d = std::max (5.0f, portHeight * 2.0f) * zoom;
            g.fillEllipse (c.getX() - d * 0.5f, c.getY() - d * 0.35f, d, d);
        }
        else
            g.fillRect (c.getX() - portWidth * 0.5f * zoom, c.getY(), portWidth * zoom, portHeight * zoom);
    }
    for (int p = 0; p < box.numOutputs; ++p)
    {
        const auto c = canvasToScreen (outletPos (box, p));
        const bool mod = isMod (box.modOutputs, p);
        g.setFillColor (mod ? modColor : ink);
        if (mod && nonColor)
        {
            const float d = std::max (5.0f, portHeight * 2.0f) * zoom;
            g.fillEllipse (c.getX() - d * 0.5f, c.getY() - d * 0.65f, d, d);
        }
        else
            g.fillRect (c.getX() - portWidth * 0.5f * zoom, c.getY() - portHeight * zoom, portWidth * zoom, portHeight * zoom);
    }
}

void Canvas::paintKeyCap (yup::Graphics& g, const CanvasBox& box) const
{
    const bool awaiting = ! awaitingKey.empty() && box.id == awaitingKey;
    if (box.key == 0 && ! awaiting)
        return;
    const auto r = boxScreenBounds (box);
    const float size = 14.0f * zoom;
    const yup::Rectangle<float> cap { r.getX() - size - 3.0f * zoom, r.getCenterY() - size * 0.5f, size, size };
    g.setFillColor (awaiting ? blue : ink);
    g.fillRoundedRect (cap, 3.0f * zoom);
    g.setFillColor (paper);
    g.fillFittedText (yup::String (std::string (1, awaiting ? '?' : box.key)), font.withHeight (11.0f * zoom), cap, yup::Justification::center);
}

void Canvas::paint (yup::Graphics& g)
{
    const double t0 = yup::Time::getMillisecondCounterHiRes();
    if (shownBiome() != biomeId)
        syncBiome();
    if (biomeRenderer == nullptr)
        paintContent (g);  // PD: exactly as before the biomes
    else
        paintBiomeContent (g);
    const double ms = yup::Time::getMillisecondCounterHiRes() - t0;
    if (stats.lastAt > 0.0)
        stats.maxGapMs = std::max (stats.maxGapMs, t0 - stats.lastAt);
    stats.lastAt = t0;
    ++stats.frames;
    stats.totalMs += ms;
    stats.maxMs = std::max (stats.maxMs, ms);
}

void Canvas::paintBreakMark (yup::Graphics& g, yup::Point<float> from, yup::Point<float> to) const
{
    // Two short parallel ticks across the cord, 16 px before the inlet (or mid-cord if short)
    const float dx = to.getX() - from.getX(), dy = to.getY() - from.getY();
    const float len = std::sqrt (dx * dx + dy * dy);
    if (len < 1.0f)
        return;
    const float ux = dx / len, uy = dy / len;
    const float back = std::min (16.0f * zoom, 0.5f * len), half = 5.0f * zoom, gap = 2.5f * zoom;
    for (const float k : { -gap, gap })
    {
        const float cx = to.getX() - ux * (back + k), cy = to.getY() - uy * (back + k);
        g.strokeLine (yup::Point<float> (cx - uy * half, cy + ux * half), yup::Point<float> (cx + uy * half, cy - ux * half));
    }
}

void Canvas::paintPortHighlight (yup::Graphics& g, const PortHit& port, const yup::Color& colour) const
{
    if (port.box < 0 || port.box >= static_cast<int> (boxes.size()))
        return;
    const auto c = portScreenPos (port);
    const float w = (portWidth + 4.0f) * zoom, h = (portHeight + 3.0f) * zoom;
    const float y = port.isInput ? c.getY() - 1.5f * zoom : c.getY() - h + 1.5f * zoom;
    g.setFillColor (colour);
    g.fillRect (c.getX() - w * 0.5f, y, w, h);
}

void Canvas::paintContent (yup::Graphics& g)
{
    g.setFillColor (paper);
    g.fillAll();

    // Cords under boxes
    for (std::size_t i = 0; i < cords.size(); ++i)
    {
        const auto& c = cords[i];
        const int a = findBox (c.from), b = findBox (c.to);
        if (a < 0 || b < 0)
            continue;
        const bool hovered = std::find (hoverCords.begin(), hoverCords.end(), static_cast<int> (i)) != hoverCords.end();
        const bool allowed = hovered && std::find (dropCords.begin(), dropCords.end(), static_cast<int> (i)) != dropCords.end();
        const bool lit = static_cast<int> (i) == selectedCord || hovered;
        const auto plain = c.style == CordStyle::mod ? modColor : ink;
        g.setStrokeColor (hovered && ! allowed ? red : (lit ? blue : (c.faded && static_cast<int> (i) != pointedCord ? plain.withMultipliedAlpha (0.5f) : plain)));
        g.setStrokeWidth ((c.style == CordStyle::audio ? 2.0f : 1.0f) * std::max (1.0f, zoom) + (hovered ? 1.0f : 0.0f));
        const auto from = canvasToScreen (outletPos (boxes[static_cast<std::size_t> (a)], c.fromPort));
        const auto to = canvasToScreen (inletPos (boxes[static_cast<std::size_t> (b)], c.toPort));
        strokeStyled (g, from, to, c.style, zoom);
        if (c.uncompensated)
            paintBreakMark (g, from, to);
    }

    paintGlows (g);
    for (const auto& box : boxes)
    {
        paintBox (g, box, selection.count (box.id) != 0);
        paintKeyCap (g, box);
        if (paintBoxExtras)
            paintBoxExtras (g, box, boxScreenBounds (box));
    }
    paintFlashes (g);

    // The port under the pointer: a press here starts a cord
    if (interaction == Interaction::idle && tipPort.has_value() && ! readOnlyMode)
        paintPortHighlight (g, *tipPort, blue);

    if (interaction == Interaction::draggingWire)
    {
        paintPortHighlight (g, wireFrom, blue);
        g.setStrokeColor (ink);
        g.setStrokeWidth (1.0f);
        g.strokeLine (portScreenPos (wireFrom), lastScreen);

        // The port the cord would land on: green if it can connect, red if not
        if (wireTarget.has_value())
            paintPortHighlight (g, *wireTarget, wireAllowed (*wireTarget) ? green : red);
    }

    if (interaction == Interaction::rubberBand)
    {
        g.setStrokeColor (blue);
        g.setStrokeWidth (1.0f);
        const auto x0 = std::min (downScreen.getX(), lastScreen.getX()), y0 = std::min (downScreen.getY(), lastScreen.getY());
        g.strokeRect (x0, y0, std::abs (lastScreen.getX() - downScreen.getX()), std::abs (lastScreen.getY() - downScreen.getY()));
    }

    if (previewLabel.has_value())
    {
        const auto r = previewBounds();
        g.setStrokeColor (grey);
        g.setStrokeWidth (1.0f);
        g.strokeRect (r);
        g.setFillColor (grey);
        g.fillFittedText (*previewLabel, font.withHeight (fontHeight * zoom), r.reduced (5.0f * zoom, 0.0f), yup::Justification::centerLeft);
    }

    paintTooltip (g);
}

//==============================================================================
void Canvas::mouseDown (const yup::MouseEvent& e)
{
    hadSelectionOnDown = ! selection.empty() || selectedCord >= 0 || ! awaitingKey.empty();
    takeKeyboardFocus();
    stopGlide();
    setTooltipPort (std::nullopt, {});
    if (onActivated)
        onActivated();
    ensureBiomeGeometry();
    const auto pos = e.getPosition();
    downScreen = lastScreen = pos;
    dragBegan = false;
    edgeScroll = {};
    edgeScroll.pointerAt ({ pos.getX(), pos.getY() }, { 0.0f, 0.0f, getWidth(), getHeight() });
    // A routed biome: the strand under the click, and any it can't be told from there
    std::vector<int> tied;
    const auto strandAt = [&] { return routing() != nullptr ? routedCordAt (pos, &tied) : cordAt (pos); };
    const bool glides = e.getModifiers().isCommandDown();  // on a cord: to its other end

    if (spaceDown || e.isMiddleButtonDown())
    {
        interaction = Interaction::panning;
        panStart = offset;
        return;
    }

    if (readOnlyMode)
    {
        // Select (a box, or a band) only
        if (e.isRightButtonDown())
            return;
        if (const int i = boxAt (pos); i >= 0)
        {
            selection = { boxes[static_cast<std::size_t> (i)].id };
            selectedCord = -1;
            repaint();
            return;
        }
        if (const int c = glides ? strandAt() : -1; c >= 0)
        {
            if (tied.size() > 1)
                chooseStrand (tied, pos, StrandUse::glide);
            else
                glideAlongCord (c, pos);
            return;
        }
        if (! e.getModifiers().isShiftDown())
            selection.clear();
        selectedCord = -1;
        interaction = Interaction::rubberBand;
        repaint();
        return;
    }

    if (e.isRightButtonDown())
    {
        if (const int i = boxAt (pos); i >= 0)
        {
            if (onBoxMenu)
                onBoxMenu (boxes[static_cast<std::size_t> (i)].id, pos);
            return;
        }
        if (const int c = strandAt(); c >= 0 && onCordMenu)
        {
            if (tied.size() > 1)
            {
                chooseStrand (tied, pos, StrandUse::cordMenu);
                return;
            }
            selectedCord = c;
            selection.clear();
            repaint();
            onCordMenu (c, pos);
        }
        else if (onBackgroundMenu)
            onBackgroundMenu (screenToCanvas (pos), pos);
        return;
    }

    if (auto port = portAt (pos))
    {
        wireFrom = *port;
        wireTarget.reset();
        interaction = Interaction::draggingWire;
        repaint();
        return;
    }

    if (const int i = boxAt (pos); i >= 0)
    {
        const auto& box = boxes[static_cast<std::size_t> (i)];
        selectedCord = -1;

        // Click on the variant: open the dropdown
        if (box.hasVariants && ! e.getModifiers().isShiftDown() && onVariantClicked)
        {
            const auto vr = variantBounds (box);
            if (! vr.isEmpty() && vr.contains (pos))
            {
                onVariantClicked (box.id, vr);
                return;
            }
        }

        shiftDownId.clear();
        if (e.getModifiers().isShiftDown())
            shiftDownId = box.id;  // a click toggles it in the selection; a drag may pull it out of its cords
        else if (selection.count (box.id) == 0)
            selection = { box.id };

        startBoxDrag();
        interaction = Interaction::draggingBoxes;
        repaint();
        return;
    }

    if (const int c = strandAt(); c >= 0)
    {
        if (tied.size() > 1)
        {
            chooseStrand (tied, pos, glides ? StrandUse::glide : StrandUse::select);
            return;
        }
        selection.clear();
        selectedCord = c;
        if (glides)
            glideAlongCord (c, pos);
        repaint();
        return;
    }

    if (! e.getModifiers().isShiftDown())
        selection.clear();
    selectedCord = -1;
    interaction = Interaction::rubberBand;
    repaint();
}

void Canvas::startBoxDrag()
{
    dragStart.clear();
    for (std::size_t k = 0; k < boxes.size(); ++k)
        if (selection.count (boxes[k].id) != 0)
            dragStart.emplace_back (static_cast<int> (k), boxes[k].pos);
}

void Canvas::mouseDrag (const yup::MouseEvent& e)
{
    const auto pos = e.getPosition();
    dragBegan = dragBegan || downScreen.distanceTo (pos) >= dragThreshold;
    edgeScroll.pointerAt ({ pos.getX(), pos.getY() }, { 0.0f, 0.0f, getWidth(), getHeight() });
    dragShift = e.getModifiers().isShiftDown();
    dragTo (pos, dragShift);
    if (autoScrollAt == 0.0 && autoScrollVelocity() != yup::Point<float>())
    {
        autoScrollAt = yup::Time::getMillisecondCounterHiRes();
        autoScrollFrames.setActive (true);
    }
}

yup::Point<float> Canvas::autoScrollVelocity() const
{
    if (! dragBegan || (interaction != Interaction::draggingBoxes && interaction != Interaction::draggingWire && interaction != Interaction::rubberBand))
        return {};
    const auto v = edgeScroll.velocity ({ lastScreen.getX(), lastScreen.getY() }, { 0.0f, 0.0f, getWidth(), getHeight() });
    return { v.x, v.y };
}

void Canvas::tickAutoScroll()
{
    const auto velocity = autoScrollVelocity();
    if (velocity == yup::Point<float>())
    {
        autoScrollAt = 0.0;
        autoScrollFrames.setActive (false);
        return;
    }
    const double now = yup::Time::getMillisecondCounterHiRes();
    const auto seconds = static_cast<float> (std::min (now - autoScrollAt, 50.0) * 0.001);  // a stall doesn't leap
    autoScrollAt = now;

    // As a scroll with the button held: the press stays at its place on the canvas
    const auto pressed = screenToCanvas (downScreen);
    const auto previous = offset;
    offset = offset + velocity * seconds;
    clampOffset (previous);
    if (offset == previous)
        return;
    downScreen = canvasToScreen (pressed);
    dragTo (lastScreen, dragShift);
}

void Canvas::dragTo (yup::Point<float> pos, bool shiftDown)
{
    ensureBiomeGeometry();
    lastScreen = pos;

    switch (interaction)
    {
        case Interaction::panning:
        {
            const auto previous = offset;
            offset = panStart + (pos - downScreen);
            clampOffset (previous);
            pauseCritterFollow();
            break;
        }

        case Interaction::draggingBoxes:
        {
            if (! dragBegan)
                return;
            if (! shiftDownId.empty())
            {
                // Shift-drag: pull the box out of its cords if it can be; else the old
                // shift behaviour (toggle it in the selection, drag the selection)
                const auto id = std::exchange (shiftDownId, std::string());
                if (onExtract && onExtract (id))
                {
                    selection = { id };
                    selectedCord = -1;
                }
                else if (! selection.erase (id))
                {
                    selection.insert (id);
                }
                startBoxDrag();
            }
            const auto delta = (pos - downScreen) / zoom;
            for (const auto& [i, start] : dragStart)
                boxes[static_cast<std::size_t> (i)].pos = { std::round (start.getX() + delta.getX()), std::round (start.getY() + delta.getY()) };
            if (biomeRenderer != nullptr && ! geometryDirty)
            {
                // Cables, crossings and gaps follow the boxes mid-drag
                std::vector<CordGeometry::Box> moved;
                moved.reserve (dragStart.size());
                for (const auto& [i, start] : dragStart)
                    moved.push_back (geometryBox (*this, boxes[static_cast<std::size_t> (i)]));
                geometry.updateBoxes (moved, routing());
            }

            // A lone box touching cords: each lights blue if mouse-up inserts it there, red if not
            hoverCords.clear();
            dropCords.clear();
            if (dragStart.size() == 1 && onDroppedOnCords)
            {
                const auto& box = boxes[static_cast<std::size_t> (dragStart.front().first)];
                hoverCords = cordsTouching (boxScreenBounds (box), box.id);
                if (! hoverCords.empty())
                {
                    if (canDropOnCords)
                        dropCords = canDropOnCords (box.id, hoverCords);
                    else if (! boxHasCords (box.id) && box.numInputs > 0 && box.numOutputs > 0)
                        dropCords = { hoverCords.front() };
                }
            }
            break;
        }

        case Interaction::rubberBand:
        {
            const auto a = screenToCanvas (downScreen), b = screenToCanvas (pos);
            const yup::Rectangle<float> band (std::min (a.getX(), b.getX()), std::min (a.getY(), b.getY()),
                                              std::abs (a.getX() - b.getX()), std::abs (a.getY() - b.getY()));
            if (! shiftDown)
                selection.clear();
            for (const auto& box : boxes)
                if (band.intersects (boxBounds (box)))
                    selection.insert (box.id);
            break;
        }

        case Interaction::draggingWire:
        {
            wireTarget = wireTargetAt (pos);
            // Port help while choosing where the cord goes (not for the port it starts from)
            auto port = portAt (pos);
            if (port.has_value() && port->box == wireFrom.box && port->port == wireFrom.port && port->isInput == wireFrom.isInput)
                port.reset();
            setTooltipPort (port, pos);
            break;
        }

        case Interaction::idle:
            break;
    }
    repaint();
}

std::optional<Canvas::PortHit> Canvas::wireTargetAt (yup::Point<float> screen) const
{
    // A port of the other kind, or anywhere on another box (its first port of that kind)
    if (auto port = portAt (screen); port.has_value() && port->isInput != wireFrom.isInput)
        return port;
    if (const int i = boxAt (screen); i >= 0 && i != wireFrom.box)
    {
        // The first port the wire may connect to (an audio wire finds the audio inlet, a
        // modulation wire the mod inlet), else port 0 (shown red)
        const auto& b = boxes[static_cast<std::size_t> (i)];
        const int count = wireFrom.isInput ? b.numOutputs : b.numInputs;
        for (int p = 0; p < count; ++p)
            if (wireAllowed ({ i, p, ! wireFrom.isInput }))
                return PortHit { i, p, ! wireFrom.isInput };
        if (count > 0)
            return PortHit { i, 0, ! wireFrom.isInput };
    }
    return std::nullopt;
}

bool Canvas::wireAllowed (const PortHit& target) const
{
    if (target.box == wireFrom.box)
        return false;
    if (! canConnect)
        return true;
    const auto& out = wireFrom.isInput ? target : wireFrom;
    const auto& in = wireFrom.isInput ? wireFrom : target;
    return canConnect (boxes[static_cast<std::size_t> (out.box)].id, out.port, boxes[static_cast<std::size_t> (in.box)].id, in.port);
}

void Canvas::mouseUp (const yup::MouseEvent& e)
{
    const auto pos = e.getPosition();
    pointer = getLocalBounds().contains (pos) ? std::optional (pos) : std::nullopt;
    const auto was = interaction;
    interaction = Interaction::idle;
    if (was == Interaction::draggingWire)
        setTooltipPort (std::nullopt, {});

    if (was == Interaction::draggingWire)
    {
        const auto target = wireTargetAt (pos);
        wireTarget.reset();
        if (target.has_value() && target->box != wireFrom.box && onConnect)
        {
            const auto& out = wireFrom.isInput ? *target : wireFrom;
            const auto& in = wireFrom.isInput ? wireFrom : *target;
            onConnect (boxes[static_cast<std::size_t> (out.box)].id, out.port, boxes[static_cast<std::size_t> (in.box)].id, in.port);
        }
    }
    else if (was == Interaction::draggingBoxes)
    {
        std::vector<std::pair<std::string, yup::Point<float>>> moved;
        for (const auto& [i, start] : dragStart)
            if (boxes[static_cast<std::size_t> (i)].pos != start)
                moved.emplace_back (boxes[static_cast<std::size_t> (i)].id, boxes[static_cast<std::size_t> (i)].pos);

        if (! shiftDownId.empty())  // shift-click without a drag: toggle in the selection
        {
            if (! selection.erase (shiftDownId))
                selection.insert (shiftDownId);
            shiftDownId.clear();
        }
        const auto drop = std::exchange (dropCords, {});
        const std::string id = dragStart.size() == 1 ? boxes[static_cast<std::size_t> (dragStart.front().first)].id : std::string();
        hoverCords.clear();
        if (! moved.empty() && onMoved)
            onMoved (moved);
        if (! drop.empty() && ! id.empty() && onDroppedOnCords)
            onDroppedOnCords (id, drop);
    }
    else if (was == Interaction::rubberBand && ! dragBegan)
    {
        // Step 7E: a plain click on the empty floor (nothing was selected) drops food for the
        // biome's animal, where its motion can be seen
        const auto mods = e.getModifiers();
        if (! hadSelectionOnDown && ! readOnlyMode && ! previewBiome.has_value() && ! theme::isHighContrast() && ! theme::reduceMotion()
            && ! biomeAnimFrozen && biomeRenderer != nullptr && zoom > 0.55f
            && ! mods.isShiftDown() && ! mods.isCommandDown() && ! mods.isAltDown() && ! mods.isControlDown())
        {
            const auto c = screenToCanvas (pos);
            if (biomeRenderer->dropCritterFood ({ c.getX(), c.getY() }, biomeAnimTime))
                updateBiomeAnimation();
        }
    }
    repaint();
}

bool Canvas::mouseWheel (const yup::MouseEvent& e, const yup::MouseWheelData& wheel)
{
    const auto pressed = screenToCanvas (downScreen);
    if (e.getModifiers().isCommandDown())
    {
        zoomBy (std::pow (1.12f, wheel.getDeltaY()), e.getPosition());
    }
    else
    {
        // SDL's deltas already carry the system's natural-scrolling inversion (isReversed()
        // only reports it), so fixed signs respect the setting. The axes differ because SDL
        // negates macOS's horizontal delta (positive x = right) but not the vertical one
        // (positive y = away from the user). Matches Max's patcher scrolling.
        if (wheel.getDeltaX() != 0.0f || wheel.getDeltaY() != 0.0f)
            stopGlide();
        const auto previous = offset;
        offset = offset + yup::Point<float> (-wheel.getDeltaX(), wheel.getDeltaY()) * 20.0f;
        clampOffset (previous);
        pauseCritterFollow();
        if (interaction == Interaction::idle)
            setTooltipPort (portAt (e.getPosition()), e.getPosition());  // the port now under the pointer
    }

    // Scrolled or zoomed with the button held (as in Max): the press stays at its place on the
    // canvas, and what is being dragged stays under the pointer
    if (interaction == Interaction::panning)
    {
        panStart = offset;
        downScreen = lastScreen;
    }
    else if (interaction != Interaction::idle)
    {
        downScreen = canvasToScreen (pressed);
        mouseDrag (e);
    }
    repaint();
    return true;
}

bool Canvas::keyDown (const yup::KeyPress& key, const yup::Point<float>&)
{
    if (key.getKey() == yup::KeyPress::spaceKey)
    {
        spaceDown = true;
        return true;
    }
    if (key.getKey() == yup::KeyPress::backspaceKey || key.getKey() == yup::KeyPress::deleteKey)
    {
        if (readOnlyMode)
            return true;
        if (selectedCord >= 0 && onDisconnect)
        {
            const int c = selectedCord;
            selectedCord = -1;
            onDisconnect (c);
        }
        else if (! selection.empty() && onDelete)
        {
            const std::vector<std::string> ids (selection.begin(), selection.end());
            selection.clear();
            onDelete (ids);
        }
        return true;
    }
    if (key.getKey() == yup::KeyPress::escapeKey)
    {
        clearSelection();
        return true;
    }
    return onKey != nullptr && onKey (key);
}

bool Canvas::keyUp (const yup::KeyPress& key, const yup::Point<float>&)
{
    if (key.getKey() != yup::KeyPress::spaceKey)
        return false;
    spaceDown = false;
    return true;
}

//==============================================================================
// Non-PD biomes (PLAN_BIOMES). Canvas keeps the order, text, flashes, extras and tooltip;
// the renderer draws the surface, cords, faces, terminals, key caps and feedback.
void Canvas::syncBiome()
{
    // Step 7E: the animal (and the food still out) carries over to the next biome where it was,
    // when it showed on (or just off) this canvas
    std::optional<CritterSnapshot> handoff;
    if (! previewBiome.has_value() && biomeRenderer != nullptr)
        if (auto snap = biomeRenderer->critterSnapshot();
            snap.has_value() && getLocalBounds().enlarged (24.0f).contains (canvasToScreen ({ snap->position.x, snap->position.y })))
            handoff = snap;
    biomeId = shownBiome();
    biomeRenderer = biomeId == biome::Id::pd ? nullptr : createCanvasBiome (biomeId);
    if (handoff.has_value() && biomeRenderer != nullptr)
        biomeRenderer->placeCritterAt (*handoff);
    hudFont.reset();
    boxLayouts.clear();
    geometryDirty = true;
    tracedCord = -1;
    updateBiomeAnimation();
}

void Canvas::visibilityChanged() { updateBiomeAnimation(); }

void Canvas::updateBiomeAnimation()
{
    // Off for a still picture (PD, a biome without motion, a gallery preview, Reduce Motion, High
    // Contrast) and for a canvas nobody sees, so the window can idle
    const bool run = biomeRenderer != nullptr && biomeRenderer->isAnimated() && ! previewBiome.has_value()
                  && ! theme::reduceMotion() && ! theme::isHighContrast() && ! biomeAnimFrozen && isShowing();
    if (! run)
        biomeAnimLastMs = biomeAnimPaintMs = 0.0;
    biomeAnimFrames.setActive (run);
}

void Canvas::tickBiomeAnimation()
{
    const double now = yup::Time::getMillisecondCounterHiRes();
    const bool first = biomeAnimLastMs <= 0.0;
    // A stall (a menu, a dragged window) pauses the motion instead of making it jump
    const double dt = first ? 0.0 : std::clamp ((now - biomeAnimLastMs) * 0.001, 0.0, 0.1);
    biomeAnimLastMs = now;
    biomeAnimTime = std::fmod (biomeAnimTime + dt, 3600.0);

    // Step 7E: at the deepest zoom the view follows the animal once it shows, keeping it inside
    // safe margins (critically damped; not clamped to the content, so it may walk off the patch)
    bool following = false;
    if (zoom < ecology::followZoom || previewBiome.has_value() || interaction != Interaction::idle)
    {
        critterFollowActive = false;
        critterFollowVel = {};
    }
    else if (now >= manualScrollUntilMs && biomeRenderer != nullptr && getWidth() > 40.0f && getHeight() > 40.0f)
    {
        if (const auto snap = biomeRenderer->critterSnapshot(); snap.has_value())
        {
            const auto sp = canvasToScreen ({ snap->position.x, snap->position.y });
            critterFollowActive = critterFollowActive || getLocalBounds().contains (sp);
            if (critterFollowActive)
            {
                const float w = getWidth(), h = getHeight();
                const float mx = std::min (std::clamp (0.20f * w, 48.0f, 140.0f), 0.5f * w);
                const float my = std::min (std::clamp (0.20f * h, 48.0f, 140.0f), 0.5f * h);
                const auto overflow = [] (float p, float lo, float hi) { return p < lo ? lo - p : (p > hi ? hi - p : 0.0f); };
                const float dx = overflow (sp.getX(), mx, w - mx), dy = overflow (sp.getY(), my, h - my);
                CordPoint vel { critterFollowVel.getX(), critterFollowVel.getY() };
                const auto next = ecology::stepCriticallyDamped ({ offset.getX(), offset.getY() }, { offset.getX() + dx, offset.getY() + dy }, vel, 7.0f,
                                                                 static_cast<float> (std::clamp (dt, 0.0, 0.05)));
                offset = { next.x, next.y };
                critterFollowVel = { vel.x, vel.y };
                following = std::hypot (dx, dy) > 0.25f || std::hypot (vel.x, vel.y) > 0.5f;
            }
        }
        else
        {
            critterFollowActive = false;
            critterFollowVel = {};
        }
    }

    // About 30 a second: every second frame at 60 Hz. The slack is for frames that come a little
    // early (33.3 ms is exactly two of them); what else repaints in between shows the same clock.
    // While the view follows the animal, every display frame.
    constexpr double interval = 1000.0 / 30.0, slack = 4.0;
    if (first || following || now - biomeAnimPaintMs >= interval - slack)
    {
        biomeAnimPaintMs = now;
        repaint();
    }
}

void Canvas::pauseCritterFollow (double ms)
{
    critterFollowVel = {};
    critterFollowActive = false;
    manualScrollUntilMs = yup::Time::getMillisecondCounterHiRes() + ms;
}

void Canvas::syncBiomeIfNeeded() const
{
    if (shownBiome() != biomeId)
        const_cast<Canvas*> (this)->syncBiome();
}

const Canvas::ResolvedHudFont& Canvas::resolveHudFont (const BoxTypography& t) const
{
    const auto themeGen = yup::ApplicationTheme::getLastGeneration();
    const std::string fam = t.family != nullptr ? t.family : "";
    const std::string sty = t.style != nullptr ? t.style : "";
    const std::string altFam = t.alternateFamily != nullptr ? t.alternateFamily : "";
    const std::string altSty = t.alternateStyle != nullptr ? t.alternateStyle : "";

    if (hudFont.has_value()
        && hudFont->themeGeneration == themeGen
        && hudFont->family == fam
        && hudFont->style == sty
        && hudFont->alternateFamily == altFam
        && hudFont->alternateStyle == altSty
        && hudFont->height == t.height
        && hudFont->monoFallback == t.monoFallback)
    {
        return *hudFont;
    }

    // Cache both successes and failures on the GUI thread per (typography, themeGeneration)
    struct FontLookupKey
    {
        std::string family, style, alternateFamily, alternateStyle;
        bool monoFallback = false;
        yup::uint32 themeGeneration = 0;
        auto operator<=> (const FontLookupKey&) const = default;
    };
    struct FontLookupResult
    {
        yup::Font baseFont;
        yup::String source;
    };
    static std::map<FontLookupKey, FontLookupResult> lookupCache;

    const FontLookupKey key { fam, sty, altFam, altSty, t.monoFallback, themeGen };
    auto it = lookupCache.find (key);
    if (it == lookupCache.end())
    {
        const auto tryLoad = [] (const std::string& fName, const std::string& sName) -> std::optional<yup::Font>
        {
            if (fName.empty())
                return std::nullopt;
            if (auto res = yup::Font::loadSystemFont (yup::String (fName), yup::String (sName)); res.wasOk())
                return res.getValue();
            return std::nullopt;
        };

        FontLookupResult entry;
        if (auto loaded = tryLoad (fam, sty); loaded.has_value())
        {
            entry.baseFont = *loaded;
            entry.source = "primary";
        }
        else if (auto alt = tryLoad (altFam, altSty); alt.has_value())
        {
            entry.baseFont = *alt;
            entry.source = "alternate";
        }
        else
        {
            auto theme = yup::ApplicationTheme::getGlobalTheme();
            entry.baseFont = t.monoFallback ? theme->getDefaultMonospaceFont() : theme->getDefaultFont();
            entry.source = t.monoFallback ? "fallback-mono" : "fallback-sans";
        }
        it = lookupCache.emplace (key, std::move (entry)).first;
    }

    ResolvedHudFont rf;
    rf.font = it->second.baseFont.withHeight (t.height);
    rf.spaceWidth = std::max (0.0f, text::width ("M M", rf.font) - text::width ("MM", rf.font));
    const auto actualFamily = rf.font.getFamilyName();
    const auto actualStyle = rf.font.getStyleName();
    rf.diagnostic = "font=" + (actualFamily.isNotEmpty() ? actualFamily : yup::String ("theme"));
    if (actualStyle.isNotEmpty())
        rf.diagnostic << "/" << actualStyle;
    rf.diagnostic << " (" << it->second.source << ")";
    rf.themeGeneration = themeGen;
    rf.family = fam;
    rf.style = sty;
    rf.alternateFamily = altFam;
    rf.alternateStyle = altSty;
    rf.height = t.height;
    rf.monoFallback = t.monoFallback;

    hudFont = std::move (rf);
    boxLayouts.clear();
    geometryDirty = true;
    return *hudFont;
}

BoxLayout Canvas::measureHudBoxLayout (const CanvasBox& box, const BoxMetrics& metrics, const ResolvedHudFont& rf)
{
    BoxLayout layout;
    layout.metrics = metrics;
    layout.primary.text = box.name.isNotEmpty() ? box.name : box.label;
    if (box.name.isNotEmpty() && ! box.nameSaysType)
        layout.type.text = box.label;
    layout.variant.text = box.variant;

    float cursor = metrics.padX;
    bool hasPrev = false;
    const auto place = [&] (LabelRun& run)
    {
        if (run.text.isEmpty())
            return;
        if (hasPrev)
            cursor += rf.spaceWidth;
        run.x = cursor;
        run.width = text::width (run.text, rf.font);
        cursor += run.width;
        hasPrev = true;
    };
    place (layout.primary);
    place (layout.type);
    place (layout.variant);

    // At least 15 u a port, however far the outer ones are inset
    const auto ports = static_cast<float> (std::max ({ 1, box.numInputs, box.numOutputs }));
    const float portMin = std::max (15.0f * ports, 2.0f * metrics.portInset + 15.0f * (ports - 1.0f));
    layout.width = std::ceil (std::max ({ 40.0f, portMin, cursor + metrics.padX + 2.0f }));
    return layout;
}

BoxLayout Canvas::hudBoxLayout (const CanvasBox& box, const BoxTypography& typography) const
{
    const auto& rf = resolveHudFont (typography);
    const auto metrics = biomeRenderer->boxMetrics();

    const bool isMember = ! boxes.empty()
                       && std::greater_equal<const CanvasBox*>() (&box, boxes.data())
                       && std::less<const CanvasBox*>() (&box, boxes.data() + boxes.size());
    std::optional<std::size_t> index;
    if (isMember)
        index = static_cast<std::size_t> (&box - boxes.data());
    else if (! box.id.empty())
        if (const int found = findBox (box.id); found >= 0)
            index = static_cast<std::size_t> (found);

    if (index.has_value())
    {
        if (boxLayouts.size() != boxes.size())
        {
            boxLayouts.clear();
            boxLayouts.resize (boxes.size());
        }
        auto& entry = boxLayouts[*index];
        const bool matches = entry.valid
                          && entry.id == box.id
                          && entry.name == box.name
                          && entry.label == box.label
                          && entry.variant == box.variant
                          && entry.nameSaysType == box.nameSaysType
                          && entry.numInputs == box.numInputs
                          && entry.numOutputs == box.numOutputs;
        if (matches)
            return entry.layout;
        if (isMember)
        {
            entry.valid = true;
            entry.id = box.id;
            entry.name = box.name;
            entry.label = box.label;
            entry.variant = box.variant;
            entry.nameSaysType = box.nameSaysType;
            entry.numInputs = box.numInputs;
            entry.numOutputs = box.numOutputs;
            entry.layout = measureHudBoxLayout (box, metrics, rf);
            entry.shapedZoom = -1.0f;
            return entry.layout;
        }
    }
    return measureHudBoxLayout (box, metrics, rf);
}

yup::String Canvas::describeBiome() const
{
    syncBiomeIfNeeded();
    if (biomeRenderer == nullptr)
        return {};
    auto desc = biomeRenderer->describe();
    if (const auto typo = biomeRenderer->boxTypography(); typo.has_value())
    {
        const auto& rf = resolveHudFont (*typo);
        if (rf.diagnostic.isNotEmpty())
        {
            if (desc.isNotEmpty())
                desc << " ";
            desc << rf.diagnostic;
        }
    }
    return desc;
}

void Canvas::setBiomeOverride (std::optional<biome::Id> id)
{
    previewBiome = id;
    if (id.has_value())
        previewColours = biome::colorsFor (*id, theme::mode());
    if (shownBiome() != biomeId)
        syncBiome();
    updateBiomeAnimation();
    repaint();
}

void Canvas::ensureBiomeGeometry()
{
    if (shownBiome() != biomeId)
        syncBiome();
    if (biomeRenderer != nullptr)
    {
        if (const auto typo = biomeRenderer->boxTypography(); typo.has_value())
            resolveHudFont (*typo);
        syncBiomeGeometry();
    }
}

yup::String Canvas::cordName (int cord) const
{
    if (cord < 0 || static_cast<std::size_t> (cord) >= cords.size())
        return {};
    const auto& c = cords[static_cast<std::size_t> (cord)];
    const auto end = [this] (const std::string& id, int port)
    {
        const int i = findBox (id);
        if (i < 0)
            return yup::String (id) + " [" + yup::String (port + 1) + "]";
        const auto& b = boxes[static_cast<std::size_t> (i)];
        return b.heading() + (b.variant.isEmpty() ? yup::String() : " " + b.variant) + " [" + yup::String (port + 1) + "]";
    };
    return end (c.from, c.fromPort) + " -> " + end (c.to, c.toPort);
}

void Canvas::chooseStrand (const std::vector<int>& candidates, yup::Point<float> screen, StrandUse use)
{
    // Kept by identity, not index: the content may change while the menu is open
    struct Ends { std::string from; int fromPort; std::string to; int toPort; };
    std::vector<Ends> ends;
    strandChoices = candidates;
    strandMenu = yup::PopupMenu::create (yup::PopupMenu::Options().withParentComponent (this).withPosition (screen));
    for (std::size_t k = 0; k < candidates.size(); ++k)
    {
        const auto& c = cords[static_cast<std::size_t> (candidates[k])];
        ends.push_back ({ c.from, c.fromPort, c.to, c.toPort });
        strandMenu->addItem (cordName (candidates[k]), static_cast<int> (k) + 1);
    }
    selection.clear();
    selectedCord = -1;
    strandFrames.setActive (true);
    repaint();
    strandMenu->show ([this, alive = SafePointer<Canvas> (this), ends, screen, use] (int chosen)
    {
        if (alive == nullptr)
            return;
        strandFrames.setActive (false);
        strandChoices.clear();
        tracedCord = -1;
        if (chosen >= 1 && static_cast<std::size_t> (chosen) <= ends.size())
        {
            const auto& e = ends[static_cast<std::size_t> (chosen - 1)];
            for (std::size_t i = 0; i < cords.size(); ++i)
                if (cords[i].from == e.from && cords[i].fromPort == e.fromPort && cords[i].to == e.to && cords[i].toPort == e.toPort)
                {
                    const int cord = static_cast<int> (i);
                    selectedCord = readOnlyMode ? -1 : cord;
                    repaint();
                    if (use == StrandUse::cordMenu && onCordMenu)
                        onCordMenu (cord, screen);
                    else if (use == StrandUse::glide)
                        glideAlongCord (cord, screen);
                    return;
                }
        }
        repaint();
    });
}

void Canvas::pollStrandMenu()
{
    if (strandMenu == nullptr || ! strandMenu->isBeingShown())
        return;
    int k = 0, lit = -1;
    for (const auto& item : *strandMenu)
    {
        if (item != nullptr && item->isHovered && static_cast<std::size_t> (k) < strandChoices.size())
            lit = strandChoices[static_cast<std::size_t> (k)];
        ++k;
    }
    setTracedCord (lit);
}

void Canvas::syncBiomeGeometry()
{
    if (! geometryDirty)
        return;
    geometryDirty = false;
    std::vector<CordGeometry::Box> gb;
    gb.reserve (boxes.size());
    for (const auto& b : boxes)
        gb.push_back (geometryBox (*this, b));
    std::vector<CordGeometry::Cord> gc;
    gc.reserve (cords.size());
    for (const auto& c : cords)
        gc.push_back (geometryCord (c));
    geometry.rebuild (std::move (gb), std::move (gc), 4.0f, routing());

    connectedIn.assign (boxes.size(), {});
    connectedOut.assign (boxes.size(), {});
    for (std::size_t i = 0; i < boxes.size(); ++i)
    {
        connectedIn[i].assign (static_cast<std::size_t> (std::max (0, boxes[i].numInputs)), 0);
        connectedOut[i].assign (static_cast<std::size_t> (std::max (0, boxes[i].numOutputs)), 0);
    }
    const auto& index = geometry.boxIndices();
    for (const auto& c : cords)
    {
        const auto from = index.find (c.from), to = index.find (c.to);
        if (from == index.end() || to == index.end())
            continue;
        if (auto& v = connectedOut[from->second]; c.fromPort >= 0 && static_cast<std::size_t> (c.fromPort) < v.size())
            v[static_cast<std::size_t> (c.fromPort)] = 1;
        if (auto& v = connectedIn[to->second]; c.toPort >= 0 && static_cast<std::size_t> (c.toPort) < v.size())
            v[static_cast<std::size_t> (c.toPort)] = 1;
    }
}

void Canvas::paintBiomeLabel (yup::Graphics& g, const CanvasBox& box, const biome::BiomeColors& c) const
{
    if (biomeRenderer != nullptr)
    {
        if (const auto typo = biomeRenderer->boxTypography(); typo.has_value())
        {
            const auto& rf = resolveHudFont (*typo);
            const auto layout = hudBoxLayout (box, *typo);
            const auto r = boxScreenBounds (box);
            const auto f = rf.font.withHeight (typo->height * zoom);
            const float textY = r.getY() + layout.metrics.labelDy * zoom;
            const float rightRail = std::max (r.getX(), r.getRight() - layout.metrics.border * zoom);

            const bool isMember = ! boxes.empty()
                               && std::greater_equal<const CanvasBox*>() (&box, boxes.data())
                               && std::less<const CanvasBox*>() (&box, boxes.data() + boxes.size());
            CachedBoxLayout* cached = nullptr;
            if (isMember)
            {
                const auto idx = static_cast<std::size_t> (&box - boxes.data());
                if (idx < boxLayouts.size() && boxLayouts[idx].valid)
                    cached = &boxLayouts[idx];
            }

            if (cached != nullptr)
            {
                if (rf.lineHeightZoom != zoom)
                {
                    rf.lineHeightZoom = zoom;
                    rf.lineHeightVal = text::lineHeight (f);
                }
                if (cached->shapedZoom != zoom)
                {
                    const std::array<const LabelRun*, 3> runs { &layout.primary, &layout.type, &layout.variant };
                    for (std::size_t k = 0; k < 3; ++k)
                    {
                        if (runs[k]->text.isNotEmpty())
                        {
                            cached->shapedRuns[k] = text::layout (runs[k]->text, f, -1.0f, yup::Justification::topLeft, false);
                            cached->shapedHeights[k] = cached->shapedRuns[k].getComputedTextBounds().getHeight();
                        }
                        else
                        {
                            cached->shapedRuns[k] = {};
                            cached->shapedHeights[k] = 0.0f;
                        }
                    }
                    cached->shapedZoom = zoom;
                }
            }

            const auto drawRun = [&] (std::size_t slot, const LabelRun& run, float nextX, const yup::Color& colour)
            {
                if (run.text.isEmpty())
                    return;
                const float x = r.getX() + run.x * zoom;
                const float w = std::max (0.0f, nextX - x);
                if (w <= 0.0f)
                    return;
                if (cached != nullptr)
                {
                    const float total = cached->shapedHeights[slot];
                    const float shown = std::min (total, rf.lineHeightVal);
                    const float y = textY + (r.getHeight() - shown) * 0.5f;
                    const auto saved = g.saveState();
                    g.setClipPath (yup::Rectangle<float> (x, y, w, shown));
                    g.setFillColor (colour);
                    g.fillFittedText (cached->shapedRuns[slot], { x, y, w, total });
                    return;
                }
                g.setFillColor (colour);
                text::fillLine (g, run.text, f, { x, textY, w, r.getHeight() }, yup::Justification::centerLeft);
            };

            const float variantNext = rightRail;
            const float typeNext = layout.variant.text.isNotEmpty() ? r.getX() + layout.variant.x * zoom : rightRail;
            const float primaryNext = layout.type.text.isNotEmpty() ? r.getX() + layout.type.x * zoom : typeNext;

            drawRun (0, layout.primary, primaryNext, c.ink);
            drawRun (1, layout.type, typeNext, c.detail);
            drawRun (2, layout.variant, variantNext, c.detail);

            if (box.hasVariants && layout.variant.text.isNotEmpty() && layout.variant.width > 0.0f)
            {
                const float scale = std::max (1.0f, g.getContextScale());
                const float thickness = std::max (1.0f / scale, zoom);
                g.setFillColor (c.detail);
                g.fillRect (r.getX() + layout.variant.x * zoom, r.getBottom() - 5.0f * zoom, layout.variant.width * zoom, thickness);
            }
            return;
        }
    }

    // PD's text layout (the box widths and the variant's click area depend on it), in the biome's
    // opaque colours: ink (the error colour outside High Contrast), Detail for what follows a
    // name and for the variant. No "! " prefix: the face carries the error badge.
    const auto r = boxScreenBounds (box);
    const bool hc = theme::isHighContrast();
    const auto colour = box.error && ! hc ? c.error : c.ink;
    const auto f = font.withHeight (fontHeight * zoom);
    auto text = r.reduced (5.0f * zoom, 0.0f);
    const auto heading = box.heading();
    g.setFillColor (colour);
    const auto paintHeading = [&] (yup::Rectangle<float> area)
    {
        if (box.name.isEmpty() || box.nameSaysType)
        {
            g.fillFittedText (heading, f, area, yup::Justification::centerLeft);
            return;
        }
        const float labelW = static_cast<float> (box.label.length()) * fontHeight * 0.6f * zoom;
        const float nameW = static_cast<float> (heading.length()) * fontHeight * 0.6f * zoom - labelW;
        g.fillFittedText (heading.dropLastCharacters (box.label.length() + 1), f, area.removeFromLeft (nameW), yup::Justification::centerLeft);
        g.setFillColor (c.detail);
        g.fillFittedText (box.label, f, area, yup::Justification::centerLeft);
    };
    if (box.variant.isEmpty())
    {
        paintHeading (text);
        return;
    }
    const float labelW = static_cast<float> (heading.length() + 1) * fontHeight * 0.6f * zoom;
    paintHeading (text.removeFromLeft (labelW));
    g.setFillColor (c.detail);
    g.fillFittedText (box.variant, f, text, yup::Justification::centerLeft);
    if (box.hasVariants)
    {
        const float w = static_cast<float> (box.variant.length()) * fontHeight * 0.6f * zoom;
        g.fillRect (text.getX(), r.getBottom() - 4.0f * zoom, w, 1.0f);
    }
}

void Canvas::paintBiomeContent (yup::Graphics& g)
{
    updateBiomeAnimation();  // Reduce Motion or High Contrast may have changed since the last paint
    if (const auto typo = biomeRenderer->boxTypography(); typo.has_value())
        resolveHudFont (*typo);
    syncBiomeGeometry();
    const auto& colours = previewBiome.has_value() ? previewColours : biome::colors();
    const bool still = theme::reduceMotion() || theme::isHighContrast() || previewBiome.has_value() || biomeAnimFrozen;
    const double animTime = still ? 0.0 : biomeAnimTime;
    const BiomeFrame frame { g, colours, zoom, g.getContextScale(), theme::isHighContrast(), theme::differentiateWithoutColor(),
                             theme::reduceMotion(), offset, visualsMode, animTime };
    auto& r = *biomeRenderer;

    // 1. Surface, 2. cords with their crossings, stems and ticks
    r.paintSurface (frame, { getLocalBounds() });
    std::optional<yup::Rectangle<float>> dropBox;
    if (! hoverCords.empty())
    {
        if (previewLabel.has_value())
            dropBox = previewBounds();
        else if (interaction == Interaction::draggingBoxes && dragStart.size() == 1)
            dropBox = boxScreenBounds (boxes[static_cast<std::size_t> (dragStart.front().first)]);
    }
    r.paintCords (frame, geometry, CordFeedback { selectedCord, tracedCord, hoverCords, dropCords, dropBox });
    if (! frame.highContrast)
        r.paintBoxShadows (frame, geometry.boxes());

    // 3. Flash glows under the boxes, 4. faces, terminals, labels, key caps and extras in box order
    // (a glass or living biome in High Contrast: no translucent glow, solid flashes instead)
    const bool solidFlashes = frame.highContrast && biome::solidHcFlashes (biomeId);
    if (! solidFlashes)
        paintGlows (g);
    for (std::size_t i = 0; i < boxes.size(); ++i)
    {
        const auto& box = boxes[i];
        portScratch.clear();
        const auto ports = [&] (bool input)
        {
            const int count = input ? box.numInputs : box.numOutputs;
            const auto& mods = input ? box.modInputs : box.modOutputs;
            const auto* conn = i < connectedIn.size() ? (input ? &connectedIn[i] : &connectedOut[i]) : nullptr;
            for (int p = 0; p < count; ++p)
            {
                const auto k = static_cast<std::size_t> (p);
                portScratch.push_back ({ canvasToScreen (input ? inletPos (box, p) : outletPos (box, p)),
                                         conn != nullptr && k < conn->size() && (*conn)[k] != 0,
                                         k < mods.size() && mods[k] });
            }
        };
        ports (true);
        ports (false);
        const auto inputs = static_cast<std::size_t> (std::max (0, box.numInputs));
        const BoxPorts bp { std::span<const BoxPorts::Port> (portScratch.data(), inputs),
                            std::span<const BoxPorts::Port> (portScratch.data() + inputs, portScratch.size() - inputs) };
        const bool awaiting = ! awaitingKey.empty() && box.id == awaitingKey;
        const BoxPaintState state { box, boxScreenBounds (box), selection.count (box.id) != 0, marked.count (box.id) != 0, awaiting, &bp };
        r.paintBox (frame, state);
        r.paintPorts (frame, state, bp);
        paintBiomeLabel (g, box, colours);
        if (box.key != 0 || awaiting)
        {
            const float size = 14.0f * zoom;
            const yup::Rectangle<float> cap { state.bounds.getX() - size - 3.0f * zoom, state.bounds.getCenterY() - size * 0.5f, size, size };
            r.paintKeyCap (frame, KeyCapState { state, cap, awaiting ? '?' : box.key });
        }
        if (paintBoxExtras)
            paintBoxExtras (g, box, state.bounds);
    }

    // 5. Flash foregrounds, 6. drag, wire, band, port and preview feedback, 7. the tooltip
    if (solidFlashes)
        paintSolidFlashes (g);
    else
        paintFlashes (g);
    OverlayState overlay;
    const int traced = selectedCord >= 0 ? selectedCord : tracedCord;
    if (traced >= 0 && static_cast<std::size_t> (traced) < geometry.runs().size() && geometry.runs()[static_cast<std::size_t> (traced)].length > 0.0f)
    {
        const auto& run = geometry.runs()[static_cast<std::size_t> (traced)];
        overlay.tracedEnds = OverlayState::Wire { frame.project (run.a), frame.project (run.b) };
    }
    if (interaction == Interaction::idle && tipPort.has_value() && ! readOnlyMode && tipPort->box >= 0 && tipPort->box < static_cast<int> (boxes.size()))
        overlay.hoverPort = OverlayState::PortMark { portScreenPos (*tipPort), tipPort->isInput };
    if (interaction == Interaction::draggingWire)
    {
        overlay.wire = OverlayState::Wire { portScreenPos (wireFrom), lastScreen };
        overlay.wireSource = OverlayState::PortMark { portScreenPos (wireFrom), wireFrom.isInput };
        if (auto* router = routing(); router != nullptr && wireFrom.box >= 0 && wireFrom.box < static_cast<int> (boxes.size()))
        {
            // The route the cord would take, outlet to inlet whichever end it was dragged from: to
            // the port it would land on (its siblings' lanes counted), else to the pointer
            PendingWire pending;
            const auto end = [&] (const std::optional<PortHit>& hit, bool outlet, int& box, int& port, CordPoint& at)
            {
                if (hit.has_value() && hit->isInput != outlet)
                {
                    box = hit->box;
                    port = hit->port;
                    const auto& b = boxes[static_cast<std::size_t> (hit->box)];
                    const auto p = outlet ? outletPos (b, hit->port) : inletPos (b, hit->port);
                    at = { p.getX(), p.getY() };
                }
                else
                {
                    const auto p = screenToCanvas (lastScreen);
                    at = { p.getX(), p.getY() };
                }
            };
            const auto target = wireTarget.has_value() && wireAllowed (*wireTarget) ? wireTarget : std::nullopt;
            pending.draggingFromOutput = ! wireFrom.isInput;
            end (wireFrom.isInput ? target : std::optional<PortHit> (wireFrom), true, pending.fromBox, pending.fromPort, pending.fromPos);
            end (wireFrom.isInput ? std::optional<PortHit> (wireFrom) : target, false, pending.toBox, pending.toPort, pending.toPos);
            router->preview (geometry.boxes(), geometry.cords(), pending, wirePreview);
            if (! wirePreview.points.empty())
                overlay.wireRoute = &wirePreview;
        }
        if (wireTarget.has_value())
        {
            overlay.wireTarget = OverlayState::PortMark { portScreenPos (*wireTarget), wireTarget->isInput };
            overlay.validTarget = wireAllowed (*wireTarget);
        }
    }
    if (interaction == Interaction::rubberBand)
        overlay.rubberBand = yup::Rectangle<float> (std::min (downScreen.getX(), lastScreen.getX()), std::min (downScreen.getY(), lastScreen.getY()),
                                                    std::abs (lastScreen.getX() - downScreen.getX()), std::abs (lastScreen.getY() - downScreen.getY()));
    if (previewLabel.has_value())
    {
        overlay.preview = previewBounds();
        overlay.previewLabel = &*previewLabel;
    }
    r.paintOverlayFeedback (frame, overlay);
    paintTooltip (g);
}

} // namespace tubarig
