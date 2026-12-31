// SPDX-License-Identifier: GPL-2.0-or-later
// What the Plugin block needs from a plugin host. The engine knows nothing of AU or VST3: the Mac
// app sets a host (app/plugins/PluginManager) and so does tubarig-render there
// (cli/OfflinePlugins); without one (the Pi, the RTSan build, tests) a Plugin block passes its
// input through.
#pragma once

#include "engine/core/PluginControls.h"
#include "engine/core/Tempo.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace tubarig
{

/** Which plugin a Plugin block runs, as its file slot holds it:
    "plugin:<format>|<identifier>|<vendor>|<name>|<path>" (format "au" or "vst3"; an AU has no path). */
struct PluginRef
{
    std::string format, identifier, vendor, name, path;

    std::string toString() const;
    static std::optional<PluginRef> parse (const std::string& text);
    /** Whether a file slot's value names a plugin (not a file on disk). */
    static bool isPlugin (const std::string& path) { return path.rfind ("plugin:", 0) == 0; }
};

/** One running plugin. Made and destroyed by the host on the main thread. */
class PluginInstance
{
public:
    virtual ~PluginInstance() = default;
    /** Audio thread: stereo, in place, at most the prepared block size. key: the sidechain, stereo, or
        nullptr if nothing is wired there. */
    virtual void process (float* const* stereo, const float* const* key, int numSamples, const TempoContext& tempo, const PluginControlValues& controls) noexcept = 0;
};

class PluginHost;

/** The link between a Plugin block and the host: the block opens one, the host puts the plugin in
    it when it has loaded, the audio thread finds it there. */
class PluginSlot
{
public:
    enum class Status { loading, ready, failed };

    PluginSlot (PluginHost& host, std::string ref, std::string state, double sampleRate, int maxBlock);
    ~PluginSlot();
    PluginSlot (const PluginSlot&) = delete;
    PluginSlot& operator= (const PluginSlot&) = delete;

    const std::string ref;
    const double sampleRate;
    const int maxBlock;

    /** The plugin's settings (base64) as last loaded into it or read from it. Any thread but audio. */
    std::string getState() const;
    void setState (std::string state);

    /** Which of the plugin's parameters the block's controls move. Any thread but audio. A changed one
        rests until the host has found its parameter (enableControls). True if any changed. */
    bool setControls (std::vector<PluginControl> controls);
    std::vector<PluginControl> getControls() const;

    Status getStatus() const noexcept { return status.load (std::memory_order_acquire); }
    std::string getError() const;
    int getLatency() const noexcept { return latency.load (std::memory_order_relaxed); }

    // ==== Audio thread
    /** The plugin, or nullptr while there is none; call leave() after using it, either way. */
    PluginInstance* enter() noexcept
    {
        inUse.store (true, std::memory_order_seq_cst);
        return active.load (std::memory_order_seq_cst);
    }
    void leave() noexcept { inUse.store (false, std::memory_order_seq_cst); }
    /** A bit for each control slot in use. */
    unsigned usedControls() const noexcept { return usable.load (std::memory_order_acquire); }

    // ==== The host, main thread
    static constexpr int maxLatency = 65536;
    void setLatency (int samples) noexcept;
    void enableControls (unsigned slots) noexcept { usable.store (slots, std::memory_order_release); }
    /** The plugin is prepared: the audio thread may run it. */
    void publish (std::unique_ptr<PluginInstance> plugin);
    void fail (std::string error);
    /** Takes the plugin from the audio thread (waits for the callback using it) until resume(). */
    void pause() noexcept;
    void resume() noexcept;
    PluginInstance* getInstance() const noexcept { return instance.get(); }

private:
    PluginHost& host;
    std::unique_ptr<PluginInstance> instance;
    std::atomic<PluginInstance*> active { nullptr };
    std::atomic<bool> inUse { false };
    std::atomic<int> latency { 0 };
    std::atomic<Status> status { Status::loading };
    mutable std::mutex lock;
    std::string state, error;
    std::vector<PluginControl> controls;
    std::atomic<unsigned> usable { 0 };
};

using PluginSlotPtr = std::shared_ptr<PluginSlot>;

/** Loads plugins. The calls below come from any thread but the audio thread and return at once;
    the work is done on the main thread (but see isOffline). */
class PluginHost
{
public:
    virtual ~PluginHost() = default;

    virtual void load (const PluginSlotPtr& slot) = 0;
    /** The rig starts fresh (power on, Rec): the plugin forgets its tails, keeping its settings. */
    virtual void restart (const PluginSlotPtr& slot) = 0;
    /** The slot has other controls (setControls): find their parameters, then enableControls(). */
    virtual void controlsChanged (const PluginSlotPtr& slot) = 0;
    /** A slot is gone: destroy its plugin on the main thread. */
    virtual void dispose (std::unique_ptr<PluginInstance> plugin) = 0;

    // ==== Offline renders
    /** The calls above, made on the main thread, are done when they return: a plugin runs from the
        first sample. */
    virtual bool isOffline() const noexcept { return false; }
    /** A render calls this between callbacks: plugins do work of their own on the main thread. True if
        a plugin came late with a latency: compile the rig again. */
    virtual bool idle() { return false; }

    /** nullptr: no plugins here. Set before any engine runs, cleared after the last is gone. */
    static PluginHost* current() noexcept;
    static void setCurrent (PluginHost* host) noexcept;
};

} // namespace tubarig
