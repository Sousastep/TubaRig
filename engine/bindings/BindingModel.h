// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/bindings/BindingBlock.h"

#include <yup_data_model/yup_data_model.h>

namespace tubarig
{
namespace presets
{
struct Kind;
}

/** The bindings (PLAN.md §4.2, §A3), as a yup::DataTree:

        Bindings { name }
          Block { id, type, x, y, <settings> }   settings are the block's other properties
          Wire { from, fromPort, to, toPort }

    Saved as *.tubabind.json: { "schemaVersion": 1, "kind": "bindings", "bindings": … }.
    Main thread only. Edits are undoable. */
class BindingModel
{
public:
    static constexpr int schemaVersion = 1;
    static const presets::Kind& presetKind();

    /** The canvas it belongs to. The Visuals canvas (PLAN_VFX §5; *.tubavfx.json, root "Visuals"
        { name, seed }) has the same blocks-and-wires shape, with its own block types. */
    enum class Canvas { bindings, visuals };

    BindingModel() : BindingModel (Canvas::bindings) {}
    Canvas getCanvas() const noexcept { return canvas; }

    const yup::DataTree& getTree() const noexcept { return tree; }
    yup::UndoManager& getUndoManager() noexcept { return undoManager; }

    /** Reads a document of result's canvas; another kind is refused. */
    static yup::Result fromJsonString (const yup::String& json, BindingModel& result);
    static yup::Result loadFromFile (const yup::File& file, BindingModel& result);
    yup::String toJsonString() const;
    yup::Result saveToFile (const yup::File& file) const;

    /** Ids unique, types known, wires between existing blocks. (Port types and loops are
        checked by the compiler.) */
    yup::Result validate() const;

    yup::DataTree addBlock (const yup::String& id, const yup::String& type, float x = 0.0f, float y = 0.0f);
    void removeBlock (const yup::String& id);  // and its wires
    void set (const yup::String& id, const yup::String& setting, const yup::var& value);
    void connect (const yup::String& from, int fromPort, const yup::String& to, int toPort);
    yup::DataTree findBlock (const yup::String& id) const;

protected:
    explicit BindingModel (Canvas c);

private:
    const presets::Kind& kind() const;

    Canvas canvas;
    yup::DataTree tree;
    yup::UndoManager undoManager;
};

/** The Visuals canvas (PLAN_VFX §5). seed: where its random draws start, so a take replays with the same show. */
class VisualModel final : public BindingModel
{
public:
    static constexpr int schemaVersion = 1;
    static const presets::Kind& presetKind();

    VisualModel() : BindingModel (Canvas::visuals) {}

    bool isEmpty() const { return getTree().getNumChildren() == 0; }
    std::uint64_t getSeed() const;
};

/** A plain copy for the compiling thread. */
struct BindingDescription
{
    struct Block
    {
        std::string id, type;
        BindingSettings settings;
    };
    struct Wire
    {
        std::string from, to;
        int fromPort = 0, toPort = 0;
    };

    std::vector<Block> blocks;
    std::vector<Wire> wires;

    static BindingDescription fromModel (const BindingModel& model);
};

namespace bids
{
inline const yup::Identifier Bindings ("Bindings"), Visuals ("Visuals"), Block ("Block"), Wire ("Wire");
inline const yup::Identifier name ("name"), id ("id"), type ("type"), x ("x"), y ("y"),
    from ("from"), fromPort ("fromPort"), to ("to"), toPort ("toPort");
} // namespace bids

} // namespace tubarig
