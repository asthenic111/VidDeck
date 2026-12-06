#pragma once

// VidDeck 1.23.2: the Program compositor's per-input frame slot and the
// worker that drops GstSample references for the Program draw thread.
//
// Lock discipline (see ProgramGpuCompositor): d3d11overlay emits "draw" on
// the output streaming thread with the GstD3D11Device lock held, and every
// D3D11 element of the decks (d3d11upload, d3d11convert, the D3D11
// decoders) shares that device. Dropping the last reference of a deck
// buffer runs GStreamer pool/allocator code (return to the pool or free of
// D3D11 memory), and with a retired graph even its final teardown. That code
// must never run
//   * while LatestFrame::mutex is held (the draw thread waits for it with
//     the device lock taken), nor
//   * on the draw thread itself (it would run under the device lock).
// LatestFrame therefore only swaps pointers under its mutex (a leaf lock),
// and the draw thread hands its snapshots to SampleReleaseQueue.

#include <gst/gst.h>

#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace vtrpon {

class LatestFrame final
{
public:
    LatestFrame() = default;
    LatestFrame(const LatestFrame &) = delete;
    LatestFrame &operator=(const LatestFrame &) = delete;
    ~LatestFrame() { clear(); }

    // Takes ownership of next. The previous sample is released after the
    // mutex is unlocked.
    void replace(GstSample *next)
    {
        if (!next) {
            return;
        }
        GstSample *previous = nullptr;
        {
            std::scoped_lock lock(mutex_);
            previous = std::exchange(sample_, next);
        }
        if (previous) {
            gst_sample_unref(previous);
        }
    }

    // New reference (or nullptr). generation identifies the source binding:
    // it changes on every clear(), never on replace().
    GstSample *snapshot(std::uint64_t *generation = nullptr) const
    {
        std::scoped_lock lock(mutex_);
        if (generation) {
            *generation = generation_;
        }
        return sample_ ? gst_sample_ref(sample_) : nullptr;
    }

    bool ready() const
    {
        std::scoped_lock lock(mutex_);
        return sample_ != nullptr;
    }

    std::uint64_t generation() const
    {
        std::scoped_lock lock(mutex_);
        return generation_;
    }

    // Empties the slot (new source generation) and hands the previous
    // sample to the caller, who releases it outside any lock (VidDeck
    // 1.23.2: the compositor gives it to its release worker).
    [[nodiscard]] GstSample *take()
    {
        std::scoped_lock lock(mutex_);
        ++generation_;
        return std::exchange(sample_, nullptr);
    }

    void clear()
    {
        if (GstSample *previous = take()) {
            gst_sample_unref(previous);
        }
    }

    // Test hook: true when the slot's mutex is currently free.
    bool lockIsFree() const
    {
        if (!mutex_.try_lock()) {
            return false;
        }
        mutex_.unlock();
        return true;
    }

private:
    mutable std::mutex mutex_;
    GstSample *sample_ = nullptr;
    std::uint64_t generation_ = 0;
};

// Drops sample references on its own thread. push() only takes a leaf mutex
// and never waits for GStreamer. Without a running worker (not started, or
// stopped) push() releases inline, which is the pre-1.23.2 behaviour.
class SampleReleaseQueue final
{
public:
    SampleReleaseQueue() = default;
    SampleReleaseQueue(const SampleReleaseQueue &) = delete;
    SampleReleaseQueue &operator=(const SampleReleaseQueue &) = delete;
    ~SampleReleaseQueue() { stop(); }

    bool start()
    {
        std::scoped_lock lock(mutex_);
        if (running_) {
            return true;
        }
        stopping_ = false;
        try {
            worker_ = std::thread([this] { run(); });
        } catch (...) {
            return false;
        }
        running_ = true;
        return true;
    }

    // Takes ownership of every non-null sample.
    template <typename... Samples>
    void push(Samples *...samples)
    {
        GstSample *list[] = {samples...};
        bool queued = false;
        {
            std::scoped_lock lock(mutex_);
            if (running_) {
                for (GstSample *sample : list) {
                    if (sample) {
                        pending_.push_back(sample);
                        queued = true;
                    }
                }
                if (queued) {
                    wake_.notify_one();
                }
                return;
            }
        }
        for (GstSample *sample : list) {
            if (sample) {
                gst_sample_unref(sample);
            }
        }
    }

    // Releases everything still queued and joins the worker. Call only when
    // no thread pushes any more, or accept inline releases afterwards.
    void stop()
    {
        std::thread worker;
        {
            std::scoped_lock lock(mutex_);
            if (!running_) {
                return;
            }
            stopping_ = true;
            worker = std::move(worker_);
            wake_.notify_one();
        }
        if (worker.joinable()) {
            worker.join();
        }
        std::vector<GstSample *> leftover;
        {
            std::scoped_lock lock(mutex_);
            running_ = false;
            leftover.swap(pending_);
        }
        for (GstSample *sample : leftover) {
            gst_sample_unref(sample);
        }
    }

    std::size_t pending() const
    {
        std::scoped_lock lock(mutex_);
        return pending_.size();
    }

    std::uint64_t releasedCount() const
    {
        std::scoped_lock lock(mutex_);
        return released_;
    }

    // Thread id of the worker (0 when not running); for diagnostics.
    std::thread::id workerId() const
    {
        std::scoped_lock lock(mutex_);
        return running_ ? workerId_ : std::thread::id{};
    }

private:
    void run()
    {
        std::vector<GstSample *> batch;
        std::unique_lock lock(mutex_);
        workerId_ = std::this_thread::get_id();
        while (true) {
            wake_.wait(lock, [this] { return stopping_ || !pending_.empty(); });
            if (pending_.empty() && stopping_) {
                return;
            }
            batch.swap(pending_);
            lock.unlock();
            for (GstSample *sample : batch) {
                gst_sample_unref(sample);
            }
            const std::size_t count = batch.size();
            batch.clear();
            lock.lock();
            released_ += count;
        }
    }

    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::vector<GstSample *> pending_;
    std::thread worker_;
    std::thread::id workerId_;
    std::uint64_t released_ = 0;
    bool running_ = false;
    bool stopping_ = false;
};

} // namespace vtrpon
