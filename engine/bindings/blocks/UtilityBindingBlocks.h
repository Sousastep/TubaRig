// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/bindings/BindingBlock.h"

namespace tubarig
{

/** The Utility binding blocks (PLAN_APPENDIX §A12): Interval and Rumble, e.g. a controller
    keep-alive. Listed by BindingRegistry::entries() after the tempo blocks. */
std::vector<BindingRegistry::Entry> utilityBindingEntries();

} // namespace tubarig
