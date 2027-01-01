// SPDX-License-Identifier: GPL-2.0-or-later
// The rows of the Look and Palette blocks (PLAN_VFX §5): where a value comes from, and how it is drawn.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace tubarig
{

/** Random numbers that are the same on every computer (splitmix64), so a take's show is too. */
class DrawRandom
{
public:
    void seed (std::uint64_t s) noexcept { state = s; }
    std::uint64_t next() noexcept
    {
        std::uint64_t z = (state += 0x9e3779b97f4a7c15ull);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
        return z ^ (z >> 31);
    }
    /** 0 <= x < 1 */
    float unit() noexcept { return static_cast<float> (next() >> 40) / 16777216.0f; }
    /** 0 .. n - 1; 0 for n < 1 */
    int below (int n) noexcept { return n > 0 ? static_cast<int> (next() % static_cast<std::uint64_t> (n)) : 0; }

private:
    std::uint64_t state = 0;
};

/** What to draw from: one value ("0.5"), a range ("0.2..0.8"), or a list ("3, 5, 7"; "divisions*3, inward"
    has the first three times). A list never draws the same place twice running, so two entries alternate. */
struct DrawTerm
{
    std::vector<float> places;
    float low = 0.0f, high = 0.0f;
    bool range = false, whole = false;

    bool isFixed() const noexcept { return ! range && places.size() == 1; }
    /** last: the place drawn before, -1 at first; kept by the caller. */
    float draw (DrawRandom& random, int& last) const noexcept;
};

/** One row, written "<mode> <value>": "fixed 0.5", "change 0.2..0.8", "driven 0 > 1". */
struct DrawRow
{
    /** opposite (fade_out): minus what fade_in was drawn; look (a slot's pattern): whatever the Look has. Both take no value. */
    enum class Mode { fixed, look, opposite, perSong, everyChange, driven, mod1, mod2 };
    Mode mode = Mode::fixed;
    DrawTerm from, to;   // to: only for the modes a signal moves
    std::uint64_t text = 0;  // draw::textHash of it as written, to see when it was edited
    bool isMoved() const noexcept { return mode >= Mode::driven; }
};

/** What a row's value may be. */
struct DrawRowSpec
{
    const char* key;
    const char* modes;      // "fixed|song|..." (song: drawn for each song; change: each time its Look comes up)
    const char* standard;   // the row as it starts, "fixed 1"
    const char* fixedValue; // a value for each kind of mode, when the mode changes
    const char* drawn;
    const char* moved;
    bool whole = false;
    const char* names = ""; // "a|b|c": the values are these, by number
};

/** The Look's rows, in order, and the Palette's. */
enum LookRow { rowBrightness, rowRadius, rowWidth, rowCurve, rowDivisions, rowRotationSpeed, rowGradientSpeed, rowFadeIn, rowFadeOut, rowPeak, rowPattern, numLookRows };
enum PaletteRow { rowHue, rowHueSpan, rowVolume, rowVolumeSwing, rowSaturation, numPaletteRows };
const DrawRowSpec& lookRow (int row);
const DrawRowSpec& paletteRow (int row);
/** The Scenes block's slot_1_pattern ..., slot from 0. */
inline constexpr int numPatternRows = 4;
const DrawRowSpec& patternRow (int slot);
/** The row of a `row` setting, by its key; nullptr if none has it. */
const DrawRowSpec* drawRow (const std::string& key);

namespace draw
{
/** FNV-1a: a tick can compare it (a string it couldn't keep without allocating). Never 0. */
std::uint64_t textHash (const std::string& text) noexcept;

/** Returns an error ("" = ok). */
std::string parseTerm (const std::string& text, const DrawRowSpec& spec, DrawTerm& term);
std::string parseRow (const std::string& text, const DrawRowSpec& spec, DrawRow& row);

/** A row's two halves, for the settings panel. */
std::string modeOf (const std::string& row);
std::string valueOf (const std::string& row);
/** The row with another mode: its value stays if the new mode can use it, else becomes a usual one. */
std::string withMode (const std::string& row, const std::string& mode, const DrawRowSpec& spec);
} // namespace draw

} // namespace tubarig
