// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

namespace tubarig
{

/** The note lengths tempo-synced params and the Subdivision binding block choose from
    (PLAN_TEMPO §1.3). One table, so a param's `choices` index and the binding block's index
    mean the same length. Beat-relative entries are in quarter-note beats; bar-relative ones
    (4 bar, 2 bar, 1 bar) are in bars and scale with beatsPerBar. */
enum class SubdivisionFamily { straight, dotted, triplet, quintuplet };

struct Subdivision
{
    const char* name;
    double length;  // bars if barRelative, else quarter-note beats
    bool barRelative;
    SubdivisionFamily family;
};

inline constexpr Subdivision subdivisions[] = {
    { "4 bar", 4.0, true, SubdivisionFamily::straight },
    { "2 bar", 2.0, true, SubdivisionFamily::straight },
    { "1 bar", 1.0, true, SubdivisionFamily::straight },
    { "1/2", 2.0, false, SubdivisionFamily::straight },
    { "1/4", 1.0, false, SubdivisionFamily::straight },
    { "1/8", 0.5, false, SubdivisionFamily::straight },
    { "1/16", 0.25, false, SubdivisionFamily::straight },
    { "1/32", 0.125, false, SubdivisionFamily::straight },
    { "1/2.", 3.0, false, SubdivisionFamily::dotted },
    { "1/4.", 1.5, false, SubdivisionFamily::dotted },
    { "1/8.", 0.75, false, SubdivisionFamily::dotted },
    { "1/16.", 0.375, false, SubdivisionFamily::dotted },
    { "1/2T", 4.0 / 3.0, false, SubdivisionFamily::triplet },
    { "1/4T", 2.0 / 3.0, false, SubdivisionFamily::triplet },
    { "1/8T", 1.0 / 3.0, false, SubdivisionFamily::triplet },
    { "1/16T", 1.0 / 6.0, false, SubdivisionFamily::triplet },
    { "1/4Q", 4.0 / 5.0, false, SubdivisionFamily::quintuplet },
    { "1/8Q", 2.0 / 5.0, false, SubdivisionFamily::quintuplet },
    { "1/16Q", 1.0 / 5.0, false, SubdivisionFamily::quintuplet },
};

inline constexpr int numSubdivisions = static_cast<int> (sizeof (subdivisions) / sizeof (subdivisions[0]));
static_assert (numSubdivisions == 19);

/** Index of 1/4 (the default for synced params). */
inline constexpr int subdivQuarter = 4;

/** `ParamSpec::choices` for an integer param over the whole table (0..numSubdivisions - 1).
    Kept in step with the table by the Subdivision tests. */
inline constexpr const char* subdivisionChoices =
    "4 bar|2 bar|1 bar|1/2|1/4|1/8|1/16|1/32|1/2.|1/4.|1/8.|1/16.|1/2T|1/4T|1/8T|1/16T|1/4Q|1/8Q|1/16Q";

constexpr const char* subdivisionChoiceString() noexcept { return subdivisionChoices; }

constexpr int clampSubdivision (int index) noexcept
{
    return index < 0 ? 0 : (index >= numSubdivisions ? numSubdivisions - 1 : index);
}

/** Length in beats (an out-of-range index is clamped). */
constexpr double subdivisionBeats (int index, double beatsPerBar = 4.0) noexcept
{
    const auto& s = subdivisions[clampSubdivision (index)];
    return s.barRelative ? s.length * beatsPerBar : s.length;
}

constexpr double subdivisionSeconds (int index, double bpm, double beatsPerBar = 4.0) noexcept
{
    return bpm > 0.0 ? subdivisionBeats (index, beatsPerBar) * 60.0 / bpm : 0.0;
}

constexpr double subdivisionMs (int index, double bpm, double beatsPerBar = 4.0) noexcept
{
    return subdivisionSeconds (index, bpm, beatsPerBar) * 1000.0;
}

/** Repeats per second (an LFO rate). */
constexpr double subdivisionHz (int index, double bpm, double beatsPerBar = 4.0) noexcept
{
    return bpm / (60.0 * subdivisionBeats (index, beatsPerBar));
}

} // namespace tubarig
