// SPDX-License-Identifier: GPL-2.0-or-later
#include "RigSession.h"

#include "app/audio/AudioEngine.h"
#include "engine/graph/RigEdits.h"

#include <algorithm>
#include <utility>

namespace tubarig
{

RigSession::RigSession (Engine& e)
    : engine (e)
    , backups (getBackupDirectory(), "current", ".tubarig.json")
    , bindingBackups (getBackupDirectory(), "current", ".tubabind.json")
{
}

yup::File RigSession::getBackupDirectory()
{
    return AudioEngine::getSettingsDirectory().getChildFile ("backups");
}

yup::File RigSession::getCurrentBindingsFile()
{
    return AudioEngine::getSettingsDirectory().getChildFile ("current.tubabind.json");
}

yup::File RigSession::getPresetDirectory()
{
    return AudioEngine::getSettingsDirectory().getChildFile ("presets");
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

yup::File RigSession::getFactoryDirectory()
{
    return yup::File (TUBARIG_FACTORY_DIR);  // the source tree until packaging
}

yup::Result RigSession::loadPerformanceFile (const yup::File& file)
{
    Performance loaded;
    if (auto r = Performance::loadFromFile (file, loaded); r.failed())
        return r;
    backUp();  // preset change: keep the rig and bindings it replaces
    RigModel::fromJsonString (loaded.rig.toJsonString(), model);
    BindingModel::fromJsonString (loaded.bindings.toJsonString(), bindings);
    performanceName = loaded.name.isNotEmpty() ? loaded.name : file.getFileNameWithoutExtension().upToFirstOccurrenceOf (".", false, false);
    performanceNotes = loaded.notes;
    engine.applyTempoDefaults (loaded.tempo);
    commit();
    commitBindings();
    return yup::Result::ok();
}

yup::Result RigSession::savePerformanceAs (const yup::File& file)
{
    const auto name = file.getFileNameWithoutExtension().upToFirstOccurrenceOf (".", false, false);
    if (! file.replaceWithText (Performance::toJsonString (model, bindings, name, performanceNotes, engine.captureTempoDefaults())))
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
    const std::string node (action.node.data()), arg (action.arg.data());
    switch (action.kind)
    {
        case GraphAction::Kind::bypass:
        {
            const auto n = model.findNode (yup::String (node));
            if (! n.isValid())
                return;
            // A block without bypass (Metronome) switches its own toggle off instead
            const auto* entry = findCatalogEntry (n.getProperty (ids::type).toString().toStdString(),
                                                  n.getProperty (ids::variant).toString().toStdString());
            const bool inverted = entry != nullptr && ! entry->bypassParam.empty();
            const std::string pid = inverted ? entry->bypassParam : std::string ("bypass");
            double value = 0.0;
            if (entry != nullptr)
                for (const auto& spec : entry->params)
                    if (pid == spec.id)
                        value = static_cast<double> (spec.def);
            const auto p = n.findChild ([&pid] (const yup::DataTree& c) { return c.getProperty (ids::id).toString() == yup::String (pid); });
            if (p.isValid())
                value = static_cast<double> (p.getProperty (ids::value));
            const bool bypassed = inverted ? value < 0.5 : value > 0.5;
            const bool want = arg == "on" || (arg == "toggle" && ! bypassed);
            edits::setParam (model, node, pid, want != inverted ? 1.0f : 0.0f);
            commit();
            return;
        }
        case GraphAction::Kind::variant:
        {
            const auto n = model.findNode (yup::String (node));
            if (! n.isValid())
                return;
            const auto variants = variantsOf (n.getProperty (ids::type).toString().toStdString());
            if (variants.empty())
                return;
            const auto current = std::find (variants.begin(), variants.end(), n.getProperty (ids::variant).toString().toStdString());
            const auto at = static_cast<int> (current == variants.end() ? 0 : current - variants.begin());
            const int count = static_cast<int> (variants.size());
            std::string chosen = arg;
            if (arg == "next" || arg == "prev")
                chosen = variants[static_cast<std::size_t> (((at + (arg == "next" ? 1 : -1)) % count + count) % count)];
            edits::setVariant (model, node, chosen);
            commit();
            return;
        }
        case GraphAction::Kind::preset:
            if (auto r = loadFile (getPresetDirectory().getChildFile (yup::String (arg) + ".tubarig.json")); r.failed())
                yup::Logger::outputDebugString ("TubaRig: preset action: " + r.getErrorMessage());
            return;
    }
}

void RigSession::backUp()
{
    if (! autoSave)
        return;
    backups.push (getCurrentRigFile());
    bindingBackups.push (getCurrentBindingsFile());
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

} // namespace tubarig
