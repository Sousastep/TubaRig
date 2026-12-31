// SPDX-License-Identifier: GPL-2.0-or-later
#include "ScriptHost.h"

#include <atomic>
#include <cctype>
#include <mutex>
#include <set>

namespace tubarig
{

namespace
{
std::atomic<ScriptHost*> currentHost { nullptr };
}

ScriptHost* ScriptHost::current() noexcept { return currentHost.load (std::memory_order_acquire); }
void ScriptHost::setCurrent (ScriptHost* host) noexcept { currentHost.store (host, std::memory_order_release); }

std::string ScriptProblem::toString() const
{
    return (line > 0 ? "line " + std::to_string (line) + ": " : std::string()) + message;
}

std::string ScriptInfo::firstError() const
{
    std::string first;
    int more = -1;
    for (const auto& p : problems)
        if (p.error && ++more == 0)
            first = p.toString();
    return more > 0 ? first + " (and " + std::to_string (more) + " more)" : first;
}

namespace scripts
{

std::string declared (const std::string& source, const std::string& key)
{
    // Words and strings only, past comments: declare <key> "..."
    std::string words[2];
    for (std::size_t i = 0; i < source.size();)
    {
        const char c = source[i];
        if (c == '/' && i + 1 < source.size() && source[i + 1] == '/')
        {
            i = std::min (source.find ('\n', i), source.size());
        }
        else if (c == '/' && i + 1 < source.size() && source[i + 1] == '*')
        {
            const auto end = source.find ("*/", i + 2);
            i = end == std::string::npos ? source.size() : end + 2;
        }
        else if (c == '"')
        {
            std::string text;
            for (++i; i < source.size() && source[i] != '"'; ++i)
            {
                if (source[i] == '\\' && i + 1 < source.size())
                    ++i;
                text += source[i];
            }
            ++i;
            if (words[0] == "declare" && words[1] == key)
                return text;
            words[0] = words[1] = {};
        }
        else if (std::isalnum (static_cast<unsigned char> (c)) != 0 || c == '_')
        {
            const auto start = i;
            while (i < source.size() && (std::isalnum (static_cast<unsigned char> (source[i])) != 0 || source[i] == '_'))
                ++i;
            words[0] = std::move (words[1]);
            words[1] = source.substr (start, i - start);
        }
        else
        {
            if (std::isspace (static_cast<unsigned char> (c)) == 0)
                words[0] = words[1] = {};
            ++i;
        }
    }
    return {};
}

bool sharedByType (const std::string& type, const std::string& paramId)
{
    return type != "Script" || paramId == "trim_in" || paramId == "trim_out" || paramId == "bypass";
}

const char* kept (const std::string& text)
{
    static std::mutex lock;
    static auto& all = *new std::set<std::string>;  // never freed: specs may outlive static destruction
    const std::lock_guard<std::mutex> guard (lock);
    return all.insert (text).first->c_str();
}

} // namespace scripts

} // namespace tubarig
