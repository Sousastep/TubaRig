// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <atomic>
#include <cstdint>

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

// Every atomic type the audio thread touches must be lock-free (true on Apple Silicon;
// these catch a platform or type change at compile time).
namespace tubarig::detail
{
static_assert (std::atomic<float>::is_always_lock_free);
static_assert (std::atomic<double>::is_always_lock_free);
static_assert (std::atomic<int>::is_always_lock_free);
static_assert (std::atomic<unsigned>::is_always_lock_free);
static_assert (std::atomic<bool>::is_always_lock_free);
static_assert (std::atomic<std::int64_t>::is_always_lock_free);
static_assert (std::atomic<void*>::is_always_lock_free);
} // namespace tubarig::detail
