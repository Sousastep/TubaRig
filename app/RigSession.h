// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/graph/Engine.h"
#include "engine/graph/RigModel.h"

namespace tubarig
{

/** The app's current Rig: loads it (last session, a file, or the built-in default),
    keeps a copy as current.tubarig.json, and hands it to the engine. Main thread. */
class RigSession
{
public:
    explicit RigSession (Engine& engine);

    /** The last session's rig, else Input -> Gain -> Output. */
    void loadStartupRig();

    yup::Result loadFile (const yup::File& file);
    yup::Result loadJson (const yup::String& json);

    /** Off: commits don't write current.tubarig.json (test modes). */
    void setAutoSave (bool shouldSave) noexcept { autoSave = shouldSave; }

    const RigModel& getModel() const noexcept { return model; }

    /** For the Rig editor: change the model, then commit(). */
    RigModel& getModelForEdit() noexcept { return model; }

    /** After an edit: saves current.tubarig.json and (if recompile) hands the rig to the engine. */
    void commit (bool recompile = true);

    /** Bumped on every load or commit, so views know to rebuild. */
    int getRevision() const noexcept { return revision; }
    yup::String getName() const;

    static yup::File getCurrentRigFile();
    static yup::String defaultRigJson();

private:
    void apply();

    Engine& engine;
    RigModel model;
    int revision = 0;
    bool autoSave = true;
};

} // namespace tubarig
