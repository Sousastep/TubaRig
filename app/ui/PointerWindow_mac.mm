// SPDX-License-Identifier: GPL-2.0-or-later
#include "PointerWindow.h"

#import <AppKit/AppKit.h>

namespace tubarig::pointer
{

namespace
{
/** Another app's ordinary window (layer 0), not an overlay, the Dock or a menu: those may cover the
    whole screen without showing anything. */
bool isOrdinaryWindow (NSInteger number)
{
    const void* ids[] = { reinterpret_cast<const void*> (static_cast<uintptr_t> (number)) };
    CFArrayRef wanted = CFArrayCreate (nullptr, ids, 1, nullptr);
    NSArray* found = CFBridgingRelease (CGWindowListCreateDescriptionFromArray (wanted));
    CFRelease (wanted);
    NSDictionary* info = [found firstObject];
    return info != nil && [info[(__bridge NSString*) kCGWindowLayer] integerValue] == 0;
}
} // namespace

bool isFrontmostAtPointer (void* nativeWindow)
{
    if (nativeWindow == nullptr)
        return true;
    @autoreleasepool
    {
        NSWindow* self = (__bridge NSWindow*) nativeWindow;
        const NSPoint p = [NSEvent mouseLocation];
        if (! NSPointInRect (p, [self frame]))
            return true;  // outside: the move that ends its hover goes through
        // Front to back, every app's windows that a click would hit
        NSInteger below = 0;
        for (int i = 0; i < 16; ++i)
        {
            const NSInteger n = [NSWindow windowNumberAtPoint:p belowWindowWithWindowNumber:below];
            if (n <= 0)
                return true;
            if (n == [self windowNumber])
                return true;
            if ([NSApp windowWithWindowNumber:n] != nil || isOrdinaryWindow (n))
                return false;
            below = n;
        }
        return true;
    }
}

} // namespace tubarig::pointer
