// SPDX-License-Identifier: GPL-2.0-or-later
#include "VisualProgram.h"

#include <algorithm>

namespace tubarig::visuals
{

namespace
{
/** FNV-1a: the same on every computer, so a show is too. */
std::uint64_t hash (const std::string& text, std::uint64_t h = 14695981039346656037ull)
{
    for (const char c : text)
        h = (h ^ static_cast<unsigned char> (c)) * 1099511628211ull;
    return h;
}
} // namespace

Compiled compile (const BindingDescription& description, std::uint64_t seed, BindingCompiler::State& state)
{
    if (description.blocks.empty())
    {
        state = {};
        return {};
    }
    auto result = std::make_unique<VisualProgram>();
    result->description = description;
    result->seed = seed;
    result->loopers.resize (VisualSnapshot::maxSources);
    result->gates.resize (VisualSnapshot::maxSources);
    int numBells = 0;

    BindingCompiler::Hooks hooks;
    hooks.what = "visuals";
    hooks.create = VisualRegistry::create;
    hooks.resolve = [&] (BindingProgram::Step& step, const BindingDescription::Block& b, bool, BindingCompiler::Result&, BindingProgram&)
    {
        auto& c = step.config;
        c.seed = hash (b.id, seed ^ 14695981039346656037ull);
        for (const auto& port : step.block->info().outputs)
            if (port.type == PortType::look)
            {
                c.look = static_cast<int> (result->looks.size());
                result->looks.emplace_back();
            }

        VisualSourceRef ref;
        if (b.type == "FromBindings")
            ref = { VisualSourceRef::Kind::binding, b.settings.str ("name", ""), {} };
        else if (b.type == "FromRig")
            ref = { VisualSourceRef::Kind::rigSend, b.settings.str ("node", ""), b.settings.str ("node_type", "") };
        else if (b.type == "LooperState")
            ref = { VisualSourceRef::Kind::looper, b.settings.str ("node", ""), b.settings.str ("node_type", "") };
        else if (b.type == "GateState")
            ref = { VisualSourceRef::Kind::gate, b.settings.str ("node", ""), b.settings.str ("node_type", "") };
        else
        {
            if (b.type == "LedBell" && ++numBells == 1)
                result->usbSerial = b.settings.str ("usb_serial", "");
            return;
        }
        auto& sources = result->sources;
        const auto slot = static_cast<std::size_t> (std::find (sources.begin(), sources.end(), ref) - sources.begin());
        if (slot == sources.size())
            sources.push_back (ref);
        if (slot >= static_cast<std::size_t> (VisualSnapshot::maxSources))
            return;  // refused below
        c.source = static_cast<int> (slot);
        c.sourceKey = static_cast<std::uint32_t> (hash (ref.nodeType + "/" + ref.id, static_cast<std::uint64_t> (ref.kind)));
        c.looper = ref.kind == VisualSourceRef::Kind::looper ? &result->loopers[slot] : nullptr;
        c.gate = ref.kind == VisualSourceRef::Kind::gate ? &result->gates[slot] : nullptr;
    };

    auto next = state;  // kept only if all is well
    auto compiled = BindingCompiler::compileWith (description, next, hooks);
    if (compiled.program == nullptr)
        return { nullptr, compiled.error };
    if (result->sources.size() > static_cast<std::size_t> (VisualSnapshot::maxSources))
        return { nullptr, "visuals: more than " + std::to_string (VisualSnapshot::maxSources) + " sources" };
    if (numBells > 1)
        return { nullptr, "visuals: only one LED Bell" };
    state = std::move (next);
    result->blocks = std::move (compiled.program);
    return { std::move (result), {} };
}

} // namespace tubarig::visuals
