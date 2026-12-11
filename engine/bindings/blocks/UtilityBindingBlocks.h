// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/bindings/BindingBlock.h"

namespace tubarig
{

/** Interval (palette section Utility) and Rumble (section Gamepad) (PLAN_APPENDIX §A12), e.g. a
    controller keep-alive. Listed by BindingRegistry::entries() after the tempo blocks. */
std::vector<BindingRegistry::Entry> utilityBindingEntries();

} // namespace tubarig
