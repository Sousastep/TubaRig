// SPDX-License-Identifier: GPL-2.0-or-later
#include "Performance.h"

#include "engine/core/Tempo.h"
#include "engine/presets/PresetFile.h"
#include "engine/presets/migrations/PerformanceMigrations.h"

#include <algorithm>

namespace tubarig
{

const presets::Kind& Performance::presetKind()
{
    static const presets::Kind kind { "performance", schemaVersion, presets::performanceMigrations() };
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
    if (const auto v = payload.getProperty ("visuals", {}); ! v.isVoid())
        if (auto r = VisualModel::fromJsonString (yup::JSON::toString (v), loaded.visuals); r.failed())
            return yup::Result::fail ("performance visuals: " + r.getErrorMessage());

    const auto t = payload.getProperty ("tempo", {});
    loaded.tempo.bpm = std::clamp (static_cast<double> (t.getProperty ("bpm", loaded.tempo.bpm)), minBpm, maxBpm);
    loaded.tempo.beatsPerBar = std::clamp (static_cast<int> (t.getProperty ("beatsPerBar", loaded.tempo.beatsPerBar)), minBeatsPerBar, maxBeatsPerBar);
    loaded.tempo.swing = std::clamp (static_cast<double> (t.getProperty ("swing", loaded.tempo.swing)), 0.0, 1.0);
    loaded.tempo.linkEnabled = static_cast<bool> (t.getProperty ("linkEnabled", loaded.tempo.linkEnabled));

    result.name = loaded.name;
    result.tempo = loaded.tempo;
    result.notes = loaded.notes;
    // Models own undo managers, so move content by JSON
    RigModel::fromJsonString (loaded.rig.toJsonString(), result.rig);
    BindingModel::fromJsonString (loaded.bindings.toJsonString(), result.bindings);
    VisualModel::fromJsonString (loaded.visuals.toJsonString(), result.visuals);
    return yup::Result::ok();
}

yup::Result Performance::loadFromFile (const yup::File& file, Performance& result)
{
    if (! file.existsAsFile())
        return yup::Result::fail ("no such file: " + file.getFullPathName());
    if (auto r = fromJsonString (file.loadFileAsString(), result); r.failed())
        return r;
    result.rig.resolveFiles (file.getParentDirectory());
    return yup::Result::ok();
}

yup::String Performance::toJsonString (const RigModel& rig, const BindingModel& bindings, const yup::String& name, const yup::String& notes,
                                    const TempoDefaults& tempo, const VisualModel* visuals)
{
    yup::var rigDoc, bindDoc;
    yup::JSON::parse (rig.toJsonString(), rigDoc);
    yup::JSON::parse (bindings.toJsonString(), bindDoc);
    auto p = std::make_unique<yup::DynamicObject>();
    p->setProperty ("name", name);
    p->setProperty ("notes", notes);
    p->setProperty ("rig", rigDoc);
    p->setProperty ("bindings", bindDoc);
    if (visuals != nullptr && ! visuals->isEmpty())
    {
        yup::var visualDoc;
        yup::JSON::parse (visuals->toJsonString(), visualDoc);
        p->setProperty ("visuals", visualDoc);
    }
    auto t = std::make_unique<yup::DynamicObject>();
    t->setProperty ("bpm", tempo.bpm);
    t->setProperty ("beatsPerBar", tempo.beatsPerBar);
    t->setProperty ("swing", tempo.swing);
    t->setProperty ("linkEnabled", tempo.linkEnabled);
    p->setProperty ("tempo", yup::var (t.release()));
    return presets::write (presetKind(), yup::var (p.release()));
}

} // namespace tubarig
