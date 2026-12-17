// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/Realtime.h"
#include "engine/core/Tempo.h"
#include "engine/io/ControllerState.h"
#include "engine/io/Midi.h"
#include "engine/tempo/TempoClock.h"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <type_traits>
#include <vector>

/** The take format (PLAN_CAPTURE §2). A take is a folder:
    - take.json: what it is (TakeInfo);
    - rig.tubarig.json, bindings.tubabind.json: the rig and bindings it started with;
    - dry.wav: the input channels the rig's Input blocks read, float32, as the engine got them;
    - heard.wav: the output channels the rig's Output blocks send to, float32 (optional);
    - control.bin: one record per device callback (below).

    control.bin, little-endian: a header ("TRCB", version, sample rate, channel counts), then
    one record per callback:
        u32 n, u16 flags,
        [start]  the clock's whole state and the engine's counters when the take began
                 (the first record only),
        [midistate] u16 count, then (u16 index, MidiInputState::Channel) per channel that
                 isn't all defaults: the MIDI state after the first callback's events (the
                 first record only),
        [pad]    the ControllerState, when it changed (always in the first record),
        [midi]   u16 count, then (slot, status, data1, data2, size) per event, as drained,
        [tempo]  u8 count, then (type, value) per TempoCommand from the UI, as applied,
        [link]   u8 count, then (at, clock state) per change Ableton Link made to the clock
                 (at: -1 after beginBlock, -2 after the bindings' lead, else the chunk's
                 offset after its blocks' lead),
        [fired]  u32: graph actions the bindings have fired so far (after this tick),
        [graph]  u32: the graph action whose rig change landed at this callback,
        [manual] u32: manual edits (mouse, AI, loads) landed so far,
        f64 beat position after the callback, u64 FNV-1a hash of the heard channels. */
namespace tubarig
{
/** Replay (PLAN_CAPTURE 12b, 12c) puts the tempo clock where a take's Ableton Link put it,
    at the points in a callback where the take recorded it (capture::LinkChange::at). Audio
    thread. */
class ReplayClock
{
public:
    virtual ~ReplayClock() = default;
    virtual void apply (std::int32_t at, TempoClock& clock) noexcept TUBARIG_NONBLOCKING = 0;
};
} // namespace tubarig

namespace tubarig::capture
{

static_assert (std::endian::native == std::endian::little, "the take format is written as the machine's bytes");

constexpr std::uint32_t controlMagic = 0x42435254u;  // "TRCB"
constexpr std::uint32_t controlVersion = 2;
constexpr int takeFormatVersion = 2;

enum RecordFlags : std::uint16_t
{
    hasStart = 1 << 0,
    hasPad = 1 << 1,
    hasMidi = 1 << 2,
    hasTempo = 1 << 3,
    hasLink = 1 << 4,
    hasFired = 1 << 5,
    hasGraph = 1 << 6,
    hasManual = 1 << 7,
    hasMidiState = 1 << 8,
};

constexpr std::int32_t linkAfterBegin = -1, linkAfterBindings = -2;

/** What the engine was at the take's first callback. */
struct StartState
{
    TempoClock::State clock;
    std::uint32_t fired = 0;         // graph actions fired before the take
    std::uint32_t graphLanded = 0;   // the last graph action whose rig was running
    std::uint32_t manualLanded = 0;  // manual edits landed before the take
};

struct LinkChange
{
    std::int32_t at = linkAfterBegin;
    TempoClock::State clock;
};

/** One device callback, read back. */
struct CallbackRecord
{
    int n = 0;
    std::optional<StartState> start;
    std::vector<std::pair<std::uint16_t, MidiInputState::Channel>> midiState;  // first record only
    std::optional<ControllerState> pad;
    std::vector<MidiInRecord> midi;
    std::vector<TempoCommand> tempo;
    std::vector<LinkChange> link;
    std::optional<std::uint32_t> fired, graphLanded, manualLanded;
    double beat = 0.0;
    std::uint64_t hash = 0;
};

struct ControlFile
{
    std::uint32_t version = 0;
    double sampleRate = 0.0;
    int numDry = 0, numHeard = 0;
    std::vector<CallbackRecord> callbacks;
    bool truncated = false;  // ended inside a record
};

/** Two pads alike in everything a binding can read (and the timestamp). */
bool samePad (const ControllerState& a, const ControllerState& b) noexcept;

/** FNV-1a 64 over the bits of n samples, continuing from h. */
inline std::uint64_t hashSamples (std::uint64_t h, const float* samples, int n) noexcept
{
    for (int i = 0; i < n; ++i)
    {
        std::uint32_t bits;
        std::memcpy (&bits, samples + i, sizeof (bits));
        for (int b = 0; b < 4; ++b)
        {
            h ^= (bits >> (8 * b)) & 0xffu;
            h *= 1099511628211ull;
        }
    }
    return h;
}
constexpr std::uint64_t hashSeed = 14695981039346656037ull;

/** Writes into a fixed buffer; never allocates. `overflow` once anything didn't fit. */
struct ByteWriter
{
    std::uint8_t* data = nullptr;
    std::size_t capacity = 0, size = 0;
    bool overflow = false;

    template <typename T>
    void put (const T& value) noexcept
    {
        static_assert (std::is_trivially_copyable_v<T>);
        if (size + sizeof (T) > capacity)
        {
            overflow = true;
            return;
        }
        std::memcpy (data + size, &value, sizeof (T));
        size += sizeof (T);
    }
    void putClock (const TempoClock::State& s) noexcept;
    void putPad (const ControllerState& p) noexcept;
};

/** The header control.bin starts with. */
std::vector<std::uint8_t> controlHeader (double sampleRate, int numDry, int numHeard);

/** Reads control.bin. Empty optional: not a control file (or unreadable). */
std::optional<ControlFile> readControlFile (const std::string& path);

//==============================================================================
/** A float32 WAV written as it goes (sizes patched on close). Writer thread. */
class WavWriter
{
public:
    ~WavWriter() { close(); }
    bool open (const std::string& path, int channels, double sampleRate);
    /** Interleaved samples (a whole number of frames). */
    bool write (const void* interleaved, std::size_t bytes);
    void close();
    std::uint64_t getDataBytes() const noexcept { return dataBytes; }

private:
    std::FILE* file = nullptr;
    int numChannels = 0;
    double rate = 0.0;
    std::uint64_t dataBytes = 0;
};

struct WavData
{
    double sampleRate = 0.0;
    std::vector<std::vector<float>> channels;  // [channel][frame]
};

/** Reads a float32 (or 16/24/32-bit PCM) WAV; empty optional on failure. */
std::optional<WavData> readWav (const std::string& path);

//==============================================================================
/** take.json, read back. */
struct TakeInfo
{
    int formatVersion = 0;
    std::string appVersion, gitHash, build, name, notes, started;
    double sampleRate = 0.0;
    int maxBlock = 0;
    bool fresh = false;  // started from a fresh engine (format 2): offline replay can match it
    std::vector<IoDevice> midiIn, midiOut;
    std::vector<int> dryChannels, heardChannels;
    int deviceInputs = 0, deviceOutputs = 0;
    double seconds = 0.0;
    std::uint64_t samples = 0, callbacks = 0;
    double bpm = 0.0, swing = 0.0, beat = 0.0;
    int beatsPerBar = 4;
    bool playing = true, link = false;
    int linkPeers = 0;
    std::uint32_t manualEdits = 0, graphActions = 0, dropped = 0;
    bool damaged = false, heard = false, complete = false;
    std::string damage;
};

std::optional<TakeInfo> readTakeInfo (const std::string& folder);

} // namespace tubarig::capture
