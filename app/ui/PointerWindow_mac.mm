// SPDX-License-Identifier: GPL-2.0-or-later
#include "PointerWindow.h"

#import <AppKit/AppKit.h>

namespace tubarig::pointer
{

bool isFrontmostAtPointer (void* nativeWindow)
{
    if (nativeWindow == nullptr)
        return true;
    @autoreleasepool
    {
        NSWindow* self = (__bridge NSWindow*) nativeWindow;
        const NSPoint p = [NSEvent mouseLocation];
        for (NSWindow* w in [NSApp orderedWindows])  // front to back
        {
            if (! [w isVisible] || [w ignoresMouseEvents] || ! NSPointInRect (p, [w frame]))
                continue;
            return w == self;
        }
        return true;
    }
}

} // namespace tubarig::pointer
