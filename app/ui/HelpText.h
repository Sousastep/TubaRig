// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/ui/TextDraw.h"
#include "app/ui/Theme.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

/** The hover help at the bottom of the Inspector and of the Bindings settings: a title, a dim
    detail, the text and a dim source, one under the other. */
struct HelpText
{
    yup::String title, detail, body, sources;

    /** Where its panel starts: at listBottom, or higher if the text needs more room, over the
        rows there, but never above `highest` (the end of what is pointed at). */
    float top (const yup::Font& font, yup::Rectangle<float> panel, float listBottom, float highest) const
    {
        const float width = panel.getWidth() - 2.0f * marginX;
        const auto lines = [&] (const yup::String& t) { return t.isEmpty() ? 0 : text::numLines (t, font, width); };
        const float needed = marginTop + marginBottom + 2.0f * gap + 1.0f
                           + static_cast<float> (1 + lines (detail) + lines (body) + lines (sources)) * text::lineHeight (font);
        return std::min (listBottom, std::max (highest, std::floor (panel.getBottom() - needed)));
    }

    /** The panel's background and its top line. */
    static void paintPanel (yup::Graphics& g, yup::Rectangle<float> panel, yup::Color background)
    {
        g.setFillColor (background);  // over any row that reaches into it
        g.fillRect (panel.withTrimmedLeft (1.0f));
        g.setStrokeColor (theme::colors.line);
        g.setStrokeWidth (1.0f);
        g.strokeLine (panel.getX(), panel.getY() + 0.5f, panel.getRight(), panel.getY() + 0.5f);
    }

    static yup::Rectangle<float> textArea (yup::Rectangle<float> panel)
    {
        return { panel.getX() + marginX, panel.getY() + marginTop, panel.getWidth() - 2.0f * marginX, panel.getHeight() - marginTop - marginBottom };
    }

    void paint (yup::Graphics& g, const yup::Font& font, yup::Rectangle<float> panel) const
    {
        auto area = textArea (panel);
        const float line = text::lineHeight (font);
        const auto paragraph = [&] (const yup::String& t, const yup::Color& color)
        {
            const int left = static_cast<int> (std::floor (area.getHeight() / line));
            if (t.isEmpty() || left <= 0)
                return;
            const int lines = std::min (text::numLines (t, font, area.getWidth()), left);
            g.setFillColor (color);
            text::fillLines (g, t, font, area.removeFromTop (static_cast<float> (lines) * line), yup::Justification::topLeft, lines);
        };
        g.setFillColor (theme::colors.ink);
        text::fillLine (g, title, font.withHeight (12.0f), area.removeFromTop (line), yup::Justification::topLeft);
        paragraph (detail, theme::colors.dim);
        area.removeFromTop (gap);
        paragraph (body, theme::colors.ink);
        area.removeFromTop (gap);
        paragraph (sources, theme::colors.dim);
    }

private:
    static constexpr float marginX = 10.0f, marginTop = 6.0f, marginBottom = 4.0f, gap = 4.0f;
};

} // namespace tubarig
