// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/analysis/mix/MixJson.h"

#include <cstdint>
#include <string>
#include <vector>

/** The analysis pictures (PLAN_CAPTURE §4), drawn into a plain RGB buffer and written as PNG.
    The engine can't use yup_graphics (it pulls in the GPU renderer, Rive and HarfBuzz), so this
    has its own small rasteriser, a PNG encoder on yup_core's zlib, and text from PlotFont.inc
    (JetBrains Mono). Each picture is 1200 x 600. */
namespace tubarig::mix
{

struct Rgb
{
    std::uint8_t r = 0, g = 0, b = 0;
};

class Canvas
{
public:
    Canvas (int width, int height, Rgb background);

    int width() const noexcept { return w; }
    int height() const noexcept { return h; }
    Rgb get (int x, int y) const noexcept;

    void blend (int x, int y, Rgb c, double alpha) noexcept;
    void fillRect (double x0, double y0, double x1, double y1, Rgb c, double alpha = 1.0) noexcept;
    void line (double x0, double y0, double x1, double y1, Rgb c, double thickness = 1.0, double alpha = 1.0) noexcept;
    /** Text with its top-left corner at x, y; returns the width drawn. */
    int text (int x, int y, const std::string& s, Rgb c) noexcept;
    static int textWidth (const std::string& s) noexcept;

    std::vector<std::uint8_t> encodePng() const;
    bool writePng (const std::string& path) const;

private:
    int w, h;
    std::vector<Rgb> pixels;
};

constexpr int pictureWidth = 1200, pictureHeight = 600;

Canvas drawSpectrogram (const Analysis& a);
/** The third-octave spectrum, each curve relative to its integrated loudness; with `other`, an
    overlay of two analyses. */
Canvas drawSpectrum (const SpectrumSummary& mine, const std::vector<Band>& bands, const SpectrumSummary* other);
Canvas drawEnvelopes (const Analysis& a);

} // namespace tubarig::mix
