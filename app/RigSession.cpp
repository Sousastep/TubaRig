// SPDX-License-Identifier: GPL-2.0-or-later
#include "RigSession.h"

#include "app/audio/AudioEngine.h"

namespace tubarig
{

RigSession::RigSession (Engine& e)
    : engine (e)
{
}

yup::File RigSession::getCurrentRigFile()
{
    return AudioEngine::getSettingsDirectory().getChildFile ("current.tubarig.json");
}

yup::String RigSession::defaultRigJson()
{
    RigModel m;
    m.addNode ("in", "Input", {}, 0.0f, 0.0f);
    m.addNode ("gain", "Gain", {}, 0.0f, 80.0f);
    m.addNode ("out", "Output", {}, 0.0f, 160.0f);
    m.connect ("in", 0, "gain", 0);
    m.connect ("gain", 0, "out", 0);
    return m.toJsonString();
}

void RigSession::loadStartupRig()
{
    if (getCurrentRigFile().existsAsFile() && RigModel::loadFromFile (getCurrentRigFile(), model).wasOk())
    {
        apply();
        return;
    }

    RigModel::fromJsonString (defaultRigJson(), model);
    apply();
}

yup::Result RigSession::loadFile (const yup::File& file)
{
    RigModel loaded;
    if (auto r = RigModel::loadFromFile (file, loaded); r.failed())
        return r;

    RigModel::fromJsonString (loaded.toJsonString(), model);
    apply();

    getCurrentRigFile().getParentDirectory().createDirectory();
    model.saveToFile (getCurrentRigFile());
    return yup::Result::ok();
}

yup::String RigSession::getName() const
{
    return model.getTree().getProperty (ids::name, "Untitled").toString();
}

void RigSession::apply()
{
    engine.setRig (RigDescription::fromModel (model));
}

} // namespace tubarig
