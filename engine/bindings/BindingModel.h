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

    BindingModel();

    const yup::DataTree& getTree() const noexcept { return tree; }
    yup::UndoManager& getUndoManager() noexcept { return undoManager; }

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

private:
    yup::DataTree tree;
    yup::UndoManager undoManager;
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
inline const yup::Identifier Bindings ("Bindings"), Block ("Block"), Wire ("Wire");
inline const yup::Identifier name ("name"), id ("id"), type ("type"), x ("x"), y ("y"),
    from ("from"), fromPort ("fromPort"), to ("to"), toPort ("toPort");
} // namespace bids

} // namespace tubarig
