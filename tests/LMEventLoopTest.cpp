// LMAIC framework
#include <LMAIC/LMEventLoop.h>

#include <atomic>
#include <chrono>
#include <iostream>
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
    if (gFailures == 0) std::cout << "LMEventLoop: all tests passed\n";
    return gFailures == 0 ? 0 : 1;
}
