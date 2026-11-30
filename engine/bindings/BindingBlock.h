// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/EffectNode.h"
#include "engine/io/ControllerState.h"
#include "engine/io/SpscQueue.h"

#include <array>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace tubarig
{

/** Binding port types (PLAN_APPENDIX §A3). */
enum class PortType { value, gate, trigger, index, vec2 };

const char* toString (PortType t) noexcept;

/** True if a wire may carry `from` into an input of type `to`: the same type, or one of
    the implicit coercions Gate->Value, Value->Gate, Trigger->Gate, Index->Value. */
bool canConnect (PortType from, PortType to) noexcept;

/** One port's value for one tick. Every type fits: Value = x, Gate/Trigger = x (0 or 1),
    Index = x (a whole number), Vec2 = (x, y). Gate reads are x > 0.5, so the coercions are free. */
struct Signal
{
    float x = 0.0f, y = 0.0f;

    bool on() const noexcept { return x > 0.5f; }
    int index() const noexcept { return static_cast<int> (x + (x >= 0.0f ? 0.5f : -0.5f)); }
};

struct BindingPort
{
    const char* name;
    PortType type;
};

/** One setting a block reads in configure(), for the Binding editor's settings panel. */
struct SettingSpec
{
    enum class Kind { choice, number, node, param, arg, text };
    const char* key;
    Kind kind;
    const char* choices = "";  // choice: "a|b|c" (first = default)
    float def = 0.0f;          // number
    const char* defText = "";  // text, node, param, arg
    bool inLabel = false;      // shown on the box after the type ("Button a")
};

struct BindingBlockInfo
{
    const char* type;
    std::vector<BindingPort> inputs, outputs;
    std::vector<SettingSpec> settings;
    const char* description = "";  // one line, for the palette and the settings panel
};

/** A request from the audio thread to change the Rig (PLAN.md §3): applied on the main
    thread to the RigModel, then recompiled. Trivially copyable, so it fits an SpscQueue. */
struct GraphAction
{
    enum class Kind : std::uint8_t { bypass, variant, preset };
    Kind kind = Kind::bypass;
    std::array<char, 32> node {};  // block id in the Rig ("" for preset)
    std::array<char, 64> arg {};   // bypass: on/off/toggle; variant: next/prev/<name>; preset: <name>
};

using GraphActionQueue = SpscQueue<GraphAction, 256>;

/** How several Parameter Targets writing the same parameter in one tick combine. */
enum class Combine { last, add, multiply, max, min, priority };

/** What a block needs, resolved on the compiling thread and fixed for one program. */
struct BlockConfig
{
    std::array<float, 8> num {};
    int slot = -1;              // Parameter Target: index into the program's parameter slots (-1 = unresolved: no-op)
    unsigned connected = 0;     // bit per input that has a wire
    GraphAction action;         // Graph Action: the request to send
};

/** A block's settings as given in the model: strings, numbers parsed on demand. */
struct BindingSettings
{
    std::map<std::string, std::string> values;

    float num (const std::string& key, float fallback) const;
    std::string str (const std::string& key, const std::string& fallback) const;
};

/** One parameter that Targets write this tick (combine state lives here). */
struct ParamSlot
{
    EffectNode* node = nullptr;
    int param = -1;
    bool written = false;
    float value = 0.0f, priority = 0.0f;
};

/** What a tick sees. Audio thread. */
struct TickContext
{
    const ControllerState& pad;
    float dt;  // seconds this tick covers
    ParamSlot* slots;
    GraphActionQueue* actions;

    void write (int slot, float value, Combine mode, float priority) const noexcept;
};

/** A binding block (PLAN.md §4.2, §A3). One instance per block id: successive programs share
    it while the id and type are unchanged, so its state (latches, menus, smoothing) survives
    recompiles. Only the audio thread calls tick() and touches state; configure() is const and
    runs on the compiling thread. */
class BindingBlock
{
public:
    virtual ~BindingBlock() = default;

    virtual const BindingBlockInfo& info() const = 0;

    /** Compiling thread: settings -> config. Returns an error message ("" = ok). Resolving
        a Parameter Target's node and parameter is the compiler's job (it fills `slot`). */
    virtual std::string configure (const BindingSettings& settings, BlockConfig& config) const = 0;

    /** Audio thread. Writes every output, every tick (Triggers are 0 unless they fire). */
    virtual void tick (const BlockConfig& config, const Signal* const* in, Signal* out, const TickContext& ctx) noexcept = 0;
};

using BindingBlockPtr = std::shared_ptr<BindingBlock>;

/** Every binding block type. */
class BindingRegistry
{
public:
    struct Entry
    {
        const char* type;
        std::function<BindingBlockPtr()> create;
    };

    static const std::vector<Entry>& entries();
    static BindingBlockPtr create (const std::string& type);
};

/** Fills a fixed char array from a string (truncating). */
template <std::size_t N>
void copyText (std::array<char, N>& to, const std::string& from) noexcept
{
    to.fill (0);
    std::memcpy (to.data(), from.data(), std::min (from.size(), N - 1));
}

} // namespace tubarig
