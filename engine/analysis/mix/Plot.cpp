// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine/analysis/mix/Plot.h"

#include <yup_core/yup_core.h>

#include <algorithm>
#include <array>
#include <cstdio>

namespace tubarig::mix
{
namespace
{
#include "engine/analysis/mix/PlotFont.inc"

// Colours (a dark sheet: AI clients and the app both show these on dark)
constexpr Rgb background { 22, 24, 29 }, panel { 28, 31, 38 }, grid { 52, 57, 68 }, axisText { 170, 176, 188 }, titleText { 225, 228, 235 };
constexpr Rgb accent { 240, 160, 64 }, second { 80, 184, 232 }, tubaCore { 240, 160, 64 }, tubaTransient { 160, 110, 50 };

constexpr int left = 64, right = 18, top = 34, bottom = 40;

std::string format (const char* f, double v)
{
    char buffer[64];
    std::snprintf (buffer, sizeof (buffer), f, v);
    return buffer;
}

std::string hzLabel (double hz)
{
    if (hz >= 1000.0)
        return format (std::fmod (hz, 1000.0) == 0.0 ? "%.0fk" : "%.1fk", hz / 1000.0);
    return format ("%.0f", hz);
}

Rgb magma (double t)
{
    static constexpr std::array<Rgb, 9> stops { { { 0, 0, 4 }, { 28, 16, 68 }, { 79, 18, 123 }, { 129, 37, 129 }, { 181, 54, 122 }, { 229, 80, 100 }, { 251, 135, 97 }, { 254, 194, 135 }, { 252, 253, 191 } } };
    t = std::clamp (t, 0.0, 1.0) * static_cast<double> (stops.size() - 1);
    const auto i = std::min (stops.size() - 2, static_cast<std::size_t> (t));
    const double f = t - static_cast<double> (i);
    auto mix = [f] (std::uint8_t a, std::uint8_t b) { return static_cast<std::uint8_t> (std::lround (a + (b - a) * f)); };
    return { mix (stops[i].r, stops[i + 1].r), mix (stops[i].g, stops[i + 1].g), mix (stops[i].b, stops[i + 1].b) };
}

double niceStep (double range, int ticks)
{
    const double raw = range / std::max (1, ticks);
    const double mag = std::pow (10.0, std::floor (std::log10 (raw)));
    for (const double m : { 1.0, 2.0, 5.0, 10.0 })
        if (raw <= m * mag)
            return m * mag;
    return 10.0 * mag;
}

std::string timeLabel (double s)
{
    if (s >= 60.0)
        return format ("%.0f", std::floor (s / 60.0)) + ":" + format ("%02.0f", std::fmod (s, 60.0));
    return format (s == std::floor (s) ? "%.0fs" : "%.1fs", s);
}

/** The plot frame and a time axis along the bottom. */
void timeAxis (Canvas& c, int x0, int x1, int yBottom, double seconds)
{
    if (seconds <= 0.0)
        return;
    const double step = niceStep (seconds, 10);
    for (double t = 0.0; t <= seconds + 1.0e-9; t += step)
    {
        const double x = x0 + (x1 - x0) * t / seconds;
        c.line (x, yBottom, x, yBottom + 4, axisText);
        const auto label = timeLabel (t);
        c.text (static_cast<int> (x) - Canvas::textWidth (label) / 2, yBottom + 7, label, axisText);
    }
}

void barLines (Canvas& c, const Analysis& a, int x0, int x1, int y0, int y1)
{
    if (! std::isfinite (a.tempo.bpm) || a.tempo.bpm <= 0.0 || a.source.seconds <= 0.0)
        return;
    const double bar = 60.0 / a.tempo.bpm * a.tempo.beatsPerBar;
    const double bars = a.source.seconds / bar;
    const int every = bars <= 64.0 ? 1 : (bars <= 256.0 ? 4 : 16);
    for (int k = 0; k * bar <= a.source.seconds; k += every)
    {
        const double x = x0 + (x1 - x0) * k * bar / a.source.seconds;
        c.line (x, y0, x, y1, grid, 1.0, 0.6);
    }
}

std::string title (const Analysis& a, const char* what)
{
    std::string s = a.source.label + "  " + what + "   I " + format ("%.1f LUFS", a.loudness.integratedLufs) + "  LRA " + format ("%.1f LU", a.loudness.rangeLu)
                    + "  TP " + format ("%.1f dBTP", a.loudness.truePeakDbtp);
    if (std::isfinite (a.tempo.bpm))
        s += "  " + format ("%.1f BPM", a.tempo.bpm) + (a.tempo.source == "detected" ? " (detected)" : "");
    return s;
}

std::uint32_t crc32 (const std::uint8_t* data, std::size_t n, std::uint32_t crc = 0)
{
    static const auto table = []
    {
        std::array<std::uint32_t, 256> t {};
        for (std::uint32_t i = 0; i < 256; ++i)
        {
            std::uint32_t c = i;
            for (int k = 0; k < 8; ++k)
                c = (c & 1u) != 0 ? 0xedb88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
        return t;
    }();
    crc = ~crc;
    for (std::size_t i = 0; i < n; ++i)
        crc = table[(crc ^ data[i]) & 0xffu] ^ (crc >> 8);
    return ~crc;
}
} // namespace

//==============================================================================
Canvas::Canvas (int width, int height, Rgb bg) : w (width), h (height), pixels (static_cast<std::size_t> (width * height), bg) {}

Rgb Canvas::get (int x, int y) const noexcept { return pixels[static_cast<std::size_t> (y * w + x)]; }

void Canvas::blend (int x, int y, Rgb c, double alpha) noexcept
{
    if (x < 0 || y < 0 || x >= w || y >= h || alpha <= 0.0)
        return;
    auto& p = pixels[static_cast<std::size_t> (y * w + x)];
    alpha = std::min (1.0, alpha);
    auto mix = [alpha] (std::uint8_t a, std::uint8_t b) { return static_cast<std::uint8_t> (std::lround (a + (b - a) * alpha)); };
    p = { mix (p.r, c.r), mix (p.g, c.g), mix (p.b, c.b) };
}

void Canvas::fillRect (double x0, double y0, double x1, double y1, Rgb c, double alpha) noexcept
{
    if (x1 < x0)
        std::swap (x0, x1);
    if (y1 < y0)
        std::swap (y0, y1);
    for (int y = static_cast<int> (std::floor (y0)); y < static_cast<int> (std::ceil (y1)); ++y)
        for (int x = static_cast<int> (std::floor (x0)); x < static_cast<int> (std::ceil (x1)); ++x)
        {
            // Partial coverage at the edges
            const double cx = std::min (x1, x + 1.0) - std::max (x0, static_cast<double> (x));
            const double cy = std::min (y1, y + 1.0) - std::max (y0, static_cast<double> (y));
            blend (x, y, c, alpha * std::clamp (cx, 0.0, 1.0) * std::clamp (cy, 0.0, 1.0));
        }
}

void Canvas::line (double x0, double y0, double x1, double y1, Rgb c, double thickness, double alpha) noexcept
{
    const double r = thickness / 2.0;
    const int xa = static_cast<int> (std::floor (std::min (x0, x1) - r - 1)), xb = static_cast<int> (std::ceil (std::max (x0, x1) + r + 1));
    const int ya = static_cast<int> (std::floor (std::min (y0, y1) - r - 1)), yb = static_cast<int> (std::ceil (std::max (y0, y1) + r + 1));
    const double dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy;
    for (int y = std::max (0, ya); y <= std::min (h - 1, yb); ++y)
        for (int x = std::max (0, xa); x <= std::min (w - 1, xb); ++x)
        {
            const double px = x + 0.5 - x0, py = y + 0.5 - y0;
            const double t = len2 > 0.0 ? std::clamp ((px * dx + py * dy) / len2, 0.0, 1.0) : 0.0;
            const double ex = px - t * dx, ey = py - t * dy;
            const double d = std::sqrt (ex * ex + ey * ey);
            blend (x, y, c, alpha * std::clamp (r + 0.5 - d, 0.0, 1.0));
        }
}

int Canvas::textWidth (const std::string& s) noexcept { return static_cast<int> (s.size()) * plotFontCellW; }

int Canvas::text (int x, int y, const std::string& s, Rgb c) noexcept
{
    int cx = x;
    for (const char ch : s)
    {
        const int code = static_cast<unsigned char> (ch);
        if (code >= 32 && code <= 126)
        {
            const auto& glyph = plotFontGlyphs[code - 32];
            for (int gy = 0; gy < plotFontCellH; ++gy)
                for (int gx = 0; gx < plotFontCellW; ++gx)
                    blend (cx + gx, y + gy, c, glyph[gy * plotFontCellW + gx] / 255.0);
        }
        cx += plotFontCellW;
    }
    return cx - x;
}

std::vector<std::uint8_t> Canvas::encodePng() const
{
    // Rows with filter 0, deflated (zlib format) by yup_core
    yup::MemoryOutputStream compressed;
    {
        yup::GZIPCompressorOutputStream zip (compressed, 6);
        std::vector<std::uint8_t> row (static_cast<std::size_t> (1 + 3 * w));
        for (int y = 0; y < h; ++y)
        {
            row[0] = 0;
            for (int x = 0; x < w; ++x)
            {
                const auto& p = pixels[static_cast<std::size_t> (y * w + x)];
                row[static_cast<std::size_t> (1 + 3 * x)] = p.r;
                row[static_cast<std::size_t> (2 + 3 * x)] = p.g;
                row[static_cast<std::size_t> (3 + 3 * x)] = p.b;
            }
            zip.write (row.data(), row.size());
        }
        zip.flush();
    }

    std::vector<std::uint8_t> png { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n' };
    auto chunk = [&png] (const char* type, const std::uint8_t* data, std::size_t n)
    {
        const auto len = static_cast<std::uint32_t> (n);
        for (int s = 24; s >= 0; s -= 8)
            png.push_back (static_cast<std::uint8_t> (len >> s));
        const auto at = png.size();
        png.insert (png.end(), type, type + 4);
        png.insert (png.end(), data, data + n);
        const auto crc = crc32 (png.data() + at, n + 4);
        for (int s = 24; s >= 0; s -= 8)
            png.push_back (static_cast<std::uint8_t> (crc >> s));
    };
    std::uint8_t header[13] {};
    for (int i = 0; i < 4; ++i)
    {
        header[i] = static_cast<std::uint8_t> (static_cast<std::uint32_t> (w) >> (24 - 8 * i));
        header[4 + i] = static_cast<std::uint8_t> (static_cast<std::uint32_t> (h) >> (24 - 8 * i));
    }
    header[8] = 8;  // bit depth
    header[9] = 2;  // RGB
    chunk ("IHDR", header, sizeof (header));
    chunk ("IDAT", static_cast<const std::uint8_t*> (compressed.getData()), compressed.getDataSize());
    chunk ("IEND", nullptr, 0);
    return png;
}

bool Canvas::writePng (const std::string& path) const
{
    const auto bytes = encodePng();
    const yup::File file { yup::String (path) };
    file.deleteFile();
    return file.replaceWithData (bytes.data(), bytes.size());
}

//==============================================================================
Canvas drawSpectrogram (const Analysis& a)
{
    Canvas c (pictureWidth, pictureHeight, background);
    const int x0 = left, x1 = pictureWidth - right, y0 = top, y1 = pictureHeight - bottom;
    c.fillRect (x0, y0, x1, y1, panel);
    c.text (10, 9, title (a, "spectrogram"), titleText);

    const auto& frames = a.pictures.spectrogram;
    const double lo = a.pictures.rowLoHz, hi = a.pictures.rowHiHz;
    if (! frames.empty() && a.source.seconds > 0.0)
    {
        // Colour range: the loudest cells down 80 dB
        std::vector<float> sample;
        for (std::size_t f = 0; f < frames.size(); f += std::max<std::size_t> (1, frames.size() / 400))
            for (const float v : frames[f])
                if (v > -199.0f)
                    sample.push_back (v);
        std::sort (sample.begin(), sample.end());
        const double ceiling = sample.empty() ? 0.0 : static_cast<double> (sample[static_cast<std::size_t> (0.995 * static_cast<double> (sample.size() - 1))]);
        const double floorDb = ceiling - 80.0;
        const auto rows = frames.front().size();
        for (int x = x0; x < x1; ++x)
        {
            const double t0 = (x - x0) * a.source.seconds / (x1 - x0), t1 = (x + 1 - x0) * a.source.seconds / (x1 - x0);
            auto frameAt = [&] (double t) { return std::clamp ((t - a.pictures.firstFrameSeconds) / a.pictures.frameSeconds, 0.0, static_cast<double> (frames.size() - 1)); };
            const auto fa = static_cast<std::size_t> (std::lround (frameAt (t0)));
            const auto fb = std::max (fa, static_cast<std::size_t> (std::lround (frameAt (t1))) - (frameAt (t1) - frameAt (t0) >= 1.0 ? 1 : 0));
            for (int y = y0; y < y1; ++y)
            {
                const double hz = lo * std::pow (hi / lo, (y1 - y - 0.5) / (y1 - y0));
                const auto r = std::min (rows - 1, static_cast<std::size_t> (std::log (hz / lo) / std::log (hi / lo) * static_cast<double> (rows)));
                float v = -200.0f;
                for (auto f = fa; f <= fb && f < frames.size(); ++f)
                    v = std::max (v, frames[f][r]);
                c.blend (x, y, magma ((static_cast<double> (v) - floorDb) / (ceiling - floorDb)), 1.0);
            }
        }
        // dB scale note
        c.text (x1 - Canvas::textWidth ("0 dB = " + format ("%.0f dBFS", ceiling) + ", 80 dB range"), 9,
                "0 dB = " + format ("%.0f dBFS", ceiling) + ", 80 dB range", axisText);
    }

    // Frequency axis, and the tuba's range beside it
    for (const double hz : { 20.0, 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0, 20000.0 })
    {
        if (hz < lo || hz > hi * 1.001)
            continue;
        const double y = y1 - (y1 - y0) * std::log (hz / lo) / std::log (hi / lo);
        c.line (x0 - 4, y, x0, y, axisText);
        c.line (x0, y, x1, y, grid, 1.0, 0.35);
        const auto label = hzLabel (hz);
        c.text (x0 - 14 - Canvas::textWidth (label), static_cast<int> (y) - 8, label, axisText);
    }
    auto yOf = [&] (double hz) { return y1 - (y1 - y0) * std::log (std::clamp (hz, lo, hi) / lo) / std::log (hi / lo); };
    c.fillRect (x0 - 10, yOf (2000.0), x0 - 7, yOf (30.0), tubaCore);
    c.fillRect (x0 - 10, yOf (8000.0), x0 - 7, yOf (2000.0), tubaTransient);
    barLines (c, a, x0, x1, y0 - 4, y0);
    timeAxis (c, x0, x1, y1, a.source.seconds);
    return c;
}

Canvas drawSpectrum (const SpectrumSummary& mine, const std::vector<Band>& bands, const SpectrumSummary* other)
{
    Canvas c (pictureWidth, pictureHeight, background);
    const int x0 = left, x1 = pictureWidth - right, y0 = top, y1 = pictureHeight - bottom;
    c.fillRect (x0, y0, x1, y1, panel);
    const double flo = bands.front().loHz, fhi = bands.back().hiHz;
    auto xOf = [&] (double hz) { return x0 + (x1 - x0) * std::log (hz / flo) / std::log (fhi / flo); };

    // Relative to each one's integrated loudness (else to its loudest band)
    auto relative = [&] (const SpectrumSummary& s, const std::vector<double>& v)
    {
        double ref = s.integratedLufs;
        if (! std::isfinite (ref))
        {
            ref = -200.0;
            for (const double l : s.levelDb)
                if (std::isfinite (l))
                    ref = std::max (ref, l);
        }
        std::vector<double> out;
        for (const double x : v)
            out.push_back (x - ref);
        return out;
    };
    const auto level = relative (mine, mine.levelDb), p10 = relative (mine, mine.p10Db), p95 = relative (mine, mine.p95Db);
    const auto otherLevel = other != nullptr ? relative (*other, other->levelDb) : std::vector<double> {};

    double vmax = -1.0e9, vmin = 1.0e9;
    for (const auto* v : { &level, &p95, &otherLevel })
        for (const double x : *v)
            if (std::isfinite (x))
                vmax = std::max (vmax, x);
    for (const auto* v : { &level, &otherLevel })
        for (const double x : *v)
            if (std::isfinite (x))
                vmin = std::min (vmin, x);
    if (vmax < vmin)
        vmax = 0.0, vmin = -60.0;
    vmax = std::ceil ((vmax + 3.0) / 6.0) * 6.0;
    vmin = std::max (vmax - 90.0, std::floor ((vmin - 3.0) / 6.0) * 6.0);
    auto yOf = [&] (double v) { return y1 - (y1 - y0) * (std::clamp (v, vmin, vmax) - vmin) / (vmax - vmin); };

    // The tuba's range
    c.fillRect (xOf (30.0), y0, xOf (2000.0), y1, tubaCore, 0.08);
    c.fillRect (xOf (2000.0), y0, xOf (8000.0), y1, tubaCore, 0.04);
    c.text (static_cast<int> (xOf (30.0)) + 4, y1 - 20, "tuba 30 Hz - 2 kHz", tubaCore);
    c.text (static_cast<int> (xOf (2000.0)) + 4, y1 - 20, "transients", tubaTransient);

    // Grid
    for (double v = vmin; v <= vmax + 1.0e-9; v += 6.0)
    {
        c.line (x0, yOf (v), x1, yOf (v), grid, 1.0, 0.5);
        const auto label = format ("%+.0f", v);
        c.text (x0 - 8 - Canvas::textWidth (label), static_cast<int> (yOf (v)) - 8, label, axisText);
    }
    for (const double hz : { 31.5, 63.0, 125.0, 250.0, 500.0, 1000.0, 2000.0, 4000.0, 8000.0, 16000.0 })
    {
        c.line (xOf (hz), y0, xOf (hz), y1, grid, 1.0, 0.5);
        const auto label = hzLabel (hz);
        c.text (static_cast<int> (xOf (hz)) - Canvas::textWidth (label) / 2, y1 + 7, label, axisText);
    }

    // Mine: the 10th-95th percentile range per band, then the average
    for (std::size_t b = 0; b < bands.size() && b < level.size(); ++b)
        if (std::isfinite (p10[b]) && std::isfinite (p95[b]))
            c.fillRect (xOf (bands[b].loHz) + 1, yOf (p95[b]), xOf (bands[b].hiHz) - 1, yOf (p10[b]), accent, 0.18);
    auto curve = [&] (const std::vector<double>& v, Rgb colour)
    {
        double px = 0.0, py = 0.0;
        bool have = false;
        for (std::size_t b = 0; b < bands.size() && b < v.size(); ++b)
        {
            if (! std::isfinite (v[b]))
            {
                have = false;
                continue;
            }
            const double x = xOf (bands[b].centreHz), y = yOf (v[b]);
            if (have)
                c.line (px, py, x, y, colour, 2.5);
            c.fillRect (x - 2.5, y - 2.5, x + 2.5, y + 2.5, colour);
            px = x, py = y, have = true;
        }
    };
    if (other != nullptr)
        curve (otherLevel, second);
    curve (level, accent);

    // Title and legend
    c.text (10, 9, other != nullptr ? "average spectrum, 1/3 octave: dB re each one's integrated loudness" : "average spectrum, 1/3 octave: dB re integrated loudness (band: 10th-95th percentile)", titleText);
    auto legend = [&] (int row, const SpectrumSummary& s, Rgb colour)
    {
        const auto text = s.label + "  I " + format ("%.1f LUFS", s.integratedLufs) + "  tilt " + format ("%+.1f dB/oct", s.tiltDbPerOct);
        const int x = x1 - 12 - Canvas::textWidth (text);
        const int y = y0 + 10 + row * 20;
        c.fillRect (x - 22, y + 6, x - 8, y + 10, colour);
        c.text (x, y, text, titleText);
    };
    legend (0, mine, accent);
    if (other != nullptr)
        legend (1, *other, second);
    return c;
}

Canvas drawEnvelopes (const Analysis& a)
{
    Canvas c (pictureWidth, pictureHeight, background);
    const int x0 = left + 24, x1 = pictureWidth - right;
    c.text (10, 9, title (a, "envelopes"), titleText);
    const double seconds = a.source.seconds;
    if (seconds <= 0.0)
        return c;
    auto xOf = [&] (double t) { return x0 + (x1 - x0) * t / seconds; };

    // Loudness panel: momentary (thin) and short-term, the integrated level dashed
    const int ly0 = top, ly1 = 214;
    c.fillRect (x0, ly0, x1, ly1, panel);
    const auto& l = a.loudness;
    const double lmax = std::isfinite (l.momentaryMaxLufs) ? std::ceil ((l.momentaryMaxLufs + 3.0) / 6.0) * 6.0 : 0.0;
    const double lmin = lmax - 42.0;
    auto lyOf = [&] (double v) { return ly1 - (ly1 - ly0) * (std::clamp (v, lmin, lmax) - lmin) / (lmax - lmin); };
    for (double v = lmin; v <= lmax + 1.0e-9; v += 6.0)
    {
        c.line (x0, lyOf (v), x1, lyOf (v), grid, 1.0, 0.5);
        const auto label = format ("%.0f", v);
        c.text (x0 - 8 - Canvas::textWidth (label), static_cast<int> (lyOf (v)) - 8, label, axisText);
    }
    c.text (4, ly0 + 2, "LUFS", axisText);
    barLines (c, a, x0, x1, ly0, pictureHeight - bottom);
    auto plotLoudness = [&] (const std::vector<float>& v, double window, Rgb colour, double thickness, double alpha)
    {
        double px = 0.0, py = 0.0;
        bool have = false;
        for (std::size_t i = 0; i < v.size(); ++i)
        {
            if (! std::isfinite (v[i]))
            {
                have = false;
                continue;
            }
            const double x = xOf (static_cast<double> (i) * l.stepSeconds + window), y = lyOf (static_cast<double> (v[i]));
            if (have)
                c.line (px, py, x, y, colour, thickness, alpha);
            px = x, py = y, have = true;
        }
    };
    plotLoudness (l.momentary, 0.4, second, 1.0, 0.7);
    plotLoudness (l.shortTerm, 3.0, accent, 2.0, 1.0);
    if (std::isfinite (l.integratedLufs))
        for (double x = x0; x < x1; x += 12.0)
            c.line (x, lyOf (l.integratedLufs), std::min (x + 6.0, static_cast<double> (x1)), lyOf (l.integratedLufs), titleText, 1.5);
    c.text (x1 - 330, ly0 + 4, "short-term 3 s (orange), momentary (blue)", axisText);
    for (const double t : a.motion.transientTimes)
        c.line (xOf (t), ly1 - 6, xOf (t), ly1, titleText, 1.0, 0.8);

    // Band lanes: octave pairs
    struct Lane
    {
        const char* name;
        std::size_t first;
    };
    constexpr Lane lanes[] = { { "sub", 0 }, { "low", 2 }, { "mid", 4 }, { "high", 6 }, { "air", 8 } };
    const auto& env = a.pictures.bandEnvelopes;
    const int laneTop = ly1 + 12, laneH = (pictureHeight - bottom - laneTop) / 5;
    for (std::size_t li = 0; li < 5; ++li)
    {
        const int y0 = laneTop + static_cast<int> (li) * laneH + 2, y1 = laneTop + static_cast<int> (li + 1) * laneH - 2;
        c.fillRect (x0, y0, x1, y1, panel);
        const auto& lane = lanes[li];
        const auto lo = a.octaves[lane.first], hi = a.octaves[lane.first + 1];
        c.text (6, y0 + 2, lane.name, titleText);
        c.text (6, y0 + 18, hzLabel (lo.loHz) + "-", axisText);
        c.text (6, y0 + 32, hzLabel (std::min (hi.hiHz, a.source.sampleRate / 2.0)), axisText);
        if (env.size() <= lane.first + 1 || env[lane.first].empty())
            continue;
        std::vector<double> db (env[lane.first].size());
        for (std::size_t i = 0; i < db.size(); ++i)
            db[i] = 10.0 * std::log10 (std::pow (10.0, static_cast<double> (env[lane.first][i]) / 10.0) + std::pow (10.0, static_cast<double> (env[lane.first + 1][i]) / 10.0));
        std::vector<double> sorted = db;
        std::sort (sorted.begin(), sorted.end());
        const double ceiling = sorted[static_cast<std::size_t> (0.99 * static_cast<double> (sorted.size() - 1))] + 3.0;
        const double floorDb = ceiling - 48.0;
        c.text (x1 - 80, y0 + 2, format ("%.0f dB", ceiling - 3.0), axisText);
        auto yOf = [&] (double v) { return y1 - (y1 - y0) * (std::clamp (v, floorDb, ceiling) - floorDb) / (ceiling - floorDb); };
        for (int x = x0; x < x1; ++x)
        {
            const auto i0 = static_cast<std::size_t> ((x - x0) * seconds / (x1 - x0) / a.pictures.envelopeStep);
            const auto i1 = std::max (i0 + 1, static_cast<std::size_t> ((x + 1 - x0) * seconds / (x1 - x0) / a.pictures.envelopeStep));
            double vmin = 1.0e9, vmax = -1.0e9;
            for (auto i = i0; i < i1 && i < db.size(); ++i)
                vmin = std::min (vmin, db[i]), vmax = std::max (vmax, db[i]);
            if (vmax < vmin)
                continue;
            c.fillRect (x, yOf (vmax) - 0.75, x + 1, yOf (vmin) + 0.75, accent, 0.9);
            c.fillRect (x, yOf (vmin), x + 1, y1, accent, 0.15);
        }
    }
    timeAxis (c, x0, x1, pictureHeight - bottom, seconds);
    return c;
}

} // namespace tubarig::mix
