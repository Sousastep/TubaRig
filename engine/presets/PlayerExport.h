// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/presets/Performance.h"

#include <string>
#include <vector>

/** "Export for player..." (PLAN_PI 13d): a folder the headless player can play on another computer.

        2026-12-22 17.05.09 SousaFX/
            performance.tubaperf.json   the rig, bindings, visuals, notes and tempo
            samples/kick1.wav ...       every sample the rig loads; a folder of them stays a folder (its WAV files)
            presets/Name.tubarig.json   the rigs its Graph Actions load, if any
            export.json                 { "name", "exported" (ms since 1970) }; written last

    Sample paths inside are relative to the file that names them (RigModel::resolveFiles), so
    the folder works wherever it is copied. Main thread. */
namespace tubarig::playerexport
{

struct Report
{
    yup::File folder;
    int samples = 0;                   // files copied
    std::vector<std::string> missing;  // samples and presets that couldn't be copied: the export is made without them
};

/** Makes a new folder in `parent`, named after the time and `performance.name`. On failure nothing is left behind.
    presetDirectory: where Graph Actions find their presets. */
yup::Result write (const Performance& performance, const yup::File& presetDirectory, const yup::File& parent, yup::Time now, Report& report);

/** The performance files that `path` stands for, best first: a file is itself; an export folder is its performance; any
    other folder is every export in it, the newest first by the time inside (a copy's file dates mean little).
    Half-made exports and names starting with a dot (a copy under way) are left out. */
std::vector<yup::File> candidates (const yup::File& path);

} // namespace tubarig::playerexport
