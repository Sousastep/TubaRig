// SPDX-License-Identifier: GPL-2.0-or-later
#include "PluginControls.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace tubarig::plugincontrols
{

namespace
{
constexpr std::array<const char*, count> ids { "control1", "control2", "control3", "control4", "control5", "control6", "control7", "control8",
                                               "control9", "control10", "control11", "control12", "control13", "control14", "control15", "control16" };

std::string clean (std::string text)
{
    std::replace_if (text.begin(), text.end(), [] (char c) { return c == '\n' || c == '\r' || c == '|'; }, ' ');
    return text;
}
} // namespace

const char* paramId (int slot) noexcept { return ids[static_cast<std::size_t> (std::clamp (slot, 0, count - 1))]; }

int slotOf (const std::string& paramId) noexcept
{
    const auto it = std::find (ids.begin(), ids.end(), paramId);
    return it != ids.end() ? static_cast<int> (it - ids.begin()) : -1;
}

std::vector<PluginControl> parse (const std::string& text)
{
    std::vector<PluginControl> controls;
    for (std::size_t from = 0; from < text.size();)
    {
        const auto end = std::min (text.find ('\n', from), text.size());
        const auto line = text.substr (from, end - from);
        from = end + 1;
        const auto a = line.find ('|'), b = a == std::string::npos ? a : line.find ('|', a + 1), c = b == std::string::npos ? b : line.find ('|', b + 1);
        if (c == std::string::npos)
            continue;
        PluginControl control;
        control.slot = std::atoi (line.c_str());
        control.id = line.substr (a + 1, b - a - 1);
        const float def = std::strtof (line.c_str() + b + 1, nullptr);
        control.def = std::isfinite (def) ? std::clamp (def, 0.0f, 1.0f) : 0.0f;
        control.name = line.substr (c + 1);
        const bool taken = std::any_of (controls.begin(), controls.end(), [&] (const auto& other) { return other.slot == control.slot || other.id == control.id; });
        if (control.slot >= 0 && control.slot < count && ! control.id.empty() && ! taken)
            controls.push_back (std::move (control));
    }
    std::sort (controls.begin(), controls.end(), [] (const auto& x, const auto& y) { return x.slot < y.slot; });
    return controls;
}

std::string toString (const std::vector<PluginControl>& controls)
{
    std::string text;
    for (const auto& c : controls)
    {
        char def[32];
        std::snprintf (def, sizeof (def), "%.6g", static_cast<double> (c.def));
        text += (text.empty() ? "" : "\n") + std::to_string (c.slot) + "|" + clean (c.id) + "|" + def + "|" + clean (c.name);
    }
    return text;
}

} // namespace tubarig::plugincontrols
