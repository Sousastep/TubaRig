// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/blocks/Gain/AutoGainBlock.h"
#include "shared/RigSession.h"

#include <functional>
#include <map>
#include <string>

namespace tubarig
{

/** Auto Gain blocks can't edit the rig themselves: this says when one starts listening, and
    writes a finished calibration's Gain (and Calibrate off) into the rig, one undo step.
    Main thread, polled by the app's and the player's timers. */
class AutoGainPoll
{
public:
    void poll (Engine& engine, RigSession& rig, const std::function<void (const yup::String&)>& say);

private:
    std::map<std::string, AutoGainBlock::State> states;  // the last state shown
};

} // namespace tubarig
