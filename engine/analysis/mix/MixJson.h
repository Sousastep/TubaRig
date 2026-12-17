// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/analysis/mix/MixAnalysis.h"

#include <optional>
#include <string>

/** The analysis as JSON (schema "tubarig-mix-analysis", version 1). The field meanings are
    MixAnalysis.h's comments; the JSON names are those fields in snake_case:

    { "schema", "version",
      "source":   { kind, path, label, from_s, to_s, seconds, sample_rate, channels, file_channels,
                    first_channel, pitch_source },
      "tempo":    { bpm, source, confidence, beats_per_bar },
      "bands":    { third_octave: [ {name, centre_hz, lo_hz, hi_hz, tuba, weight, valid} x31 ],
                    octave: [ ... x10 ] },
      "loudness": { integrated_lufs, momentary_max_lufs, short_term_max_lufs, range_lu,
                    true_peak_dbtp, sample_peak_dbfs, rms_dbfs, crest_db, plr_db },
      "spectrum": { level_db, rel_db, p10_db, p95_db, dynamics_db (x31, by third-octave),
                    tilt_db_per_oct, tilt_low_db_per_oct, tilt_high_db_per_oct },
      "stereo":   { channels, width, correlation, side_to_mid_db,
                    bands: { width, correlation } (x10, by octave),
                    sub: { cutoff_hz, width, correlation, mono_loss_db } },
      "texture":  { flatness, flatness_db, peaks_per_octave, pitched_s, median_f0_hz,
                    sub_octave_db, upper_harmonics_db,
                    decay: { method, count, rt60_s, tail_300ms_db } },
      "motion":   { broadband: { peaks: [ {hz, beats, note, error_pct, depth_db} ], depth_at_db: {...} },
                    bands: [ { centre_hz, peaks, depth_at_db } x10 ],
                    transients: { count, per_second, per_beat } },
      "pictures": { spectrogram, spectrum, envelopes } }   // PNG paths beside the JSON

    Arrays by band are in the order of "bands"; a missing value is null. */
namespace tubarig::mix
{

std::string toJson (const Analysis& analysis);

/** What an overlay picture needs from another analysis (its JSON). */
struct SpectrumSummary
{
    std::string label;
    double integratedLufs = nan, tiltDbPerOct = nan;
    std::vector<double> levelDb, p10Db, p95Db;
};

std::optional<SpectrumSummary> readSpectrum (const std::string& jsonPath, std::string& error);
SpectrumSummary summarise (const Analysis& analysis);

} // namespace tubarig::mix
