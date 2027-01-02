// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

namespace tubarig
{

enum class InputMonitoringAccess { granted, denied, unknown };

/** Non-blocking TCC check for Input Monitoring (kIOHIDRequestTypeListenEvent). Returns granted off macOS. */
InputMonitoringAccess checkInputMonitoring() noexcept;

/** Prompts macOS for Input Monitoring if access is unknown. No-op (returns true) off macOS. */
bool requestInputMonitoring() noexcept;

} // namespace tubarig
