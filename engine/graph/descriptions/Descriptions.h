// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <string>
#include <vector>

namespace tubarig::descriptions
{

/** The inspector's hover help for the registered blocks, kept out of the DSP files so the
    words can be read and edited in one place. `blockCatalog()` fills CatalogEntry (and its
    ParamSpec / FileSlot copies) from here; the Catalog.EveryBlockIsDescribed test fails if a
    block, variant, parameter or file slot has no text, so a new block can't miss it.

    Written for a young tubist learning the rig: short, concrete, with units. The inspector
    panel is ~33 characters wide, so a parameter's text should stay under ~200 characters and a
    block's description under ~300. */
struct Param
{
    const char* id;  // a parameter id, "file:<slot id>" for a file slot, "in:<port>" / "out:<port>" for a port
    const char* text;
};

struct Block
{
    const char* type;
    const char* variant;      // "" = every variant of the type (shared parameters); "*" type = every block
    const char* description;  // what the block / variant does ("" in a shared entry)
    const char* sources;      // where its algorithm comes from
    std::vector<Param> params;
};

/** One function per palette section, each appending its blocks. */
void addUtility (std::vector<Block>&);
void addModulators (std::vector<Block>&);
void addDynamics (std::vector<Block>&);
void addFilters (std::vector<Block>&);
void addPitch (std::vector<Block>&);
void addModulation (std::vector<Block>&);
void addDrive (std::vector<Block>&);
void addTimeAndSpace (std::vector<Block>&);
void addPerformance (std::vector<Block>&);

/** Every entry, for the test that checks each names a real block and parameter. */
const std::vector<Block>& all();

/** The canvas tooltips' table (Ports.cpp): "in:<port>" / "out:<port>" ids only. */
const std::vector<Block>& portEntries();

/** Lookups: the variant's own entry, then the type's shared entry ("" variant). */
std::string blockDescription (const std::string& type, const std::string& variant);
std::string blockSources (const std::string& type, const std::string& variant);

/** A parameter's (or "file:<slot>"'s) text: the variant's entry, the type's shared entry,
    then `inlineText` (what the spec itself says), then the "*" entry. "" if none. */
const char* paramText (const std::string& type, const std::string& variant, const std::string& id, const char* inlineText);

/** A port's canvas tooltip: the "in:<name>" / "out:<name>" entry (variant, then shared), else
    a text for its kind (the main sound in or out, a modulation inlet or outlet). Never "". */
std::string portText (const std::string& type, const std::string& variant, bool input, int index, const std::string& name, bool mod);

} // namespace tubarig::descriptions
