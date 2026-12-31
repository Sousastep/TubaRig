// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/bindings/BindingModel.h"
#include "engine/graph/Engine.h"
#include "engine/graph/RigModel.h"
#include "engine/presets/BackupRing.h"
#include "engine/presets/Performance.h"
#include "engine/presets/PlayerExport.h"
#include "engine/presets/TempoMemory.h"
#include "engine/visuals/Visuals.h"

#include <array>
#include <functional>
#include <map>

namespace tubarig
{

/** The app's current Rig: loads it (last session, a file, or the built-in default),
    keeps a copy as current.tubarig.json (saved on every edit and on quit), and hands it to
    the engine. current.tubarig.json goes into a ring of 20 numbered backups
    (backups/current.01.tubarig.json = newest) at startup, before each preset load and on
    quit, so no load or session can lose a rig. Main thread. */
class RigSession
{
public:
    explicit RigSession (Engine& engine);

    /** The last session's rig, else Input -> Gain -> Output. */
    void loadStartupRig();

    yup::Result loadFile (const yup::File& file);
    yup::Result loadJson (const yup::String& json);

    /** Saves the rig as a preset file and names the rig after it. */
    yup::Result saveAs (const yup::File& file);

    /** Called before anything is saved or exported: the plugins' settings go into the model then. */
    std::function<void()> beforeSave;

    /** App quit: saves current.tubarig.json and backs it up. */
    void saveOnQuit();

    /** Off: commits don't write current.tubarig.json (test modes). */
    void setAutoSave (bool shouldSave) noexcept { autoSave = shouldSave; }

    const RigModel& getModel() const noexcept { return model; }

    /** For the Rig editor: change the model, then commit(). */
    RigModel& getModelForEdit() noexcept { return model; }

    /** After an edit: saves current.tubarig.json and (if recompile) hands the rig to the engine. */
    void commit (bool recompile = true);

    /** Bindings (headless until the Binding editor, Step 5b): the last session's
        current.tubabind.json, or a file. Loading one saves it as current. */
    yup::Result loadBindingsFile (const yup::File& file);
    void loadStartupBindings();
    /** The last session's BPM, beats per bar and swing (tempo.json); Link and Play start off. */
    void loadStartupTempo();
    /** Often (main window timer): keeps tempo.json up to date with the engine's tempo. */
    void updateTempoMemory();
    const BindingModel& getBindings() const noexcept { return bindings; }

    /** For the Binding editor: change the bindings, then commitBindings(). */
    BindingModel& getBindingsForEdit() noexcept { return bindings; }
    /** Saves current.tubabind.json and (if recompile) hands the bindings to the engine. */
    void commitBindings (bool recompile = true);
    /** The Visuals canvas (PLAN_VFX 14b), as the bindings: current.tubavfx.json. Without setVisuals() it
        is only kept, loaded and saved. */
    void setVisuals (Visuals* runner);
    yup::Result loadVisualsFile (const yup::File& file);
    void loadStartupVisuals();
    const VisualModel& getVisuals() const noexcept { return visuals; }
    /** For the Visuals editor: change the visuals, then commitVisuals(). */
    VisualModel& getVisualsForEdit() noexcept { return visuals; }
    /** Saves current.tubavfx.json and (if recompile) runs the visuals as they are now. */
    void commitVisuals (bool recompile = true);
    /** A block's button on the Visuals canvas (Scenes: Draw again). */
    void pressVisual (const std::string& blockId);
    yup::Result saveVisualsAs (const yup::File& file);
    int getVisualsRevision() const noexcept { return visualsRevision; }
    /** The Visuals blocks that read something that isn't in the rig or the bindings. */
    const std::vector<std::string>& getUnresolvedVisuals() const;
    std::map<std::string, std::vector<Signal>> getVisualValues() const;
    std::map<std::string, std::vector<std::uint32_t>> getVisualEdges() const;
    /** The last frame made for the bell, for the preview (on = false: no LED Bell, or it is off). */
    bool isPowered() const noexcept { return engine.isPowered(); }
    BellFrame getBellFrame() const { return visualsRunner != nullptr ? visualsRunner->getLastFrame() : BellFrame {}; }
    /** Why the visuals don't run ("" = they do). */
    const std::string& getVisualsError() const noexcept { return visualsError; }
    BellPort::Status getBellStatus() const { return visualsRunner != nullptr ? visualsRunner->getBellStatus() : BellPort::Status {}; }
    static yup::File getCurrentVisualsFile();

    int getBindingRevision() const noexcept { return bindingRevision; }
    /** Every parameter a Target drives: the engine's live values while it runs, else (power off,
        no audio) the same parameters from the models, with their saved values. */
    std::vector<Engine::BoundParam> getBoundParams() const;
    yup::Result saveBindingsAs (const yup::File& file);

    /** Performance presets (PLAN.md §4.3): a rig + bindings + visuals + notes. Loading one replaces
        them (backed up first) through the hot-swap path; saving names it after the file. */
    yup::Result loadPerformanceFile (const yup::File& file);
    yup::Result savePerformanceAs (const yup::File& file);
    /** The last loaded or saved performance ("" if the rig or bindings came from elsewhere). */
    const yup::String& getPerformanceName() const noexcept { return performanceName; }
    const yup::String& getPerformanceNotes() const noexcept { return performanceNotes; }

    /** The factory presets shipped with TubaRig (presets/factory). */
    static yup::File getFactoryDirectory();

    /** Main thread: applies a binding's graph action (bypass, variant, preset) as an edit. */
    void applyGraphAction (const GraphAction& action);

    /** The first device output of every Output block's pair (first_channel; 0 if unset). */
    std::vector<int> getOutputFirstChannels() const;
    /** The device input channel each Input block reads (its `channel`). */
    std::vector<int> getInputChannels() const;

    /** midiOwner() of every binding block that exists now (MidiDevices::setLiveOwners). */
    std::vector<std::uint32_t> getMidiOwners() const;

    /** Bumped on every load or commit, so views know to rebuild. */
    int getRevision() const noexcept { return revision; }
    yup::String getName() const;

    static yup::File getCurrentRigFile();
    static yup::File getBackupDirectory();
    static yup::File getTempoFile();
    static yup::File getCurrentBindingsFile();
    /** Graph Action "preset" loads <name>.tubarig.json from here, unless setPresetDirectory() named another. */
    static yup::File getPresetDirectory();
    void setPresetDirectory (const yup::File& folder) { presetDirectory = folder; }

    /** "Export for player..." (PLAN_PI 13d): the current rig and bindings with every sample they need, in a new
        folder of getExportDirectory(). */
    yup::Result exportForPlayer (playerexport::Report& report) const;
    static yup::File getExportDirectory();
    static yup::String defaultRigJson();

private:
    void apply();
    void backUp();

    Engine& engine;
    RigModel model;
    BindingModel bindings;
    VisualModel visuals;
    Visuals* visualsRunner = nullptr;
    std::string visualsError;
    int visualsRevision = 0;
    mutable std::vector<std::string> unresolvedVisuals;  // for these revisions of the rig, bindings and visuals
    mutable std::array<int, 3> unresolvedFor { -1, -1, -1 };
    int revision = 0;
    bool autoSave = true;
    presets::BackupRing backups, bindingBackups, visualBackups;
    TempoMemory tempoMemory;
    int bindingRevision = 0;
    mutable std::vector<Engine::BoundParam> offBound;  // getBoundParams() while off, for these revisions
    mutable int offBoundRevision = -1, offBoundBindingRevision = -1;
    yup::String performanceName, performanceNotes;
    yup::File presetDirectory = getPresetDirectory();
    std::uint32_t graphActionSeq = 0;  // while applying a graph action: its seq (0 = manual)
};

} // namespace tubarig
