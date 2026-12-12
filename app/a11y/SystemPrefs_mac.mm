// SPDX-License-Identifier: GPL-2.0-or-later
#include "SystemPrefs.h"

#import <AppKit/AppKit.h>

namespace tubarig::a11y
{

namespace
{
id gObserver = nil;
} // namespace

SystemPrefs getSystemPrefs()
{
    @autoreleasepool
    {
        NSWorkspace* ws = [NSWorkspace sharedWorkspace];
        SystemPrefs prefs;
        prefs.increaseContrast = [ws accessibilityDisplayShouldIncreaseContrast] == YES;
        prefs.differentiateWithoutColor = [ws accessibilityDisplayShouldDifferentiateWithoutColor] == YES;
        prefs.reduceMotion = [ws accessibilityDisplayShouldReduceMotion] == YES;
        if (@available (macOS 10.13, *))
            prefs.voiceOverEnabled = [ws isVoiceOverEnabled] == YES;
        return prefs;
    }
}

void startObservingSystemPrefs (std::function<void (SystemPrefs)> onChanged)
{
    stopObservingSystemPrefs();
    if (! onChanged)
        return;

    @autoreleasepool
    {
        auto callback = std::make_shared<std::function<void (SystemPrefs)>> (std::move (onChanged));
        NSNotificationCenter* center = [[NSWorkspace sharedWorkspace] notificationCenter];
        gObserver = [center addObserverForName:NSWorkspaceAccessibilityDisplayOptionsDidChangeNotification
                                        object:nil
                                         queue:[NSOperationQueue mainQueue]
                                    usingBlock:^ (NSNotification*)
                                    {
                                        if (*callback)
                                            (*callback) (getSystemPrefs());
                                    }];
    }
}

void stopObservingSystemPrefs()
{
    @autoreleasepool
    {
        if (gObserver != nil)
        {
            [[[NSWorkspace sharedWorkspace] notificationCenter] removeObserver:gObserver];
            gObserver = nil;
        }
    }
}

} // namespace tubarig::a11y
