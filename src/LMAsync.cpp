// LMAIC framework
#include <LMAIC/LMAsync.h>

#include <LMAIC/LMLogger.h>

#include <algorithm>
#include <iterator>

#include "LMPlatform.h"

namespace {

LMEventLoop& requireLoop() {
    auto* loop = LMEventLoop::current();
    if (!loop) throw LMException("LMSleep: no event loop on this thread");
    return *loop;
}

}

LMFuture<void> LMSleep(LMEventLoop::Clock::duration duration) {
    LMFuture<void> result;
    requireLoop().postAfter(duration, [result] { result.supplyValue(); });
    return result;
}

LMFuture<void> LMSleep(LMEventLoop::Clock::duration duration, LMCancel cancel) {
    LMFuture<void> result;
    auto& loop = requireLoop();
    if (cancel.cancelled()) {
        result.supplyException(std::make_exception_ptr(LMCancelled()));
        return result;
    }
    auto poll = std::make_shared<LMTimer>();
    *poll = loop.every(std::chrono::milliseconds(50), [result, cancel, weak = std::weak_ptr<LMTimer>(poll)] {
        if (cancel.cancelled()) {
            result.supplyException(std::make_exception_ptr(LMCancelled()));
            if (auto p = weak.lock()) p->cancel();
        }
    });
    loop.postAfter(duration, [result, poll] {
        result.supplyValue();
        poll->cancel();
    });
    return result;
}

LMThreadPool::LMThreadPool(std::size_t threads, std::string name) : mName(std::move(name)) {
    threads = std::max<std::size_t>(threads, 1);
    mThreads.reserve(threads);
    try {
        for (std::size_t i = 0; i < threads; ++i) {
            mThreads.emplace_back([this, i] {
                const auto title = (mName + "-" + std::to_string(i)).substr(0, 15);
                lmaic::platform::setThreadName(title);
                work();
            });
        }
    } catch (...) {
        finish();
        throw;
    }
}

LMThreadPool::~LMThreadPool() { finish(); }

void LMThreadPool::finish() noexcept {
    {
        std::lock_guard lock(mMutex);
        mStopping = true;
    }
    mWake.notify_all();
    for (auto& thread : mThreads) {
        if (thread.joinable()) thread.join();
    }
}

LMThreadPool& LMThreadPool::global() {
    static LMThreadPool pool(std::clamp<std::size_t>(std::thread::hardware_concurrency(), 2, 8), "lmpool");
    return pool;
}

void LMThreadPool::submit(std::function<void()> task) {
    {
        std::lock_guard lock(mMutex);
        if (mStopping) throw LMException("LMThreadPool: submit after shutdown");
        mQueue.push_back(std::move(task));
    }
    mWake.notify_one();
}

std::size_t LMThreadPool::pending() const {
    std::lock_guard lock(mMutex);
    return mQueue.size();
}

void LMThreadPool::work() {
    for (;;) {
        std::function<void()> task;
        {
            std::unique_lock lock(mMutex);
            mWake.wait(lock, [this] { return mStopping || !mQueue.empty(); });
            if (mQueue.empty()) return;
            task = std::move(mQueue.front());
            mQueue.pop_front();
        }
        try {
            task();
        } catch (const std::exception& e) {
            LMLogger::err("LMThreadPool") << "task failed: " << e;
        } catch (...) {
            LMLogger::err("LMThreadPool") << "task failed with a non-standard exception";
        }
    }
}

void LMAsyncScope::report(const std::exception_ptr& error) noexcept {
    if (!error) return;
    try {
        std::rethrow_exception(error);
    } catch (const LMCancelled&) {
    } catch (const LMInterrupted&) {
    } catch (const std::exception& e) {
        try {
            LMLogger::err("LMAsyncScope") << "task failed: " << e;
        } catch (...) {
        }
    } catch (...) {
        try {
            LMLogger::err("LMAsyncScope") << "task failed with a non-standard exception";
        } catch (...) {
        }
    }
}

void LMAsyncScope::prune() {
    const auto finished = std::partition(mEntries.begin(), mEntries.end(), [](const Entry& e) { return !e.ready(); });
    const std::vector<Entry> released(std::make_move_iterator(finished), std::make_move_iterator(mEntries.end()));
    mEntries.erase(finished, mEntries.end());
    mPruneAt = std::max<std::size_t>(16, mEntries.size() * 2);
}

bool LMAsyncScope::empty() {
    prune();
    return mEntries.empty();
}

std::size_t LMAsyncScope::size() {
    prune();
    return mEntries.size();
}

void LMAsyncScope::waitAll(LMEventLoop& loop) {
    loop.runUntil([this] { return empty(); });
}

void LMAsyncScope::waitAll() {
    auto* loop = LMEventLoop::current();
    if (!loop) throw LMException("LMAsyncScope::waitAll: no event loop on this thread");
    waitAll(*loop);
}
