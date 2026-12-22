// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/graph/Engine.h"
#include "engine/io/Midi.h"

#include <yup_audio_devices/yup_audio_devices.h>

#include <array>
#include <deque>
#include <functional>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace tubarig
{

/** The MIDI devices TubaRig uses (PLAN_MIDI_OSC.md), switched on and off in the MIDI... window
    and saved in Application Support/TubaRig/midi-devices.json.

    Inputs: each switched-on, connected input is opened with its own callback and gets a slot
    (0..15, kept for the session). The callback (a CoreMIDI thread) pushes each short message
    into the slot's two SPSC queues: one the audio thread drains into its MidiInputState
    (AudioEngine), one the UI drains (pollUi(): the monitor and Learn). A device that goes away
    (or is switched off) sends a "released" marker (size 0) down the audio queue, so its held
    notes let go.

    Outputs (10b): MIDI output blocks push MidiOutRequests into getOutQueue() on the audio thread;
    a sender thread sends them (MidiOutput::sendMessageNow) and logs them for the monitor. It
    keeps the notes it has started, by block (MidiOutRequest::owner), so notes a deleted block
    (setLiveOwners) or a switched-off output left sounding are released. The virtual output
    "TubaRig" (on by default) is a MIDI source other apps on this Mac can listen to.

    The Engine gets the open devices as an IoDirectory whenever they change, so binding blocks
    naming a device resolve (or go red) at once. Hot-plug follows MidiDeviceListConnection. */
class MidiDevices
{
public:
    explicit MidiDevices (Engine& engine);
    ~MidiDevices();

    /** One row of the MIDI... window. Main thread. */
    struct Row
    {
        yup::String name, identifier;
        bool input = false, enabled = false, connected = false;
    };
    std::vector<Row> getRows() const;
    /** The devices open now (for the bindings' device menus). Main thread. */
    std::vector<IoDevice> getOpen (bool inputs) const;
    void setEnabled (bool input, const yup::String& identifier, const yup::String& name, bool enabled);

    /** Main thread: drains the UI queues into the monitor (and onInput). Returns how many
        messages arrived. */
    int pollUi();

    /** Main thread: an input message, for Learn. */
    std::function<void (const IoDevice& device, const MidiInEvent& e)> onInput;
    /** Main thread: devices appeared, went away, or were switched on or off. */
    std::function<void()> onDevicesChanged;

    /** The monitor: every open device, its recent messages, newest last. Main thread. */
    struct MonitorDevice
    {
        yup::String name;
        std::deque<yup::String> lines;
    };
    const std::vector<MonitorDevice>& getMonitor() const noexcept { return monitor; }
    static constexpr int monitorLines = 6;

    /** The audio thread's queues, one per input slot (drained by AudioEngine). */
    std::array<MidiInQueue, maxMidiInputs>& getAudioQueues() noexcept { return audioQueues; }

    /** Main thread: the binding blocks that exist now (midiOwner of their ids); notes any other
        block started are released. */
    void setLiveOwners (std::vector<std::uint32_t> owners);
    /** Main thread: releases every note the outputs are holding (power off). */
    void releaseAllNotes();

    static constexpr const char* virtualIdentifier = "tubarig-virtual";
    static constexpr const char* virtualName = "TubaRig";

    static yup::File getSettingsFile();

private:
    struct OpenInput;
    struct OpenOutput
    {
        int slot = -1;
        yup::MidiDeviceInfo info;
        std::unique_ptr<yup::MidiOutput> device;
    };
    struct HeldNote
    {
        std::uint32_t owner;
        std::uint8_t slot, channel, note;
    };
    struct OutLog
    {
        std::uint8_t slot = 0;
        MidiInEvent e;
    };

    void runSender();
    void sendLocked (const MidiOutRequest& r);                      // outLock held
    void releaseLocked (const std::function<bool (const HeldNote&)>& which);  // outLock held
    bool outputEnabled (const yup::String& identifier) const;
    void refresh();  // open what is enabled and connected, close the rest; publish
    void publish();
    void load();
    void save() const;
    void addLine (const yup::String& device, const yup::String& line);

    Engine& engine;
    std::array<MidiInQueue, maxMidiInputs> audioQueues;
    std::array<MidiInQueue, maxMidiInputs> uiQueues;

    struct Saved
    {
        yup::String identifier, name;
    };
    std::vector<Saved> enabledInputs, enabledOutputs;
    bool virtualEnabled = true;
    std::map<yup::String, int> outputSlots;
    std::vector<std::unique_ptr<OpenOutput>> openOutputs;  // changed on the main thread under outLock

    MidiOutQueue outQueue;  // audio thread -> sender
    SpscQueue<OutLog, 1024> outLog;  // pushed under outLock (sender or main), popped by the UI
    std::mutex outLock;
    std::array<yup::MidiOutput*, maxMidiOutputs> outBySlot {};  // under outLock
    std::vector<HeldNote> held;                                 // under outLock
    std::atomic<bool> stopSender { false };
    std::thread sender;
    std::map<yup::String, int> inputSlots;  // identifier -> slot, kept for the session
    std::vector<std::unique_ptr<OpenInput>> openInputs;
    std::vector<MonitorDevice> monitor;
    yup::MidiDeviceListConnection listConnection;
};

} // namespace tubarig
