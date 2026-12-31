// SPDX-License-Identifier: GPL-2.0-or-later
#include "FloatAbove.h"

#import <AppKit/AppKit.h>

namespace tubarig
{

void floatAbove (void* window, void* main)
{
    if (window == nullptr || main == nullptr || window == main)
        return;
    NSWindow* child = (__bridge NSWindow*) window;
    NSWindow* parent = (__bridge NSWindow*) main;
    if ([child parentWindow] == parent)
    {
        // Child windows keep the order they were added in: the one clicked goes in front of the others
        if (! [child isKeyWindow] || [[parent childWindows] lastObject] == child)
            return;
        [parent removeChildWindow:child];
    }
    if (! [child isVisible] || [child isMiniaturized] || ! [parent isVisible] || [parent isMiniaturized])
        return;
    // Over a full-screen main window it floats too, instead of having a full screen of its own
    [child setCollectionBehavior:([child collectionBehavior] & ~static_cast<NSUInteger> (NSWindowCollectionBehaviorFullScreenPrimary))
                                 | NSWindowCollectionBehaviorFullScreenAuxiliary];
    // Minimising a child window minimises its parent with it: it can be closed instead
    [child setStyleMask:[child styleMask] & ~static_cast<NSUInteger> (NSWindowStyleMaskMiniaturizable)];
    [parent addChildWindow:child ordered:NSWindowAbove];
}

} // namespace tubarig
