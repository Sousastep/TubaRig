// SPDX-License-Identifier: GPL-2.0-or-later
#include "DrawRow.h"

#include "engine/visuals/BellState.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace tubarig
{

namespace
{
constexpr const char* allModes = "fixed|song|change|driven|mod_1|mod_2";
constexpr const char* fadeOutModes = "fixed|song|change|opposite|driven|mod_1|mod_2";
constexpr const char* patternModes = "look|fixed|song|change";
constexpr const char* drawModes = "fixed|song|change";
constexpr const char* paletteModes = "fixed|random";

constexpr DrawRowSpec lookRows[numLookRows] = {
    { "brightness", allModes, "fixed 1", "1", "0.5..1", "0.1 > 1" },
    { "radius", allModes, "driven 0 > 1", "1", "0.5..1", "0 > 1" },
    { "width", allModes, "fixed 0.5", "0.5", "0.5..1", "0 > 1" },
    { "curve", allModes, "fixed 0", "0", "-0.6..0.6", "0 > -0.4, 0.4" },
    { "divisions", allModes, "fixed 3", "3", "1..6", "1 > 6", true },
    { "rotation_speed", allModes, "fixed 0.5", "0.5", "0.77, 0.83, 0.91, 1.11, 1.25, 1.43", "0 > 1" },
    { "gradient_speed", allModes, "fixed 1", "1", "-0.67, -0.5, -0.33, -0.25, 0.25, 0.33, 0.5, 0.67", "0 > 2" },
    { "fade_in", allModes, "fixed 1", "1", "0, 1", "0 > 1" },
    { "fade_out", fadeOutModes, "fixed 1", "1", "0, 1", "0 > 1" },
    { "peak", allModes, "fixed 0.5", "0.5", "0.02..0.97", "0 > 1" },
    { "pattern", drawModes, "fixed divisions", "divisions", "divisions*3, outward*3, inward, clockwise, counterclockwise", "", true, bellPatterns },
};

#define TUBARIG_PATTERN_ROW(key) { key, patternModes, "look", "divisions", "divisions, outward, inward, clockwise, counterclockwise, north, north_east, east, south_east, south, south_west, west, north_west", "", true, bellPatterns }
constexpr DrawRowSpec patternRows[numPatternRows] = { TUBARIG_PATTERN_ROW ("slot_1_pattern"), TUBARIG_PATTERN_ROW ("slot_2_pattern"),
                                                      TUBARIG_PATTERN_ROW ("slot_3_pattern"), TUBARIG_PATTERN_ROW ("slot_4_pattern") };
#undef TUBARIG_PATTERN_ROW

constexpr DrawRowSpec paletteRows[numPaletteRows] = {
    { "hue", paletteModes, "random 0..1", "0", "0..1", "" },
    { "hue_span", paletteModes, "random 0.08..0.78", "1", "0.08..0.78", "" },
    { "volume", paletteModes, "fixed 0.78", "0.78", "0.6..0.9", "" },
    { "volume_swing", paletteModes, "random 0.04..0.39", "0.2", "0.04..0.39", "" },
    { "saturation", paletteModes, "random 0.39..1", "0.94", "0.39..1", "" },
};

std::string trim (const std::string& s)
{
    const auto a = s.find_first_not_of (" \t"), b = s.find_last_not_of (" \t");
    return a == std::string::npos ? std::string() : s.substr (a, b - a + 1);
}

std::vector<std::string> split (const std::string& s, char at)
{
    std::vector<std::string> v;
    std::size_t from = 0;
    for (auto to = s.find (at); to != std::string::npos; from = to + 1, to = s.find (at, from))
        v.push_back (s.substr (from, to - from));
    v.push_back (s.substr (from));
    return v;
}

bool readNumber (const std::string& text, const DrawRowSpec& spec, float& value)
{
    const auto t = trim (text);
    if (*spec.names != 0)
    {
        const auto names = split (spec.names, '|');
        const auto it = std::find (names.begin(), names.end(), t);
        value = static_cast<float> (it - names.begin());
        return it != names.end();
    }
    if (t.empty())
        return false;
    char* end = nullptr;
    value = std::strtof (t.c_str(), &end);
    if (spec.whole)
        value = std::round (value);
    return *end == 0 && std::isfinite (value);
}
} // namespace

const DrawRowSpec& lookRow (int row) { return lookRows[std::clamp (row, 0, numLookRows - 1)]; }
const DrawRowSpec& paletteRow (int row) { return paletteRows[std::clamp (row, 0, numPaletteRows - 1)]; }

const DrawRowSpec& patternRow (int slot) { return patternRows[std::clamp (slot, 0, numPatternRows - 1)]; }

const DrawRowSpec* drawRow (const std::string& key)
{
    for (const auto& row : lookRows)
        if (key == row.key)
            return &row;
    for (const auto& row : paletteRows)
        if (key == row.key)
            return &row;
    for (const auto& row : patternRows)
        if (key == row.key)
            return &row;
    return nullptr;
}

float DrawTerm::draw (DrawRandom& random, int& last) const noexcept
{
    if (range)
    {
        last = -1;
        if (whole)
            return low + static_cast<float> (random.below (static_cast<int> (high - low) + 1));
        return low + (high - low) * random.unit();
    }
    const int n = static_cast<int> (places.size());
    if (n == 0)
        return 0.0f;
    int place = 0;
    if (n > 1 && last >= 0 && last < n)
    {
        place = random.below (n - 1);
        place += place >= last ? 1 : 0;
    }
    else
    {
        place = random.below (n);
    }
    last = place;
    return places[static_cast<std::size_t> (place)];
}

namespace draw
{

std::uint64_t textHash (const std::string& text) noexcept
{
    std::uint64_t h = 0xcbf29ce484222325ull;
    for (const char ch : text)
        h = (h ^ static_cast<unsigned char> (ch)) * 0x100000001b3ull;
    return h != 0 ? h : 1;
}

std::string parseTerm (const std::string& text, const DrawRowSpec& spec, DrawTerm& term)
{
    term = {};
    term.whole = spec.whole;
    if (const auto dots = text.find (".."); dots != std::string::npos && *spec.names == 0)
    {
        if (! readNumber (text.substr (0, dots), spec, term.low) || ! readNumber (text.substr (dots + 2), spec, term.high))
            return "'" + trim (text) + "' isn't a range like 0.2..0.8";
        if (term.low > term.high)
            std::swap (term.low, term.high);
        term.range = true;
        return {};
    }
    auto list = text;
    std::replace (list.begin(), list.end(), '|', ',');
    for (const auto& item : split (list, ','))
    {
        const auto star = item.find ('*');
        const int times = star == std::string::npos ? 1 : std::atoi (item.substr (star + 1).c_str());
        float value = 0.0f;
        if (! readNumber (item.substr (0, star), spec, value) || times < 1 || times > 100)
            return "'" + trim (item) + (*spec.names != 0 ? "' isn't one of its names" : "' isn't a number");
        term.places.insert (term.places.end(), static_cast<std::size_t> (times), value);
    }
    return {};
}

std::string modeOf (const std::string& row)
{
    const auto t = trim (row);
    return t.substr (0, t.find (' '));
}

std::string valueOf (const std::string& row)
{
    const auto t = trim (row);
    const auto space = t.find (' ');
    return space == std::string::npos ? std::string() : trim (t.substr (space));
}

std::string parseRow (const std::string& text, const DrawRowSpec& spec, DrawRow& row)
{
    row = {};
    row.text = textHash (text);
    const auto fail = [&] (const std::string& why) { return std::string (spec.key) + ": " + why; };
    const auto mode = modeOf (text), value = valueOf (text);
    const auto modes = split (spec.modes, '|');
    if (std::find (modes.begin(), modes.end(), mode) == modes.end())
        return fail ("'" + mode + "' isn't one of its modes");
    row.mode = mode == "fixed" ? DrawRow::Mode::fixed : mode == "song" ? DrawRow::Mode::perSong : mode == "driven" ? DrawRow::Mode::driven
             : mode == "opposite" ? DrawRow::Mode::opposite : mode == "look" ? DrawRow::Mode::look : mode == "mod_1" ? DrawRow::Mode::mod1 : mode == "mod_2" ? DrawRow::Mode::mod2 : DrawRow::Mode::everyChange;
    if (row.mode == DrawRow::Mode::opposite || row.mode == DrawRow::Mode::look)
        return {};
    const auto arrow = value.find ('>');
    if (row.isMoved() != (arrow != std::string::npos))
        return fail (row.isMoved() ? mode + " needs two values, like 0 > 1" : mode + " doesn't take 'from > to'");
    if (auto e = parseTerm (value.substr (0, arrow), spec, row.from); ! e.empty())
        return fail (e);
    if (row.isMoved())
        if (auto e = parseTerm (value.substr (arrow + 1), spec, row.to); ! e.empty())
            return fail (e);
    if (row.mode == DrawRow::Mode::fixed && ! row.from.isFixed())
        return fail ("fixed takes one value (song and change draw from a range or list)");
    return {};
}

std::string withMode (const std::string& row, const std::string& mode, const DrawRowSpec& spec)
{
    if (mode == "opposite" || mode == "look")
        return mode;
    DrawRow parsed;
    const auto kept = mode + " " + valueOf (row);
    if (parseRow (kept, spec, parsed).empty() && (parsed.isMoved() || (parsed.mode == DrawRow::Mode::fixed) == parsed.from.isFixed()))
        return kept;
    const bool moved = mode == "driven" || mode == "mod_1" || mode == "mod_2";
    return mode + " " + (moved ? spec.moved : mode == "fixed" ? spec.fixedValue : spec.drawn);
}

} // namespace draw

} // namespace tubarig
