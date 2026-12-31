// SPDX-License-Identifier: GPL-2.0-or-later
#include "PluginManager.h"

#include "app/plugins/PluginParams.h"
#include "app/plugins/ScanWorker.h"
#include "app/ui/Theme.h"
#include "engine/control/ControlProtocol.h"
#include "engine/bindings/BindingModel.h"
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
        params.reserve (plugincontrols::count);
        for (const auto& param : plugin->getParameters())
            parameterList.push_back (param);
        prepare();
    }

    void prepare() { plugin->prepareToPlay (yup::AudioSpec (static_cast<float> (sampleRate), block)); }

    void process (float* const* stereo, int n, const TempoContext& tempo, const PluginControlValues& controls) noexcept override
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
        for (int k = 0; k < plugincontrols::count; ++k)
        {
            // A control's value goes to the plugin when it changes, or when the plugin has lost it
            auto& c = links[k];
            const int index = c.index.load (std::memory_order_acquire);
            if ((controls.used & (1u << k)) == 0 || index < 0)
                continue;
            const float v = controls.value[k];
            c.wanted.store (v, std::memory_order_relaxed);
            if (! c.lost.exchange (false, std::memory_order_acq_rel) && c.sent.load (std::memory_order_relaxed) == v)
                continue;
            c.sent.store (v, std::memory_order_relaxed);
            parameterList[static_cast<std::size_t> (index)]->setNormalizedValue (v);
            params.addChange (index, v, 0);
        }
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
        for (auto& c : links)
            c.lost.store (true, std::memory_order_release);  // the rig's values win
    }

    /** Main thread: finds the controls' parameters. Returns the slots that have one. A new one gets the
        block's value; but one just picked by moving it (`picked`: its value then) isn't sent back there. */
    unsigned link (const std::vector<PluginControl>& controls)
    {
        unsigned found = 0;
        for (int k = 0; k < plugincontrols::count; ++k)
        {
            int index = -1;
            for (const auto& c : controls)
                for (std::size_t i = 0; c.slot == k && index < 0 && i < parameterList.size(); ++i)
                    if (parameterList[i]->getID() == yup::String (c.id))
                        index = static_cast<int> (i);
            if (index != links[k].index.load (std::memory_order_relaxed))
            {
                auto& c = links[k];
                const auto pick = index >= 0 ? picked.find (static_cast<std::size_t> (index)) : picked.end();
                const bool handPicked = pick != picked.end();
                if (handPicked)
                {
                    c.sent.store (pick->second, std::memory_order_relaxed);
                    c.seen = pick->second;
                    c.seenAt = yup::Time::getMillisecondCounterHiRes() + 150.0;  // the new plan lands first
                    picked.erase (pick);
                }
                c.lost.store (! handPicked, std::memory_order_release);
                c.index.store (index, std::memory_order_release);
            }
            if (index >= 0)
                found |= 1u << k;
        }
        return found;
    }

    /** The control slot that moves parameter `index`, or -1. */
    int slotOf (std::size_t index) const
    {
        for (int k = 0; k < plugincontrols::count; ++k)
            if (links[k].index.load (std::memory_order_relaxed) == static_cast<int> (index))
                return k;
        return -1;
    }

    /** One control's parameter, as the audio thread and the main thread see it. */
    struct Link
    {
        std::atomic<int> index { -1 };
        std::atomic<float> sent { -1.0f }, wanted { -1.0f };  // the last value given to the plugin; the block's now
        std::atomic<bool> lost { true };                      // give it again
        // Main thread
        float seen = -1.0f;
        double seenAt = 0.0;
    };
    Link links[plugincontrols::count];
    std::map<std::size_t, float> picked;  // by parameter

    /** Changes when a parameter moves that isn't a control (those are saved with the block). */
    std::vector<float> paramValues() const
    {
        std::vector<float> values;
        for (std::size_t i = 0; i < parameterList.size(); ++i)
            values.push_back (parameterList[i]->isReadOnly() || slotOf (i) >= 0 ? 0.0f : parameterList[i]->getNormalizedValue());
        return values;
    }

    const std::vector<yup::AudioParameter::Ptr>& parameters() const noexcept { return parameterList; }

    static constexpr int maxChannels = 16;
    std::unique_ptr<yup::AudioPluginInstance> plugin;
    std::string defaults;  // its settings as it came

private:
    std::vector<yup::AudioParameter::Ptr> parameterList;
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

    /** Configure: the parameters moved since the last call (indices), but the controls and those it can't move. */
    std::vector<std::size_t> takeMoved()
    {
        const auto& hosted = static_cast<Hosted&> (*slot->getInstance());
        const auto& all = hosted.parameters();
        std::vector<std::size_t> moved;
        for (std::size_t i = 0; i < std::min (all.size(), watched.size()); ++i)
        {
            const float now = all[i]->getNormalizedValue();
            // A control goes on being watched, or taking it out would look like a move
            const bool isControl = hosted.slotOf (i) >= 0;
            if (! isControl && std::abs (now - watched[i]) <= 0.002f)
                continue;
            watched[i] = now;
            if (! isControl && ! all[i]->isReadOnly() && all[i]->isAutomatable())
                moved.push_back (i);
        }
        return moved;
    }
    void watchAgain()
    {
        watched.clear();
        for (const auto& p : static_cast<Hosted&> (*slot->getInstance()).parameters())
            watched.push_back (p->getNormalizedValue());
    }

    const PluginSlotPtr slot;
    yup::Size<int> size { 480, 320 };

private:
    std::unique_ptr<yup::AudioProcessorEditor> editor;
    std::unique_ptr<PluginParams> params;
    std::function<void()> onClose;
    std::vector<float> lastValues, watched;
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

void PluginManager::addJob (const PluginSlotPtr& slot, Job::Kind kind)
{
    {
        const std::lock_guard<std::mutex> guard (lock);
        jobs.push_back ({ slot, kind });
    }
    wake();
}

void PluginManager::load (const PluginSlotPtr& slot) { addJob (slot, Job::Kind::load); }
void PluginManager::restart (const PluginSlotPtr& slot) { addJob (slot, Job::Kind::restart); }
void PluginManager::controlsChanged (const PluginSlotPtr& slot) { addJob (slot, Job::Kind::controls); }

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
        bool any = false;
        auto kind = Job::Kind::load;
        {
            const std::lock_guard<std::mutex> guard (lock);
            gone.swap (disposed);
            if (! jobs.empty())
            {
                any = true;
                slot = jobs.front().slot.lock();
                kind = jobs.front().kind;
                jobs.erase (jobs.begin());
            }
        }
        const bool none = gone.empty() && ! any;
        gone.clear();
        if (none)
            break;
        if (slot == nullptr)
            continue;
        if (kind == Job::Kind::load)
        {
            loadNow (slot);
            continue;
        }
        auto* hosted = static_cast<Hosted*> (slot->getInstance());
        if (hosted == nullptr)
            continue;  // still to be loaded
        if (kind == Job::Kind::controls)
        {
            slot->enableControls (hosted->link (slot->getControls()));
        }
        else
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
    slot->enableControls (hosted->link (slot->getControls()));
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
    if (! configuring.empty() && windows.count (configuring) == 0)
        configuring.clear();
    const auto now = yup::Time::getMillisecondCounterHiRes();
    const auto slots = slotsById();
    if (! engine->isReplaying())
    {
        addMovedControls();
        followControls (slots, now);
    }
    if (now < nextCheck)
        return;
    nextCheck = now + 250.0;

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

// ==== Controls
std::string PluginManager::configure (const std::string& id, bool on)
{
    if (! on)
    {
        if (configuring == id)
            configuring.clear();
        return {};
    }
    if (engine != nullptr && engine->isReplaying())
        return "Not while a take plays";
    if (auto problem = openWindow (id); ! problem.empty())
        return problem;
    windows.at (id)->watchAgain();
    configuring = id;
    return {};
}

void PluginManager::addMovedControls()
{
    if (configuring.empty())
        return;
    const auto& id = configuring;
    const auto& window = *windows.at (id);
    if (edits::filePath (session->getModel(), id, "plugin") != window.slot->ref)
        return;
    const auto moved = windows.at (id)->takeMoved();
    // Many at once is a preset of the plugin's, not a hand on a knob
    if (moved.empty() || moved.size() > 4)
        return;

    // A Target left from before would take over a new control in its slot
    unsigned taken = 0;
    for (const auto& c : edits::pluginControls (session->getModel(), id))
        taken |= 1u << c.slot;
    for (const auto& b : BindingDescription::fromModel (session->getBindings()).blocks)
        if (b.type == "Target" && b.settings.str ("node", "") == id)
            if (const int slot = plugincontrols::slotOf (b.settings.str ("param", "")); slot >= 0)
                taken |= 1u << slot;

    auto& hosted = static_cast<Hosted&> (*window.slot->getInstance());
    bool added = false;
    for (const auto index : moved)
    {
        PluginControl control;
        while (control.slot < plugincontrols::count && (taken & (1u << control.slot)) != 0)
            ++control.slot;
        if (control.slot == plugincontrols::count)
        {
            configureProblem = "No more: 16 controls at most";
            break;
        }
        const auto& p = hosted.parameters()[index];
        control.id = p->getID().toStdString();
        control.def = p->convertToNormalizedValue (p->getDefaultValue());
        control.name = p->getName().toStdString();
        const float value = std::clamp (p->getNormalizedValue(), 0.0f, 1.0f);
        if (! edits::addPluginControl (session->getModelForEdit(), id, control, value))
            continue;
        hosted.picked[index] = value * 100.0f * 0.01f;  // as process() will see it
        taken |= 1u << control.slot;
        added = true;
    }
    if (added)
        session->commit();
}

/** A control's parameter moved in the plugin's window (or by a preset chosen there): the block's param
    goes along, unless a binding drives it; then the plugin gets the binding's value back. */
void PluginManager::followControls (const std::map<std::string, PluginSlotPtr>& slots, double now)
{
    std::optional<std::vector<Engine::BoundParam>> bound;
    for (const auto& [id, slot] : slots)
    {
        auto* hosted = static_cast<Hosted*> (slot->getInstance());
        const unsigned used = slot->usedControls();
        if (hosted == nullptr || used == 0 || edits::filePath (session->getModel(), id, "plugin") != slot->ref)
            continue;
        for (int k = 0; k < plugincontrols::count; ++k)
        {
            auto& c = hosted->links[k];
            const int index = c.index.load (std::memory_order_relaxed);
            if ((used & (1u << k)) == 0 || index < 0)
                continue;
            const float sent = c.sent.load (std::memory_order_relaxed);
            if (sent != c.seen)  // on its way there from this side: plugins take a moment to answer
            {
                c.seen = sent;
                c.seenAt = now;
            }
            if (now - c.seenAt < 150.0 || c.lost.load (std::memory_order_acquire) || c.wanted.load (std::memory_order_relaxed) != sent)
                continue;
            const auto& p = *hosted->parameters()[static_cast<std::size_t> (index)];
            const float is = p.getNormalizedValue();
            const float expected = p.convertToNormalizedValue (p.getMetadata().valueRange.snapToLegalValue (p.convertToDenormalizedValue (sent)));
            if (std::abs (is - expected) < 0.0005f)
                continue;
            if (! bound)
                bound = session->getBoundParams();
            const std::string param = plugincontrols::paramId (k);
            if (std::any_of (bound->begin(), bound->end(), [&, &node = id] (const auto& b) { return b.node == node && b.param == param; }))
            {
                c.lost.store (true, std::memory_order_release);
                c.seenAt = now;
                continue;
            }
            if (! edits::followPluginControl (session->getModelForEdit(), id, k, is))
                continue;
            const float value = is * 100.0f;
            for (const auto& n : engine->getNodes())
                if (n.id == id)
                    n.node->setParam (k, value);
            c.seen = value * 0.01f;
            c.sent.store (c.seen, std::memory_order_relaxed);  // after the block's: the plugin has it already
            followedAt = now;
        }
    }
    if (followedAt > 0.0 && now - followedAt > 300.0)
    {
        followedAt = 0.0;
        session->commit();
    }
}

std::string PluginManager::controlText (const std::string& id, int slot, float value) const
{
    if (engine != nullptr)
        for (const auto& n : engine->getNodes())
            if (n.id == id)
                if (const auto s = n.node->getPlugin(); s != nullptr && slot >= 0 && slot < plugincontrols::count)
                    if (const auto* hosted = static_cast<const Hosted*> (s->getInstance()))
                        if (const int index = hosted->links[slot].index.load (std::memory_order_relaxed); index >= 0)
                        {
                            const auto& p = *hosted->parameters()[static_cast<std::size_t> (index)];
                            return p.convertToString (p.convertToDenormalizedValue (std::clamp (value, 0.0f, 1.0f))).toStdString();
                        }
    return {};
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
