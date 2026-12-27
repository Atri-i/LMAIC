// LMAIC framework
#include <LMAIC/LMEventLoop.h>

#include <LMAIC/LMException.h>
#include <LMAIC/LMLogger.h>

#include "LMPlatform.h"
#include "LMWaiter.h"

#include <algorithm>
#include <exception>
#include <limits>
#include <utility>

struct LMTimer::State {
    LMEventLoop* loop = nullptr;
    LMEventLoop::Task task;
    LMEventLoop::Clock::duration interval {};
    std::atomic_bool cancelled = false;
    std::atomic_bool fired = false;
};

struct LMWatch::State {
    LMSocket fd = static_cast<LMSocket>(-1);
    short events = 0;
    std::function<void(short)> callback;
    std::function<bool()> hook;
    std::atomic_bool cancelled = false;
};

namespace {
thread_local LMEventLoop* tCurrent = nullptr;
thread_local LMEventLoop* tNewest = nullptr;
constexpr auto LOG_TAG = "LMEventLoop";
}

LMTimer& LMTimer::operator=(LMTimer&& other) noexcept {
    if (this != &other) {
        cancel();
        mState = std::move(other.mState);
    }
    return *this;
}

LMTimer::~LMTimer() { cancel(); }

void LMTimer::cancel() noexcept {
    if (mState) mState->cancelled = true;
    mState.reset();
}

bool LMTimer::active() const noexcept {
    if (!mState || mState->cancelled) return false;
    return mState->interval != LMEventLoop::Clock::duration::zero() || !mState->fired;
}

LMWatch& LMWatch::operator=(LMWatch&& other) noexcept {
    if (this != &other) {
        cancel();
        mState = std::move(other.mState);
    }
    return *this;
}

LMWatch::~LMWatch() { cancel(); }

void LMWatch::cancel() noexcept {
    if (mState) mState->cancelled = true;
    mState.reset();
}

bool LMWatch::active() const noexcept { return mState && !mState->cancelled; }

LMEventLoop::LMEventLoop() : mOwner(std::this_thread::get_id()), mWaiter(std::make_unique<lmaic::platform::Waiter>()) {
    mPrevious = tNewest;
    tNewest = this;
    tCurrent = this;
    mHandle->mLoop = this;
}

LMEventLoop::~LMEventLoop() {
    {
        std::lock_guard lock(mHandle->mMutex);
        mHandle->mLoop = nullptr;
    }
    for (auto** link = &tNewest; *link; link = &(*link)->mPrevious) {
        if (*link != this) continue;
        *link = mPrevious;
        break;
    }
    if (tCurrent == this) tCurrent = tNewest;
    takeTasks();
    while (mBatch) delete std::exchange(mBatch, mBatch->next);
}

LMEventLoop* LMEventLoop::current() noexcept { return tCurrent; }

void LMEventLoop::leave(LMEventLoop* previous) noexcept {
    const auto* loop = tNewest;
    while (loop && loop != previous) loop = loop->mPrevious;
    tCurrent = loop ? previous : tNewest;
}

bool LMLoopHandle::post(std::function<void()> task) {
    std::lock_guard lock(mMutex);
    if (!mLoop) return false;
    mLoop->post(std::move(task));
    return true;
}

bool LMLoopHandle::alive() {
    std::lock_guard lock(mMutex);
    return mLoop != nullptr;
}

void LMEventLoop::notify() noexcept {
    mLastNotifier = lmaic::platform::threadId();
    if (!mNotified.exchange(true)) mWaiter->wake();
}

void LMEventLoop::post(Task task) {
    auto* node = new Node { std::move(task), mHead.load(std::memory_order_relaxed) };
    while (!mHead.compare_exchange_weak(node->next, node, std::memory_order_release, std::memory_order_relaxed)) {
    }
    notify();
}

void LMEventLoop::schedule(std::shared_ptr<LMTimer::State> state, Clock::duration delay) {
    const auto now = Clock::now();
    const auto due = delay < Clock::time_point::max() - now ? now + delay : Clock::time_point::max();
    if (isLoopThread()) {
        addTimer({ due, 0, std::move(state) });
        return;
    }
    post([this, state = std::move(state), due]() mutable { addTimer({ due, 0, std::move(state) }); });
}

void LMEventLoop::addTimer(TimerEntry entry) {
    entry.sequence = mTimerSequence++;
    mTimers.push(std::move(entry));
    if (mTimers.size() < mPruneTimersAt) return;
    std::vector<TimerEntry> kept;
    std::vector<TimerEntry> cancelled;
    kept.reserve(mTimers.size());
    cancelled.reserve(mTimers.size());
    for (; !mTimers.empty(); mTimers.pop()) {
        (mTimers.top().state->cancelled ? cancelled : kept).push_back(mTimers.top());
    }
    mTimers = decltype(mTimers)(std::greater<>(), std::move(kept));
    mPruneTimersAt = std::max<std::size_t>(64, mTimers.size() * 2);
}

void LMEventLoop::postAfter(Clock::duration delay, Task task) {
    auto state = std::make_shared<LMTimer::State>();
    state->loop = this;
    state->task = std::move(task);
    schedule(std::move(state), delay);
}

LMTimer LMEventLoop::after(Clock::duration delay, Task task) {
    auto state = std::make_shared<LMTimer::State>();
    state->loop = this;
    state->task = std::move(task);
    schedule(state, delay);
    return LMTimer(std::move(state));
}

LMTimer LMEventLoop::every(Clock::duration interval, Task task) {
    if (interval <= Clock::duration::zero()) throw LMException("LMEventLoop::every: interval must be positive");
    auto state = std::make_shared<LMTimer::State>();
    state->loop = this;
    state->task = std::move(task);
    state->interval = interval;
    schedule(state, interval);
    return LMTimer(std::move(state));
}

void LMEventLoop::addWatch(std::shared_ptr<LMWatch::State> state) {
    if (isLoopThread()) {
        mWatches.push_back(std::move(state));
        return;
    }
    post([this, state = std::move(state)]() mutable { mWatches.push_back(std::move(state)); });
}

LMWatch LMEventLoop::watch(LMSocket fd, short events, std::function<void(short)> callback) {
#ifdef _WIN32
    const bool valid = fd != static_cast<LMSocket>(-1);
#else
    const bool valid = fd >= 0;
#endif
    if (!valid) throw LMException("LMEventLoop::watch: bad file descriptor");
    auto state = std::make_shared<LMWatch::State>();
    state->fd = fd;
    state->events = events;
    state->callback = std::move(callback);
    addWatch(state);
    return LMWatch(std::move(state));
}

void LMEventLoop::invoke(const Task& task) noexcept {
    try {
        task();
    } catch (const std::exception& e) {
        ++mTaskErrors;
        try {
            LMLogger::err(LOG_TAG) << "task failed: " << e;
        } catch (...) {
        }
    } catch (...) {
        ++mTaskErrors;
        try {
            LMLogger::err(LOG_TAG) << "task failed with a non-standard exception";
        } catch (...) {
        }
    }
}

int LMEventLoop::pollTimeoutMs(Wait mode) const {
    if (mode == Wait::None || mBatch || mHead.load(std::memory_order_acquire) != nullptr || mNotified.load()) return 0;
    auto wait = mMaxWait;
    if (mode == Wait::Bounded && wait.count() < 0) wait = std::chrono::milliseconds(100);
    if (!mTimers.empty()) {
        const auto now = Clock::now();
        const auto due = mTimers.top().due;
        if (due <= now) return 0;
        auto untilDue = std::chrono::ceil<std::chrono::milliseconds>(due - now);
        if (wait.count() < 0 || untilDue < wait) wait = untilDue;
    }
    return static_cast<int>(std::min<std::chrono::milliseconds::rep>(wait.count(), std::numeric_limits<int>::max()));
}

void LMEventLoop::takeTasks() noexcept {
    Node* list = mHead.exchange(nullptr, std::memory_order_acquire);
    Node* ordered = nullptr;
    while (list) {
        Node* next = list->next;
        list->next = ordered;
        ordered = list;
        list = next;
    }
    Node** end = &mBatch;
    while (*end) end = &(*end)->next;
    *end = ordered;
}

void LMEventLoop::runTasks() {
    takeTasks();
    while (mBatch) {
        const std::unique_ptr<Node> node(std::exchange(mBatch, mBatch->next));
        invoke(node->task);
    }
}

void LMEventLoop::runTimers() {
    const auto now = Clock::now();
    while (!mTimers.empty() && mTimers.top().due <= now) {
        auto entry = mTimers.top();
        mTimers.pop();
        auto& state = *entry.state;
        if (state.cancelled) continue;
        if (state.interval > Clock::duration::zero()) {
            entry.due += state.interval;
            if (entry.due <= now) entry.due = now + state.interval;
            entry.sequence = mTimerSequence++;
            invoke(state.task);
            if (!state.cancelled) mTimers.push(std::move(entry));
        } else {
            state.fired = true;
            auto task = std::move(state.task);
            state.task = nullptr;
            invoke(task);
        }
    }
}

bool LMEventLoop::iteration() {
    return iterate(Wait::Bounded);
}

bool LMEventLoop::drain() { return iterate(Wait::None); }

LMWatch LMEventLoop::beforeWait(std::function<bool()> hook) {
    if (!isLoopThread()) throw LMException("LMEventLoop::beforeWait: called from a foreign thread");
    auto state = std::make_shared<LMWatch::State>();
    state->hook = std::move(hook);
    mHooks.push_back(state);
    return LMWatch(std::move(state));
}

bool LMEventLoop::runHooks() {
    if (mHooks.empty()) return false;
    std::erase_if(mHooks, [](const auto& hook) { return hook->cancelled.load(); });
    bool more = false;
    const auto hooks = mHooks;
    for (const auto& hook : hooks) {
        if (!hook->cancelled) invoke([&] { more = hook->hook() || more; });
    }
    return more;
}

bool LMEventLoop::iterate(Wait mode) {
    if (!isLoopThread()) throw LMException("LMEventLoop: iteration() called from a foreign thread");
    LMEventLoop* previous = tCurrent;
    tCurrent = this;
    if (runHooks()) mode = Wait::None;
    std::erase_if(mWatches, [](const auto& w) { return w->cancelled.load(); });
    lmaic::platform::PollEntry wake {};
    std::vector<lmaic::platform::PollEntry> fds;
    const auto watches = mWatches;
    if (!watches.empty()) {
        fds.reserve(watches.size() + 1);
        fds.push_back(wake);
        for (const auto& w : watches) fds.push_back({ .fd = w->fd, .events = w->events, .revents = 0 });
    }

    const std::span entries(watches.empty() ? &wake : fds.data(), watches.size() + 1);
    const int ready = mWaiter->wait(entries, pollTimeoutMs(mode));
    if (ready < 0) {
        leave(previous);
        throw LMException("LMEventLoop: poll failed");
    }

    mNotified = false;
    const auto round = ++mIterations;

    const bool hadTasks = mBatch || mHead.load(std::memory_order_acquire) != nullptr;
    runTasks();
    runTimers();
    for (std::size_t i = 0; ready > 0 && mIterations == round && i < watches.size(); ++i) {
        const short revents = fds[i + 1].revents;
        if (revents == 0 || watches[i]->cancelled) continue;
        auto& w = *watches[i];
        invoke([&w, revents] { w.callback(revents); });
    }
    leave(previous);
    return hadTasks || ready > 0;
}

void LMEventLoop::run() {
    if (!isLoopThread()) throw LMException("LMEventLoop: run() called from a foreign thread");
    const bool nested = mRunning.exchange(true);
    while (!mStopRequested.exchange(false)) iterate(Wait::Forever);
    mRunning = nested;
}

void LMEventLoop::stop() noexcept {
    mStopRequested = true;
    notify();
}

void LMEventLoop::runFor(Clock::duration duration) {
    bool done = false;
    auto timer = after(duration, [&done] { done = true; });
    while (!done) iterate(Wait::Forever);
}
