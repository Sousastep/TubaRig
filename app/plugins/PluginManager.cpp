// SPDX-License-Identifier: GPL-2.0-or-later
#include "PluginManager.h"

#include "app/plugins/PluginParams.h"
#include "app/plugins/ScanWorker.h"
#include "app/ui/Theme.h"
#include "engine/control/ControlProtocol.h"
#include "engine/graph/RigEdits.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace tubarig
{

namespace
{
/** What a plugin asks about the tempo and the transport. */
class PlayHead final : public yup::AudioPlayHead
{
public:
    void set (const TempoContext& tempo, double sampleRate, std::int64_t position) noexcept
    {
        info.setBpm (tempo.bpm);
        info.setTimeSignature (TimeSignature { static_cast<int> (tempo.beatsPerBar), 4 });
        info.setPpqPosition (tempo.beatAtBlockStart);
        info.setPpqPositionOfLastBarStart (std::floor (tempo.beatAtBlockStart / tempo.beatsPerBar) * tempo.beatsPerBar);
        info.setIsPlaying (tempo.playing);
        info.setTimeInSamples (position);
        info.setTimeInSeconds (static_cast<double> (position) / sampleRate);
    }

    std::optional<PositionInfo> getPosition() const override { return info; }

private:
    PositionInfo info;
};

std::string toBase64 (const yup::MemoryBlock& data)
{
    return data.isEmpty() ? std::string() : yup::Base64::toBase64 (data.getData(), data.getSize()).toStdString();
}

yup::MemoryBlock fromBase64 (const std::string& text)
{
    yup::MemoryOutputStream out;
    yup::Base64::convertFromBase64 (out, yup::String (text));
    return out.getMemoryBlock();
}

std::string formatOf (yup::AudioPluginFormatType type) { return type == yup::AudioPluginFormatType::audioUnit ? "au" : "vst3"; }

PluginRef refOf (const yup::AudioPluginDescription& d)
{
    return { formatOf (d.formatType), d.identifier.toStdString(), d.vendor.toStdString(), d.name.toStdString(), d.fileOrBundlePath.toStdString() };
}
} // namespace

//==============================================================================
/** A plugin that runs. */
class PluginManager::Hosted final : public PluginInstance
{
public:
    Hosted (std::unique_ptr<yup::AudioPluginInstance> p, double rate, int maxBlock)
        : plugin (std::move (p))
        , sampleRate (rate)
        , block (maxBlock)
    {
        // As many channels as it uses; those after the first two stay silent (a sidechain)
        const auto& d = plugin->getDescription();
        const auto& layout = plugin->getBusLayout();
        channels = std::clamp (std::max ({ 2, d.numInputChannels, d.numOutputChannels, layout.getNumAudioInputChannels(), layout.getNumAudioOutputChannels() }), 2, maxChannels);
        outputs = std::max (d.numOutputChannels, layout.getNumAudioOutputChannels());
        spare.assign (static_cast<std::size_t> (std::max (0, channels - 2) * block), 0.0f);
        midi.ensureSize (2048);
        prepare();
    }

    void prepare() { plugin->prepareToPlay (yup::AudioSpec (static_cast<float> (sampleRate), block)); }

    void process (float* const* stereo, int n, const TempoContext& tempo) noexcept override
    {
        float* all[maxChannels] = { stereo[0], stereo[1] };
        for (int ch = 2; ch < channels; ++ch)
        {
            all[ch] = spare.data() + static_cast<std::ptrdiff_t> ((ch - 2) * block);
            std::fill_n (all[ch], n, 0.0f);
        }
        yup::AudioBuffer<float> buffer (all, channels, n);
        midi.clear();
        params.clear();
        playHead.set (tempo, sampleRate, position);
        position += n;
        yup::AudioProcessContext<float> context { buffer, midi, params, &playHead, {}, {}, nullptr };
        plugin->processBlock (context);
        if (outputs == 1)
            std::copy_n (stereo[0], n, stereo[1]);
    }

    int latency() { return plugin->getLatencySamples(); }

    std::string readSettings() const
    {
        yup::MemoryBlock data;
        return plugin->saveStateIntoMemory (data).wasOk() ? toBase64 (data) : std::string();
    }

    void loadSettings (const std::string& settings)
    {
        const auto data = fromBase64 (settings.empty() ? defaults : settings);
        if (! data.isEmpty())
            plugin->loadStateFromMemory (data);
    }

    /** Changes when a parameter moves. */
    std::vector<float> paramValues() const
    {
        std::vector<float> values;
        for (const auto& p : plugin->getParameters())
            values.push_back (p->isReadOnly() ? 0.0f : p->getNormalizedValue());
        return values;
    }

    static constexpr int maxChannels = 16;
    std::unique_ptr<yup::AudioPluginInstance> plugin;
    std::string defaults;  // its settings as it came

private:
    double sampleRate;
    int block, channels = 2, outputs = 2;
    std::vector<float> spare;
    yup::MidiBuffer midi;
    yup::ParameterChangeBuffer params;
    PlayHead playHead;
    std::int64_t position = 0;
};

//==============================================================================
/** A plugin's own window, or its parameters if it has none. Keeps the plugin alive. */
class PluginManager::Window final : public yup::DocumentWindow
{
public:
    Window (const yup::String& title, PluginSlotPtr s, std::unique_ptr<yup::AudioProcessorEditor> own, std::function<void()> closed)
        : yup::DocumentWindow (yup::ComponentNative::Options().withResizableWindow (own == nullptr || own->isResizable()), theme::colors.paper)
        , slot (std::move (s))
        , editor (std::move (own))
        , onClose (std::move (closed))
    {
        setTitle (title);
        auto& hosted = static_cast<Hosted&> (*slot->getInstance());
        lastValues = hosted.paramValues();
        if (editor != nullptr)
        {
            size = editor->getPreferredSize();
            if (editor->isResizable() && editor->shouldPreserveAspectRatio())
                if (const auto ratio = editor->getPreferredAspectRatioSize(); ratio.getWidth() > 0 && ratio.getHeight() > 0)
                    setWindowAspectRatio (static_cast<float> (ratio.getWidth()) / static_cast<float> (ratio.getHeight()));
        }
        else
        {
            params = std::make_unique<PluginParams> (*hosted.plugin);
            size = params->preferredSize();
            addAndMakeVisible (*params);
        }
    }

    ~Window() override
    {
        editor.reset();  // before the plugin
        params.reset();
    }

    void resized() override
    {
        if (editor != nullptr)
            editor->setBounds (getLocalBounds());
        else if (params != nullptr)
            params->setBounds (getLocalBounds());
    }

    /** Shows it. The plugin's view goes in only then: some draw nothing if put in a hidden window (Pro-Q 3). */
    void open()
    {
        centreWithSize (size);
        setVisible (true);
        toFront (true);
        if (editor != nullptr)
        {
            addAndMakeVisible (*editor);
            editor->setBounds (getLocalBounds());
            editor->attachedToNative();
        }
    }

    void userTriedToCloseWindow() override { onClose(); }

    /** A parameter moved since the last call and has stayed put since the one before. */
    bool settled()
    {
        if (params != nullptr)
            params->refresh();
        auto now = static_cast<Hosted&> (*slot->getInstance()).paramValues();
        const bool moved = now != lastValues;
        lastValues = std::move (now);
        const bool done = moving && ! moved;
        moving = moved;
        return done;
    }

    const PluginSlotPtr slot;
    yup::Size<int> size { 480, 320 };

private:
    std::unique_ptr<yup::AudioProcessorEditor> editor;
    std::unique_ptr<PluginParams> params;
    std::function<void()> onClose;
    std::vector<float> lastValues;
    bool moving = false;
};

//==============================================================================
PluginManager::PluginManager()
    : alive (std::make_shared<PluginManager*> (this))
{
}

PluginManager::~PluginManager()
{
    *alive = nullptr;
    detach();
    if (scanner != nullptr)
        scanner->cancelPendingScans();
    scanner.reset();
    disposed.clear();
}

bool PluginManager::startAsScanWorker (const yup::String& commandLine) { return scanworker::start (commandLine); }

void PluginManager::attach (Engine& e, RigSession& s)
{
    engine = &e;
    session = &s;
    s.beforeSave = [this] { captureSettings(); };
}

void PluginManager::detach()
{
    if (session != nullptr)
    {
        captureSettings();
        session->beforeSave = nullptr;
    }
    windows.clear();
    engine = nullptr;
    session = nullptr;
}

// ==== Jobs (any thread adds, the main thread does them)
void PluginManager::wake()
{
    yup::MessageManager::callAsync ([self = alive]
    {
        if (*self != nullptr)
            (*self)->runJobs();
    });
}

void PluginManager::load (const PluginSlotPtr& slot)
{
    {
        const std::lock_guard<std::mutex> guard (lock);
        jobs.push_back ({ slot, false });
    }
    wake();
}

void PluginManager::restart (const PluginSlotPtr& slot)
{
    {
        const std::lock_guard<std::mutex> guard (lock);
        jobs.push_back ({ slot, true });
    }
    wake();
}

void PluginManager::dispose (std::unique_ptr<PluginInstance> plugin)
{
    {
        const std::lock_guard<std::mutex> guard (lock);
        disposed.push_back (std::move (plugin));
    }
    wake();
}

void PluginManager::runJobs()
{
    if (busy)
        return;  // the one that runs goes on with the rest
    busy = true;
    for (;;)
    {
        std::vector<std::unique_ptr<PluginInstance>> gone;
        PluginSlotPtr slot;
        bool again = false, any = false;
        {
            const std::lock_guard<std::mutex> guard (lock);
            gone.swap (disposed);
            if (! jobs.empty())
            {
                any = true;
                slot = jobs.front().slot.lock();
                again = jobs.front().restart;
                jobs.erase (jobs.begin());
            }
        }
        const bool none = gone.empty() && ! any;
        gone.clear();
        if (none)
            break;
        if (slot == nullptr)
            continue;
        if (! again)
        {
            loadNow (slot);
        }
        else if (auto* hosted = static_cast<Hosted*> (slot->getInstance()))  // else it is still to be loaded
        {
            slot->pause();
            hosted->prepare();
            slot->resume();
        }
    }
    busy = false;
}

yup::ResultValue<yup::AudioPluginDescription> PluginManager::describe (const PluginRef& ref)
{
    auto& format = ref.format == "au" ? static_cast<yup::AudioPluginFormat&> (audioUnits) : static_cast<yup::AudioPluginFormat&> (vst3);
    yup::StringArray paths { yup::String (ref.path) };
    for (const auto& e : plugins)  // it moved
        if (e.ref.format == ref.format && e.ref.identifier == ref.identifier)
            paths.addIfNotAlreadyThere (yup::String (e.ref.path));
    for (const auto& path : paths)
    {
        const yup::File file { yup::File::isAbsolutePath (path) ? path : yup::String() };
        if (ref.format != "au" && ! file.exists())
            continue;
        auto found = format.scanFile (file);
        if (found.failed())
            continue;
        for (const auto& d : found.getReference())
            if (d.identifier == yup::String (ref.identifier))
                return yup::makeResultValueOk (yup::AudioPluginDescription (d));
    }
    return yup::makeResultValueFail ("It isn't installed on this Mac");
}

void PluginManager::loadNow (const PluginSlotPtr& slot)
{
    const auto ref = PluginRef::parse (slot->ref);
    if (! ref || (ref->format != "au" && ref->format != "vst3"))
        return slot->fail ("Not an AU or VST3 plugin");
    auto description = describe (*ref);
    if (description.failed())
        return slot->fail (description.getErrorMessage().toStdString());

    yup::AudioPluginHostContext context;
    context.sampleRate = static_cast<float> (slot->sampleRate);
    context.maxBlockSize = slot->maxBlock;
    context.hostName = "TubaRig";
    context.hostVendor = "SousaStep";
    context.hostVersion = TUBARIG_VERSION;
    auto& format = ref->format == "au" ? static_cast<yup::AudioPluginFormat&> (audioUnits) : static_cast<yup::AudioPluginFormat&> (vst3);
    auto loaded = format.loadPlugin (description.getReference(), context);
    if (loaded.failed())
        return slot->fail (("It didn't open: " + loaded.getErrorMessage()).toStdString());

    auto hosted = std::make_unique<Hosted> (std::move (loaded).getValue(), slot->sampleRate, slot->maxBlock);
    hosted->defaults = hosted->readSettings();
    if (const auto settings = slot->getState(); ! settings.empty())
        hosted->loadSettings (settings);
    slot->setLatency (hosted->latency());
    slot->publish (std::move (hosted));
    ++revision;
    if (slot->getLatency() != 0 && engine != nullptr)
        engine->recompile();  // the paths beside it wait for it
}

// ==== Main window timer
std::map<std::string, PluginSlotPtr> PluginManager::slotsById() const
{
    std::map<std::string, PluginSlotPtr> slots;
    if (engine != nullptr)
        for (const auto& n : engine->getNodes())
            if (auto slot = n.node->getPlugin())
                slots[n.id] = std::move (slot);
    return slots;
}

void PluginManager::update()
{
    if (engine == nullptr || busy)
        return;
    for (const auto& id : std::exchange (closing, {}))
    {
        captureSettings();
        windows.erase (id);
    }
    const auto now = yup::Time::getMillisecondCounterHiRes();
    if (now < nextCheck)
        return;
    nextCheck = now + 250.0;

    const auto slots = slotsById();
    // A window goes with its plugin (deleted, swapped, a new sample rate)
    for (auto it = windows.begin(); it != windows.end();)
    {
        const auto slot = slots.find (it->first);
        it = slot == slots.end() || slot->second != it->second->slot ? windows.erase (it) : std::next (it);
    }

    bool moved = false;
    for (const auto& [id, slot] : slots)
        if (auto* hosted = static_cast<Hosted*> (slot->getInstance()))
            if (const int latency = std::clamp (hosted->latency(), 0, PluginSlot::maxLatency); latency != slot->getLatency())
            {
                slot->setLatency (latency);
                moved = true;
            }
    if (moved)
        engine->recompile();

    if (engine->isReplaying())
        return;  // the take's plugins, not the model's
    applySettings (slots);
    bool changed = false;
    for (const auto& [id, window] : windows)
        if (window->settled())
            changed = capture (id, window->slot) || changed;
    if (changed)
        session->commit (false);
}

void PluginManager::applySettings (const std::map<std::string, PluginSlotPtr>& slots)
{
    for (const auto& [id, slot] : slots)
    {
        auto* hosted = static_cast<Hosted*> (slot->getInstance());
        if (hosted == nullptr || edits::filePath (session->getModel(), id, "plugin") != slot->ref)
            continue;
        const auto wanted = edits::pluginState (session->getModel(), id);
        if (wanted == slot->getState())
            continue;
        hosted->loadSettings (wanted);
        slot->setState (wanted);
    }
}

bool PluginManager::capture (const std::string& id, const PluginSlotPtr& slot)
{
    auto* hosted = static_cast<Hosted*> (slot->getInstance());
    if (hosted == nullptr || edits::filePath (session->getModel(), id, "plugin") != slot->ref
        || edits::pluginState (session->getModel(), id) != slot->getState())  // the model has newer ones for it
        return false;
    auto settings = hosted->readSettings();
    if (settings.empty() || settings == slot->getState())
        return false;
    slot->setState (settings);
    return edits::setPluginState (session->getModelForEdit(), id, settings);
}

void PluginManager::captureSettings()
{
    if (session == nullptr || engine == nullptr || engine->isReplaying())
        return;
    bool changed = false;
    for (const auto& [id, window] : windows)
        changed = capture (id, window->slot) || changed;
    if (changed)
        session->commit (false);
}

// ==== Windows
std::string PluginManager::openWindow (const std::string& id)
{
    if (const auto open = windows.find (id); open != windows.end())
    {
        open->second->toFront (true);
        return {};
    }
    const auto slots = slotsById();
    const auto it = slots.find (id);
    if (it == slots.end())
        return engine != nullptr && engine->isPowered() ? "No plugin runs there" : "Turn the power on to open the plugin's window";
    const auto& slot = it->second;
    if (slot->getStatus() == PluginSlot::Status::failed)
        return slot->getError();
    auto* hosted = static_cast<Hosted*> (slot->getInstance());
    if (hosted == nullptr)
        return "The plugin is still loading";

    std::unique_ptr<yup::AudioProcessorEditor> editor;
    if (hosted->plugin->hasEditor())
        editor.reset (hosted->plugin->createEditor());
    const auto ref = PluginRef::parse (slot->ref);
    auto window = std::make_unique<Window> (yup::String (ref->name) + " - " + yup::String (edits::spokenName (session->getModel(), id)), slot, std::move (editor),
                                            [this, id] { closing.push_back (id); });  // not in the middle of its own event
    window->open();
    windows[id] = std::move (window);
    return {};
}

void PluginManager::forEachWindow (const std::function<void (yup::Component&)>& f) const
{
    for (const auto& [id, window] : windows)
        f (*window);
}

// ==== What is installed
void PluginManager::scan (bool again)
{
    if (scanning)
        return;
    if (scanner == nullptr)
    {
        scanner = std::make_unique<yup::AudioPluginScanner>();
        scanner->addFormat (std::make_unique<yup::VST3Format>());
        scanner->addFormat (std::make_unique<yup::AUFormat>());
        database = std::make_shared<yup::AudioPluginDatabase>();
        const auto folder = control::appDataDirectory();
        folder.createDirectory();
        if (database->open (folder.getChildFile ("plugins.db")).wasOk())
            scanner->setDatabase (database);
        scanner->setOutOfProcessScanning (scanworker::options());
    }
    if (again && database->isOpen())
    {
        for (const auto& f : database->getFailures())
            database->invalidate (f.file);
        database->clearBlacklist();
    }
    scanning = true;
    ++revision;
    scanner->scanDefaultsAsync ([self = alive] (yup::AudioPluginScanner::ScanResult result)
    {
        yup::MessageManager::callAsync ([self, result = std::move (result)]
        {
            auto* manager = *self;
            if (manager == nullptr)
                return;
            manager->plugins.clear();
            for (const auto& d : result.discovered)
                if (d.isEffect && ! d.isInstrument && ! d.isV3)
                    manager->plugins.push_back ({ refOf (d), d.category.toStdString() });
            pluginlist::sort (manager->plugins);
            manager->failed.clear();
            for (const auto* paths : { &result.failedPaths, &result.blacklistedPaths })
                for (const auto& p : *paths)
                    manager->failed.push_back (p.toStdString());
            manager->scanning = false;
            manager->scanned = true;
            ++manager->revision;
        });
    });
}

} // namespace tubarig
