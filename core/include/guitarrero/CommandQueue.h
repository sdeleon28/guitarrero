#pragma once

#include <array>
#include <atomic>
#include <thread>
#include <type_traits>

namespace guitarrero
{

/// Hands small commands from control threads (interface, MIDI) to the audio thread.
///
/// Any number of threads may push; they briefly wait for each other. The audio
/// thread drains without ever waiting: if a push is in progress it leaves the
/// commands for its next block.
template <typename Command, int capacity = 64>
class CommandQueue
{
    static_assert (std::is_trivially_copyable_v<Command>, "commands are copied across threads");

public:
    /// Returns false when the queue is full and the command was dropped.
    bool push (const Command& command) noexcept
    {
        while (busy.test_and_set (std::memory_order_acquire))
            std::this_thread::yield();

        const bool hasRoom = count < capacity;
        if (hasRoom)
            items[(size_t) count++] = command;

        busy.clear (std::memory_order_release);
        return hasRoom;
    }

    /// Calls handler for every queued command, oldest first. Real-time safe.
    template <typename Handler>
    void drain (Handler&& handler) noexcept
    {
        if (busy.test_and_set (std::memory_order_acquire))
            return;

        std::array<Command, (size_t) capacity> taken;
        const int n = count;
        for (int i = 0; i < n; ++i)
            taken[(size_t) i] = items[(size_t) i];
        count = 0;
        busy.clear (std::memory_order_release);

        for (int i = 0; i < n; ++i)
            handler (taken[(size_t) i]);
    }

private:
    std::atomic_flag busy = ATOMIC_FLAG_INIT;
    std::array<Command, (size_t) capacity> items {};
    int count = 0;
};

} // namespace guitarrero
