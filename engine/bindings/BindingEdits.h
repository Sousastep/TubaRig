// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/bindings/BindingModel.h"
#include "engine/bindings/TargetParams.h"
#include "engine/graph/RigModel.h"

namespace tubarig::bedits
{

/** The Binding editor's operations on a BindingModel, one undo transaction each. */

std::string uniqueId (const BindingModel& model, const std::string& type);
std::string addBlock (BindingModel& model, const std::string& type, float x, float y);
void deleteBlocks (BindingModel& model, const std::vector<std::string>& ids);

/** Inserts an unconnected block into wire wireIndex: from -> block (inlet 0) -> to (outlet 0).
    False if the block has wires, lacks ports, the types don't connect (§A3), or no such wire. */
bool insertOnCord (BindingModel& model, const std::string& id, int wireIndex);

/** Whether insertOnCord() would succeed for a block, or for a new block of a type (palette
    drop). No change to the model. */
bool canInsertOnCord (const BindingModel& model, const std::string& id, int wireIndex);
bool canInsertTypeOnCord (const BindingModel& model, const std::string& type, int wireIndex);

/** A box dropped on several wires at once: of the touched wires (nearest first), the ones it
    can go into together (each fits; all from the same outlet, since its inlet 0 takes one
    wire), greedily. insertOnCords() wires that source into inlet 0 and outlet 0 into every
    target, in one undo step; false (no change) unless all of them can go together. */
std::vector<int> insertableCords (const BindingModel& model, const std::string& id, const std::vector<int>& touched);
std::vector<int> insertableCordsForType (const BindingModel& model, const std::string& type, const std::vector<int>& touched);
bool insertOnCords (BindingModel& model, const std::string& id, const std::vector<int>& wireIndices);

/** Shift-drag out of a wire (as in Max): removes the block's wires and wires what fed its
    first inlet to what its first outlet fed, where the types connect. Only when the block
    has wires and all of them are on inlet 0 / outlet 0. False (no change) otherwise. */
bool canExtract (const BindingModel& model, const std::string& id);
bool extractBlock (BindingModel& model, const std::string& id);

/** Whether connect() would succeed (no change to the model): the editor colours ports with it. */
bool canWire (const BindingModel& model, const std::string& from, int fromPort, const std::string& to, int toPort);

/** False if a port doesn't exist, the types don't connect (§A3 coercions allowed), or it
    would make a loop. A wire already into that input is replaced. */
bool connect (BindingModel& model, const std::string& from, int fromPort, const std::string& to, int toPort);
void disconnect (BindingModel& model, int wireIndex);
void moveBlock (BindingModel& model, const std::string& id, float x, float y);
/** Several blocks moved in one undo step (a drag of a selection, align, distribute). */
void moveBlocks (BindingModel& model, const std::vector<std::pair<std::string, std::pair<float, float>>>& moves);
void set (BindingModel& model, const std::string& id, const std::string& key, const yup::var& value);
/** Several settings in one undo step. */
void set (BindingModel& model, const std::string& id, const std::vector<std::pair<std::string, yup::var>>& settings);

std::vector<yup::DataTree> wires (const BindingModel& model);
const BindingBlockInfo* infoFor (const BindingModel& model, const std::string& id);
const BindingBlockInfo* infoForType (const std::string& type);

/** "delay.feedback", "a", "scaled_radial": the settings marked inLabel, for the box ("> 0.1" on a
    Compare; only ">" while its b is wired).
    With the rig, a named Rig block reads by its name: "Drum Delay.feedback" (edits::spokenName).
    A Target with several parameters names every one: "hp_hz: drum, solo Delay", or
    "LFO.subdiv, drum Sampler.roll"; with the rig, "(gone)" after one it doesn't have. */
std::string summary (const yup::DataTree& block, const RigModel* rig = nullptr);

/** A block's settings, as the compiler reads them. */
BindingSettings settingsOf (const yup::DataTree& block);

/** Why these can't become one Target ("" = they can): two or more Targets, fed by the same outlet
    (or none), with the same mode, combine, priority and rate. */
std::string mergeProblem (const BindingModel& model, const std::vector<std::string>& ids);
/** Makes them one Target that writes all their parameters, where the topmost was. One undo step.
    Its id, or "" (no change). */
std::string mergeTargets (BindingModel& model, const std::vector<std::string>& ids);
/** A Target with several parameters becomes one Target for each, one below the other. One undo step.
    All their ids, the old one first; empty (no change) if it has one parameter. */
std::vector<std::string> splitTarget (BindingModel& model, const std::string& id);

/** The Rig block a LooperState or a DelayState reads, as the compiler finds it: its `node` if that is still one of
    the right type, else the first one of `node_type`, else `node` as it is (gone). "" for other
    blocks, or with nothing chosen. */
std::string rigBlockRead (const yup::DataTree& block, const RigModel& rig);

/** The type of a block's output port (for cord styles). */
PortType outputType (const BindingModel& model, const std::string& id, int port);

struct Clip
{
    std::vector<yup::DataTree> blocks, wires;
    bool empty() const noexcept { return blocks.empty(); }
};
Clip copyBlocks (const BindingModel& model, const std::vector<std::string>& ids);
std::vector<std::string> pasteBlocks (BindingModel& model, const Clip& clip, float dx, float dy);

/** Makes the bindings' blocks, wires and name those of `snapshot` (a clone of a Bindings tree),
    in one undo step named `name` (AI control's batches). */
void replaceAll (BindingModel& model, const yup::DataTree& snapshot, const std::string& name);

} // namespace tubarig::bedits
