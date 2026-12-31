// SPDX-License-Identifier: GPL-2.0-or-later
// A Plugin block's controls: parameters of its plugin that the user has picked (Configure), which
// then are params of the block, for the Inspector, bindings and the AI.
#pragma once

#include <optional>
#include <string>
#include <vector>

namespace tubarig
{

/** One picked parameter. The block's param `control<slot + 1>` moves it, 0..100 % of its range. */
struct PluginControl
{
    int slot = 0;       // 0 .. plugincontrols::count - 1
    std::string id;     // the plugin's own id for the parameter
    float def = 0.0f;   // its default, 0..1
    std::string name;
    bool operator== (const PluginControl&) const = default;
};

namespace plugincontrols
{
inline constexpr int count = 16;

/** "control1" for slot 0. */
const char* paramId (int slot) noexcept;
/** The slot of a param id, -1 if it is no control's. */
int slotOf (const std::string& paramId) noexcept;

/** As a node's `plugin_controls` property holds them: a line each, "slot|id|default|name". Lines
    that say nothing sensible are left out. */
std::vector<PluginControl> parse (const std::string& text);
std::string toString (const std::vector<PluginControl>& controls);
} // namespace plugincontrols

/** What the audio thread gives a plugin: the values (0..1) of the slots whose bit is set. */
struct PluginControlValues
{
    unsigned used = 0;
    float value[plugincontrols::count] {};
};

} // namespace tubarig
