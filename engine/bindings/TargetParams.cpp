// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine/bindings/TargetParams.h"

namespace tubarig
{

namespace
{
constexpr char partMark = '\x1e';  // in no id a user or a file would give

std::string trimmed (const std::string& s)
{
    const auto a = s.find_first_not_of (" \t\n"), b = s.find_last_not_of (" \t\n");
    return a == std::string::npos ? std::string() : s.substr (a, b - a + 1);
}
} // namespace

std::vector<TargetParam> parseAlso (const std::string& also)
{
    std::vector<TargetParam> params;
    for (std::size_t from = 0; from < also.size();)
    {
        const auto end = std::min (also.find (';', from), also.size());
        auto entry = trimmed (also.substr (from, end - from));
        from = end + 1;
        TargetParam p;
        if (const auto open = entry.rfind (" ("); open != std::string::npos && entry.back() == ')')
        {
            p.type = trimmed (entry.substr (open + 2, entry.size() - open - 3));
            entry = trimmed (entry.substr (0, open));
        }
        const auto dot = entry.rfind ('.');  // a param id has none
        if (dot == std::string::npos)
            continue;
        p.node = trimmed (entry.substr (0, dot));
        p.param = trimmed (entry.substr (dot + 1));
        if (! p.node.empty() && ! p.param.empty())
            params.push_back (std::move (p));
    }
    return params;
}

std::string alsoText (const std::vector<TargetParam>& params)
{
    std::string text;
    for (const auto& p : params)
        text += (text.empty() ? "" : "; ") + p.node + "." + p.param + (p.type.empty() ? "" : " (" + p.type + ")");
    return text;
}

std::vector<TargetParam> targetParams (const BindingSettings& settings)
{
    std::vector<TargetParam> all { { settings.str ("node", ""), settings.str ("param", ""), settings.str ("node_type", "") } };
    for (auto& p : parseAlso (settings.str ("also", "")))
        all.push_back (std::move (p));
    return all;
}

std::string partBlockId (const std::string& id, std::size_t part) { return part == 0 ? id : id + partMark + std::to_string (part); }
std::string baseBlockId (const std::string& id) { return id.substr (0, id.find (partMark)); }

} // namespace tubarig
