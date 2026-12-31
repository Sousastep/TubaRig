// SPDX-License-Identifier: GPL-2.0-or-later
#include "OfflinePlugins.h"

#if TUBARIG_HOSTS_PLUGINS

 #include "hosting/HostedPlugin.h"

 #include <yup_events/yup_events.h>

 #include <CoreFoundation/CoreFoundation.h>

 #include <chrono>
 #include <mutex>
 #include <optional>
 #include <thread>
 #include <utility>
 #include <vector>

class OfflinePlugins::Host final : public tubarig::PluginHost
{
public:
    explicit Host (bool isOfflineRender)
        : offline (isOfflineRender)
    {
        setCurrent (this);
    }
    ~Host() override { setCurrent (nullptr); }

    void load (const tubarig::PluginSlotPtr& slot) override { add (slot, Kind::load); }
    void restart (const tubarig::PluginSlotPtr& slot) override { add (slot, Kind::restart); }
    void controlsChanged (const tubarig::PluginSlotPtr& slot) override { add (slot, Kind::controls); }

    void dispose (std::unique_ptr<tubarig::PluginInstance> plugin) override
    {
        if (! isMainThread())
        {
            const std::lock_guard<std::mutex> guard (lock);
            disposed.push_back (std::move (plugin));
        }
    }

    bool isOffline() const noexcept override { return true; }

    bool idle() override
    {
        // Calls from the engine's compile thread (--bench) wait for this one
        std::vector<Job> late;
        std::vector<std::unique_ptr<tubarig::PluginInstance>> gone;
        {
            const std::lock_guard<std::mutex> guard (lock);
            late.swap (jobs);
            gone.swap (disposed);
        }
        gone.clear();
        bool recompile = false;
        for (const auto& job : late)
            if (const auto slot = job.slot.lock())
            {
                run (*slot, job.kind);
                recompile = recompile || (job.kind == Kind::load && slot->getLatency() != 0);
            }

        if (used())
            if (const auto now = std::chrono::steady_clock::now(); now >= nextTurn)
            {
                runEventLoop (0.0);
                nextTurn = now + std::chrono::milliseconds (10);
            }
        return recompile;
    }

    bool used() const noexcept { return events.has_value(); }

private:
    enum class Kind { load, restart, controls };
    struct Job
    {
        std::weak_ptr<tubarig::PluginSlot> slot;
        Kind kind;
    };

    bool isMainThread() const { return std::this_thread::get_id() == mainThread; }

    void add (const tubarig::PluginSlotPtr& slot, Kind kind)
    {
        if (isMainThread())
            return run (*slot, kind);
        const std::lock_guard<std::mutex> guard (lock);
        jobs.push_back ({ slot, kind });
    }

    void run (tubarig::PluginSlot& slot, Kind kind)
    {
        if (kind == Kind::load)
        {
            if (! used())
                events.emplace();  // plugins need a message thread
            if (formats == nullptr)
                formats = std::make_unique<tubarig::PluginFormats>();
            // Many finish taking in their settings on the event loop
            formats->open (slot, elsewhere (slot), offline, [] { runEventLoop (0.05); });
            return;
        }
        auto* hosted = static_cast<tubarig::HostedPlugin*> (slot.getInstance());
        if (hosted == nullptr)
            return;
        if (kind == Kind::controls)
        {
            slot.enableControls (hosted->link (slot.getControls()));
            return;
        }
        slot.pause();
        hosted->prepare();
        slot.resume();
    }

    /** Where a VST3 of that file name would be, if the rig came from another Mac or user. */
    yup::StringArray elsewhere (const tubarig::PluginSlot& slot) const
    {
        yup::StringArray paths;
        const auto ref = tubarig::PluginRef::parse (slot.ref);
        if (! ref || ref->format != "vst3")
            return paths;
        const auto folders = yup::VST3Format().getDefaultSearchPaths();
        for (int i = 0; i < folders.getNumPaths(); ++i)
            paths.add (folders[i].getChildFile (yup::String (ref->path).fromLastOccurrenceOf ("/", false, false)).getFullPathName());
        return paths;
    }

    static void runEventLoop (double seconds)
    {
        const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double> (seconds);
        do
        {
            const double left = std::chrono::duration<double> (end - std::chrono::steady_clock::now()).count();
            if (CFRunLoopRunInMode (kCFRunLoopDefaultMode, left > 0.0 ? left : 0.0, false) == kCFRunLoopRunFinished)
                break;  // nothing there to run
        } while (std::chrono::steady_clock::now() < end);
    }

    const bool offline;
    const std::thread::id mainThread = std::this_thread::get_id();
    std::optional<yup::ScopedYupInitialiser_GUI> events;
    std::unique_ptr<tubarig::PluginFormats> formats;
    std::chrono::steady_clock::time_point nextTurn;
    std::mutex lock;  // jobs, disposed
    std::vector<Job> jobs;
    std::vector<std::unique_ptr<tubarig::PluginInstance>> disposed;
};

OfflinePlugins::OfflinePlugins (bool offline)
    : host (std::make_unique<Host> (offline))
{
}

bool OfflinePlugins::used() const { return host->used(); }

#else

class OfflinePlugins::Host
{
};

OfflinePlugins::OfflinePlugins (bool) {}

bool OfflinePlugins::used() const { return false; }

#endif

OfflinePlugins::~OfflinePlugins() = default;
