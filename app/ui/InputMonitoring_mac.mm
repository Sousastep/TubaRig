// SPDX-License-Identifier: GPL-2.0-or-later
#include "InputMonitoring.h"

#include <IOKit/hidsystem/IOHIDLib.h>

namespace tubarig
{

InputMonitoringAccess checkInputMonitoring() noexcept
{
    switch (IOHIDCheckAccess (kIOHIDRequestTypeListenEvent))
    {
        case kIOHIDAccessTypeGranted: return InputMonitoringAccess::granted;
        case kIOHIDAccessTypeDenied:  return InputMonitoringAccess::denied;
        case kIOHIDAccessTypeUnknown:
        default:                      return InputMonitoringAccess::unknown;
    }
}

bool requestInputMonitoring() noexcept
{
    return IOHIDRequestAccess (kIOHIDRequestTypeListenEvent);
}

} // namespace tubarig
