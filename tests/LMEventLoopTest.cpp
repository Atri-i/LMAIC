// LMAIC framework
#include <LMAIC/LMEventLoop.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "LMTestPlatform.h"

using namespace std::chrono_literals;

namespace {

int gFailures = 0;

void expect(bool condition, std::string_view what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++gFailures;
    }
}

void postIsFifo() {
    LMEventLoop loop;
    std::string order;
    for (char c : std::string("abcdef")) loop.post([&order, c] { order += c; });
    loop.iteration();
    expect(order == "abcdef", "post keeps order");
}

void postedDuringTaskRunsNextIteration() {
    LMEventLoop loop;
    int stage = 0;
    loop.post([&] {
        stage = 1;
        loop.post([&] { stage = 2; });
    });
    loop.iteration();
    expect(stage == 1, "nested post deferred");
    loop.iteration();
    expect(stage == 2, "nested post runs");
}

void currentIsBound() {
    expect(LMEventLoop::current() == nullptr, "no loop by default");
    {
        LMEventLoop outer;
        expect(LMEventLoop::current() == &outer, "current outer");
        {
            LMEventLoop inner;
            expect(LMEventLoop::current() == &inner, "current inner");
        }
        expect(LMEventLoop::current() == &outer, "current restored");
    }
    expect(LMEventLoop::current() == nullptr, "current cleared");
}

void foreignThreadsPost() {
    LMEventLoop loop;
    std::atomic<int> done = 0;
    long sum = 0;
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&loop, &done, &sum, t] {
            for (int i = 0; i < 1000; ++i) loop.post([&sum, t] { sum += t + 1; });
            ++done;
        });
    }
    loop.runUntil([&] { return done == 4 && sum == 1000 * (1 + 2 + 3 + 4); });
    for (auto& t : threads) t.join();
    expect(sum == 10000, "foreign posts all delivered");
}

void timersFireInDueOrder() {
    LMEventLoop loop;
    std::string order;
    loop.postAfter(30ms, [&] { order += "c"; });
    loop.postAfter(10ms, [&] { order += "a"; });
    loop.postAfter(20ms, [&] { order += "b"; });
    loop.postAfter(20ms, [&] { order += "B"; });
    const auto start = LMEventLoop::Clock::now();
    loop.runUntil([&] { return order.size() == 4; });
    const auto elapsed = LMEventLoop::Clock::now() - start;
    expect(order == "abBc", "timer order " + order);
    expect(elapsed >= 30ms && elapsed < 500ms, "timer timing");
}

void everyAndCancel() {
    LMEventLoop loop;
    int ticks = 0;
    auto timer = loop.every(5ms, [&] { ++ticks; });
    expect(timer.active(), "every active");
    loop.runUntil([&] { return ticks >= 5; });
    timer.cancel();
    expect(!timer.active(), "cancelled inactive");
    const int frozen = ticks;
    loop.runFor(30ms);
    expect(ticks == frozen, "cancelled timer silent");
}

void timerHandleCancelsOnDestruction() {
    LMEventLoop loop;
    bool fired = false;
    {
        auto timer = loop.after(5ms, [&] { fired = true; });
    }
    loop.runFor(30ms);
    expect(!fired, "destroyed handle cancels");
    auto kept = loop.after(5ms, [&] { fired = true; });
    loop.runFor(30ms);
    expect(fired && !kept.active(), "one-shot fires and goes inactive");
}

void timerCancelsItself() {
    LMEventLoop loop;
    int ticks = 0;
    LMTimer timer;
    timer = loop.every(2ms, [&] {
        if (++ticks == 3) timer.cancel();
    });
    loop.runFor(40ms);
    expect(ticks == 3, "self-cancelling every");
}

void timerFromForeignThread() {
    LMEventLoop loop;
    std::atomic_bool fired = false;
    std::thread([&] { loop.postAfter(5ms, [&] { fired = true; }); }).join();
    loop.runUntil([&] { return fired.load(); });
    expect(fired, "foreign postAfter");
}

void watchSocket() {
    LMEventLoop loop;
    const auto [reader, writer] = lmtest::connectedPair();
    std::string received;
    auto w = loop.watch(reader, POLLIN, [&](short revents) {
        if (revents & POLLIN) {
            char buffer[16];
            const auto n = ::recv(reader, buffer, sizeof(buffer), 0);
            if (n > 0) received.append(buffer, static_cast<std::size_t>(n));
        }
    });
    std::thread sender([&] {
        std::this_thread::sleep_for(10ms);
        ::send(writer, "hi", 2, lmtest::kSendFlags);
    });
    loop.runUntil([&] { return received == "hi"; });
    sender.join();
    expect(received == "hi", "watch reads");

    bool posted = false;
    loop.setMaxWait(5s);
    std::thread poster([&] {
        std::this_thread::sleep_for(20ms);
        loop.post([&] { posted = true; });
    });
    const auto start = LMEventLoop::Clock::now();
    loop.runUntil([&] { return posted; });
    poster.join();
    expect(LMEventLoop::Clock::now() - start < 1s, "post wakes a loop that watches a socket");
    loop.setMaxWait(-1ms);

    w.cancel();
    ::send(writer, "x", 1, lmtest::kSendFlags);
    loop.runFor(20ms);
    expect(received == "hi", "cancelled watch silent");
    lmtest::closeSocket(reader);
    lmtest::closeSocket(writer);
}

void watchManyPosts() {
    LMEventLoop loop;
    const auto [reader, writer] = lmtest::connectedPair();
    auto w = loop.watch(reader, POLLIN, [](short) {});
    std::atomic<int> count = 0;
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&] {
            for (int i = 0; i < 2000; ++i) loop.post([&] { ++count; });
        });
    }
    loop.setMaxWait(10s);
    const auto start = LMEventLoop::Clock::now();
    loop.runUntil([&] { return count == 8000; });
    expect(LMEventLoop::Clock::now() - start < 5s, "no wake-up lost while watching");
    for (auto& t : threads) t.join();
    lmtest::closeSocket(reader);
    lmtest::closeSocket(writer);
}

void exceptionDoesNotKillLoop() {
    LMEventLoop loop;
    bool after = false;
    loop.post([] { throw std::runtime_error("boom"); });
    loop.post([] { throw 42; });
    loop.post([&] { after = true; });
    loop.iteration();
    expect(after, "loop continues after throw");
    expect(loop.taskErrors() == 2, "errors counted");
}

void stopFromForeignThread() {
    LMEventLoop loop;
    loop.setMaxWait(10s);
    std::thread stopper([&] {
        std::this_thread::sleep_for(20ms);
        loop.stop();
    });
    const auto start = LMEventLoop::Clock::now();
    loop.run();
    stopper.join();
    expect(LMEventLoop::Clock::now() - start < 2s, "stop wakes loop");
    expect(!loop.running(), "not running after stop");
}

void handleOutlivesLoop() {
    std::shared_ptr<LMLoopHandle> handle;
    bool ran = false;
    {
        LMEventLoop loop;
        handle = loop.handle();
        expect(handle->alive(), "handle alive");
        expect(handle->post([&] { ran = true; }), "handle post");
        loop.iteration();
    }
    expect(ran, "handle task ran");
    expect(!handle->alive(), "handle dead");
    expect(!handle->post([] {}), "post to dead loop refused");
}

void foreignIterationRejected() {
    LMEventLoop loop;
    bool threw = false;
    std::thread([&] {
        try {
            loop.iteration();
        } catch (const std::exception&) {
            threw = true;
        }
    }).join();
    expect(threw, "iteration from foreign thread throws");
}

void idleRunWaitsForDeadline() {
    LMEventLoop loop;
    loop.postAfter(350ms, [&] { loop.stop(); });
    loop.run();
    expect(loop.iterations() < 3, "run sleeps until timer without 100 ms ticks");
}

void idleRunWakesForPost() {
    LMEventLoop loop;
    bool delivered = false;
    std::thread producer([&] {
        std::this_thread::sleep_for(30ms);
        loop.post([&] { delivered = true; loop.stop(); });
    });
    loop.run();
    producer.join();
    expect(delivered, "post wakes unbounded run");
}

void idleLoopSleeps() {
    LMEventLoop loop;
    loop.setMaxWait(50ms);
    const auto before = loop.iterations();
    loop.runFor(200ms);
    const auto spins = loop.iterations() - before;
    expect(spins >= 2, "explicit max wait still limits runFor");
    expect(spins < 20, "idle loop does not spin: " + std::to_string(spins));
}

void negativeMaxWaitMeansNoLimit() {
    LMEventLoop loop;
    loop.setMaxWait(10ms);
    loop.setMaxWait(-5s);
    loop.runFor(200ms);
    expect(loop.iterations() < 5, "negative max wait restores the unlimited sleep: " + std::to_string(loop.iterations()));
}

void waitNested(LMEventLoop& loop, const std::function<bool()>& done) {
    const auto limit = LMEventLoop::Clock::now() + 1s;
    loop.runUntil([&] { return done() || LMEventLoop::Clock::now() > limit; });
}

void nestedLoopRunsTheRestOfTheBatch() {
    LMEventLoop loop;
    std::string order;
    loop.post([&] {
        order += 'a';
        loop.post([&] { order += 'e'; });
        waitNested(loop, [&] { return order.find('e') != std::string::npos; });
        order += 'A';
    });
    loop.post([&] { order += 'b'; });
    loop.post([&] {
        order += 'c';
        waitNested(loop, [&] { return order.find('d') != std::string::npos; });
        order += 'C';
    });
    loop.post([&] { order += 'd'; });
    loop.iteration();
    expect(order == "abcdeCA", "nested loop continues the batch in order: " + order);

    order.clear();
    loop.post([&] { loop.drain(); order += 'A'; });
    loop.post([&] { order += 'b'; });
    loop.drain();
    expect(order == "bA", "nested drain continues the batch: " + order);
}

void nestedLoopKeepsEveryTask() {
    const auto token = std::make_shared<int>(0);
    int ran = 0;
    {
        LMEventLoop loop;
        loop.post([&, token] {
            loop.post([&, token] { ++ran; });
            waitNested(loop, [&] { return ran == 4; });
            throw std::runtime_error("after a nested loop");
        });
        loop.post([&, token] { ++ran; throw std::runtime_error("inside a nested loop"); });
        loop.post([&, token] { ++ran; loop.stop(); });
        loop.post([&, token] { ++ran; });
        loop.run();
        expect(ran == 4, "no task lost: " + std::to_string(ran));
        expect(loop.taskErrors() == 2, "nested errors counted");
        expect(token.use_count() == 1, "finished tasks are freed");
        loop.post([&, token] { ++ran; });
    }
    expect(ran == 4 && token.use_count() == 1, "queued tasks are freed with the loop");
}

void nestedRunKeepsRunning() {
    LMEventLoop loop;
    bool running = false;
    loop.post([&] {
        loop.post([&] { loop.stop(); });
        loop.run();
        running = loop.running();
        loop.stop();
    });
    loop.run();
    expect(running && !loop.running(), "outer run is still running after a nested one");
}

void nestedLoopInsideTimer() {
    LMEventLoop loop;
    int depth = 0;
    int deepest = 0;
    int ticks = 0;
    bool other = false;
    bool sawOther = false;
    auto tick = loop.every(5ms, [&] {
        deepest = std::max(deepest, ++depth);
        ++ticks;
        if (depth < 5) {
            const auto until = LMEventLoop::Clock::now() + 30ms;
            waitNested(loop, [&] { return LMEventLoop::Clock::now() > until; });
            sawOther = sawOther || other;
        }
        --depth;
    });
    loop.postAfter(5ms, [&] { other = true; });
    std::this_thread::sleep_for(10ms);
    loop.runUntil([&] { return ticks >= 3 && depth == 0; });
    expect(deepest == 1, "repeating timer is not entered again: " + std::to_string(deepest));
    expect(sawOther, "timer due in the same step fires in the nested loop");

    int selfCancelled = 0;
    LMTimer self;
    self = loop.every(2ms, [&] {
        ++selfCancelled;
        self.cancel();
        const auto until = LMEventLoop::Clock::now() + 10ms;
        waitNested(loop, [&] { return LMEventLoop::Clock::now() > until; });
    });
    tick.cancel();
    loop.runFor(30ms);
    expect(selfCancelled == 1, "timer cancelled before a nested loop");
}

void nestedLoopInsideWatch() {
    LMEventLoop loop;
    const auto first = lmtest::connectedPair();
    const auto second = lmtest::connectedPair();
    char byte = 0;
    int calls[2] = {};
    auto a = loop.watch(first.first, POLLIN, [&](short) {
        static_cast<void>(::recv(first.first, &byte, 1, 0));
        ++calls[0];
        waitNested(loop, [&] { return calls[1] > 0; });
    });
    auto b = loop.watch(second.first, POLLIN, [&](short) {
        if (++calls[1] == 1) static_cast<void>(::recv(second.first, &byte, 1, 0));
    });
    ::send(first.second, "x", 1, lmtest::kSendFlags);
    ::send(second.second, "x", 1, lmtest::kSendFlags);
    std::this_thread::sleep_for(20ms);
    loop.iteration();
    loop.drain();
    expect(calls[0] == 1 && calls[1] == 1, "events handled by a nested loop are not repeated: " + std::to_string(calls[1]));
    ::send(second.second, "x", 1, lmtest::kSendFlags);
    std::this_thread::sleep_for(20ms);
    loop.iteration();
    expect(calls[1] == 2, "watch still works after a nested loop");
    a.cancel();
    b.cancel();
    for (const auto socket : {first.first, first.second, second.first, second.second}) lmtest::closeSocket(socket);
}

void stopFromHook() {
    LMEventLoop loop;
    auto hook = loop.beforeWait([&] {
        loop.stop();
        return false;
    });
    std::thread rescue([handle = loop.handle()] {
        std::this_thread::sleep_for(500ms);
        handle->post([] {});
    });
    const auto start = LMEventLoop::Clock::now();
    loop.run();
    expect(LMEventLoop::Clock::now() - start < 400ms, "stop from a hook does not sleep");
    rescue.join();
}

void loopsEndInAnyOrder() {
    auto first = std::make_unique<LMEventLoop>();
    auto second = std::make_unique<LMEventLoop>();
    auto third = std::make_unique<LMEventLoop>();
    second.reset();
    expect(LMEventLoop::current() == third.get(), "an older loop ends");
    third.reset();
    expect(LMEventLoop::current() == first.get(), "a destroyed loop is not current again");
    first.reset();
    expect(LMEventLoop::current() == nullptr, "no loop is left");

    LMEventLoop outer;
    auto inner = std::make_unique<LMEventLoop>();
    outer.post([&] { inner.reset(); });
    outer.iteration();
    expect(LMEventLoop::current() == &outer, "a loop that ended inside a task is not current again");
}

void cancelledTimersAreFreed() {
    LMEventLoop loop;
    const auto token = std::make_shared<int>(0);
    std::string order;
    auto late = loop.after(20ms, [&] { order += 'b'; });
    auto early = loop.after(10ms, [&] { order += 'a'; });
    long most = 0;
    for (int i = 0; i < 10000; ++i) {
        auto timeout = loop.after(1h, [token] {});
        most = std::max(most, token.use_count());
    }
    expect(most < 200, "cancelled timers do not pile up: " + std::to_string(most));
    loop.runUntil([&] { return order.size() == 2; });
    expect(order == "ab", "other timers stay in order");
}

void hugeDelayNeverFires() {
    LMEventLoop loop;
    bool fired = false;
    auto timer = loop.after(LMEventLoop::Clock::duration::max(), [&] { fired = true; });
    loop.runFor(10ms);
    expect(!fired && timer.active(), "longest delay does not overflow");
}

}

int main() {
    postIsFifo();
    postedDuringTaskRunsNextIteration();
    currentIsBound();
    foreignThreadsPost();
    timersFireInDueOrder();
    everyAndCancel();
    timerHandleCancelsOnDestruction();
    timerCancelsItself();
    timerFromForeignThread();
    watchSocket();
    watchManyPosts();
    exceptionDoesNotKillLoop();
    stopFromForeignThread();
    handleOutlivesLoop();
    foreignIterationRejected();
    idleRunWaitsForDeadline();
    idleRunWakesForPost();
    idleLoopSleeps();
    negativeMaxWaitMeansNoLimit();
    nestedLoopRunsTheRestOfTheBatch();
    nestedLoopKeepsEveryTask();
    nestedRunKeepsRunning();
    nestedLoopInsideTimer();
    nestedLoopInsideWatch();
    stopFromHook();
    hugeDelayNeverFires();
    loopsEndInAnyOrder();
    cancelledTimersAreFreed();
    if (gFailures == 0) std::cout << "LMEventLoop: all tests passed\n";
    return gFailures == 0 ? 0 : 1;
}
