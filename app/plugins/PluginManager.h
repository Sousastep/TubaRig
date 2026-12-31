// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/PluginHost.h"
#include "engine/core/PluginList.h"
#include "shared/RigSession.h"

#include <yup_audio_plugin_host/yup_audio_plugin_host.h>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace tubarig
{

/** Runs the Plugin blocks' plugins (AUv2 and VST3 effects), lists what is installed, and shows the
    plugins' windows. Main thread, but for the PluginHost calls.

    Plugins are made, prepared and destroyed on the main thread, one after the other. Their
    settings live in the rig model (edits::pluginState): read from a plugin while its window is
    open (when a parameter moved), as it closes and before anything is saved; and loaded into it
    when the model has others (a preset). */
class PluginManager final : public PluginHost
{
public:
    PluginManager();
    ~PluginManager() override;

    /** True if this process was started by scan() to look into plugins: it does nothing else. */
    static bool startAsScanWorker (const yup::String& commandLine);

    /** Call once both exist. The engine must be destroyed before this. */
    void attach (Engine& engine, RigSession& session);
    /** Closes the windows and stops looking at the engine and session (before they go). */
    void detach();

    /** Often (main window timer). */
    void update();

    // ==== What is installed
    /** Looks for plugins in the background: the first time everything, later only what changed. again:
        also those that failed before. */
    void scan (bool again);
    bool isScanning() const noexcept { return scanning; }
    bool hasScanned() const noexcept { return scanned; }
    const std::vector<PluginEntry>& getPlugins() const noexcept { return plugins; }
    /** The files that couldn't be read. */
    const std::vector<std::string>& getFailed() const noexcept { return failed; }
    /** Changes whenever the list or the scan's state does. */
    int getRevision() const noexcept { return revision; }

    // ==== The plugins' windows
    /** Shows the window of this block's plugin. Returns why it can't ("" = it does). */
    std::string openWindow (const std::string& nodeId);
    /** Each open window (floatAbove). */
    void forEachWindow (const std::function<void (yup::Component&)>& f) const;
    std::size_t numWindows() const noexcept { return windows.size(); }

    /** Puts the settings of the plugins whose window is or was open into the model. */
    void captureSettings();

    // ==== Controls (engine/core/PluginControls.h)
    /** While on for a block, each parameter moved in its plugin's window becomes a control of the block.
        Turning it on opens the window; closing that turns it off. Returns why it can't ("" = it does). */
    std::string configure (const std::string& nodeId, bool on);
    bool isConfiguring (const std::string& nodeId) const { return ! nodeId.empty() && configuring == nodeId; }
    /** What went wrong while configuring, once ("" = nothing). */
    std::string takeConfigureProblem() { return std::exchange (configureProblem, {}); }
    /** A control's value (0..1) in the plugin's own words ("-6.0 dB"); "" if no plugin runs there. */
    std::string controlText (const std::string& nodeId, int slot, float value) const;

    // ==== PluginHost
    void load (const PluginSlotPtr& slot) override;
    void restart (const PluginSlotPtr& slot) override;
    void controlsChanged (const PluginSlotPtr& slot) override;
    void dispose (std::unique_ptr<PluginInstance> plugin) override;

private:
    class Hosted;
    class Window;
    struct Job
    {
        enum class Kind { load, restart, controls };
        std::weak_ptr<PluginSlot> slot;
        Kind kind = Kind::load;
    };

    void addJob (const PluginSlotPtr& slot, Job::Kind kind);
    void wake();
    void runJobs();
    void loadNow (const PluginSlotPtr& slot);
    std::map<std::string, PluginSlotPtr> slotsById() const;
    bool capture (const std::string& nodeId, const PluginSlotPtr& slot);
    void followControls (const std::map<std::string, PluginSlotPtr>& slots, double now);
    void addMovedControls();
    void applySettings (const std::map<std::string, PluginSlotPtr>& slots);
    yup::ResultValue<yup::AudioPluginDescription> describe (const PluginRef& ref);

    std::shared_ptr<PluginManager*> alive;  // for calls that arrive after this is gone
    yup::VST3Format vst3;
    yup::AUFormat audioUnits;

    std::mutex lock;  // jobs, disposed
    std::vector<Job> jobs;
    std::vector<std::unique_ptr<PluginInstance>> disposed;
    bool busy = false;  // an AU's prepareToPlay runs the event loop: no second job in the middle of one

    Engine* engine = nullptr;
    RigSession* session = nullptr;
    std::map<std::string, std::unique_ptr<Window>> windows;  // by node id
    std::vector<std::string> closing;  // windows whose close button was pressed
    double nextCheck = 0.0;
    std::string configuring, configureProblem;
    double followedAt = 0.0;  // a control was moved in a plugin's window: saved once it rests

    std::unique_ptr<yup::AudioPluginScanner> scanner;
    std::shared_ptr<yup::AudioPluginDatabase> database;
    std::vector<PluginEntry> plugins;
    std::vector<std::string> failed;
    bool scanning = false, scanned = false;
    int revision = 0;
};

} // namespace tubarig
