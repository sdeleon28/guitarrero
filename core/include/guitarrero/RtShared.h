#pragma once

#include <atomic>
#include <memory>
#include <thread>

namespace guitarrero
{

/// Shares an object that a control thread replaces and the audio thread uses.
///
/// The control thread swaps in a new object with set(); the old one is released
/// on that thread, never on the audio thread. The audio thread takes a Use for
/// the length of a block. If a swap is in progress at that instant the Use is
/// empty and the audio thread goes without for that one block rather than wait.
template <typename Object>
class RtShared
{
public:
    /// Replaces the object. Waits for the audio thread to finish the block it is in.
    void set (std::shared_ptr<Object> replacement) noexcept
    {
        lock();
        current.swap (replacement);
        unlock();
        // replacement now holds the old object and releases it here.
    }

    /// The current object, for control threads.
    std::shared_ptr<Object> get() const noexcept
    {
        lock();
        auto copy = current;
        unlock();
        return copy;
    }

    /// Real-time safe access for the audio thread.
    class Use
    {
    public:
        explicit Use (const RtShared& sharedObject) noexcept : shared (sharedObject)
        {
            held = ! shared.busy.test_and_set (std::memory_order_acquire);
            object = held ? shared.current.get() : nullptr;
        }

        ~Use() noexcept
        {
            if (held)
                shared.busy.clear (std::memory_order_release);
        }

        Use (const Use&) = delete;
        Use& operator= (const Use&) = delete;

        Object* get() const noexcept { return object; }
        Object* operator->() const noexcept { return object; }
        Object& operator*() const noexcept { return *object; }
        explicit operator bool() const noexcept { return object != nullptr; }

    private:
        const RtShared& shared;
        Object* object = nullptr;
        bool held = false;
    };

private:
    void lock() const noexcept
    {
        while (busy.test_and_set (std::memory_order_acquire))
            std::this_thread::yield();
    }

    void unlock() const noexcept { busy.clear (std::memory_order_release); }

    mutable std::atomic_flag busy = ATOMIC_FLAG_INIT;
    std::shared_ptr<Object> current;
};

} // namespace guitarrero
