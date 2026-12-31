// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "shared/RigSession.h"

#include <algorithm>
#include <vector>

/** Where scripts for the Script block are kept as files. A rig holds its own copy of the text. */
namespace tubarig::scriptfiles
{

/** The user's: Application Support/TubaRig/Scripts. */
inline yup::File ownFolder() { return RigSession::getPresetDirectory().getSiblingFile ("Scripts"); }

/** The examples: beside the factory presets, in the source tree until packaging. */
inline yup::File exampleFolder() { return RigSession::getFactoryDirectory().getSiblingFile ("scripts"); }

/** By name. */
inline std::vector<yup::File> list (const yup::File& folder)
{
    std::vector<yup::File> files;
    for (const auto& f : folder.findChildFiles (yup::File::findFiles, false, "*.ydsp"))
        files.push_back (f);
    std::sort (files.begin(), files.end(), [] (const auto& a, const auto& b) { return a.getFileName().compareIgnoreCase (b.getFileName()) < 0; });
    return files;
}

} // namespace tubarig::scriptfiles
