// LMAIC framework
#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <queue>
#include <thread>
#include <vector>

namespace lmaic::platform {
class Waiter;
}

#ifdef _WIN32
using LMSocket = std::uintptr_t;
#else
using LMSocket = int;
#endif

class LMEventLoop;

class LMLoopHandle {
public:
    bool post(std::function<void()> task);
    bool alive();

private:
    friend class LMEventLoop;
    std::mutex mMutex;
    LMEventLoop* mLoop = nullptr;
};

class [[nodiscard]] LMTimer {
public:
    LMTimer() = default;
    LMTimer(LMTimer&&) noexcept = default;
    LMTimer& operator=(LMTimer&& other) noexcept;
    LMTimer(const LMTimer&) = delete;
    LMTimer& operator=(const LMTimer&) = delete;
    ~LMTimer();

    void cancel() noexcept;
    bool active() const noexcept;

    struct State;

private:
    friend class LMEventLoop;
    explicit LMTimer(std::shared_ptr<State> state) : mState(std::move(state)) {}
    std::shared_ptr<State> mState;
};

class [[nodiscard]] LMWatch {
public:
    LMWatch() = default;
    LMWatch(LMWatch&&) noexcept = default;
    LMWatch& operator=(LMWatch&& other) noexcept;
    LMWatch(const LMWatch&) = delete;
    LMWatch& operator=(const LMWatch&) = delete;
    ~LMWatch();

    void cancel() noexcept;
    bool active() const noexcept;

    struct State;

private:
    friend class LMEventLoop;
    explicit LMWatch(std::shared_ptr<State> state) : mState(std::move(state)) {}
    std::shared_ptr<State> mState;
};

class LMEventLoop {
public:
    using Clock = std::chrono::steady_clock;
    using Task = std::function<void()>;

    LMEventLoop();
    ~LMEventLoop();
    LMEventLoop(const LMEventLoop&) = delete;
    LMEventLoop& operator=(const LMEventLoop&) = delete;

    static LMEventLoop* current() noexcept;
    std::shared_ptr<LMLoopHandle> handle() const noexcept { return mHandle; }

    void post(Task task);
    void postAfter(Clock::duration delay, Task task);
    LMTimer after(Clock::duration delay, Task task);
    LMTimer every(Clock::duration interval, Task task);
    LMWatch watch(LMSocket fd, short events, std::function<void(short revents)> callback);
    LMWatch beforeWait(std::function<bool()> hook);

    void run();
    void stop() noexcept;
    bool iteration();
    bool drain();
    template <typename Predicate>
    void runUntil(Predicate&& done) {
        while (!done()) iteration();
    }
    void runFor(Clock::duration duration);

    bool isLoopThread() const noexcept { return std::this_thread::get_id() == mOwner; }
    bool running() const noexcept { return mRunning.load(); }
    void setMaxWait(std::chrono::milliseconds maxWait) noexcept {
        mMaxWait = maxWait < maxWait.zero() ? std::chrono::milliseconds(-1) : maxWait;
    }

    std::uint64_t iterations() const noexcept { return mIterations.load(); }
    std::uint64_t taskErrors() const noexcept { return mTaskErrors.load(); }
    int lastNotifier() const noexcept { return mLastNotifier.load(); }

private:
    struct Node {
        Task task;
        Node* next = nullptr;
    };
    struct TimerEntry {
        Clock::time_point due;
        std::uint64_t sequence;
        std::shared_ptr<LMTimer::State> state;
        bool operator>(const TimerEntry& other) const noexcept {
            return due != other.due ? due > other.due : sequence > other.sequence;
        }
    };

    void notify() noexcept;
    void takeTasks() noexcept;
    void runTasks();
    void runTimers();
    void schedule(std::shared_ptr<LMTimer::State> state, Clock::duration delay);
    void addTimer(TimerEntry entry);
    void leave(LMEventLoop* previous) noexcept;
    void addWatch(std::shared_ptr<LMWatch::State> state);
    void invoke(const Task& task) noexcept;
    enum class Wait { Forever, Bounded, None };
    bool iterate(Wait mode);
    bool runHooks();
    int pollTimeoutMs(Wait mode) const;

    std::thread::id mOwner;
    std::unique_ptr<lmaic::platform::Waiter> mWaiter;
    std::atomic<Node*> mHead = nullptr;
    Node* mBatch = nullptr;
    std::atomic_bool mNotified = false;
    std::atomic_bool mRunning = false;
    std::atomic_bool mStopRequested = false;
    std::chrono::milliseconds mMaxWait { -1 };
    std::priority_queue<TimerEntry, std::vector<TimerEntry>, std::greater<>> mTimers;
    std::uint64_t mTimerSequence = 0;
    std::size_t mPruneTimersAt = 64;
    std::vector<std::shared_ptr<LMWatch::State>> mWatches;
    std::vector<std::shared_ptr<LMWatch::State>> mHooks;
    std::atomic<std::uint64_t> mIterations = 0;
    std::atomic<std::uint64_t> mTaskErrors = 0;
    std::atomic<int> mLastNotifier = 0;
    LMEventLoop* mPrevious = nullptr;
    std::shared_ptr<LMLoopHandle> mHandle = std::make_shared<LMLoopHandle>();
};
