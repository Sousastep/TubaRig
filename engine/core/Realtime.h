// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// TUBARIG_NONBLOCKING: put after `noexcept` on the declaration and definition of the
// audio-thread entry points. In the rtsan build (just rtsan) RealtimeSanitizer then aborts
// on any allocation, lock or blocking call made while such a function runs, including in
// everything it calls. Elsewhere it expands to nothing. (The rtsan build turns off clang's
// compile-time -Wfunction-effects warnings; the runtime check is the gate.)
#if TUBARIG_RTSAN
 #define TUBARIG_NONBLOCKING [[clang::nonblocking]]
#else
 #define TUBARIG_NONBLOCKING
#endif
