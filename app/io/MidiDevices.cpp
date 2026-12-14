// SPDX-License-Identifier: GPL-2.0-or-later
#include "MidiDevices.h"

#include "app/audio/AudioEngine.h"

#include <algorithm>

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

//==============================================================================
MidiDevices::MidiDevices (Engine& e)
    : engine (e)
{
    load();
    refresh();
    listConnection = yup::MidiDeviceListConnection::make ([this] { refresh(); });
}

MidiDevices::~MidiDevices()
{
    listConnection.reset();
    for (auto& in : openInputs)
        if (in->device != nullptr)
            in->device->stop();
    openInputs.clear();
}

yup::File MidiDevices::getSettingsFile()
{
    return AudioEngine::getSettingsDirectory().getChildFile ("midi-devices.json");
}

void MidiDevices::load()
{
    const auto file = getSettingsFile();
    if (! file.existsAsFile())
        return;
    const auto parsed = yup::JSON::parse (file.loadFileAsString());
    if (const auto* list = parsed.getProperty ("inputs", {}).getArray())
        for (const auto& v : *list)
            enabledInputs.push_back ({ v.getProperty ("id", {}).toString(), v.getProperty ("name", {}).toString() });
}

void MidiDevices::save() const
{
    yup::Array<yup::var> inputs;
    for (const auto& s : enabledInputs)
    {
        auto obj = std::make_unique<yup::DynamicObject>();
        obj->setProperty ("id", s.identifier);
        obj->setProperty ("name", s.name);
        inputs.add (yup::var (obj.release()));
    }
    auto root = std::make_unique<yup::DynamicObject>();
    root->setProperty ("inputs", inputs);
    getSettingsFile().getParentDirectory().createDirectory();
    getSettingsFile().replaceWithText (yup::JSON::toString (yup::var (root.release()), false));
}

std::vector<MidiDevices::Row> MidiDevices::getRows() const
{
    std::vector<Row> rows;
    const auto enabled = [this] (const yup::String& id, const yup::String& name)
    {
        return std::any_of (enabledInputs.begin(), enabledInputs.end(), [&] (const Saved& s) { return s.identifier == id || (s.identifier.isEmpty() && s.name == name); });
    };
    for (const auto& d : yup::MidiInput::getAvailableDevices())
        rows.push_back ({ d.name, d.identifier, true, enabled (d.identifier, d.name), true });
    // Switched on but not connected now: shown, so they can be switched off
    for (const auto& s : enabledInputs)
        if (std::none_of (rows.begin(), rows.end(), [&] (const Row& r) { return r.input && r.identifier == s.identifier; }))
            rows.push_back ({ s.name, s.identifier, true, true, false });
    return rows;
}

std::vector<IoDevice> MidiDevices::getOpen (bool inputs) const
{
    std::vector<IoDevice> v;
    if (inputs)
        for (const auto& in : openInputs)
            v.push_back ({ in->info.identifier.toStdString(), in->info.name.toStdString(), in->slot });
    return v;
}

void MidiDevices::setEnabled (bool input, const yup::String& identifier, const yup::String& name, bool enabled)
{
    if (! input)
        return;
    auto it = std::find_if (enabledInputs.begin(), enabledInputs.end(), [&] (const Saved& s) { return s.identifier == identifier; });
    if (enabled && it == enabledInputs.end())
        enabledInputs.push_back ({ identifier, name });
    else if (! enabled && it != enabledInputs.end())
        enabledInputs.erase (it);
    save();
    refresh();
}

int MidiDevices::slotFor (const yup::String& identifier)
{
    if (const auto it = inputSlots.find (identifier); it != inputSlots.end())
        return it->second;
    for (int s = 0; s < maxMidiInputs; ++s)
        if (std::none_of (inputSlots.begin(), inputSlots.end(), [s] (const auto& kv) { return kv.second == s; }))
        {
            inputSlots[identifier] = s;
            return s;
        }
    // Every slot used this session: reuse one that is closed now
    for (auto it = inputSlots.begin(); it != inputSlots.end(); ++it)
    {
        const int slot = it->second;
        if (std::any_of (openInputs.begin(), openInputs.end(), [slot] (const auto& in) { return in->slot == slot; }))
            continue;
        inputSlots.erase (it);
        inputSlots[identifier] = slot;
        return slot;
    }
    return -1;
}

void MidiDevices::refresh()
{
    const auto available = yup::MidiInput::getAvailableDevices();
    const auto isEnabled = [this] (const yup::MidiDeviceInfo& d)
    {
        return std::any_of (enabledInputs.begin(), enabledInputs.end(), [&] (const Saved& s) { return s.identifier == d.identifier; });
    };

    // Close what went away or was switched off; its held notes let go
    for (auto it = openInputs.begin(); it != openInputs.end();)
    {
        const auto& info = (*it)->info;
        const bool stillThere = std::any_of (available.begin(), available.end(), [&] (const auto& d) { return d.identifier == info.identifier; });
        if (stillThere && isEnabled (info))
        {
            ++it;
            continue;
        }
        if ((*it)->device != nullptr)
            (*it)->device->stop();
        (*it)->device.reset();
        audioQueues[static_cast<std::size_t> ((*it)->slot)].push ({});  // size 0: released
        for (MidiInEvent e; uiQueues[static_cast<std::size_t> ((*it)->slot)].pop (e);)
        {
        }
        it = openInputs.erase (it);
    }

    // Open what is switched on and connected
    for (const auto& d : available)
    {
        if (! isEnabled (d) || std::any_of (openInputs.begin(), openInputs.end(), [&] (const auto& in) { return in->info.identifier == d.identifier; }))
            continue;
        const int slot = slotFor (d.identifier);
        if (slot < 0)
            continue;
        auto in = std::make_unique<OpenInput> (*this, slot, d);
        in->device = yup::MidiInput::openDevice (d.identifier, in.get());
        if (in->device == nullptr)
            continue;
        // Names saved before the device was seen (or renamed) follow the device
        for (auto& s : enabledInputs)
            if (s.identifier == d.identifier)
                s.name = d.name;
        in->device->start();
        openInputs.push_back (std::move (in));
    }
    publish();
}

void MidiDevices::publish()
{
    IoDirectory io;
    for (const auto& in : openInputs)
        io.midiIn.push_back ({ in->info.identifier.toStdString(), in->info.name.toStdString(), in->slot });
    engine.setIoDirectory (std::move (io));

    // The monitor lists the open devices, keeping their lines
    std::vector<MonitorDevice> next;
    for (const auto& in : openInputs)
    {
        if (std::any_of (next.begin(), next.end(), [&] (const auto& m) { return m.name == in->info.name; }))
            continue;
        const auto old = std::find_if (monitor.begin(), monitor.end(), [&] (const auto& m) { return m.name == in->info.name; });
        next.push_back (old != monitor.end() ? *old : MonitorDevice { in->info.name, {} });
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
    return count;
}

} // namespace tubarig
