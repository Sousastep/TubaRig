// SPDX-License-Identifier: GPL-2.0-or-later
#include "RigSession.h"

#include "app/audio/AudioEngine.h"

namespace tubarig
{

RigSession::RigSession (Engine& e)
    : engine (e)
    , backups (getBackupDirectory(), "current", ".tubarig.json")
{
}

yup::File RigSession::getBackupDirectory()
{
    return AudioEngine::getSettingsDirectory().getChildFile ("backups");
}

void RigSession::backUp()
{
    if (autoSave)
        backups.push (getCurrentRigFile());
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
    backUp();  // the last session's rig, before this session edits it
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
    return loadJson (loaded.toJsonString());
}

yup::Result RigSession::loadJson (const yup::String& json)
{
    RigModel loaded;
    if (auto r = RigModel::fromJsonString (json, loaded); r.failed())
        return r;
    backUp();  // preset change: keep the rig it replaces
    if (auto r = RigModel::fromJsonString (loaded.toJsonString(), model); r.failed())
        return r;
    commit();
    return yup::Result::ok();
}

void RigSession::commit (bool recompile)
{
    ++revision;
    if (recompile)
        apply();
    if (! autoSave)
        return;
    getCurrentRigFile().getParentDirectory().createDirectory();
    model.saveToFile (getCurrentRigFile());
}

yup::Result RigSession::saveAs (const yup::File& file)
{
    {
        auto tree = model.getTree();
        auto tx = tree.beginTransaction();  // not an undo step
        tx.setProperty (ids::name, file.getFileNameWithoutExtension().upToFirstOccurrenceOf (".", false, false));
    }
    if (auto r = model.saveToFile (file); r.failed())
        return r;
    commit (false);
    return yup::Result::ok();
}

void RigSession::saveOnQuit()
{
    if (! autoSave)
        return;
    getCurrentRigFile().getParentDirectory().createDirectory();
    model.saveToFile (getCurrentRigFile());
    backUp();
}

yup::String RigSession::getName() const
{
    return model.getTree().getProperty (ids::name, "Untitled").toString();
}

void RigSession::apply()
{
    ++revision;
    engine.setRig (RigDescription::fromModel (model));
}

} // namespace tubarig
