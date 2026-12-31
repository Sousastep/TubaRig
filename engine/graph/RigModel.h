// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <yup_data_model/yup_data_model.h>

namespace tubarig
{
namespace presets
{
struct Kind;
}

/** The Rig: blocks and audio cords, as a yup::DataTree (PLAN.md §1.7, §A7).

        Rig { name }
          Node { id, type, variant, x, y }
            Param { id, value }        one per non-default parameter
            File { id, path }          one per file slot not at its default (a sample)
          Cord { from, fromPort, to, toPort, compensate }   compensate: only written when false
          (and `faded`, only when true: the canvas draws the cord at half strength)

    Saved as *.tubarig.json: { "schemaVersion": 6, "kind": "rig", "rig": <DataTree JSON> };
    older files are migrated on load (engine/presets/).
    Main thread only. */
class RigModel
{
public:
    /** v2: the file carries "kind": "rig" (engine/presets/migrations/rig_v1_to_v2.cpp).
        v3: DJ Filter Sweep is low-pass left, high-pass right (rig_v2_to_v3.cpp).
        v4: Filter SVF is its own type, Multimode Filter (rig_v3_to_v4.cpp).
        v5: dry outlet 0, wet outlet 1 on Stutter, Looper, Delay, Granular, Octaver; their mix
        knobs go (rig_v4_to_v5.cpp). */
    static constexpr int schemaVersion = 13;
    static const presets::Kind& presetKind();

    RigModel();
    explicit RigModel (yup::DataTree tree);

    const yup::DataTree& getTree() const noexcept { return tree; }
    yup::UndoManager& getUndoManager() noexcept { return undoManager; }

    //==============================================================================
    /** Parses and validates a .tubarig.json document. */
    static yup::Result fromJsonString (const yup::String& json, RigModel& result);
    static yup::Result loadFromFile (const yup::File& file, RigModel& result);

    yup::String toJsonString() const;
    yup::Result saveToFile (const yup::File& file) const;

    /** Schema validation of the current tree. */
    yup::Result validate() const;

    //==============================================================================
    // Edits (undoable). Editors arrive in Step 4; these keep tests and tools simple.
    yup::DataTree addNode (const yup::String& id, const yup::String& type, const yup::String& variant = {},
                           float x = 0.0f, float y = 0.0f);
    void removeNode (const yup::String& id);
    void connect (const yup::String& from, int fromPort, const yup::String& to, int toPort);
    void setParam (const yup::String& nodeId, const yup::String& paramId, float value);
    /** A block's file (a sample path; see FileSlot), as a File child. */
    void setFile (const yup::String& nodeId, const yup::String& fileId, const yup::String& path);

    /** Turns sample paths relative to `folder` (an export for the player, PLAN_PI 13d) into absolute ones;
        "builtin:" and absolute paths stay. Loading a file does it with the file's folder. Not an undo step. */
    void resolveFiles (const yup::File& folder);

    yup::DataTree findNode (const yup::String& id) const;

    static const yup::DataTreeSchema::Ptr& getSchema();

private:
    yup::DataTree tree;
    yup::UndoManager undoManager;
};

namespace ids
{
inline const yup::Identifier Rig ("Rig"), Node ("Node"), Param ("Param"), File ("File"), Cord ("Cord");
inline const yup::Identifier name ("name"), id ("id"), type ("type"), variant ("variant"), x ("x"), y ("y"),
    value ("value"), path ("path"), from ("from"), fromPort ("fromPort"), to ("to"), toPort ("toPort"),
    compensate ("compensate"), faded ("faded"), plugin_state ("plugin_state"), plugin_controls ("plugin_controls"), script ("script");
} // namespace ids

} // namespace tubarig
