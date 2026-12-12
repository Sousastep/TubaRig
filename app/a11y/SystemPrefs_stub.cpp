// SPDX-License-Identifier: GPL-2.0-or-later
#include <yup_core/yup_core.h>

#if ! YUP_MAC
#include "SystemPrefs.h"

namespace tubarig::a11y
{

SystemPrefs getSystemPrefs() { return {}; }
void startObservingSystemPrefs (std::function<void (SystemPrefs)>) {}
void stopObservingSystemPrefs() {}

} // namespace tubarig::a11y
#endif
