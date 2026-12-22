// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/bindings/BindingModel.h"
#include "engine/core/Tempo.h"
#include "engine/graph/RigModel.h"

namespace tubarig
{

/** A Performance preset (PLAN.md §4.3, §A7): a Rig, its Bindings and notes in one
    *.tubaperf.json:

        { "schemaVersion": 1, "kind": "performance",
          "performance": { "name": …, "notes": …,
                           "rig": <a whole rig preset document>,
                           "bindings": <a whole bindings preset document> } }

    The rig and bindings are embedded as complete documents with their own schemaVersion, so
    each runs its own migrations when loaded. Scenes come later.

    Schema 2 adds "tempo": { "bpm", "beatsPerBar", "swing", "linkEnabled" } inside
    "performance" (PLAN_TEMPO §1.8); the v1 → v2 migration gives older files the defaults.

    Schema 3 adds "visuals": <a whole visuals preset document> (PLAN_VFX 14b), left out while the
    Visuals canvas is empty. Older files have none. */

struct Performance
{
    static constexpr int schemaVersion = 3;
    static const presets::Kind& presetKind();

    yup::String name, notes;
    RigModel rig;
    BindingModel bindings;
    VisualModel visuals;
    TempoDefaults tempo;

    static yup::Result fromJsonString (const yup::String& json, Performance& result);
    static yup::Result loadFromFile (const yup::File& file, Performance& result);
    static yup::String toJsonString (const RigModel& rig, const BindingModel& bindings, const yup::String& name, const yup::String& notes,
                                   const TempoDefaults& tempo = {}, const VisualModel* visuals = nullptr);
    yup::String toJsonString() const { return toJsonString (rig, bindings, name, notes, tempo, &visuals); }
};

} // namespace tubarig
