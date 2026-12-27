// LMAIC framework
#include <LMAIC/LMAsync.h>
#include <LMAIC/LMFuture.h>

#ifdef __linux__
#include <sys/resource.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

namespace {

int gFailures = 0;

void expect(bool condition, std::string_view what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++gFailures;
    }
}

LMFuture<int> immediate(int x) { co_return x * 2; }

LMFuture<> sleepAndCount(int i, int& done) {
    co_await LMSleep(std::chrono::milliseconds(i));
    ++done;
    if (i == 5) throw std::runtime_error("one fails, scope keeps going");
}

LMFuture<std::string> chained() {
    int a = co_await immediate(1);
    int b = co_await immediate(a);
    co_return std::to_string(b);
}

void synchronousChain() {
    LMEventLoop loop;
    auto f = chained();
    expect(f.isReady(), "sync chain ready without loop iteration");
    expect(*f == "4", "sync chain value");
}

void eagerStart() {
    LMEventLoop loop;
    bool started = false;
    LMFuture<> gate;
    auto taskBody = [&]() -> LMFuture<> {
        started = true;
        co_await gate;
    };
    auto task = taskBody();
    expect(started, "coroutine starts eagerly");
    expect(!task.isReady(), "suspended on gate");
    gate.supplyValue();
    expect(!task.isReady(), "resume is posted, not inline");
    loop.iteration();
    expect(task.isReady(), "resumed by loop");
}

void resumesOnAwaitingLoopThread() {
    LMEventLoop loop;
    const auto loopThread = std::this_thread::get_id();
    std::thread::id resumedOn;
    std::thread::id producedOn;
    auto taskBody = [&]() -> LMFuture<int> {
        int v = co_await LMRunInPool([&] {
            producedOn = std::this_thread::get_id();
            return 21;
        });
        resumedOn = std::this_thread::get_id();
        co_return v * 2;
    };
    auto task = taskBody();
    expect(LMRunUntilReady(loop, task) == 42, "pool value");
    expect(producedOn != loopThread, "pool runs elsewhere");
    expect(resumedOn == loopThread, "coroutine resumes on loop thread");
}

void exceptionsPropagateAsIs() {
    LMEventLoop loop;
    auto failingBody = []() -> LMFuture<int> {
        co_await LMSleep(1ms);
        throw std::invalid_argument("bad");
    };
    auto failing = failingBody();
    auto outerBody = [&]() -> LMFuture<std::string> {
        try {
            co_await failing;
        } catch (const std::invalid_argument& e) {
            co_return std::string("caught ") + e.what();
        }
        co_return "no";
    };
    auto outer = outerBody();
    expect(LMRunUntilReady(loop, outer) == "caught bad", "exception type preserved");
    expect(failing.hasException(), "failing has exception");
    bool rethrown = false;
    try {
        (void)failing.value();
    } catch (const std::invalid_argument&) {
        rethrown = true;
    }
    expect(rethrown, "value rethrows");
}

void manualSupplyFromThread() {
    LMEventLoop loop;
    LMFuture<std::string> f;
    std::thread producer([f] {
        std::this_thread::sleep_for(5ms);
        f.supplyValue(std::string("from thread"));
    });
    auto taskBody = [&]() -> LMFuture<std::size_t> { co_return (co_await f).size(); };
    auto task = taskBody();
    expect(LMRunUntilReady(loop, task) == 11, "manual supply");
    producer.join();
    expect(!f.supplyValue(std::string("again")), "second supply ignored");
    expect(*f == "from thread", "first value kept");
}

void multipleAwaiters() {
    LMEventLoop loop;
    LMFuture<std::vector<int>> shared;
    int total = 0;
    auto waiter = [&]() -> LMFuture<> {
        auto v = co_await shared;
        total += static_cast<int>(v.size());
    };
    LMAsyncScope scope;
    scope << waiter() << waiter() << waiter();
    shared.supplyValue(std::vector<int> {1, 2, 3});
    scope.waitAll(loop);
    expect(total == 9, "all awaiters got a copy");
    expect(shared->size() == 3, "source not moved out");
}

void awaitersOnManyThreads() {
    for (int round = 0; round < 200; ++round) {
        LMFuture<std::string> gate;
        std::atomic<int> whole = 0;
        std::vector<std::thread> threads;
        for (int i = 0; i < 4; ++i) {
            threads.emplace_back([gate, &whole]() mutable {
                LMEventLoop loop;
                auto wait = [](LMFuture<std::string> text) -> LMFuture<std::string> { co_return co_await std::move(text); };
                if (LMRunUntilReady(loop, wait(std::move(gate))) == std::string(100, 'x')) ++whole;
            });
        }
        std::exchange(gate, {}).supplyValue(std::string(100, 'x'));
        for (auto& thread : threads) thread.join();
        expect(whole == 4, "every thread gets the whole value");
    }
}

void moveOnlyValue() {
    LMEventLoop loop;
    auto make = []() -> LMFuture<std::unique_ptr<int>> {
        co_await LMSleep(1ms);
        co_return std::make_unique<int>(7);
    };
    auto taskBody = [&]() -> LMFuture<int> {
        auto p = co_await make();
        co_return *p;
    };
    auto task = taskBody();
    expect(LMRunUntilReady(loop, task) == 7, "move-only through co_await");
}

void voidFutures() {
    LMEventLoop loop;
    int steps = 0;
    auto taskBody = [&]() -> LMFuture<> {
        co_await LMSleep(1ms);
        ++steps;
        co_await LMRunInPool([] {});
        ++steps;
    };
    auto task = taskBody();
    LMRunUntilReady(loop, task);
    expect(steps == 2 && task.hasValue(), "void chain");
    auto ready = LMFuture<>::fromValue();
    expect(ready.isReady(), "void fromValue");
}

void sleepTiming() {
    LMEventLoop loop;
    const auto start = LMEventLoop::Clock::now();
    LMRunUntilReady(loop, LMSleep(40ms));
    const auto elapsed = LMEventLoop::Clock::now() - start;
    expect(elapsed >= 40ms && elapsed < 1s, "sleep duration");
}

void sleepCancel() {
    LMEventLoop loop;
    LMCancel cancel;
    auto sleeping = LMSleep(10s, cancel);
    loop.postAfter(20ms, [cancel] { cancel.cancel(); });
    const auto start = LMEventLoop::Clock::now();
    loop.runUntil([&] { return sleeping.isReady(); });
    expect(LMEventLoop::Clock::now() - start < 2s, "cancel wakes sleep");
    bool cancelled = false;
    try {
        sleeping.value();
    } catch (const LMCancelled&) {
        cancelled = true;
    }
    expect(cancelled, "sleep throws LMCancelled");
}

void callbacks() {
    LMEventLoop loop;
    LMFuture<int> f;
    int got = 0;
    std::exception_ptr err;
    f.onValue([&](int v) { got = v; }).onError([&](std::exception_ptr e) { err = e; });
    f.supplyValue(5);
    expect(got == 5 && !err, "onValue");
    LMFuture<int> g;
    g.onValue([&](int) { got = -1; }).onError([&](std::exception_ptr e) { err = e; });
    g.supplyException(std::make_exception_ptr(std::runtime_error("x")));
    expect(got == 5 && err, "onError");
    int late = 0;
    f.onReady([&] { late = 1; });
    expect(late == 1, "onReady on ready future runs now");
}

void notReadyValueThrows() {
    LMFuture<int> f;
    bool threw = false;
    try {
        (void)f.value();
    } catch (const LMException&) {
        threw = true;
    }
    expect(threw, "value before ready throws");
}

void scopeLogsAndWaits() {
    LMEventLoop loop;
    LMAsyncScope scope;
    int done = 0;
    for (int i = 0; i < 10; ++i) scope << sleepAndCount(i, done);
    expect(scope.size() == 10, "scope size");
    scope.waitAll(loop);
    expect(done == 10 && scope.empty(), "scope waited for all");
}

void scopeFreesFinishedTasks() {
    struct Payload {
        explicit Payload(int& counter) : live(&counter) { ++*live; }
        Payload(const Payload& other) : live(other.live) { ++*live; }
        Payload& operator=(const Payload&) = delete;
        ~Payload() { --*live; }
        int* live;
    };
    LMEventLoop loop;
    int live = 0;
    int most = 0;
    {
        LMAsyncScope scope;
        LMFuture<Payload> pending;
        scope << pending;
        for (int i = 0; i < 1000; ++i) {
            LMFuture<Payload> future;
            scope << future;
            future.supplyValue(Payload(live));
            most = std::max(most, live);
        }
        expect(most <= 20, "finished tasks do not pile up: " + std::to_string(most));
        expect(scope.size() == 1, "unfinished task stays");
        pending.supplyValue(Payload(live));
        scope.waitAll(loop);
        expect(live == 1, "waitAll frees the rest");
    }
    expect(live == 0, "nothing kept after the scope");
}

void waitInsideTask() {
    LMEventLoop loop;
    int value = 0;
    bool finished = false;
    const auto step = [](int number) -> LMFuture<int> {
        co_await LMSleep(1ms);
        co_return number;
    };
    auto outer = [&]() -> LMFuture<> {
        co_await LMSleep(1ms);
        value = LMRunUntilReady(step(7));
        LMAsyncScope scope;
        scope << step(8);
        scope.waitAll();
        finished = true;
    };
    LMFuture<int> gate;
    loop.post([&] {
        const auto limit = LMEventLoop::Clock::now() + 1s;
        loop.runUntil([&] { return gate.isReady() || LMEventLoop::Clock::now() > limit; });
        expect(gate.isReady(), "wait inside a task sees the next task");
    });
    loop.post([&] { gate.supplyValue(1); });
    const auto task = outer();
    LMRunUntilReady(loop, task);
    expect(finished && value == 7, "waiting inside a coroutine");
}

void poolPropagatesExceptions() {
    LMEventLoop loop;
    auto f = LMRunInPool([]() -> int { throw std::logic_error("pool"); });
    loop.runUntil([&] { return f.isReady(); });
    expect(f.hasException(), "pool exception captured");
}

void ownPool() {
    LMEventLoop loop;
    LMThreadPool pool(2, "testpool");
    expect(pool.size() == 2, "pool size");
    std::vector<LMFuture<int>> results;
    for (int i = 0; i < 50; ++i) results.push_back(LMRunInPool(pool, [i] { return i; }));
    int sum = 0;
    for (auto& r : results) sum += LMRunUntilReady(loop, r);
    expect(sum == 49 * 50 / 2, "own pool sum");
}

#ifdef __linux__
bool threadStarts() {
    try {
        std::thread([] {}).join();
        return true;
    } catch (const std::system_error&) {
        return false;
    }
}

void poolReportsMissingThreads() {
    rlimit old {};
    ::getrlimit(RLIMIT_NPROC, &old);
    const auto limit = [&](rlim_t value) {
        const rlimit next { std::min(value, old.rlim_cur), old.rlim_max };
        ::setrlimit(RLIMIT_NPROC, &next);
    };
    limit(1);
    if (threadStarts()) {
        limit(old.rlim_cur);
        std::cout << "thread limit has no effect for this user, pool test skipped\n";
        return;
    }
    rlim_t low = 1;
    rlim_t high = std::min<rlim_t>(old.rlim_cur, 1 << 20);
    while (high - low > 1) {
        const auto middle = low + (high - low) / 2;
        limit(middle);
        (threadStarts() ? high : low) = middle;
    }
    limit(high + 20);
    bool threw = false;
    try {
        LMThreadPool pool(400, "toomany");
    } catch (const std::system_error&) {
        threw = true;
    }
    limit(old.rlim_cur);
    expect(threw, "pool without enough threads throws");
    LMEventLoop loop;
    LMThreadPool pool(2, "again");
    expect(LMRunUntilReady(loop, LMRunInPool(pool, [] { return 5; })) == 5, "pool works after a failed one");
}
#endif

struct Flag {
    bool* destroyed;
    ~Flag() { *destroyed = true; }
};

LMFuture<int> abandonable(LMFuture<int> gate, bool* destroyed, bool* continued, bool* swallowed) {
    Flag flag { destroyed };
    try {
        int v = co_await gate;
        *continued = true;
        co_return v;
    } catch (const std::exception&) {
        *swallowed = true;
        throw;
    }
}

void droppedFutureInterruptsCoroutine() {
    LMEventLoop loop;
    LMFuture<int> gate;
    bool destroyed = false, continued = false, swallowed = false;
    {
        auto task = abandonable(gate, &destroyed, &continued, &swallowed);
        expect(!task.isReady(), "abandonable suspended");
    }
    gate.supplyValue(1);
    loop.iteration();
    expect(destroyed, "abandoned coroutine unwound");
    expect(!continued, "abandoned coroutine did not continue");
    expect(!swallowed, "interruption is not a std::exception");

    bool destroyed2 = false, continued2 = false, swallowed2 = false;
    LMFuture<int> gate2;
    LMAsyncScope scope;
    scope << abandonable(gate2, &destroyed2, &continued2, &swallowed2);
    gate2.supplyValue(2);
    scope.waitAll(loop);
    expect(continued2 && destroyed2, "held coroutine continues normally");
}

void deadLoopDoesNotCrash() {
    LMFuture<int> gate;
    {
        LMEventLoop loop;
        auto body = [&]() -> LMFuture<int> { co_return co_await gate; };
        auto task = body();
        (void)task;
    }
    gate.supplyValue(1);
    expect(true, "supply after loop death survives");
}

}

int main() {
    synchronousChain();
    eagerStart();
    resumesOnAwaitingLoopThread();
    exceptionsPropagateAsIs();
    manualSupplyFromThread();
    multipleAwaiters();
    awaitersOnManyThreads();
    moveOnlyValue();
    voidFutures();
    sleepTiming();
    sleepCancel();
    callbacks();
    droppedFutureInterruptsCoroutine();
    notReadyValueThrows();
    scopeLogsAndWaits();
    scopeFreesFinishedTasks();
    waitInsideTask();
    poolPropagatesExceptions();
    ownPool();
#ifdef __linux__
    poolReportsMissingThreads();
#endif
#if defined(__has_feature)
#if !__has_feature(address_sanitizer)
    deadLoopDoesNotCrash();
#endif
#else
    deadLoopDoesNotCrash();
#endif
    if (gFailures == 0) std::cout << "LMFuture: all tests passed\n";
    return gFailures == 0 ? 0 : 1;
}
