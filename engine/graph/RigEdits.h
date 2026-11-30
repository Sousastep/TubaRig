// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/EffectNode.h"
#include "engine/graph/RigModel.h"

#include <string>
#include <vector>

namespace tubarig
{

/** The block types the editor offers, from BlockRegistry (built once, on first use). */
struct CatalogEntry
{
    std::string type, variant;
    int numInputs = 0, numOutputs = 0;
    TailPolicy tailPolicy = TailPolicy::crossfade;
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
    one is wired to every block it fed (unless already wired, or that would loop). */
void deleteBlocks (RigModel& model, const std::vector<std::string>& ids);

/** Inserts an unconnected block into the cord at index cordIndex (among the Cord children):
    from -> block -> to. False if the block has cords already, lacks ports, or no such cord. */
bool insertOnCord (RigModel& model, const std::string& id, int cordIndex);

/** False if the cord exists, a port is out of range, or it would make a loop. */
bool connect (RigModel& model, const std::string& from, int fromPort, const std::string& to, int toPort);

/** Removes the cord at index cordIndex (among the Cord children). */
void disconnect (RigModel& model, int cordIndex);

/** Variant dropdown: the compiler hot-swaps the block (PLAN.md §6). */
void setVariant (RigModel& model, const std::string& id, const std::string& variant);

void moveBlock (RigModel& model, const std::string& id, float x, float y);

/** True if a path of cords leads from -> to. */
bool reaches (const RigModel& model, const std::string& from, const std::string& to);

/** The Cord children, in order (indices used above). */
std::vector<yup::DataTree> cords (const RigModel& model);
} // namespace edits

} // namespace tubarig
