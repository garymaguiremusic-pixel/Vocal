#pragma once

#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

namespace vc
{
/** Publishes immutable snapshots from background/message threads to the audio
    thread without locks or allocation on the reading side.

    Reader (audio thread):  SnapshotSlot<T>::Reader r (slot); if (r) use (*r);
    Writer (any other thread): slot.publish (std::make_unique<T> (...));

    Retired snapshots are freed by collectGarbage() only after the slot has
    been seen with zero readers after the swap (Dekker-style ordering with
    seq_cst atomics), so a reader can never see a freed object. */
template <typename T>
class SnapshotSlot
{
public:
    SnapshotSlot() = default;
    ~SnapshotSlot()
    {
        delete current.load();
        // retired is cleared by its own destructor
    }

    SnapshotSlot (const SnapshotSlot&) = delete;
    SnapshotSlot& operator= (const SnapshotSlot&) = delete;

    class Reader
    {
    public:
        explicit Reader (const SnapshotSlot& s) noexcept : slot (s)
        {
            slot.readers.fetch_add (1);
            ptr = slot.current.load();
        }
        ~Reader() { slot.readers.fetch_sub (1); }
        Reader (const Reader&) = delete;
        Reader& operator= (const Reader&) = delete;

        explicit operator bool() const noexcept { return ptr != nullptr; }
        const T& operator*() const noexcept     { return *ptr; }
        const T* operator->() const noexcept    { return ptr; }
        const T* get() const noexcept           { return ptr; }

    private:
        const SnapshotSlot& slot;
        const T* ptr = nullptr;
    };

    /** Not for the audio thread. */
    void publish (std::unique_ptr<const T> next)
    {
        std::lock_guard<std::mutex> lock (writerMutex);
        const T* old = current.exchange (next.release());
        if (old != nullptr)
            retired.emplace_back (old);
        collectGarbageLocked();
    }

    /** Not for the audio thread. Call periodically (e.g. from a timer). */
    void collectGarbage()
    {
        std::lock_guard<std::mutex> lock (writerMutex);
        collectGarbageLocked();
    }

    /** Peek from a non-audio thread. The caller must not keep the pointer
        past the next publish() from another thread. */
    const T* peek() const noexcept { return current.load(); }

private:
    void collectGarbageLocked()
    {
        if (! retired.empty() && readers.load() == 0)
            retired.clear();
    }

    std::atomic<const T*> current { nullptr };
    mutable std::atomic<int> readers { 0 };
    std::mutex writerMutex;
    std::vector<std::unique_ptr<const T>> retired;
};
} // namespace vc
