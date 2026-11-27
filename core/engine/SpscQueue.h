#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <utility>

namespace gc::core::engine
{
// AD-3: the single bounded lock-free SPSC channel. One producer, one consumer,
// power-of-two capacity, acquire/release head-tail ordering, no allocation after
// construction, and a push that refuses (returns false) when full — no
// overwrite, no blocking, ever. The full-queue refusal surfaces as a visible
// reason at the caller (the bounded back-off contract on the producer side);
// it can never block or degrade the other side.
//
// Ordering: the producer publishes a slot by storing head_ with release (the
// slot write happens-before the consumer's acquire load of head_); the consumer
// releases tail_ the same way, which is what lets the producer reuse a slot.
// Counters are monotonic std::size_t — no wrap ambiguity in practice.
template <typename T, std::size_t Capacity>
class SpscQueue
{
    static_assert (Capacity != 0 && (Capacity & (Capacity - 1)) == 0,
                   "SpscQueue capacity must be a power of two");

public:
    // Producer side. Copies `value` into the ring; false when full (the caller
    // keeps its value and backs off visibly — nothing was consumed or torn).
    [[nodiscard]] bool push (const T& value)
    {
        const auto head = head_.load (std::memory_order_relaxed);
        const auto tail = tail_.load (std::memory_order_acquire);
        if (head - tail >= Capacity)
            return false;
        slots_[index (head)] = value;
        head_.store (head + 1, std::memory_order_release);
        return true;
    }

    // Producer side, move form: on refusal `value` is left untouched (the move
    // happens only after the capacity check), so the caller may retry with it.
    [[nodiscard]] bool push (T&& value)
    {
        const auto head = head_.load (std::memory_order_relaxed);
        const auto tail = tail_.load (std::memory_order_acquire);
        if (head - tail >= Capacity)
            return false;
        slots_[index (head)] = std::move (value);
        head_.store (head + 1, std::memory_order_release);
        return true;
    }

    // Consumer side. Moves the oldest slot into `out`; false when empty.
    [[nodiscard]] bool pop (T& out)
    {
        const auto tail = tail_.load (std::memory_order_relaxed);
        const auto head = head_.load (std::memory_order_acquire);
        if (tail == head)
            return false;
        out = std::move (slots_[index (tail)]);
        tail_.store (tail + 1, std::memory_order_release);
        return true;
    }

    // Diagnostics only (both counters move concurrently; the value is approximate).
    [[nodiscard]] std::size_t approximateSize() const noexcept
    {
        return head_.load (std::memory_order_acquire) - tail_.load (std::memory_order_acquire);
    }

private:
    static constexpr std::size_t index (std::size_t counter) noexcept
    {
        return counter & (Capacity - 1);
    }

    std::array<T, Capacity> slots_ {};
    std::atomic<std::size_t> head_ { 0 };   // written only by the producer
    std::atomic<std::size_t> tail_ { 0 };   // written only by the consumer
};
} // namespace gc::core::engine
