// SPDX-License-Identifier: GPL-2.0-or-later
#include "Performance.h"

#include "engine/presets/PresetFile.h"

namespace tubarig
{

const presets::Kind& Performance::presetKind()
{
    static const std::vector<presets::Migration> none;
    static const presets::Kind kind { "performance", schemaVersion, none };
    return kind;
}

yup::Result Performance::fromJsonString (const yup::String& json, Performance& result)
{
    yup::var payload;
    if (auto r = presets::read (json, presetKind(), payload); r.failed())
        return r;
    if (payload.getDynamicObject() == nullptr)
        return yup::Result::fail ("performance: not an object");

    Performance loaded;
    loaded.name = payload.getProperty ("name", "").toString();
    loaded.notes = payload.getProperty ("notes", "").toString();
    if (auto r = RigModel::fromJsonString (yup::JSON::toString (payload.getProperty ("rig", {})), loaded.rig); r.failed())
        return yup::Result::fail ("performance rig: " + r.getErrorMessage());
    if (const auto b = payload.getProperty ("bindings", {}); ! b.isVoid())
        if (auto r = BindingModel::fromJsonString (yup::JSON::toString (b), loaded.bindings); r.failed())
            return yup::Result::fail ("performance bindings: " + r.getErrorMessage());

    result.name = loaded.name;
    result.notes = loaded.notes;
    // Models own undo managers, so move content by JSON
    RigModel::fromJsonString (loaded.rig.toJsonString(), result.rig);
    BindingModel::fromJsonString (loaded.bindings.toJsonString(), result.bindings);
    return yup::Result::ok();
}

yup::Result Performance::loadFromFile (const yup::File& file, Performance& result)
{
    if (! file.existsAsFile())
        return yup::Result::fail ("no such file: " + file.getFullPathName());
    return fromJsonString (file.loadFileAsString(), result);
}

yup::String Performance::toJsonString (const RigModel& rig, const BindingModel& bindings, const yup::String& name, const yup::String& notes)
{
    yup::var rigDoc, bindDoc;
    yup::JSON::parse (rig.toJsonString(), rigDoc);
    yup::JSON::parse (bindings.toJsonString(), bindDoc);
    auto p = std::make_unique<yup::DynamicObject>();
    p->setProperty ("name", name);
    p->setProperty ("notes", notes);
    p->setProperty ("rig", rigDoc);
    p->setProperty ("bindings", bindDoc);
    return presets::write (presetKind(), yup::var (p.release()));
}

} // namespace tubarig
