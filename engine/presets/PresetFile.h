// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <yup_core/yup_core.h>

#include <vector>

namespace tubarig::presets
{

/** One step that upgrades a preset document from fromVersion to fromVersion + 1. It edits
    the parsed JSON before it becomes a DataTree (PLAN_APPENDIX §A7), so old files always
    load. Migrations live in engine/presets/migrations/, one file per step. */
struct Migration
{
    int fromVersion;
    const char* description;
    yup::Result (*apply) (yup::DynamicObject& root);
};

/** A preset kind: Rig now; Bindings and Performance in Step 5c. */
struct Kind
{
    const char* name;  // the "kind" tag and the key of the payload: "rig"
    int currentVersion;
    const std::vector<Migration>& migrations;
};

/** Parses a preset document, refuses other kinds and newer versions, runs the migrations
    up to kind.currentVersion and returns the payload (root[kind.name]). */
yup::Result read (const yup::String& json, const Kind& kind, yup::var& payload, int* loadedVersion = nullptr);

/** { "schemaVersion": N, "kind": name, name: payload } */
yup::String write (const Kind& kind, const yup::var& payload);

} // namespace tubarig::presets
