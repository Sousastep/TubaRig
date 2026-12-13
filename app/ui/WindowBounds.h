// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <yup_core/yup_core.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace tubarig::windowbounds
{

/** The main window's outer frame (title bar included), in screen points. Pure (yup_core only),
    so headless tests can check the persistence and the clamping. */
struct Bounds
{
    int x = 0, y = 0, w = 0, h = 0;

    bool operator== (const Bounds& o) const noexcept { return x == o.x && y == o.y && w == o.w && h == o.h; }
    bool isEmpty() const noexcept { return w <= 0 || h <= 0; }
    int right() const noexcept { return x + w; }
    int bottom() const noexcept { return y + h; }
};

/** Smaller than this, the toolbar and the editors don't fit. */
constexpr int minWidth = 640, minHeight = 400;

/** Default size for a first launch (centred by the caller). */
constexpr int defaultWidth = 1280, defaultHeight = 760;

/** The file in TubaRig's Application Support folder. */
inline const char* fileName() noexcept { return "window-bounds.json"; }

inline int overlapArea (const Bounds& a, const Bounds& b) noexcept
{
    const int w = std::min (a.right(), b.right()) - std::max (a.x, b.x);
    const int h = std::min (a.bottom(), b.bottom()) - std::max (a.y, b.y);
    return w > 0 && h > 0 ? w * h : 0;
}

/** Where a saved frame goes on the screens there are now (their work areas: menu bar and Dock
    left out; the first is the primary). The screen it overlaps most keeps it; if it overlaps
    none (a display unplugged since), it is centred on the primary. Its size is clamped to the
    minimum and to that screen, then it is moved fully onto the screen. Nothing if the saved
    frame is empty or there is no screen. */
inline std::optional<Bounds> fitToScreens (const Bounds& saved, const std::vector<Bounds>& workAreas)
{
    if (saved.isEmpty() || workAreas.empty())
        return std::nullopt;

    const Bounds* best = nullptr;
    int bestOverlap = 0;
    for (const auto& a : workAreas)
        if (! a.isEmpty())
            if (const int o = overlapArea (saved, a); o > bestOverlap)
                bestOverlap = o, best = &a;

    const bool lost = best == nullptr;  // on no screen: centre it on the primary
    if (lost)
    {
        const auto primary = std::find_if (workAreas.begin(), workAreas.end(), [] (const Bounds& a) { return ! a.isEmpty(); });
        if (primary == workAreas.end())
            return std::nullopt;
        best = &*primary;
    }

    const auto& a = *best;
    Bounds r = saved;
    r.w = std::clamp (r.w, std::min (minWidth, a.w), a.w);
    r.h = std::clamp (r.h, std::min (minHeight, a.h), a.h);
    if (lost)
    {
        r.x = a.x + (a.w - r.w) / 2;
        r.y = a.y + (a.h - r.h) / 2;
    }
    r.x = std::clamp (r.x, a.x, a.right() - r.w);
    r.y = std::clamp (r.y, a.y, a.bottom() - r.h);
    return r;
}

inline yup::String toJson (const Bounds& b)
{
    auto obj = std::make_unique<yup::DynamicObject>();
    obj->setProperty ("schemaVersion", 1);
    obj->setProperty ("x", b.x);
    obj->setProperty ("y", b.y);
    obj->setProperty ("width", b.w);
    obj->setProperty ("height", b.h);
    return yup::JSON::toString (yup::var (obj.release()), false);
}

/** Nothing if the text isn't a bounds object with all four numbers. */
inline std::optional<Bounds> fromJson (const yup::String& text)
{
    const auto parsed = yup::JSON::parse (text);
    const auto* obj = parsed.getDynamicObject();
    if (obj == nullptr)
        return std::nullopt;
    for (const char* key : { "x", "y", "width", "height" })
        if (! obj->hasProperty (key) || ! (obj->getProperty (key).isInt() || obj->getProperty (key).isInt64() || obj->getProperty (key).isDouble()))
            return std::nullopt;
    const auto num = [obj] (const char* key) { return static_cast<int> (std::lround (static_cast<double> (obj->getProperty (key)))); };
    Bounds b { num ("x"), num ("y"), num ("width"), num ("height") };
    if (b.isEmpty())
        return std::nullopt;
    return b;
}

inline std::optional<Bounds> load (const yup::File& settingsDir)
{
    const auto file = settingsDir.getChildFile (fileName());
    return file.existsAsFile() ? fromJson (file.loadFileAsString()) : std::nullopt;
}

inline void save (const yup::File& settingsDir, const Bounds& b)
{
    settingsDir.createDirectory();
    settingsDir.getChildFile (fileName()).replaceWithText (toJson (b));
}

} // namespace tubarig::windowbounds
