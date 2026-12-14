// SPDX-License-Identifier: GPL-2.0-or-later
// MIDI binding blocks (PLAN_MIDI_OSC.md): sources that read the MIDI input devices
// (MidiInputState, per device slot and channel) and sinks that send to MIDI outputs.
#include "MidiBindingBlocks.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
using P = PortType;
using K = SettingSpec::Kind;

#define TUBARIG_BINDING_INFO(...)                        \
    const BindingBlockInfo& info() const override        \
    {                                                    \
        static const BindingBlockInfo i { __VA_ARGS__ }; \
        return i;                                        \
    }

constexpr const char* inChannels = "omni|ch1|ch2|ch3|ch4|ch5|ch6|ch7|ch8|ch9|ch10|ch11|ch12|ch13|ch14|ch15|ch16";

SettingSpec deviceIn() { return { "device", K::midiIn, "", 0.0f, "any", true }; }
SettingSpec channelIn() { return { "channel", K::choice, inChannels, 0.0f, "omni", true }; }

/** "omni" -> MidiInputState::omni, "ch1".."ch16" -> 0..15; else an error. */
int parseChannel (const std::string& v, bool allowOmni, std::string& error)
{
    if (allowOmni && (v == "omni" || v.empty()))
        return MidiInputState::omni;
    if (v.size() >= 3 && v.compare (0, 2, "ch") == 0)
    {
        const int c = std::atoi (v.c_str() + 2);
        if (c >= 1 && c <= 16)
            return c - 1;
    }
    error = "channel: unknown value '" + v + "'";
    return allowOmni ? MidiInputState::omni : 0;
}

/** The input channel this block reads, or null (no MIDI, or its device isn't open). */
const MidiInputState::Channel* channelOf (const BlockConfig& c, const TickContext& ctx) noexcept
{
    if (ctx.midi == nullptr || c.device < 0)
        return nullptr;
    return &ctx.midi->at (c.device, static_cast<int> (c.num[0]));
}

/** Edge detection on an event counter: fires when the count moves, never on the first look or
    after the block starts reading somewhere else (a new device, channel or number). */
struct CountWatch
{
    std::uint32_t last = 0;
    float key = -1.0f;
    bool primed = false;

    bool moved (std::uint32_t count, float newKey) noexcept
    {
        const bool fire = primed && key == newKey && count != last;
        last = count;
        key = newKey;
        primed = true;
        return fire;
    }
};

float keyOf (const BlockConfig& c) noexcept
{
    return static_cast<float> (c.device) * 100000.0f + c.num[0] * 1000.0f + c.num[1];
}

//==============================================================================
/** One controller (CC 0..127): its value 0..1 and a trigger whenever a message for it arrives. */
class MidiCCBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("MidiCC", {}, { { "value", P::value }, { "changed", P::trigger } },
                          { deviceIn(), channelIn(), { "cc", K::number, "", 1.0f, "", true } },
                          "a MIDI controller (CC): its value 0..1, from one device and channel", "MIDI")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        std::string e;
        c.num[0] = static_cast<float> (parseChannel (s.str ("channel", "omni"), true, e));
        c.num[1] = std::round (std::clamp (s.num ("cc", 1.0f), 0.0f, 127.0f));
        return e;
    }

    void tick (const BlockConfig& c, const Signal* const*, Signal* out, const TickContext& ctx) noexcept override
    {
        const auto* ch = channelOf (c, ctx);
        const auto n = static_cast<std::size_t> (c.num[1]);
        out[0].x = ch != nullptr ? static_cast<float> (ch->cc[n]) / 127.0f : 0.0f;
        out[1].x = watch.moved (ch != nullptr ? ch->ccCount[n] : 0u, keyOf (c)) ? 1.0f : 0.0f;
    }

private:
    CountWatch watch;
};

//==============================================================================
/** One note (or any note, -1): held, velocity, note number, press and release. A note pressed
    and released inside one tick still shows: press and release fire and the gate is on for
    that tick. */
class MidiNoteBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("MidiNote", {},
                          { { "gate", P::gate }, { "velocity", P::value }, { "note", P::index }, { "press", P::trigger }, { "release", P::trigger } },
                          { deviceIn(), channelIn(), { "note", K::number, "", -1.0f, "", true } },
                          "a MIDI note (or any note): held, velocity, note number, press and release", "MIDI")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        std::string e;
        c.num[0] = static_cast<float> (parseChannel (s.str ("channel", "omni"), true, e));
        c.num[1] = std::round (std::clamp (s.num ("note", -1.0f), -1.0f, 127.0f));
        return e;
    }

    void tick (const BlockConfig& c, const Signal* const*, Signal* out, const TickContext& ctx) noexcept override
    {
        const auto* ch = channelOf (c, ctx);
        const int note = static_cast<int> (c.num[1]);
        const float key = keyOf (c);
        bool held = false, press = false, release = false;
        if (ch != nullptr && note >= 0)
        {
            const auto n = static_cast<std::size_t> (note);
            held = ch->held[n] != 0;
            press = onWatch.moved (ch->noteOnCount[n], key);
            release = offWatch.moved (ch->noteOffCount[n], key);
            velocity = static_cast<float> (ch->velocity[n]) / 127.0f;
            lastNote = note;
        }
        else if (ch != nullptr)
        {
            held = ch->heldNotes > 0;
            press = onWatch.moved (ch->anyNoteOn, key);
            release = offWatch.moved (ch->anyNoteOff, key) && ! held;  // the last note let go
            velocity = static_cast<float> (ch->lastVelocity) / 127.0f;
            lastNote = ch->lastNote;
        }
        else
        {
            onWatch.moved (0u, key);
            offWatch.moved (0u, key);
        }
        out[0].x = held || press ? 1.0f : 0.0f;
        out[1].x = velocity;
        out[2].x = static_cast<float> (lastNote);
        out[3].x = press ? 1.0f : 0.0f;
        out[4].x = release ? 1.0f : 0.0f;
    }

private:
    CountWatch onWatch, offWatch;
    float velocity = 0.0f;
    int lastNote = 0;
};

//==============================================================================
/** Pitch bend, -1..1 (0 = centred). */
class MidiBendBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("MidiBend", {}, { { "bend", P::value } }, { deviceIn(), channelIn() },
                          "MIDI pitch bend, -1..1 (0 centred)", "MIDI")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        std::string e;
        c.num[0] = static_cast<float> (parseChannel (s.str ("channel", "omni"), true, e));
        return e;
    }

    void tick (const BlockConfig& c, const Signal* const*, Signal* out, const TickContext& ctx) noexcept override
    {
        const auto* ch = channelOf (c, ctx);
        out[0].x = ch != nullptr ? ch->bend : 0.0f;
    }
};

//==============================================================================
/** Program change: the last program (an index, 0 = program 1) and a trigger on each change. */
class MidiProgramBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("MidiProgram", {}, { { "program", P::index }, { "changed", P::trigger } }, { deviceIn(), channelIn() },
                          "MIDI program change: the program (0 = program 1) and a trigger on each one", "MIDI")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        std::string e;
        c.num[0] = static_cast<float> (parseChannel (s.str ("channel", "omni"), true, e));
        return e;
    }

    void tick (const BlockConfig& c, const Signal* const*, Signal* out, const TickContext& ctx) noexcept override
    {
        const auto* ch = channelOf (c, ctx);
        out[0].x = ch != nullptr ? static_cast<float> (ch->program) : 0.0f;
        out[1].x = watch.moved (ch != nullptr ? ch->programCount : 0u, keyOf (c)) ? 1.0f : 0.0f;
    }

private:
    CountWatch watch;
};

//==============================================================================
/** Aftertouch, 0..1: the channel's pressure, or one note's (poly; note -1 = the last note). */
class MidiPressureBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("MidiPressure", {}, { { "value", P::value } },
                          { deviceIn(), channelIn(), { "source", K::choice, "channel|poly", 0.0f, "", true }, { "note", K::number, "", -1.0f } },
                          "MIDI aftertouch (how hard a key is pressed down), 0..1: channel or poly", "MIDI")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        std::string e;
        c.num[0] = static_cast<float> (parseChannel (s.str ("channel", "omni"), true, e));
        c.num[1] = std::round (std::clamp (s.num ("note", -1.0f), -1.0f, 127.0f));
        const auto source = s.str ("source", "channel");
        if (source != "channel" && source != "poly")
            e = "source: unknown value '" + source + "'";
        c.num[2] = source == "poly" ? 1.0f : 0.0f;
        return e;
    }

    void tick (const BlockConfig& c, const Signal* const*, Signal* out, const TickContext& ctx) noexcept override
    {
        const auto* ch = channelOf (c, ctx);
        float v = 0.0f;
        if (ch != nullptr && c.num[2] < 0.5f)
            v = static_cast<float> (ch->pressure) / 127.0f;
        else if (ch != nullptr)
        {
            const int note = c.num[1] >= 0.0f ? static_cast<int> (c.num[1]) : ch->lastNote;
            v = static_cast<float> (ch->polyPressure[static_cast<std::size_t> (note)]) / 127.0f;
        }
        out[0].x = v;
    }
};

#undef TUBARIG_BINDING_INFO

template <class T>
BindingRegistry::Entry entry()
{
    return { T().info().type, [] { return BindingBlockPtr (std::make_shared<T>()); } };
}
} // namespace

std::vector<BindingRegistry::Entry> midiBindingEntries()
{
    return { entry<MidiCCBlock>(), entry<MidiNoteBlock>(), entry<MidiBendBlock>(), entry<MidiProgramBlock>(), entry<MidiPressureBlock>() };
}

} // namespace tubarig
