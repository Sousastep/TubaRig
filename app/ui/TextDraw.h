// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <yup_gui/yup_gui.h>

#include <algorithm>
#include <cmath>

namespace tubarig::text
{

/** Text drawing that never spills: Graphics::fillFittedText wraps at the rect's width and
    draws every line, even below the rect. These lay the text out top-aligned, place the shown
    lines by the justification's vertical part, and clip to the rect. */

inline yup::StyledText layout (const yup::String& s, const yup::Font& font, float width, yup::Justification j, bool wrap)
{
    yup::StyledText t;
    {
        auto m = t.startUpdate();
        m.setMaxSize ({ width, -1.0f });
        m.setWrap (wrap ? yup::StyledText::wrap : yup::StyledText::noWrap);
        m.setHorizontalAlign (yup::StyledText::toHorizontalAlign (j));
        m.setVerticalAlign (yup::StyledText::top);
        m.appendText (s, font);
    }
    return t;
}

/** The height of one line in this font. */
inline float lineHeight (const yup::Font& font)
{
    return layout ("Mg", font, -1.0f, yup::Justification::topLeft, false).getComputedTextBounds().getHeight();
}

/** The width of the text on one line. */
inline float width (const yup::String& s, const yup::Font& font)
{
    return layout (s, font, -1.0f, yup::Justification::topLeft, false).getComputedTextBounds().getWidth();
}

/** How many lines the text wraps to at this width. */
inline int numLines (const yup::String& s, const yup::Font& font, float width)
{
    const float h = layout (s, font, width, yup::Justification::topLeft, true).getComputedTextBounds().getHeight();
    return std::max (1, static_cast<int> (std::lround (h / std::max (1.0f, lineHeight (font)))));
}

/** Draws at most maxLines lines (wrapping at the rect's width) and clips the rest; maxLines 1
    never wraps. The shown lines may be taller than the rect (they are centred on it then). */
inline void fillLines (yup::Graphics& g, const yup::String& s, const yup::Font& font, yup::Rectangle<float> r, yup::Justification j,
                       int maxLines)
{
    if (s.isEmpty() || r.getWidth() <= 0.0f)
        return;
    const auto t = layout (s, font, r.getWidth(), j, maxLines > 1);
    const float total = t.getComputedTextBounds().getHeight();
    const float shown = std::min (total, static_cast<float> (maxLines) * lineHeight (font));
    float y = r.getY() + (r.getHeight() - shown) * 0.5f;
    if (j.testFlags (yup::Justification::top))
        y = r.getY();
    else if (j.testFlags (yup::Justification::bottom))
        y = r.getBottom() - shown;

    const auto saved = g.saveState();
    g.setClipPath (yup::Rectangle<float> (r.getX(), y, r.getWidth(), shown));
    g.fillFittedText (t, { r.getX(), y, r.getWidth(), total });
}

/** One line, clipped at the rect's edges. */
inline void fillLine (yup::Graphics& g, const yup::String& s, const yup::Font& font, yup::Rectangle<float> r, yup::Justification j)
{
    fillLines (g, s, font, r, j, 1);
}

} // namespace tubarig::text
