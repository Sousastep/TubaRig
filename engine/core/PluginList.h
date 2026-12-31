// SPDX-License-Identifier: GPL-2.0-or-later
// The plugins found on this computer, and the search the Inspector's picker does in them.
#pragma once

#include "engine/core/PluginHost.h"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace tubarig
{

struct PluginEntry
{
    PluginRef ref;
    std::string category;  // as the plugin says it: "Fx|Reverb"
    bool instrument = false;
};

namespace pluginlist
{

inline std::string lower (std::string text)
{
    std::transform (text.begin(), text.end(), text.begin(), [] (unsigned char c) { return static_cast<char> (std::tolower (c)); });
    return text;
}

inline const char* formatName (const std::string& format) { return format == "au" ? "AU" : "VST3"; }

/** By name, then maker, then format, whatever the case; a plugin found twice is listed once. */
inline void sort (std::vector<PluginEntry>& list)
{
    const auto key = [] (const PluginEntry& e) { return std::tuple { lower (e.ref.name), lower (e.ref.vendor), e.ref.format, e.ref.identifier }; };
    std::sort (list.begin(), list.end(), [&] (const auto& a, const auto& b) { return key (a) < key (b); });
    list.erase (std::unique (list.begin(), list.end(),
                             [] (const auto& a, const auto& b) { return a.ref.format == b.ref.format && a.ref.identifier == b.ref.identifier; }),
                list.end());
}

/** The entries (indices) that have every word typed somewhere in their name, maker, category,
    kind ("instrument", "effect") or format, those with a word at the start of their name first. format "": both. */
inline std::vector<std::size_t> search (const std::vector<PluginEntry>& list, const std::string& typed, const std::string& format)
{
    std::vector<std::string> words;
    std::istringstream stream (lower (typed));
    for (std::string word; stream >> word;)
        words.push_back (word);

    std::vector<std::size_t> starts, others;
    for (std::size_t i = 0; i < list.size(); ++i)
    {
        const auto& e = list[i];
        if (! format.empty() && e.ref.format != format)
            continue;
        const auto name = lower (e.ref.name);
        const auto text = name + " " + lower (e.ref.vendor + " " + e.category + (e.instrument ? " instrument " : " effect ") + formatName (e.ref.format));
        if (! std::all_of (words.begin(), words.end(), [&] (const auto& w) { return text.find (w) != std::string::npos; }))
            continue;
        const bool atStart = std::any_of (words.begin(), words.end(), [&] (const auto& w) { return name.rfind (w, 0) == 0; });
        (atStart ? starts : others).push_back (i);
    }
    starts.insert (starts.end(), others.begin(), others.end());
    return starts;
}

} // namespace pluginlist
} // namespace tubarig
