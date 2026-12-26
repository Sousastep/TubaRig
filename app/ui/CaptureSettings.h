// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <yup_core/yup_core.h>

#include <memory>

namespace tubarig::capturesettings
{

/** Recording's settings, in capture.json (`dir` below is TubaRig's Application Support folder).
    Pure (yup_core only), so headless tests can check them. */
struct Settings
{
    bool recordHeard = true;
    yup::String takesFolder;  // absolute; empty: the default, "takes" in `dir`
};

inline yup::File file (const yup::File& dir) { return dir.getChildFile ("capture.json"); }
inline yup::File defaultTakesFolder (const yup::File& dir) { return dir.getChildFile ("takes"); }

inline Settings load (const yup::File& dir)
{
    Settings s;
    yup::var doc;
    if (! file (dir).existsAsFile() || yup::JSON::parse (file (dir).loadFileAsString(), doc).failed())
        return s;
    s.recordHeard = static_cast<bool> (doc.getProperty ("record_heard", true));
    const auto folder = doc.getProperty ("takes_folder", yup::var()).toString();
    if (yup::File::isAbsolutePath (folder))
        s.takesFolder = folder;
    return s;
}

inline bool save (const yup::File& dir, const Settings& s)
{
    auto o = std::make_unique<yup::DynamicObject>();
    o->setProperty ("record_heard", s.recordHeard);
    if (s.takesFolder.isNotEmpty())
        o->setProperty ("takes_folder", s.takesFolder);
    dir.createDirectory();
    return file (dir).replaceWithText (yup::JSON::toString (yup::var (o.release())));
}

inline yup::File takesFolder (const yup::File& dir)
{
    const auto s = load (dir);
    return s.takesFolder.isEmpty() ? defaultTakesFolder (dir) : yup::File (s.takesFolder);
}

/** Makes the takes folder ready to use: "" if it is, else why not. Only the default one is
    created: a chosen one that is missing is usually on a drive that isn't connected. */
inline yup::String prepareTakesFolder (const yup::File& dir)
{
    const auto folder = takesFolder (dir);
    if (folder == defaultTakesFolder (dir))
        folder.createDirectory();
    if (! folder.isDirectory())
        return "The takes folder isn't there (is its drive connected?): " + folder.getFullPathName();
    if (! folder.hasWriteAccess())
        return "Can't write to the takes folder: " + folder.getFullPathName();
    return {};
}

} // namespace tubarig::capturesettings
