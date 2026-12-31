// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/canvas/CordGeometry.h"
#include "app/canvas/LivingEcology.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace tubarig
{

/** Cmd-click on a cord: scrolls a canvas along the cord to one of its ends. How far along it is
    goes from rest to the end critically damped. The place it has reached moves from under the
    click to the middle of the view, stays there, and ends where the end shall land. Corners are
    rounded (a mean over a stretch of the cord), so the view never turns at once.
    Screen px, except the route (canvas units). */
class CordGlide
{
public:
    static constexpr float corner = 150.0f;  // px of cord each way that the mean covers

    /** `route`: the whole cord as drawn, outlet first. It starts at its point nearest `click`. */
    CordGlide (std::vector<CordPoint> route, CordPoint click, bool towardOutlet, CordPoint offset, float zoom, CordPoint viewSize, CordPoint endLands)
        : middle { viewSize.x * 0.5f, viewSize.y * 0.5f }, landing (endLands)
    {
        if (towardOutlet)
            std::reverse (route.begin(), route.end());
        for (auto& p : route)
            p = { p.x * zoom, p.y * zoom };
        const CordPoint at { click.x - offset.x, click.y - offset.y };

        std::size_t next = route.size();
        float best = 0.0f;
        CordPoint nearest = route.empty() ? at : route.front();
        for (std::size_t i = 1; i < route.size(); ++i)
        {
            const auto a = route[i - 1], b = route[i];
            const float dx = b.x - a.x, dy = b.y - a.y, sq = dx * dx + dy * dy;
            const float t = sq > 0.0f ? std::clamp (((at.x - a.x) * dx + (at.y - a.y) * dy) / sq, 0.0f, 1.0f) : 0.0f;
            const CordPoint p { a.x + dx * t, a.y + dy * t };
            if (const float d = std::hypot (p.x - at.x, p.y - at.y); next == route.size() || d < best)
                best = d, next = i, nearest = p;
        }
        points.push_back ({ nearest, 0.0f });
        for (std::size_t i = next; i < route.size(); ++i)
            if (const float d = std::hypot (route[i].x - points.back().position.x, route[i].y - points.back().position.y); d > 0.0f)
                points.push_back ({ route[i], points.back().distance + d });

        first = { nearest.x + offset.x, nearest.y + offset.y };
        blend = std::max (1.0f, std::min (length(), std::max (200.0f, std::min (middle.x, middle.y))));
        // Longer cords take longer, but far from in proportion
        omega = std::clamp (8.0f * std::sqrt (800.0f / std::max (length(), 1.0f)), 3.0f, 8.0f);
    }

    /** On by `seconds`: the view's new offset. */
    CordPoint step (float seconds)
    {
        CordPoint v { speed, 0.0f };
        along = std::clamp (ecology::stepCriticallyDamped ({ along, 0.0f }, { length(), 0.0f }, v, omega, seconds).x, 0.0f, length());
        speed = v.x;
        if (length() - along < 0.25f && std::abs (speed) < 2.0f)
            along = length(), speed = 0.0f;
        return offsetNow();
    }

    bool finished() const noexcept { return along >= length(); }
    float length() const noexcept { return points.back().distance; }
    /** Where on the cord it is (canvas units times zoom), and where in the view that shows. */
    CordPoint place() const
    {
        const float reach = std::min ({ corner, along, length() - along });
        if (reach <= 0.0f)
            return at (along);
        constexpr int n = 24;
        CordPoint sum { 0.0f, 0.0f };
        for (int i = 0; i < n; ++i)
        {
            const auto p = at (along + reach * ((2.0f * static_cast<float> (i) + 1.0f) / static_cast<float> (n) - 1.0f));
            sum = { sum.x + p.x, sum.y + p.y };
        }
        return { sum.x / static_cast<float> (n), sum.y / static_cast<float> (n) };
    }
    CordPoint shownAt() const noexcept
    {
        const auto ease = [] (float t) { t = std::clamp (t, 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); };
        const float in = ease (along / blend), out = ease (1.0f - (length() - along) / blend);
        const CordPoint p { std::lerp (first.x, middle.x, in), std::lerp (first.y, middle.y, in) };
        return { std::lerp (p.x, landing.x, out), std::lerp (p.y, landing.y, out) };
    }

private:
    CordPoint offsetNow() const
    {
        const auto p = place(), s = shownAt();
        return { s.x - p.x, s.y - p.y };
    }
    CordPoint at (float distance) const
    {
        const auto it = std::lower_bound (points.begin(), points.end(), distance, [] (const RoutePoint& p, float d) { return p.distance < d; });
        if (it == points.begin())
            return points.front().position;
        if (it == points.end())
            return points.back().position;
        const auto& a = *(it - 1);
        const float t = (distance - a.distance) / (it->distance - a.distance);
        return { std::lerp (a.position.x, it->position.x, t), std::lerp (a.position.y, it->position.y, t) };
    }

    std::vector<RoutePoint> points;  // from the click to the end; px
    CordPoint middle, landing, first {};
    float blend = 1.0f, omega = 8.0f, along = 0.0f, speed = 0.0f;
};

} // namespace tubarig
