// SPDX-License-Identifier: GPL-2.0-or-later
#include "RigSession.h"

#include "engine/control/ControlProtocol.h"
#include "engine/graph/BoundParams.h"
#include "engine/graph/GraphActionEdit.h"
#include "engine/graph/RigEdits.h"

#include <algorithm>
#include <utility>

namespace tubarig
{

RigSession::RigSession (Engine& e)
    : engine (e)
    , backups (getBackupDirectory(), "current", ".tubarig.json")
    , bindingBackups (getBackupDirectory(), "current", ".tubabind.json")
    , visualBackups (getBackupDirectory(), "current", ".tubavfx.json")
    , tempoMemory (getTempoFile())
{
}

yup::File RigSession::getBackupDirectory()
{
    return control::appDataDirectory().getChildFile ("backups");
}

yup::File RigSession::getCurrentBindingsFile()
{
    return control::appDataDirectory().getChildFile ("current.tubabind.json");
}

yup::File RigSession::getCurrentVisualsFile()
{
    return control::appDataDirectory().getChildFile ("current.tubavfx.json");
}

void RigSession::setVisuals (Visuals* runner)
{
    visualsRunner = runner;
    if (visualsRunner != nullptr)
        visualsError = visualsRunner->setModel (visuals);
}

yup::Result RigSession::loadVisualsFile (const yup::File& file)
{
    VisualModel loaded;
    if (auto r = VisualModel::loadFromFile (file, loaded); r.failed())
        return r;
    backUp();
    VisualModel::fromJsonString (loaded.toJsonString(), visuals);
    performanceName = {};
    commitVisuals();
    return yup::Result::ok();
}

void RigSession::loadStartupVisuals()
{
    if (getCurrentVisualsFile().existsAsFile())
        VisualModel::loadFromFile (getCurrentVisualsFile(), visuals);
    ++visualsRevision;
    setVisuals (visualsRunner);
}

const std::vector<std::string>& RigSession::getUnresolvedVisuals() const
{
    if (const std::array now { revision, bindingRevision, visualsRevision }; now != unresolvedFor)
    {
        unresolvedFor = now;
        unresolvedVisuals = visuals::unresolved (visuals, model, bindings);
    }
    return unresolvedVisuals;
}

std::map<std::string, std::vector<Signal>> RigSession::getVisualValues() const
{
    if (visualsRunner == nullptr)
        return {};
    return visualsRunner->getValues();
}

std::map<std::string, std::vector<std::uint32_t>> RigSession::getVisualEdges() const
{
    if (visualsRunner == nullptr)
        return {};
    return visualsRunner->getEdges();
}

void RigSession::pressVisual (const std::string& blockId)
{
    if (visualsRunner != nullptr)
        visualsRunner->press (blockId);
}

yup::Result RigSession::saveVisualsAs (const yup::File& file)
{
    {
        auto tree = visuals.getTree();
        auto tx = tree.beginTransaction();
        tx.setProperty (bids::name, file.getFileNameWithoutExtension().upToFirstOccurrenceOf (".", false, false));
    }
    if (auto r = visuals.saveToFile (file); r.failed())
        return r;
    commitVisuals (false);
    return yup::Result::ok();
}

void RigSession::commitVisuals (bool recompile)
{
    ++visualsRevision;
    if (recompile)
        setVisuals (visualsRunner);
    // No file until there have been visuals
    if (autoSave && (! visuals.isEmpty() || getCurrentVisualsFile().existsAsFile()))
    {
        getCurrentVisualsFile().getParentDirectory().createDirectory();
        visuals.saveToFile (getCurrentVisualsFile());
    }
}

yup::File RigSession::getTempoFile()
{
    return control::appDataDirectory().getChildFile ("tempo.json");
}

void RigSession::loadStartupTempo()
{
    if (const auto tempo = tempoMemory.load())
        engine.applyTempoDefaults (*tempo);
}

void RigSession::updateTempoMemory()
{
    // A replay runs at its take's tempo, which isn't the user's choice
    if (autoSave && ! engine.isReplaying())
        tempoMemory.update (engine.captureTempoDefaults(), yup::Time::getMillisecondCounterHiRes());
}

yup::File RigSession::getPresetDirectory()
{
    return control::appDataDirectory().getChildFile ("presets");
}

yup::Result RigSession::loadBindingsFile (const yup::File& file)
{
    BindingModel loaded;
    if (auto r = BindingModel::loadFromFile (file, loaded); r.failed())
        return r;
    backUp();  // preset change: keep what it replaces
    if (auto r = BindingModel::fromJsonString (loaded.toJsonString(), bindings); r.failed())
        return r;
    performanceName = {};
    commitBindings();
    return yup::Result::ok();
}

void RigSession::loadStartupBindings()
{
    if (getCurrentBindingsFile().existsAsFile() && BindingModel::loadFromFile (getCurrentBindingsFile(), bindings).wasOk())
        engine.setBindings (BindingDescription::fromModel (bindings));
    ++bindingRevision;
}

std::vector<Engine::BoundParam> RigSession::getBoundParams() const
{
    if (engine.isPowered() && engine.getSampleRate() > 0.0)
        return engine.getBoundParams();
    if (offBoundRevision != revision || offBoundBindingRevision != bindingRevision)
    {
        offBound = boundParamsOf (model, bindings);
        offBoundRevision = revision;
        offBoundBindingRevision = bindingRevision;
    }
    return offBound;
}

yup::File RigSession::getFactoryDirectory()
{
    return yup::File (TUBARIG_FACTORY_DIR);  // the source tree until packaging
}

yup::Result RigSession::loadPerformanceFile (const yup::File& file)
{
    Performance loaded;
    if (auto r = Performance::loadFromFile (file, loaded); r.failed())
        return r;
    backUp();  // preset change: keep what it replaces
    RigModel::fromJsonString (loaded.rig.toJsonString(), model);
    BindingModel::fromJsonString (loaded.bindings.toJsonString(), bindings);
    VisualModel::fromJsonString (loaded.visuals.toJsonString(), visuals);
    performanceName = loaded.name.isNotEmpty() ? loaded.name : file.getFileNameWithoutExtension().upToFirstOccurrenceOf (".", false, false);
    performanceNotes = loaded.notes;
    engine.applyTempoDefaults (loaded.tempo);
    commit();
    commitBindings();
    commitVisuals();
    return yup::Result::ok();
}

yup::File RigSession::getExportDirectory()
{
    return control::appDataDirectory().getChildFile ("exports");
}

yup::Result RigSession::exportForPlayer (playerexport::Report& report) const
{
    Performance p;
    if (auto r = RigModel::fromJsonString (model.toJsonString(), p.rig); r.failed())
        return r;
    if (auto r = BindingModel::fromJsonString (bindings.toJsonString(), p.bindings); r.failed())
        return r;
    if (auto r = VisualModel::fromJsonString (visuals.toJsonString(), p.visuals); r.failed())
        return r;
    p.name = performanceName.isNotEmpty() ? performanceName : getName();
    p.notes = performanceNotes;
    p.tempo = engine.captureTempoDefaults();
    return playerexport::write (p, presetDirectory, getExportDirectory(), yup::Time::getCurrentTime(), report);
}

yup::Result RigSession::savePerformanceAs (const yup::File& file)
{
    const auto name = file.getFileNameWithoutExtension().upToFirstOccurrenceOf (".", false, false);
    if (! file.replaceWithText (Performance::toJsonString (model, bindings, name, performanceNotes, engine.captureTempoDefaults(), &visuals)))
        return yup::Result::fail ("could not write " + file.getFullPathName());
    performanceName = name;
    return yup::Result::ok();
}

void RigSession::applyGraphAction (const GraphAction& action)
{
    // The rig change it makes is tagged with the action's seq, so a take can replay it
    // (PLAN_CAPTURE §2); everything else is a manual change
    const auto previousSeq = std::exchange (graphActionSeq, action.seq);
    struct Restore
    {
        std::uint32_t& seq;
        std::uint32_t previous;
        ~Restore() { seq = previous; }
    } restore { graphActionSeq, previousSeq };
    const auto edit = tubarig::applyGraphAction (model, action);
    if (edit.commit)
        commit();
    else if (! edit.presetName.empty())
    {
        if (auto r = loadFile (presetDirectory.getChildFile (yup::String (edit.presetName) + ".tubarig.json")); r.failed())
        {
            yup::Logger::outputDebugString ("TubaRig: preset action: " + r.getErrorMessage());
            return;
        }
    }
    else
        return;
    if (engine.isRecording())
        engine.saveTakeRig (action.seq, model.toJsonString().toStdString());  // replay's fallback (PLAN_CAPTURE 12b)
}

void RigSession::backUp()
{
    if (! autoSave)
        return;
    backups.push (getCurrentRigFile());
    bindingBackups.push (getCurrentBindingsFile());
    visualBackups.push (getCurrentVisualsFile());
}

void RigSession::commitBindings (bool recompile)
{
    ++bindingRevision;
    if (recompile)
        engine.setBindings (BindingDescription::fromModel (bindings));
    if (autoSave)
    {
        getCurrentBindingsFile().getParentDirectory().createDirectory();
        bindings.saveToFile (getCurrentBindingsFile());
    }
}

yup::Result RigSession::saveBindingsAs (const yup::File& file)
{
    {
        auto tree = bindings.getTree();
        auto tx = tree.beginTransaction();
        tx.setProperty (bids::name, file.getFileNameWithoutExtension().upToFirstOccurrenceOf (".", false, false));
    }
    if (auto r = bindings.saveToFile (file); r.failed())
        return r;
    commitBindings (false);
    return yup::Result::ok();
}

yup::File RigSession::getCurrentRigFile()
{
    return control::appDataDirectory().getChildFile ("current.tubarig.json");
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
    performanceName = {};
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
    tempoMemory.flush();
    getCurrentRigFile().getParentDirectory().createDirectory();
    model.saveToFile (getCurrentRigFile());
    if (bindings.getTree().getNumChildren() > 0 || getCurrentBindingsFile().existsAsFile())
        bindings.saveToFile (getCurrentBindingsFile());
    backUp();
}

yup::String RigSession::getName() const
{
    return model.getTree().getProperty (ids::name, "Untitled").toString();
}

void RigSession::apply()
{
    ++revision;
    engine.setRig (RigDescription::fromModel (model), graphActionSeq);
}

std::vector<int> RigSession::getOutputFirstChannels() const
{
    std::vector<int> firsts;
    for (const auto& node : RigDescription::fromModel (model).nodes)
    {
        if (node.type != "Output")
            continue;
        int first = 0;
        for (const auto& [id, value] : node.params)
            if (id == "first_channel")
                first = static_cast<int> (value);
        firsts.push_back (first);
    }
    return firsts;
}

std::vector<std::uint32_t> RigSession::getMidiOwners() const
{
    std::vector<std::uint32_t> owners;
    const auto& tree = bindings.getTree();
    for (int i = 0; i < tree.getNumChildren(); ++i)
        if (tree.getChild (i).getType() == bids::Block)
            owners.push_back (midiOwner (tree.getChild (i).getProperty (bids::id).toString().toStdString()));
    return owners;
}

std::vector<int> RigSession::getInputChannels() const
{
    std::vector<int> channels;
    for (const auto& node : RigDescription::fromModel (model).nodes)
    {
        if (node.type != "Input")
            continue;
        int channel = 0;
        for (const auto& [id, value] : node.params)
            if (id == "channel")
                channel = static_cast<int> (value);
        channels.push_back (channel);
    }
    return channels;
}

} // namespace tubarig
