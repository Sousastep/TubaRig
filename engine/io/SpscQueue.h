// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <optional>

namespace tubarig
{

/** Bounded lock-free single-producer/single-consumer queue. No allocation after
    construction; push() and pop() are wait-free and real-time safe.
    Capacity must be a power of two; one slot is kept free. */
template <typename T, std::size_t Capacity>
class SpscQueue
{
    static_assert (Capacity >= 2 && (Capacity & (Capacity - 1)) == 0, "Capacity must be a power of two");

public:
    /** Producer side. Returns false (and drops the item) when full. */
    bool push (const T& item) noexcept
    {
        const auto head = writeIndex.load (std::memory_order_relaxed);
        const auto next = (head + 1) & mask;

        if (next == readIndex.load (std::memory_order_acquire))
            return false;

        slots[head] = item;
        writeIndex.store (next, std::memory_order_release);
        return true;
    }

    /** Consumer side. */
    bool pop (T& out) noexcept
    {
        const auto tail = readIndex.load (std::memory_order_relaxed);

        if (tail == writeIndex.load (std::memory_order_acquire))
            return false;

        out = slots[tail];
        readIndex.store ((tail + 1) & mask, std::memory_order_release);
        return true;
    }

    bool isEmpty() const noexcept
    {
        return readIndex.load (std::memory_order_acquire) == writeIndex.load (std::memory_order_acquire);
    }

    static constexpr std::size_t capacity() noexcept { return Capacity - 1; }

private:
    static constexpr std::size_t mask = Capacity - 1;

    std::array<T, Capacity> slots {};
    alignas (64) std::atomic<std::size_t> writeIndex { 0 };
    alignas (64) std::atomic<std::size_t> readIndex { 0 };
};

} // namespace tubarig
