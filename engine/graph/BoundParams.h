// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/bindings/BindingModel.h"
#include "engine/bindings/TargetParams.h"
#include "engine/graph/Engine.h"
#include "engine/graph/RigModel.h"

namespace tubarig
{

/** What Engine::getBoundParams() would say, read from the models alone, for when the engine has
    nothing compiled (power off, no audio device). Each parameter a Target finds (by block id,
    else by `node_type`, as the binding compiler does) with its saved value, in the order the
    Target blocks were made. Main thread. */
std::vector<Engine::BoundParam> boundParamsOf (const RigModel& rig, const BindingModel& bindings);

/** Of the parameters a Target writes, those the rig doesn't have. */
std::vector<TargetParam> missingParams (const RigModel& rig, const BindingSettings& target);

} // namespace tubarig
