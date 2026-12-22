// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/control/ControlHandler.h"
#include "shared/MeterBank.h"

/** What the AI control tools' `status` and `get_meters` say about a running Engine, shared by the
    app's and the player's control::Context. Main thread. */
namespace tubarig::control
{

yup::var engineStatus (Engine& engine, bool audioRunning, const yup::String& device);
std::vector<MeterInfo> meterInfos (const MeterBank& bank);

} // namespace tubarig::control
