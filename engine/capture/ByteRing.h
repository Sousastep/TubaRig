// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/Realtime.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace tubarig::capture
{

/** A lock-free single-producer/single-consumer ring of bytes (PLAN_CAPTURE §1.6): the audio
    thread writes whole records, the take's writer thread reads them out. allocate() with
    neither side running; write() and read() never allocate, lock or block. */
class ByteRing
{
public:
    void allocate (std::size_t capacityBytes)
    {
        buffer.assign (std::max<std::size_t> (capacityBytes, 16), 0);
        writeCount.store (0, std::memory_order_relaxed);
        readCount.store (0, std::memory_order_relaxed);
    }

    void release()
    {
        buffer.clear();
        buffer.shrink_to_fit();
        writeCount.store (0, std::memory_order_relaxed);
        readCount.store (0, std::memory_order_relaxed);
    }

    std::size_t capacity() const noexcept { return buffer.size(); }

    /** Producer: all of it, or nothing (false: not enough room, or never allocated). */
    bool write (const void* data, std::size_t size) noexcept TUBARIG_NONBLOCKING
    {
        const auto cap = buffer.size();
        const auto w = writeCount.load (std::memory_order_relaxed);
        const auto r = readCount.load (std::memory_order_acquire);
        if (cap == 0 || size > cap - static_cast<std::size_t> (w - r))
            return false;
        const auto at = static_cast<std::size_t> (w % cap);
        const auto first = std::min (size, cap - at);
        const auto* bytes = static_cast<const std::uint8_t*> (data);
        std::memcpy (buffer.data() + at, bytes, first);
        if (size > first)
            std::memcpy (buffer.data(), bytes + first, size - first);
        writeCount.store (w + size, std::memory_order_release);
        return true;
    }

    /** Consumer: up to `maxBytes`; returns how many. */
    std::size_t read (void* dest, std::size_t maxBytes) noexcept
    {
        const auto cap = buffer.size();
        const auto r = readCount.load (std::memory_order_relaxed);
        const auto w = writeCount.load (std::memory_order_acquire);
        const auto size = std::min (maxBytes, static_cast<std::size_t> (w - r));
        if (cap == 0 || size == 0)
            return 0;
        const auto at = static_cast<std::size_t> (r % cap);
        const auto first = std::min (size, cap - at);
        auto* bytes = static_cast<std::uint8_t*> (dest);
        std::memcpy (bytes, buffer.data() + at, first);
        if (size > first)
            std::memcpy (bytes + first, buffer.data(), size - first);
        readCount.store (r + size, std::memory_order_release);
        return size;
    }

    std::size_t available() const noexcept
    {
        return static_cast<std::size_t> (writeCount.load (std::memory_order_acquire) - readCount.load (std::memory_order_acquire));
    }

private:
    std::vector<std::uint8_t> buffer;
    alignas (64) std::atomic<std::uint64_t> writeCount { 0 };
    alignas (64) std::atomic<std::uint64_t> readCount { 0 };
};

} // namespace tubarig::capture
