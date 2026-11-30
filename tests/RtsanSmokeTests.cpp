// SPDX-License-Identifier: GPL-2.0-or-later
// Proves RealtimeSanitizer is really active in the rtsan build: an allocation inside a
// [[clang::nonblocking]] function must abort. Compiled out of normal builds.
#if TUBARIG_RTSAN

#include <gtest/gtest.h>

#include <cstdlib>

namespace
{
[[clang::optnone]] void allocateInRealtimeContext() [[clang::nonblocking]]
{
    void* p = std::malloc (64);
    std::free (p);
}
} // namespace

TEST (RtsanSmoke, AllocationInNonblockingFunctionIsCaught)
{
    EXPECT_DEATH (allocateInRealtimeContext(), "RealtimeSanitizer");
}

#endif
