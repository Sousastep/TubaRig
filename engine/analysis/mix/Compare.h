// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// Comparing two mix analyses (PLAN_CAPTURE §4, 12e): the agent's `compare` tool and
// render_candidates' scores. Works on the analysis JSON (schema tubarig-mix-analysis v1), so it
// compares files written by any build.

#include <yup_core/yup_core.h>

#include <string>
#include <vector>

namespace tubarig::mix
{

/** The score's terms (PLAN_CAPTURE §4, the human's answer): a distance in dB, lower is better.
    A term that can't be measured on both sides is left out (and named in `skipped`). */
struct ScoreTerms
{
    double spectrum = 0.0;      // weighted RMS of Δrel_db over third-octave bands
    double tilt = 0.0;          // (|Δ tilt below 500 Hz| + |Δ tilt above|) × 2
    double bandDynamics = 0.0;  // weighted RMS of Δ(p95 − p10) × 0.5
    double loudnessRange = 0.0; // |ΔLRA| × 0.5
    double plr = 0.0;           // |ΔPLR| × 0.5
    double motion = 0.0;        // weighted RMS over octave bands × subdivisions of Δdepth_at_db × 0.5
    double tail = 0.0;          // |Δ tail at 300 ms| × 0.25, both sides with ≥ 5 note ends
    double width = 0.0;         // weighted RMS of Δwidth per octave × 6
    double total() const noexcept { return spectrum + tilt + bandDynamics + loudnessRange + plr + motion + tail + width; }
};

inline constexpr double tiltFactor = 2.0, bandDynamicsFactor = 0.5, loudnessRangeFactor = 0.5, plrFactor = 0.5,
                        motionFactor = 0.5, tailFactor = 0.25, widthFactor = 6.0;
inline constexpr int minNoteEndsForTail = 5;

struct Comparison
{
    ScoreTerms terms;
    double score = 0.0;
    std::vector<std::string> skipped;  // terms left out, and why
    std::vector<std::string> flags;    // e.g. "a is mono: width compares two speakers against one"
    yup::var details;                  // per-band deltas (b − a), loudness, dynamics, width, motion, texture
};

/** Compares a (yours: a take or a render) against b (usually the reference). Every delta is
    b − a: how far a would have to move to match b. */
Comparison compare (const yup::var& a, const yup::var& b);

/** Reads an analysis JSON file; a void var and `error` if it isn't one. */
yup::var readAnalysisJson (const std::string& path, std::string& error);

/** The comparison as JSON-ready var: score, terms, skipped, flags, details. */
yup::var toVar (const Comparison& c);

/** A spectrum overlay of the two analyses (each curve against its integrated loudness), 1200 × 600. */
bool writeOverlayPng (const std::string& aJson, const std::string& bJson, const std::string& pngPath, std::string& error);

} // namespace tubarig::mix
