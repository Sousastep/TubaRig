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

    const RigModel& getModel() const noexcept { return model; }
    yup::String getName() const;

    static yup::File getCurrentRigFile();
    static yup::String defaultRigJson();

private:
    void apply();

    Engine& engine;
    RigModel model;
};

} // namespace tubarig
