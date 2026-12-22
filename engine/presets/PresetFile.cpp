// SPDX-License-Identifier: GPL-2.0-or-later
#include "PresetFile.h"

namespace tubarig::presets
{

yup::Result read (const yup::String& json, const Kind& kind, yup::var& payload, int* loadedVersion)
{
    yup::var parsed;
    if (auto r = yup::JSON::parse (json, parsed); r.failed())
        return yup::Result::fail ("not valid JSON: " + r.getErrorMessage());
    auto* root = parsed.getDynamicObject();
    if (root == nullptr)
        return yup::Result::fail ("not a TubaRig preset");

    int version = root->getProperty ("schemaVersion");
    if (loadedVersion != nullptr)
        *loadedVersion = version;
    if (const auto tag = root->getProperty ("kind").toString(); tag.isNotEmpty() && tag != kind.name)
        return yup::Result::fail ("this is a " + tag + " preset, not a " + kind.name);
    if (version < 1)
        return yup::Result::fail ("missing schemaVersion");
    if (version > kind.currentVersion)
        return yup::Result::fail ("file is from a newer TubaRig (schemaVersion " + yup::String (version) + "): update this one");

    while (version < kind.currentVersion)
    {
        const Migration* step = nullptr;
        for (const auto& m : kind.migrations)
            if (m.fromVersion == version)
                step = &m;
        if (step == nullptr)
            return yup::Result::fail ("no migration from schemaVersion " + yup::String (version));
        if (auto r = step->apply (*root); r.failed())
            return yup::Result::fail ("migration " + yup::String (version) + " -> " + yup::String (version + 1) + " failed: " + r.getErrorMessage());
        root->setProperty ("schemaVersion", ++version);
    }

    if (! root->hasProperty (kind.name))
        return yup::Result::fail (yup::String ("no \"") + kind.name + "\" in the file");
    payload = root->getProperty (kind.name);
    return yup::Result::ok();
}

yup::String write (const Kind& kind, const yup::var& payload)
{
    auto root = std::make_unique<yup::DynamicObject>();
    root->setProperty ("schemaVersion", kind.currentVersion);
    root->setProperty ("kind", kind.name);
    root->setProperty (kind.name, payload);
    return yup::JSON::toString (yup::var (root.release()));
}

} // namespace tubarig::presets
