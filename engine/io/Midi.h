// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/io/SpscQueue.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace tubarig
{

/** MIDI for the bindings (PLAN_MIDI_OSC.md). Open devices get a slot each (inputs and outputs
    separately), stable for the session; the bindings name devices, resolved to slots when they
    compile. */
constexpr int maxMidiInputs = 16;
constexpr int maxMidiOutputs = 16;

/** One short MIDI message from an input device's callback, for its slot's queues. Trivially
    copyable (SpscQueue). size: 1-3 bytes. */
struct MidiInEvent
{
    std::uint8_t status = 0, data1 = 0, data2 = 0, size = 0;
};

/** One input device's callback thread (producer) -> the audio thread or the UI (consumer). */
using MidiInQueue = SpscQueue<MidiInEvent, 512>;

/** An event as the audio thread drained it from a slot's queue (size 0: the device went
    away, its notes let go). A take records these (PLAN_CAPTURE §2). Trivially copyable. */
struct MidiInRecord
{
    std::uint8_t slot = 0;
    MidiInEvent event;
};

/** The events drained in one device callback, in order, for Engine::process (which records
    them while a take runs). `dropped`: drained but not listed (the list was full). */
struct MidiInBatch
{
    const MidiInRecord* events = nullptr;
    int count = 0;
    int dropped = 0;
};

/** A device the bindings may name, open now: its slot, identifier and name (main thread ->
    the compiling thread, through Engine::setIoDirectory). */
struct IoDevice
{
    std::string identifier, name;
    int slot = -1;
};

struct IoDirectory
{
    std::vector<IoDevice> midiIn, midiOut;

    /** A device setting -> its slot: "any" (or empty) = anyDevice for inputs; else the
        identifier first, then the name. -1 = not open. */
    static constexpr int anyDevice = maxMidiInputs;
    static int find (const std::vector<IoDevice>& devices, const std::string& identifier, const std::string& name) noexcept
    {
        if (! identifier.empty())
            for (const auto& d : devices)
                if (d.identifier == identifier)
                    return d.slot;
        for (const auto& d : devices)
            if (d.name == name)
                return d.slot;
        return -1;
    }
};

/** What the MIDI input devices are doing, as the bindings read it. Kept per device slot and
    channel, plus an "any device" slot (anyDevice) and an "omni" channel (omni) that every event
    also updates, so a block reads one place whatever it listens to. Counters (CC and note
    events, program changes) let a block see an event even when it began and ended inside one
    block. apply() is real-time safe; about 0.5 MB, so allocate it once (e.g. make_unique). */
class MidiInputState
{
public:
    static constexpr int numDevices = maxMidiInputs + 1;  // + any
    static constexpr int anyDevice = maxMidiInputs;
    static constexpr int numChannels = 17;                // 16 + omni
    static constexpr int omni = 16;

    struct Channel
    {
        std::array<std::uint8_t, 128> cc {};
        std::array<std::uint32_t, 128> ccCount {};
        std::array<std::uint8_t, 128> held {};      // per note: 0/1 for a device's channel, how many hold it for aggregates
        std::array<std::uint8_t, 128> velocity {};  // last note-on velocity per note
        std::array<std::uint32_t, 128> noteOnCount {}, noteOffCount {};
        std::array<std::uint8_t, 128> polyPressure {};
        std::uint32_t heldNotes = 0, anyNoteOn = 0, anyNoteOff = 0;
        std::uint8_t lastNote = 0, lastVelocity = 0;
        float bend = 0.0f;  // -1..1
        std::uint8_t pressure = 0;
        std::uint8_t program = 0;
        std::uint32_t programCount = 0;
    };

    const Channel& at (int device, int channel) const noexcept { return channels[index (device, channel)]; }

    /** Every (device, channel) pair as one index, for a take's snapshot of the state
        (PLAN_CAPTURE 12b). */
    static constexpr int numSlots = numDevices * numChannels;
    const Channel& slot (int i) const noexcept { return channels[static_cast<std::size_t> (i)]; }
    Channel& slot (int i) noexcept { return channels[static_cast<std::size_t> (i)]; }

    /** Audio thread (or a test): one message from device slot `device`. Messages other than
        the ones listed in PLAN_MIDI_OSC.md (clock, sysex, ...) are ignored. */
    void apply (int device, const MidiInEvent& e) noexcept
    {
        if (device < 0 || device >= maxMidiInputs || e.status < 0x80 || e.status >= 0xf0)
            return;
        const int ch = e.status & 0x0f;
        const int type = e.status & 0xf0;
        const int d1 = e.data1 & 0x7f, d2 = e.data2 & 0x7f;
        switch (type)
        {
            case 0x90:
                if (d2 > 0)
                {
                    noteOn (device, ch, d1, d2);
                    break;
                }
                [[fallthrough]];
            case 0x80: noteOff (device, ch, d1); break;
            case 0xb0:
                if (d1 == 120 || d1 == 123)  // all sound / all notes off
                    for (int n = 0; n < 128; ++n)
                        noteOff (device, ch, n);
                forEach (device, ch, [&] (Channel& c)
                {
                    c.cc[static_cast<std::size_t> (d1)] = static_cast<std::uint8_t> (d2);
                    ++c.ccCount[static_cast<std::size_t> (d1)];
                });
                break;
            case 0xa0: forEach (device, ch, [&] (Channel& c) { c.polyPressure[static_cast<std::size_t> (d1)] = static_cast<std::uint8_t> (d2); }); break;
            case 0xd0: forEach (device, ch, [&] (Channel& c) { c.pressure = static_cast<std::uint8_t> (d1); }); break;
            case 0xc0:
                forEach (device, ch, [&] (Channel& c)
                {
                    c.program = static_cast<std::uint8_t> (d1);
                    ++c.programCount;
                });
                break;
            case 0xe0:
            {
                const float v = static_cast<float> ((d1 | (d2 << 7)) - 8192) / 8191.0f;
                forEach (device, ch, [&] (Channel& c) { c.bend = v < -1.0f ? -1.0f : v; });
                break;
            }
            default: break;
        }
    }

    /** A device went away (or was switched off): its held notes are released. */
    void releaseDevice (int device) noexcept
    {
        if (device < 0 || device >= maxMidiInputs)
            return;
        for (int ch = 0; ch < 16; ++ch)
            for (int n = 0; n < 128; ++n)
                noteOff (device, ch, n);
    }

private:
    static std::size_t index (int device, int channel) noexcept { return static_cast<std::size_t> (device * numChannels + channel); }

    template <class F>
    void forEach (int device, int ch, F&& f) noexcept
    {
        f (channels[index (device, ch)]);
        f (channels[index (device, omni)]);
        f (channels[index (anyDevice, ch)]);
        f (channels[index (anyDevice, omni)]);
    }

    void noteOn (int device, int ch, int note, int vel) noexcept
    {
        const auto n = static_cast<std::size_t> (note);
        const bool wasHeld = channels[index (device, ch)].held[n] != 0;
        forEach (device, ch, [&] (Channel& c)
        {
            c.velocity[n] = static_cast<std::uint8_t> (vel);
            ++c.noteOnCount[n];
            ++c.anyNoteOn;
            c.lastNote = static_cast<std::uint8_t> (note);
            c.lastVelocity = static_cast<std::uint8_t> (vel);
            if (! wasHeld)
            {
                ++c.held[n];
                ++c.heldNotes;
            }
        });
    }

    void noteOff (int device, int ch, int note) noexcept
    {
        const auto n = static_cast<std::size_t> (note);
        if (channels[index (device, ch)].held[n] == 0)
            return;
        forEach (device, ch, [&] (Channel& c)
        {
            if (c.held[n] > 0)
                --c.held[n];
            if (c.heldNotes > 0)
                --c.heldNotes;
            ++c.noteOffCount[n];
            ++c.anyNoteOff;
        });
    }

    std::array<Channel, static_cast<std::size_t> (numDevices * numChannels)> channels {};
};

//==============================================================================
/** A message for a MIDI output (10b), from a binding block on the audio thread to the app's
    sender thread. `owner` is the block (midiOwner of its id), so notes a deleted block left
    sounding can be released. Trivially copyable. */
struct MidiOutRequest
{
    std::uint8_t slot = 0;  // output device slot
    std::uint8_t size = 0;  // 1-3
    std::uint8_t status = 0, data1 = 0, data2 = 0;
    std::uint32_t owner = 0;
};

/** Audio thread (producer) -> the app's MIDI sender thread (consumer). Full = dropped. */
using MidiOutQueue = SpscQueue<MidiOutRequest, 1024>;

/** A block id's owner tag (FNV-1a), the same on every thread. Never 0. */
inline std::uint32_t midiOwner (const std::string& blockId) noexcept
{
    std::uint32_t h = 2166136261u;
    for (const char c : blockId)
        h = (h ^ static_cast<std::uint8_t> (c)) * 16777619u;
    return h == 0 ? 1u : h;
}

/** "ch1 CC 7 = 64", "ch2 Note On C3 vel 100" ... for the monitor. Any thread. */
std::string describeMidi (const MidiInEvent& e);

/** "C3" for 60 (middle C is C3, as in Ableton Live and most controllers' editors). */
std::string midiNoteName (int note);

} // namespace tubarig
