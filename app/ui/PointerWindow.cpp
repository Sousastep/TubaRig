// SPDX-License-Identifier: GPL-2.0-or-later
#include "PointerWindow.h"

#if ! defined (__APPLE__)
namespace tubarig::pointer
{
bool isFrontmostAtPointer (void*) { return true; }
} // namespace tubarig::pointer
#endif
