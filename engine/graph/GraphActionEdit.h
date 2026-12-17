// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/bindings/BindingBlock.h"
#include "engine/graph/RigModel.h"

#include <string>

namespace tubarig
{

/** What a bindings' GraphAction (bypass, variant) does to the rig model: the one place both the
    app (RigSession) and offline replay (PLAN_CAPTURE 12b) apply it, so a take replays the same
    rig change. */
struct GraphActionEdit
{
    bool commit = false;     // the model was edited: compile it (tagged with the action's seq)
    std::string presetName;  // a preset action: load presets/<name>.tubarig.json instead
};

GraphActionEdit applyGraphAction (RigModel& model, const GraphAction& action);

} // namespace tubarig
