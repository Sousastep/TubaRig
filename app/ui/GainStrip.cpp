// SPDX-License-Identifier: GPL-2.0-or-later
#include "GainStrip.h"
#include "app/ui/TextDraw.h"
#include "app/ui/Theme.h"

#include "engine/graph/RigEdits.h"

#include <cmath>
#include <functional>
#include <map>

namespace tubarig
{

namespace
{
const yup::Color &ink = theme::colors.ink, &surface = theme::colors.surface, &faint = theme::colors.faint, &border = theme::colors.line,
                 &green = theme::colors.green, &yellow = theme::colors.meterYellow, &orange = theme::colors.meterOrange, &red = theme::colors.red;
constexpr float floorDb = -60.0f;
constexpr float narrowestSlot = 22.0f;  // the small strip: the diagonal names just clear each other

float toDb (float v) noexcept { return v > 1.0e-6f ? 20.0f * std::log10 (v) : -120.0f; }
std::string prop (const yup::DataTree& t, const yup::Identifier& p) { return t.getProperty (p).toString().toStdString(); }
} // namespace

GainStrip::GainStrip (RigSession& s, MeterBank& m)
    : session (s)
    , meters (m)
{
}

std::set<std::string> GainStrip::mainPath (const RigModel& model)
{
    std::map<std::string, std::string> types;
    std::multimap<std::string, std::string> preds;
    const auto& tree = model.getTree();
    for (int i = 0; i < tree.getNumChildren(); ++i)
        if (const auto c = tree.getChild (i); c.getType() == ids::Node)
            types[prop (c, ids::id)] = prop (c, ids::type);
    for (const auto& c : edits::cords (model))
        preds.emplace (prop (c, ids::to), prop (c, ids::from));

    // Longest chain from an Input to each block (memoised; the rig is acyclic)
    std::map<std::string, std::pair<int, std::string>> best;  // id -> (length, previous)
    std::function<int (const std::string&, int)> length = [&] (const std::string& id, int depth) -> int
    {
        if (const auto it = best.find (id); it != best.end())
            return it->second.first;
        if (depth > 1000)
            return -1;
        std::pair<int, std::string> b { types[id] == "Input" ? 1 : -1, {} };
        const auto [from, to] = preds.equal_range (id);
        for (auto it = from; it != to; ++it)
            if (const int l = length (it->second, depth + 1); l > 0 && l + 1 > b.first)
                b = { l + 1, it->second };
        best[id] = b;
        return b.first;
    };

    std::string end;
    int longest = 0;
    for (const auto& [id, type] : types)
        if (type == "Output" && length (id, 0) > longest)
            longest = best[id].first, end = id;

    std::set<std::string> result;
    for (auto id = end; ! id.empty(); id = best[id].second)
        result.insert (id);
    return result;
}

std::set<std::string> GainStrip::endBlocks (const RigModel& model)
{
    std::set<std::string> result;
    const auto& tree = model.getTree();
    for (int i = 0; i < tree.getNumChildren(); ++i)
        if (const auto c = tree.getChild (i); c.getType() == ids::Node)
            if (const auto type = prop (c, ids::type); type == "Input" || type == "Output")
                result.insert (prop (c, ids::id));
    return result;
}

void GainStrip::setWide (bool isWide)
{
    if (wide == isWide)
        return;
    wide = isWide;
    pathRevision = -1;
    scroll = 0.0f;
    repaint();
}

yup::Rectangle<float> GainStrip::toggleBounds() const
{
    return { getWidth() - 74.0f, 6.0f, 64.0f, 16.0f };
}

void GainStrip::paint (yup::Graphics& g)
{
    if (session.getRevision() != pathRevision)
    {
        path = wide ? mainPath (session.getModel()) : endBlocks (session.getModel());
        pathRevision = session.getRevision();
    }

    g.setFillColor (surface);
    g.fillAll();
    g.setStrokeColor (border);
    g.setStrokeWidth (1.0f);
    g.strokeLine (0.0f, 0.5f, getWidth(), 0.5f);

    const auto font = yup::ApplicationTheme::getGlobalTheme()->getDefaultMonospaceFont().withHeight (10.0f);
    g.setFillColor (ink);
    g.fillFittedText ("gain strip", font.withHeight (12.0f), { 10.0f, 6.0f, 120.0f, 16.0f }, yup::Justification::centerLeft);
    const auto tb = toggleBounds();
    g.strokeRect (tb);
    g.fillFittedText (showAll ? "all" : "main", font, tb, yup::Justification::center);

    std::vector<std::pair<std::string, const MeterBank::Meter*>> shown;
    for (const auto& id : meters.getOrder())
        if (showAll || (wide && path.empty()) || path.count (id) != 0)
            if (const auto* m = meters.find (id))
                shown.emplace_back (id, m);
    if (shown.empty())
    {
        maxScroll = scroll = 0.0f;
        return;
    }

    // Labels run diagonally (45 degrees, reading up to the right, ending under their meter), so
    // long block ids show whole instead of wrapping in a narrow slot. The label area is as tall as
    // the longest one needs (capped); the first meters move right so their labels fit on the left.
    constexpr float diag = 0.70710678f, maxLabelArea = 90.0f;
    const float lineH = text::lineHeight (font);
    std::vector<yup::String> labels;
    std::vector<float> widths;
    float longest = 0.0f;
    for (const auto& [id, m] : shown)
    {
        const auto name = edits::nameOf (session.getModel(), id);
        labels.push_back (yup::String (name.empty() ? id : name));
        widths.push_back (text::width (labels.back(), font));
        longest = std::max (longest, widths.back());
    }
    const float labelArea = std::min (maxLabelArea, longest * diag + lineH * diag) + 4.0f;
    const float top = 34.0f;
    const float bottom = getHeight() - labelArea - 6.0f;
    float left = 10.0f, slot = 48.0f;
    for (int pass = 0; pass < 3; ++pass)  // the pad depends on the slot width, and back
    {
        slot = std::min (48.0f, (getWidth() - 10.0f - left) / static_cast<float> (shown.size()));
        if (! wide)
            slot = std::max (slot, narrowestSlot);
        float need = 10.0f;
        for (std::size_t i = 0; i < shown.size(); ++i)
            need = std::max (need, std::min (widths[i], (labelArea - 4.0f) / diag) * diag + lineH * 0.5f + 2.0f - slot * (static_cast<float> (i) + 0.5f));
        left = std::min (need, getWidth() * 0.5f);
    }
    // What doesn't fit scrolls (never in Perform: there the slots shrink)
    const float content = left + slot * static_cast<float> (shown.size()) + 10.0f;
    maxScroll = wide ? 0.0f : std::max (0.0f, content - getWidth());
    scroll = std::clamp (scroll, 0.0f, maxScroll);
    if (maxScroll > 0.0f)
    {
        const float track = getWidth() - 20.0f, thumb = std::max (24.0f, track * getWidth() / content);
        g.setFillColor (faint);
        g.fillRect (10.0f, getHeight() - 5.0f, track, 3.0f);
        g.setFillColor (theme::colors.grey);
        g.fillRect (10.0f + (track - thumb) * scroll / maxScroll, getHeight() - 5.0f, thumb, 3.0f);
    }

    const float labelY = bottom + 6.0f;
    const float barW = std::min (12.0f, slot * 0.5f);
    const auto yOf = [&] (float db) { return bottom - (bottom - top) * std::clamp ((db - floorDb) / -floorDb, 0.0f, 1.0f); };

    for (std::size_t i = 0; i < shown.size(); ++i)
    {
        const auto* m = shown[i].second;
        const float cx = left + slot * (static_cast<float> (i) + 0.5f) - scroll;
        if (cx < -slot || cx > getWidth() + labelArea)
            continue;  // scrolled out, name and all
        const float x = cx - barW * 0.5f;

        // Zone backdrop, then the RMS bar coloured by zone, then the peak-hold tick
        g.setFillColor (faint);
        g.fillRect (x, top, barW, bottom - top);
        if (m->modulator)
        {
            // A modulator isn't audio: its current 0..1 value, linear, in one solid mod colour
            // (as its box meter), with no zones, hold or clip box
            const float h = (bottom - top) * std::clamp (m->outPeak, 0.0f, 1.0f);
            g.setFillColor (theme::colors.mod);
            g.fillRect (x, bottom - h, barW, h);
            g.setStrokeColor (theme::colors.mod);
            g.strokeRect (x, top, barW, bottom - top);
        }
        else
        {
            const float rmsDb = toDb (m->levelRms);
            const std::pair<float, yup::Color> zones[] = { { -18.0f, green }, { -6.0f, yellow }, { -1.0f, orange }, { 0.0f, red } };
            float lo = floorDb;
            for (const auto& [hi, color] : zones)
            {
                const float to = std::min (hi, rmsDb);
                if (to > lo)
                {
                    g.setFillColor (color);
                    g.fillRect (x, yOf (to), barW, yOf (lo) - yOf (to));
                }
                lo = hi;
            }
            if (m->levelHold > 1.0e-4f)
            {
                g.setStrokeColor (ink);
                g.strokeLine (x - 1.0f, yOf (toDb (m->levelHold)), x + barW + 1.0f, yOf (toDb (m->levelHold)));
            }
            g.setStrokeColor (border);
            g.strokeRect (x, top, barW, bottom - top);
            if (m->clipped)
            {
                g.setFillColor (red);
                g.fillRect (x, top - 7.0f, barW, 5.0f);
                if (theme::differentiateWithoutColor())
                {
                    g.setStrokeColor (ink);
                    g.strokeRect (x - 0.5f, top - 7.5f, barW + 1.0f, 6.0f);
                    g.setFillColor (ink);
                    g.fillFittedText ("!", font.withHeight (9.0f), { x - 2.0f, top - 17.0f, barW + 4.0f, 10.0f }, yup::Justification::center);
                }
            }
        }

        {
            const auto saved = g.saveState();
            g.addTransform (yup::AffineTransform::rotation (-0.78539816f, cx, labelY));
            g.setFillColor (ink);
            const float w = std::min (widths[i], (labelArea - 4.0f) / diag) + 2.0f;
            text::fillLine (g, labels[i], font, { cx - w, labelY - lineH * 0.5f, w, lineH }, yup::Justification::centerRight);
        }
    }
}

bool GainStrip::mouseWheel (const yup::MouseEvent&, const yup::MouseWheelData& wheel)
{
    if (maxScroll <= 0.0f)
        return false;
    // Sideways as the canvas does; a plain wheel, which has no sideways, scrolls too
    const float by = std::abs (wheel.getDeltaX()) > std::abs (wheel.getDeltaY()) ? wheel.getDeltaX() : -wheel.getDeltaY();
    scroll = std::clamp (scroll + by * 20.0f, 0.0f, maxScroll);
    repaint();
    return true;
}

void GainStrip::mouseDown (const yup::MouseEvent& e)
{
    if (toggleBounds().contains (e.getPosition()))
        showAll = ! showAll;
    else
        meters.clearLatches();
    repaint();
}

} // namespace tubarig
