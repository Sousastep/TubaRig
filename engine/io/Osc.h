// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/io/SpscQueue.h"

#include <array>
#include <cstdint>
#include <string>

namespace tubarig
{

/** OSC out (PLAN_MIDI_OSC.md 10c). YUP has no OSC module, so TubaRig encodes OSC 1.0 messages
    itself (one argument or none; no bundles) and the app sends them over UDP. */

/** One message for the app's OSC sender thread, from the OSC Send binding block on the audio
    thread. Trivially copyable. */
struct OscOutRequest
{
    enum class Type : std::uint8_t { float32, int32, boolean, none };
    std::array<char, 64> address {};  // "/tubarig/value"
    std::array<char, 48> host {};     // "127.0.0.1"
    std::uint16_t port = 0;
    Type type = Type::float32;
    float value = 0.0f;
};

/** Audio thread (producer) -> the OSC sender thread (consumer). Full = dropped. */
using OscOutQueue = SpscQueue<OscOutRequest, 512>;

/** Encodes one OSC message into out (big-endian, 4-byte aligned, as OSC 1.0). int32 rounds the
    value; boolean is the T or F type tag (no data); none has no arguments. Returns the size, or
    0 if it doesn't fit or the address doesn't start with '/'. Real-time safe. */
int encodeOsc (const OscOutRequest& r, std::uint8_t* out, int capacity) noexcept;

/** "/tubarig/value 0.500" for the monitor. */
std::string describeOsc (const OscOutRequest& r);

/** An address OSC accepts here: starts with '/', printable ASCII without spaces or
    # * , ? [ ] { } (pattern characters belong to receivers), under 64 characters. */
bool isValidOscAddress (const std::string& address);

} // namespace tubarig
