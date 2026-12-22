// SPDX-License-Identifier: GPL-2.0-or-later
#include "MidiDevices.h"

#include "engine/control/ControlProtocol.h"

#include <algorithm>
#include <chrono>

namespace tubarig
{

//==============================================================================
/** One open input: its callback runs on a CoreMIDI thread and only pushes into the slot's
    two queues. */
struct MidiDevices::OpenInput final : public yup::MidiInputCallback
{
    OpenInput (MidiDevices& o, int s, yup::MidiDeviceInfo i)
        : owner (o)
        , slot (s)
        , info (std::move (i))
    {
    }

    void handleIncomingMidiMessage (yup::MidiInput*, const yup::MidiMessage& m) override
    {
        const int size = m.getRawDataSize();
        const auto* d = m.getRawData();
        if (size < 1 || size > 3 || d[0] == 0xf8 || d[0] == 0xfe)  // sysex, clock, active sensing
            return;
        MidiInEvent e;
        e.status = d[0];
        e.data1 = size > 1 ? d[1] : 0;
        e.data2 = size > 2 ? d[2] : 0;
        e.size = static_cast<std::uint8_t> (size);
        owner.audioQueues[static_cast<std::size_t> (slot)].push (e);
        owner.uiQueues[static_cast<std::size_t> (slot)].push (e);
    }

    MidiDevices& owner;
    int slot;
    yup::MidiDeviceInfo info;
    std::unique_ptr<yup::MidiInput> device;
};

namespace
{
/** A slot for an identifier: the one it had this session, else a free one, else one whose
    device is closed now (taken from its old identifier). -1 = all in use. */
int assignSlot (std::map<yup::String, int>& slots, const yup::String& identifier, int maxSlots, const std::function<bool (int)>& inUse)
{
    if (const auto it = slots.find (identifier); it != slots.end())
        return it->second;
    for (int s = 0; s < maxSlots; ++s)
        if (std::none_of (slots.begin(), slots.end(), [s] (const auto& kv) { return kv.second == s; }))
        {
            slots[identifier] = s;
            return s;
        }
    for (auto it = slots.begin(); it != slots.end(); ++it)
    {
        const int slot = it->second;
        if (inUse (slot))
            continue;
        slots.erase (it);
        slots[identifier] = slot;
        return slot;
    }
    return -1;
}

std::vector<yup::var> savedList (const yup::var& parsed, const char* key)
{
    std::vector<yup::var> v;
    if (const auto* list = parsed.getProperty (key, {}).getArray())
        for (const auto& item : *list)
            v.push_back (item);
    return v;
}
} // namespace

//==============================================================================
MidiDevices::MidiDevices (Engine& e)
    : engine (e)
{
    load();
    refresh();
    listConnection = yup::MidiDeviceListConnection::make ([this] { refresh(); });
    engine.setMidiOutQueue (&outQueue);
    sender = std::thread ([this] { runSender(); });
}

MidiDevices::~MidiDevices()
{
    engine.setMidiOutQueue (nullptr);
    listConnection.reset();
    stopSender.store (true);
    if (sender.joinable())
        sender.join();
    {
        const std::lock_guard<std::mutex> guard (outLock);
        releaseLocked ([] (const HeldNote&) { return true; });
        outBySlot.fill (nullptr);
    }
    openOutputs.clear();
    for (auto& in : openInputs)
        if (in->device != nullptr)
            in->device->stop();
    openInputs.clear();
}

yup::File MidiDevices::getSettingsFile()
{
    return control::appDataDirectory().getChildFile ("midi-devices.json");
}

void MidiDevices::load()
{
    const auto file = getSettingsFile();
    if (! file.existsAsFile())
        return;
    const auto parsed = yup::JSON::parse (file.loadFileAsString());
    for (const auto& v : savedList (parsed, "inputs"))
        enabledInputs.push_back ({ v.getProperty ("id", {}).toString(), v.getProperty ("name", {}).toString() });
    for (const auto& v : savedList (parsed, "outputs"))
        enabledOutputs.push_back ({ v.getProperty ("id", {}).toString(), v.getProperty ("name", {}).toString() });
    if (parsed.hasProperty ("virtual"))
        virtualEnabled = static_cast<bool> (parsed.getProperty ("virtual", true));
}

void MidiDevices::save() const
{
    const auto list = [] (const std::vector<Saved>& saved)
    {
        yup::Array<yup::var> a;
        for (const auto& s : saved)
        {
            auto obj = std::make_unique<yup::DynamicObject>();
            obj->setProperty ("id", s.identifier);
            obj->setProperty ("name", s.name);
            a.add (yup::var (obj.release()));
        }
        return a;
    };
    auto root = std::make_unique<yup::DynamicObject>();
    root->setProperty ("inputs", list (enabledInputs));
    root->setProperty ("outputs", list (enabledOutputs));
    root->setProperty ("virtual", virtualEnabled);
    getSettingsFile().getParentDirectory().createDirectory();
    getSettingsFile().replaceWithText (yup::JSON::toString (yup::var (root.release()), false));
}

bool MidiDevices::outputEnabled (const yup::String& identifier) const
{
    if (identifier == virtualIdentifier)
        return virtualEnabled;
    return std::any_of (enabledOutputs.begin(), enabledOutputs.end(), [&] (const Saved& s) { return s.identifier == identifier; });
}

//==============================================================================
std::vector<MidiDevices::Row> MidiDevices::getRows() const
{
    std::vector<Row> rows;
    for (const auto& d : yup::MidiInput::getAvailableDevices())
    {
        if (virtualEnabled && d.name == virtualName)
            continue;  // our own virtual output, seen as a source: never listen to ourselves
        const bool on = std::any_of (enabledInputs.begin(), enabledInputs.end(), [&] (const Saved& s) { return s.identifier == d.identifier; });
        rows.push_back ({ d.name, d.identifier, true, on, true });
    }
    // Switched on but not connected now: shown, so they can be switched off
    for (const auto& s : enabledInputs)
        if (std::none_of (rows.begin(), rows.end(), [&] (const Row& r) { return r.input && r.identifier == s.identifier; }))
            rows.push_back ({ s.name, s.identifier, true, true, false });

    rows.push_back ({ yup::String (virtualName) + " (virtual: other apps on this Mac)", virtualIdentifier, false, virtualEnabled, true });
    for (const auto& d : yup::MidiOutput::getAvailableDevices())
        rows.push_back ({ d.name, d.identifier, false, outputEnabled (d.identifier), true });
    for (const auto& s : enabledOutputs)
        if (std::none_of (rows.begin(), rows.end(), [&] (const Row& r) { return ! r.input && r.identifier == s.identifier; }))
            rows.push_back ({ s.name, s.identifier, false, true, false });
    return rows;
}

std::vector<IoDevice> MidiDevices::getOpen (bool inputs) const
{
    std::vector<IoDevice> v;
    if (inputs)
        for (const auto& in : openInputs)
            v.push_back ({ in->info.identifier.toStdString(), in->info.name.toStdString(), in->slot });
    else
        for (const auto& out : openOutputs)
            v.push_back ({ out->info.identifier.toStdString(), out->info.name.toStdString(), out->slot });
    return v;
}

void MidiDevices::setEnabled (bool input, const yup::String& identifier, const yup::String& name, bool enabled)
{
    if (! input && identifier == virtualIdentifier)
        virtualEnabled = enabled;
    else
    {
        auto& list = input ? enabledInputs : enabledOutputs;
        auto it = std::find_if (list.begin(), list.end(), [&] (const Saved& s) { return s.identifier == identifier; });
        if (enabled && it == list.end())
            list.push_back ({ identifier, name });
        else if (! enabled && it != list.end())
            list.erase (it);
    }
    save();
    refresh();
}

//==============================================================================
void MidiDevices::refresh()
{
    // Inputs ----------------------------------------------------------------
    const auto available = yup::MidiInput::getAvailableDevices();
    const auto inputOn = [this] (const yup::MidiDeviceInfo& d)
    {
        if (virtualEnabled && d.name == virtualName)
            return false;
        return std::any_of (enabledInputs.begin(), enabledInputs.end(), [&] (const Saved& s) { return s.identifier == d.identifier; });
    };

    // Close what went away or was switched off; its held notes let go
    for (auto it = openInputs.begin(); it != openInputs.end();)
    {
        const auto& info = (*it)->info;
        const bool stillThere = std::any_of (available.begin(), available.end(), [&] (const auto& d) { return d.identifier == info.identifier; });
        if (stillThere && inputOn (info))
        {
            ++it;
            continue;
        }
        if ((*it)->device != nullptr)
            (*it)->device->stop();
        (*it)->device.reset();
        const auto slot = static_cast<std::size_t> ((*it)->slot);
        audioQueues[slot].push ({});  // size 0: released
        for (MidiInEvent e; uiQueues[slot].pop (e);)
        {
        }
        it = openInputs.erase (it);
    }

    // Open what is switched on and connected
    for (const auto& d : available)
    {
        if (! inputOn (d) || std::any_of (openInputs.begin(), openInputs.end(), [&] (const auto& in) { return in->info.identifier == d.identifier; }))
            continue;
        const int slot = assignSlot (inputSlots, d.identifier, maxMidiInputs, [this] (int s)
                                     { return std::any_of (openInputs.begin(), openInputs.end(), [s] (const auto& in) { return in->slot == s; }); });
        if (slot < 0)
            continue;
        auto in = std::make_unique<OpenInput> (*this, slot, d);
        in->device = yup::MidiInput::openDevice (d.identifier, in.get());
        if (in->device == nullptr)
            continue;
        for (auto& s : enabledInputs)  // a saved name follows the device's
            if (s.identifier == d.identifier)
                s.name = d.name;
        in->device->start();
        openInputs.push_back (std::move (in));
    }

    // Outputs ---------------------------------------------------------------
    auto outputs = yup::MidiOutput::getAvailableDevices();
    std::vector<std::unique_ptr<OpenOutput>> closing;
    {
        const std::lock_guard<std::mutex> guard (outLock);
        for (auto it = openOutputs.begin(); it != openOutputs.end();)
        {
            const auto& info = (*it)->info;
            const bool isVirtual = info.identifier == virtualIdentifier;
            const bool stillThere = isVirtual || std::any_of (outputs.begin(), outputs.end(), [&] (const auto& d) { return d.identifier == info.identifier; });
            if (stillThere && outputEnabled (info.identifier))
            {
                ++it;
                continue;
            }
            // Switched off: its notes stop (sent while it is still open); gone: just forgotten
            const auto slot = static_cast<std::uint8_t> ((*it)->slot);
            if (! stillThere)
                outBySlot[slot] = nullptr;
            releaseLocked ([slot] (const HeldNote& h) { return h.slot == slot; });
            outBySlot[slot] = nullptr;
            closing.push_back (std::move (*it));
            it = openOutputs.erase (it);
        }
    }
    closing.clear();  // closed outside the lock

    std::vector<yup::MidiDeviceInfo> wanted;
    if (virtualEnabled)
        wanted.push_back ({ virtualName, virtualIdentifier });
    for (const auto& d : outputs)
        if (outputEnabled (d.identifier))
            wanted.push_back (d);
    for (const auto& d : wanted)
    {
        if (std::any_of (openOutputs.begin(), openOutputs.end(), [&] (const auto& o) { return o->info.identifier == d.identifier; }))
            continue;
        const int slot = assignSlot (outputSlots, d.identifier, maxMidiOutputs, [this] (int s)
                                     { return std::any_of (openOutputs.begin(), openOutputs.end(), [s] (const auto& o) { return o->slot == s; }); });
        if (slot < 0)
            continue;
        auto out = std::make_unique<OpenOutput>();
        out->slot = slot;
        out->info = d;
        out->device = d.identifier == virtualIdentifier ? yup::MidiOutput::createNewDevice (virtualName) : yup::MidiOutput::openDevice (d.identifier);
        if (out->device == nullptr)
            continue;
        for (auto& s : enabledOutputs)
            if (s.identifier == d.identifier)
                s.name = d.name;
        const std::lock_guard<std::mutex> guard (outLock);
        outBySlot[static_cast<std::size_t> (slot)] = out->device.get();
        openOutputs.push_back (std::move (out));
    }
    publish();
}

void MidiDevices::publish()
{
    IoDirectory io;
    io.midiIn = getOpen (true);
    io.midiOut = getOpen (false);
    engine.setIoDirectory (std::move (io));

    // The monitor lists the open devices (an input and an output of the same name share one),
    // keeping their lines
    std::vector<yup::String> names;
    for (const auto& in : openInputs)
        names.push_back (in->info.name);
    for (const auto& out : openOutputs)
        names.push_back (out->info.name);
    std::vector<MonitorDevice> next;
    for (const auto& name : names)
    {
        if (std::any_of (next.begin(), next.end(), [&] (const auto& m) { return m.name == name; }))
            continue;
        const auto old = std::find_if (monitor.begin(), monitor.end(), [&] (const auto& m) { return m.name == name; });
        next.push_back (old != monitor.end() ? *old : MonitorDevice { name, {} });
    }
    monitor = std::move (next);
    if (onDevicesChanged)
        onDevicesChanged();
}

void MidiDevices::addLine (const yup::String& device, const yup::String& line)
{
    for (auto& m : monitor)
        if (m.name == device)
        {
            m.lines.push_back (line);
            while (static_cast<int> (m.lines.size()) > monitorLines)
                m.lines.pop_front();
            return;
        }
}

int MidiDevices::pollUi()
{
    int count = 0;
    for (const auto& in : openInputs)
    {
        MidiInEvent e;
        while (uiQueues[static_cast<std::size_t> (in->slot)].pop (e))
        {
            ++count;
            addLine (in->info.name, "in   " + yup::String (describeMidi (e)));
            if (onInput)
                onInput ({ in->info.identifier.toStdString(), in->info.name.toStdString(), in->slot }, e);
        }
    }
    for (OutLog log; outLog.pop (log);)
    {
        ++count;
        for (const auto& out : openOutputs)
            if (out->slot == log.slot)
                addLine (out->info.name, "out  " + yup::String (describeMidi (log.e)));
    }
    return count;
}

//==============================================================================
void MidiDevices::runSender()
{
    while (! stopSender.load (std::memory_order_relaxed))
    {
        {
            const std::lock_guard<std::mutex> guard (outLock);
            for (MidiOutRequest r; outQueue.pop (r);)
                sendLocked (r);
        }
        std::this_thread::sleep_for (std::chrono::milliseconds (1));
    }
}

void MidiDevices::sendLocked (const MidiOutRequest& r)
{
    if (r.slot >= maxMidiOutputs || r.size < 1 || r.size > 3)
        return;
    auto* out = outBySlot[r.slot];
    if (out == nullptr)
        return;
    const yup::MidiMessage m = r.size == 1 ? yup::MidiMessage (r.status) : r.size == 2 ? yup::MidiMessage (r.status, r.data1) : yup::MidiMessage (r.status, r.data1, r.data2);
    out->sendMessageNow (m);

    const auto channel = static_cast<std::uint8_t> (r.status & 0x0f);
    const int type = r.status & 0xf0;
    const auto same = [&] (const HeldNote& h) { return h.slot == r.slot && h.channel == channel && h.note == r.data1; };
    if (type == 0x90 && r.data2 > 0)
    {
        if (std::none_of (held.begin(), held.end(), same))
            held.push_back ({ r.owner, r.slot, channel, r.data1 });
    }
    else if (type == 0x80 || type == 0x90)
        held.erase (std::remove_if (held.begin(), held.end(), same), held.end());
    outLog.push ({ r.slot, { r.status, r.data1, r.data2, r.size } });
}

void MidiDevices::releaseLocked (const std::function<bool (const HeldNote&)>& which)
{
    std::vector<HeldNote> release;
    for (const auto& h : held)
        if (which (h))
            release.push_back (h);
    for (const auto& h : release)
        sendLocked ({ h.slot, 3, static_cast<std::uint8_t> (0x80 | h.channel), h.note, 0, h.owner });
    held.erase (std::remove_if (held.begin(), held.end(), which), held.end());
}

void MidiDevices::setLiveOwners (std::vector<std::uint32_t> owners)
{
    std::sort (owners.begin(), owners.end());
    const std::lock_guard<std::mutex> guard (outLock);
    releaseLocked ([&owners] (const HeldNote& h) { return ! std::binary_search (owners.begin(), owners.end(), h.owner); });
}

void MidiDevices::releaseAllNotes()
{
    const std::lock_guard<std::mutex> guard (outLock);
    releaseLocked ([] (const HeldNote&) { return true; });
}

} // namespace tubarig
