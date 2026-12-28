// SPDX-License-Identifier: GPL-2.0-or-later
#include "VisualProgram.h"

#include <algorithm>

namespace tubarig
{
void VisualProgram::press (const std::string& id) noexcept
{
    for (std::size_t i = 0; i < blocks->ids.size(); ++i)
        if (blocks->ids[i] == id)
            blocks->steps[i].block->press();
}
} // namespace tubarig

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

    // Divisions follows the bell's layout, which only the LED Bell knows
    auto complete = description;
    for (const auto& bell : description.blocks)
        if (bell.type == "LedBell")
            for (auto& b : complete.blocks)
                if (b.type == "Divisions")
                {
                    b.settings.values["_layout"] = bell.settings.str ("layout", "spiral");
                    b.settings.values["_strips"] = bell.settings.str ("strips", "8");
                }

    auto next = state;  // kept only if all is well
    auto compiled = BindingCompiler::compileWith (complete, next, hooks);
    if (compiled.program == nullptr)
        return { nullptr, compiled.error };
    if (result->sources.size() > static_cast<std::size_t> (VisualSnapshot::maxSources))
        return { nullptr, "visuals: more than " + std::to_string (VisualSnapshot::maxSources) + " sources" };
    if (numBells > 1)
        return { nullptr, "visuals: only one LED Bell" };
    if (result->looks.size() > 32)
        return { nullptr, "visuals: more than 32 looks" };

    // A Divisions draws when a Look it is wired to comes up
    auto& steps = compiled.program->steps;
    const auto& ids = compiled.program->ids;
    const auto stepOf = [&] (const std::string& id) { return static_cast<std::size_t> (std::find (ids.begin(), ids.end(), id) - ids.begin()); };
    for (const auto& w : description.wires)
    {
        auto &from = steps[stepOf (w.from)], &to = steps[stepOf (w.to)];
        if (std::string (from.block->info().type) == "Divisions" && to.config.look >= 0)
            from.config.looks |= 1u << static_cast<unsigned> (to.config.look);
    }
    state = std::move (next);
    result->blocks = std::move (compiled.program);
    return { std::move (result), {} };
}

namespace
{
std::string text (const yup::DataTree& t, const char* key) { return t.getProperty (yup::Identifier (key)).toString().toStdString(); }
} // namespace

std::vector<std::string> toVisualsNames (const BindingModel& bindings)
{
    std::vector<std::string> names;
    const auto& tree = bindings.getTree();
    for (int i = 0; i < tree.getNumChildren(); ++i)
        if (const auto block = tree.getChild (i); block.getType() == bids::Block && text (block, "type") == "ToVisuals")
            if (const auto name = text (block, "name"); ! name.empty() && std::find (names.begin(), names.end(), name) == names.end())
                names.push_back (name);
    return names;
}

std::string pairedType (const std::string& type)
{
    return type == "ToVisuals" ? "FromBindings" : type == "FromBindings" ? "ToVisuals" : "";
}

std::vector<std::string> blocksNamed (const BindingModel& model, const std::string& type, const std::string& name)
{
    std::vector<std::string> found;
    const auto& tree = model.getTree();
    for (int i = 0; i < tree.getNumChildren(); ++i)
        if (const auto block = tree.getChild (i);
            block.getType() == bids::Block && text (block, "type") == type && text (block, "name") == name)
            found.push_back (text (block, "id"));
    return found;
}

std::vector<std::string> fromRigReading (const VisualModel& visualModel, const RigModel& rig, const std::string& node)
{
    std::string firstSend;
    const auto& nodes = rig.getTree();
    for (int n = 0; n < nodes.getNumChildren() && firstSend.empty(); ++n)
        if (const auto child = nodes.getChild (n); child.getType() == ids::Node && text (child, "type") == "VFX Send")
            firstSend = text (child, "id");

    std::vector<std::string> found;
    const auto& tree = visualModel.getTree();
    for (int i = 0; i < tree.getNumChildren(); ++i)
    {
        const auto block = tree.getChild (i);
        if (block.getType() != bids::Block || text (block, "type") != "FromRig")
            continue;
        auto reads = text (block, "node");
        if (! rig.findNode (yup::String (reads)).isValid() && text (block, "node_type") == "VFX Send")
            reads = firstSend;
        if (! reads.empty() && reads == node)
            found.push_back (text (block, "id"));
    }
    return found;
}

std::vector<std::string> unresolved (const VisualModel& visualModel, const RigModel& rig, const BindingModel& bindings)
{
    std::vector<std::string> missing;
    const auto names = toVisualsNames (bindings);
    const auto& nodes = rig.getTree();
    const auto& tree = visualModel.getTree();
    for (int i = 0; i < tree.getNumChildren(); ++i)
    {
        const auto block = tree.getChild (i);
        if (block.getType() != bids::Block)
            continue;
        const auto type = text (block, "type");
        bool found = true;
        if (type == "FromBindings")
            found = std::find (names.begin(), names.end(), text (block, "name")) != names.end();
        else if (type == "FromRig" || type == "LooperState" || type == "GateState")
        {
            const std::string wanted = type == "FromRig" ? "VFX Send" : type == "LooperState" ? "Looper" : "Noise Gate";
            const auto id = text (block, "node"), nodeType = text (block, "node_type");
            found = false;
            const auto byId = rig.findNode (yup::String (id));
            if (byId.isValid())
                found = text (byId, "type") == wanted;  // of another type: nothing to read
            else if (nodeType == wanted)
                for (int n = 0; n < nodes.getNumChildren() && ! found; ++n)
                    found = nodes.getChild (n).getType() == ids::Node && text (nodes.getChild (n), "type") == wanted;
        }
        if (! found)
            missing.push_back (text (block, "id"));
    }
    return missing;
}

} // namespace tubarig::visuals
