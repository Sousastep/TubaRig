// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/EffectNode.h"
#include "engine/core/PluginControls.h"
#include "engine/graph/RigModel.h"

#include <string>
#include <vector>

namespace tubarig
{

/** The block types the editor offers, from BlockRegistry (built once, on first use). */
struct CatalogEntry
{
    std::string type, variant;
    std::string category;       // one of blockCategories
    bool experimental = false;  // palette's Experimental section only
    int numInputs = 0, numOutputs = 0;
    std::vector<PortKind> inputKinds, outputKinds;  // one per port
    TailPolicy tailPolicy = TailPolicy::crossfade;
    std::vector<ParamSpec> params;  // block-specific first, then trim_in, trim_out, bypass
    std::vector<FileSlot> files;    // samples the block loads
    std::string description {}, sources {};  // the inspector's hover help (every description filled in)
    std::vector<std::string> inputNames {}, outputNames {};  // one per port
    std::vector<std::string> inputHelp {}, outputHelp {};    // one per port: the canvas tooltip text
    bool dryWet = false;  // outlet 0 the dry, outlet 1 the wet (BlockInfo::dryWetOutputs)
    /** Empty when the block has bypass; else the toggle a GraphAction bypass sets instead,
        inverted (BlockInfo::hasBypass, bypassParam: Metronome's `active`). */
    std::string bypassParam {};
};

const std::vector<CatalogEntry>& blockCatalog();

/** An empty variant finds the type's first one; nullptr if unknown. */
const CatalogEntry* findCatalogEntry (const std::string& type, const std::string& variant);

std::vector<std::string> variantsOf (const std::string& type);

/** The Rig editor's edits (PLAN.md §5), as operations on a RigModel. Each is one undoable
    transaction on the model's UndoManager. Shared by the editor and the scripted edit test
    (tubarig-render --edit-test), so the test runs exactly what the editor does.
    Main thread (or a test's thread). */
namespace edits
{
/** A fresh id for a block of this type: "delay", "delay2", ... */
std::string uniqueId (const RigModel& model, const std::string& type);

/** Adds a block (palette drop). Returns its id, or "" if the type is unknown. */
std::string addBlock (RigModel& model, const std::string& type, const std::string& variant, float x, float y);

/** Deletes blocks and their cords, then closes each gap: every block that fed a deleted
    one is wired to every block it fed (unless already wired, the kinds differ, or that
    would loop). */
void deleteBlocks (RigModel& model, const std::vector<std::string>& ids);

/** Inserts an unconnected block into the cord at index cordIndex (among the Cord children):
    from -> block -> to. A dry/wet block (CatalogEntry::dryWet) sends both outlets to `to`.
    False if the block has cords already, lacks ports, its inlet 0 or outlet 0 is of another
    kind than the cord (audio vs modulation), or no such cord. */
bool insertOnCord (RigModel& model, const std::string& id, int cordIndex);

/** Whether insertOnCord() would succeed for a block, or for a new block of a type (palette
    drop). No change to the model: the editor lights the cord blue or red with these. */
bool canInsertOnCord (const RigModel& model, const std::string& id, int cordIndex);
bool canInsertTypeOnCord (const RigModel& model, const std::string& type, int cordIndex);

/** A box dropped on several cords at once: of the touched cords (indices, nearest first), the
    ones it can go into together (each of the right kind; together they must not loop), chosen
    greedily in that order. insertOnCords() puts an unconnected block into all of them in one
    undo step: every cord's source feeds inlet 0 (they mix), outlet 0 (and a dry/wet block's
    outlet 1) feeds every cord's target. False (no change) unless all of them can go together. */
std::vector<int> insertableCords (const RigModel& model, const std::string& id, const std::vector<int>& touched);
std::vector<int> insertableCordsForType (const RigModel& model, const std::string& type, const std::vector<int>& touched);
bool insertOnCords (RigModel& model, const std::string& id, const std::vector<int>& cordIndices);

/** Shift-drag out of a cord (as in Max): removes the block's cords and wires what fed its
    first inlet straight to what its first outlet fed (where the port kinds match). Only when the block has cords and all
    of them are on inlet 0 / outlet 0 (or outlet 1, the wet, of a dry/wet block). False (no change) otherwise. */
bool canExtract (const RigModel& model, const std::string& id);
bool extractBlock (RigModel& model, const std::string& id);

/** Whether connect() would succeed (no change to the model): the editor colours ports with it. */
bool canWire (const RigModel& model, const std::string& from, int fromPort, const std::string& to, int toPort);

/** False if the cord exists, a port is out of range, the ports' kinds differ (audio vs
    modulation), or it would make a loop. */
bool connect (RigModel& model, const std::string& from, int fromPort, const std::string& to, int toPort);

/** Removes the cord at index cordIndex (among the Cord children). */
void disconnect (RigModel& model, int cordIndex);

/** Latency compensation on one cord (on by default; see RigDescription::Cord::compensate).
    One undo step; nothing happens if it is already so. */
void setCompensation (RigModel& model, int cordIndex, bool on);
bool compensates (const yup::DataTree& cord);

/** A cord drawn at half strength, to quiet a busy canvas; the sound doesn't change. One undo
    step. Kept when a block is inserted on the cord (both halves), copied or pasted; a cord that
    closes a gap is faded if both sides were. */
void setFaded (RigModel& model, int cordIndex, bool on);
bool isFaded (const yup::DataTree& cord);

/** Variant dropdown: the compiler hot-swaps the block (PLAN.md §6). Params with the same role tag
    keep their values, written into the rig where they aren't the new variant's defaults. */
void setVariant (RigModel& model, const std::string& id, const std::string& variant);

/** The user's own name for a block ("Drum", "Bass line"): only a label, so the id, cords and
    bindings don't change, and two blocks may share one. Trimmed, one line, at most
    maxNameLength characters; "" removes it. One undo step; false (no step) if nothing changed. */
constexpr int maxNameLength = 40;
bool setName (RigModel& model, const std::string& id, const std::string& name);
/** Its name, or "" (unnamed, or no such block). */
std::string nameOf (const RigModel& model, const std::string& id);
/** The name says the type already ("Drum delay" for a Delay), so labels don't repeat it. */
bool nameSaysType (const std::string& name, const std::string& type);
/** What to call a block away from its box (a Target, the meters' lists): "Drum Delay" (the name,
    then the type unless the name says it), or its id when unnamed or missing. */
std::string spokenName (const RigModel& model, const std::string& id);

void moveBlock (RigModel& model, const std::string& id, float x, float y);
/** Several blocks moved in one undo step (a drag of a selection, align, distribute). */
void moveBlocks (RigModel& model, const std::vector<std::pair<std::string, std::pair<float, float>>>& moves);

/** Inspector: sets a parameter. newTransaction false appends to the current undo
    transaction (a knob drag: beginNewTransaction() on mouse-down, then one undo step). */
void setParam (RigModel& model, const std::string& id, const std::string& param, float value, bool newTransaction = true);
struct ParamValue
{
    std::string id, param;
    float value = 0.0f;
};
/** Several params, and cords' latency compensation (cord index, on), in one undo step. */
void setParams (RigModel& model, const std::vector<ParamValue>& values, const std::vector<std::pair<int, bool>>& compensation = {});

/** A block's file slot (FileSlot): "builtin:<sound>" or an absolute path (a folder, if the slot takes them). One undo step. */
void setFile (RigModel& model, const std::string& id, const std::string& slot, const std::string& path);

/** A Plugin block's plugin's settings (base64), "" = the plugin's own defaults. Setting them isn't an undo step: they
    follow the plugin's window, which has its own undo. Returns whether they changed. */
std::string pluginState (const RigModel& model, const std::string& id);
bool setPluginState (RigModel& model, const std::string& id, const std::string& state);

/** A Plugin block's controls (PluginControls.h). Adding one (in a free slot, for a parameter that has
    none; `value` 0..1 is where it stands) and removing one are undo steps. */
std::vector<PluginControl> pluginControls (const RigModel& model, const std::string& id);
bool addPluginControl (RigModel& model, const std::string& id, const PluginControl& control, float value);
bool removePluginControl (RigModel& model, const std::string& id, int slot);
/** A control's parameter was moved in the plugin's own window (0..1): not an undo step, as setPluginState. */
bool followPluginControl (RigModel& model, const std::string& id, int slot, float value);

/** A Script block's source (YDSP), "" = none. Setting it is one undo step; values saved for params the new one
    hasn't got go with it. Returns whether it changed. It isn't checked: ScriptHost::tryOut() first. */
std::string script (const RigModel& model, const std::string& id);
bool setScript (RigModel& model, const std::string& id, const std::string& source);

/** A block's params as it stands: its catalog entry's, after a Plugin's controls under their own names or a
    Script's own. Main thread. */
std::vector<ParamSpec> paramsOf (const yup::DataTree& node);
std::vector<ParamSpec> paramsOf (const RigModel& model, const std::string& id);
/** A param as texts name it: its id, or the name of a Plugin's control. */
std::string spokenParam (const RigModel& model, const std::string& id, const std::string& param);

/** The path a block's file slot has in the model (its default if the model names none). */
std::string filePath (const RigModel& model, const std::string& id, const std::string& slot);

/** Copied blocks (with their parameters) and the cords between them. */
struct Clip
{
    std::vector<yup::DataTree> nodes;
    std::vector<yup::DataTree> cords;
    bool empty() const noexcept { return nodes.empty(); }
};
Clip copyBlocks (const RigModel& model, const std::vector<std::string>& blockIds);

/** Adds the clip's blocks under fresh ids, offset by (dx, dy), with their inner cords.
    Returns the new ids. */
std::vector<std::string> pasteBlocks (RigModel& model, const Clip& clip, float dx, float dy);

/** True if a path of cords leads from -> to. */
bool reaches (const RigModel& model, const std::string& from, const std::string& to);

/** Makes the rig's blocks, cords and name those of `snapshot` (a clone of a Rig tree), in one
    undo step named `name`: AI control folds a batch of its edits into one step with it. */
void replaceAll (RigModel& model, const yup::DataTree& snapshot, const std::string& name);

/** The Cord children, in order (indices used above). */
std::vector<yup::DataTree> cords (const RigModel& model);
} // namespace edits

} // namespace tubarig
