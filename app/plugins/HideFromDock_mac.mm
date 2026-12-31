// SPDX-License-Identifier: GPL-2.0-or-later
#include "HideFromDock.h"

#import <Cocoa/Cocoa.h>

namespace tubarig
{

void hideFromDock()
{
    [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
}

} // namespace tubarig
