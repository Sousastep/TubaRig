// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <yup_core/yup_core.h>

#include <algorithm>
#include <memory>
#include <vector>

/** Preset files on disk, as the Presets window lists and names them. Pure (yup_core only). */
namespace tubarig::presetfiles
{

enum class Kind
{
    performance,
    rig,
    bindings,
    visuals
};

inline constexpr Kind allKinds[] = { Kind::performance, Kind::rig, Kind::bindings, Kind::visuals };

/** "rig": the word for it on screen, and the payload's key in the file. */
inline const char* word (Kind k) noexcept
{
    switch (k)
    {
        case Kind::performance: return "performance";
        case Kind::rig: return "rig";
        case Kind::bindings: return "bindings";
        case Kind::visuals: break;
    }
    return "visuals";
}

inline const char* extension (Kind k) noexcept
{
    switch (k)
    {
        case Kind::performance: return ".tubaperf.json";
        case Kind::rig: return ".tubarig.json";
        case Kind::bindings: return ".tubabind.json";
        case Kind::visuals: break;
    }
    return ".tubavfx.json";
}

/** The file's name without its preset extension: "Mix 1.5.tubarig.json" is "Mix 1.5". */
inline yup::String nameOf (const yup::File& file)
{
    const auto name = file.getFileName();
    for (const auto k : allKinds)
        if (const yup::String ext (extension (k)); name.endsWithIgnoreCase (ext))
            return name.dropLastCharacters (ext.length());
    return file.getFileNameWithoutExtension();
}

/** A typed name as a file can have it ("" if nothing is left). */
inline yup::String cleanName (const yup::String& typed)
{
    return typed.replaceCharacters ("/:\\\r\n", "-----").trim().trimCharactersAtStart (".").trim();
}

inline yup::File fileFor (const yup::File& folder, const yup::String& name, Kind k)
{
    return folder.getChildFile (name + extension (k));
}

struct Entry
{
    yup::File file;
    yup::String name;
    bool factory = false;
};

/** The user's presets of a kind, then the factory's, each by name. */
inline std::vector<Entry> list (const yup::File& userFolder, const yup::File& factoryFolder, Kind k)
{
    std::vector<Entry> entries;
    for (const bool factory : { false, true })
        for (const auto& f : (factory ? factoryFolder : userFolder).findChildFiles (yup::File::findFiles | yup::File::ignoreHiddenFiles, false, yup::String ("*") + extension (k)))
            entries.push_back ({ f, nameOf (f), factory });
    std::sort (entries.begin(), entries.end(), [] (const Entry& a, const Entry& b)
    {
        if (a.factory != b.factory)
            return b.factory;
        return a.name.compareNatural (b.name) < 0;
    });
    return entries;
}

/** Renames a preset: its file, and the name inside it. "" if it worked, else why not. */
inline yup::String rename (const yup::File& file, const yup::String& name, Kind k)
{
    const auto target = fileFor (file.getParentDirectory(), name, k);
    if (name.isEmpty())
        return "A preset needs a name";
    if (target != file && target.exists())
        return "There is already a preset called that";

    yup::var doc;
    if (yup::JSON::parse (file.loadFileAsString(), doc).failed())
        return "Can't read " + file.getFileName();
    auto* payload = doc.getProperty (word (k), {}).getDynamicObject();
    // A performance's name is its own property; the others are saved trees
    if (payload != nullptr && k != Kind::performance)
        payload = payload->getProperty ("properties").getDynamicObject();
    if (payload == nullptr)
        return file.getFileName() + " isn't a preset";
    payload->setProperty ("name", name);

    if (! file.moveFileTo (target))
        return "Couldn't rename " + file.getFileName();
    if (! target.replaceWithText (yup::JSON::toString (doc)))
        return "Renamed the file, but couldn't write its new name into it";
    return {};
}

} // namespace tubarig::presetfiles
