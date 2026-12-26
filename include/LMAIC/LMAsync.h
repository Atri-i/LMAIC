// LMAIC framework
#pragma once

#include <LMAIC/LMEventLoop.h>
#include <LMAIC/LMException.h>
#include <LMAIC/LMFuture.h>

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

class LMCancelled : public LMException {
public:
    LMCancelled() : LMException("cancelled", nullptr) {}
};

class LMCancel {
public:
    void cancel() const noexcept { mFlag->store(true); }
    bool cancelled() const noexcept { return mFlag->load(); }
    void throwIfCancelled() const {
        if (cancelled()) throw LMCancelled();
    }

private:
    std::shared_ptr<std::atomic_bool> mFlag = std::make_shared<std::atomic_bool>(false);
};

LMFuture<void> LMSleep(LMEventLoop::Clock::duration duration);
LMFuture<void> LMSleep(LMEventLoop::Clock::duration duration, LMCancel cancel);

class LMThreadPool {
public:
    explicit LMThreadPool(std::size_t threads, std::string name = "lmpool");
    ~LMThreadPool();
    LMThreadPool(const LMThreadPool&) = delete;
    LMThreadPool& operator=(const LMThreadPool&) = delete;

    static LMThreadPool& global();

    void submit(std::function<void()> task);
    std::size_t size() const noexcept { return mThreads.size(); }
    std::size_t pending() const;

private:
    void work();
    void finish() noexcept;

    mutable std::mutex mMutex;
    std::condition_variable mWake;
    std::deque<std::function<void()>> mQueue;
    bool mStopping = false;
    std::vector<std::thread> mThreads;
    std::string mName;
};

template <typename F, typename R = std::invoke_result_t<F>>
LMFuture<R> LMRunInPool(LMThreadPool& pool, F&& function) {
    LMFuture<R> result;
    pool.submit([result, function = std::forward<F>(function)]() mutable {
        try {
            if constexpr (std::is_void_v<R>) {
                function();
                result.supplyValue();
            } else {
                result.supplyValue(function());
            }
        } catch (...) {
            result.supplyException(std::current_exception());
        }
    });
    return result;
}

template <typename F, typename R = std::invoke_result_t<F>>
LMFuture<R> LMRunInPool(F&& function) {
    return LMRunInPool(LMThreadPool::global(), std::forward<F>(function));
}

class LMAsyncScope {
public:
    LMAsyncScope() = default;
    LMAsyncScope(const LMAsyncScope&) = delete;
    LMAsyncScope& operator=(const LMAsyncScope&) = delete;

    template <typename T>
    LMAsyncScope& operator<<(LMFuture<T> future) {
        if (future.isReady()) {
            report(future.state()->error);
            return *this;
        }
        if (mEntries.size() >= mPruneAt) prune();
        auto* raw = future.state().get();
        future.onReady([raw] { report(raw->error); });
        mEntries.push_back({ future.state(), [raw] { return raw->isReady(); } });
        return *this;
    }

    bool empty();
    std::size_t size();
    void waitAll(LMEventLoop& loop);
    void waitAll();

private:
    static void report(const std::exception_ptr& error) noexcept;

    struct Entry {
        std::shared_ptr<void> keepAlive;
        std::function<bool()> ready;
    };
    void prune();
    std::vector<Entry> mEntries;
    std::size_t mPruneAt = 16;
};

template <typename T>
auto LMRunUntilReady(LMEventLoop& loop, const LMFuture<T>& future) {
    loop.runUntil([&] { return future.isReady(); });
    return future.take();
}

template <typename T>
auto LMRunUntilReady(const LMFuture<T>& future) {
    auto* loop = LMEventLoop::current();
    if (!loop) throw LMException("LMRunUntilReady: no event loop on this thread");
    return LMRunUntilReady(*loop, future);
}
