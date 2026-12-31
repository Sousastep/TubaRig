// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/bindings/BindingBlock.h"

#include <string>
#include <vector>

namespace tubarig
{

/** One Rig parameter a Target writes: the block's id, the param's id, and the block's type (the
    fallback when that block is gone; "" = none). */
struct TargetParam
{
    std::string node, param, type;
    bool operator== (const TargetParam& o) const { return node == o.node && param == o.param; }
};

/** The `also` setting: "delay2.hp_hz (Delay); delay3.hp_hz (Delay)". Entries that don't read are
    left out. */
std::vector<TargetParam> parseAlso (const std::string& also);
std::string alsoText (const std::vector<TargetParam>& params);

/** Everything a Target writes: `node` / `param` first, then `also`. */
std::vector<TargetParam> targetParams (const BindingSettings& settings);

/** The compiler runs a Target with several parameters as one block per parameter. The first keeps
    the Target's id, the others get one made here; baseBlockId() gives the Target's id for any. */
std::string partBlockId (const std::string& id, std::size_t part);
std::string baseBlockId (const std::string& id);

} // namespace tubarig
