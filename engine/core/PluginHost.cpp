// SPDX-License-Identifier: GPL-2.0-or-later
#include "PluginHost.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <thread>
#include <utility>

namespace tubarig
{

namespace
{
constexpr const char* prefix = "plugin:";
std::atomic<PluginHost*> currentHost { nullptr };
} // namespace

std::string PluginRef::toString() const
{
    const auto field = [] (std::string text)
    {
        std::replace (text.begin(), text.end(), '|', '/');
        return text + "|";
    };
    return prefix + field (format) + field (identifier) + field (vendor) + field (name) + path;
}

std::optional<PluginRef> PluginRef::parse (const std::string& text)
{
    if (! isPlugin (text))
        return std::nullopt;
    PluginRef ref;
    std::size_t pos = std::string (prefix).size();
    for (auto* field : std::array { &ref.format, &ref.identifier, &ref.vendor, &ref.name })
    {
        const auto end = text.find ('|', pos);
        if (end == std::string::npos)
            return std::nullopt;
        *field = text.substr (pos, end - pos);
        pos = end + 1;
    }
    ref.path = text.substr (pos);
    if (ref.format.empty() || ref.identifier.empty())
        return std::nullopt;
    return ref;
}

//==============================================================================
PluginSlot::PluginSlot (PluginHost& h, std::string r, std::string s, double rate, int block)
    : ref (std::move (r))
    , sampleRate (rate)
    , maxBlock (block)
    , host (h)
    , state (std::move (s))
{
}

PluginSlot::~PluginSlot()
{
    // Its blocks are gone, so the audio thread can't be in it
    if (instance != nullptr)
        host.dispose (std::move (instance));
}

std::string PluginSlot::getState() const
{
    const std::lock_guard<std::mutex> guard (lock);
    return state;
}

void PluginSlot::setState (std::string s)
{
    const std::lock_guard<std::mutex> guard (lock);
    state = std::move (s);
}

bool PluginSlot::setControls (std::vector<PluginControl> now)
{
    const std::lock_guard<std::mutex> guard (lock);
    if (now == controls)
        return false;
    unsigned same = 0;
    for (const auto& c : now)
        for (const auto& old : controls)
            if (old.slot == c.slot && old.id == c.id)
                same |= 1u << c.slot;
    usable.fetch_and (same, std::memory_order_acq_rel);
    controls = std::move (now);
    return true;
}

std::vector<PluginControl> PluginSlot::getControls() const
{
    const std::lock_guard<std::mutex> guard (lock);
    return controls;
}

std::string PluginSlot::getError() const
{
    const std::lock_guard<std::mutex> guard (lock);
    return error;
}

void PluginSlot::setLatency (int samples) noexcept
{
    latency.store (std::clamp (samples, 0, maxLatency), std::memory_order_relaxed);
}

void PluginSlot::publish (std::unique_ptr<PluginInstance> plugin)
{
    instance = std::move (plugin);
    status.store (Status::ready, std::memory_order_release);
    resume();
}

void PluginSlot::fail (std::string message)
{
    {
        const std::lock_guard<std::mutex> guard (lock);
        error = std::move (message);
    }
    status.store (Status::failed, std::memory_order_release);
}

void PluginSlot::pause() noexcept
{
    active.store (nullptr, std::memory_order_seq_cst);
    while (inUse.load (std::memory_order_seq_cst))
        std::this_thread::sleep_for (std::chrono::microseconds (100));
}

void PluginSlot::resume() noexcept
{
    active.store (instance.get(), std::memory_order_seq_cst);
}

//==============================================================================
PluginHost* PluginHost::current() noexcept { return currentHost.load (std::memory_order_acquire); }
void PluginHost::setCurrent (PluginHost* host) noexcept { currentHost.store (host, std::memory_order_release); }

} // namespace tubarig
