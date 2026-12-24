// LMAIC framework
#include <LMAIC/LMAsync.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <random>
#include <string>
#include <thread>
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

int scale() {
    const char* s = std::getenv("LMAIC_STRESS_SCALE");
    return s ? std::max(1, std::atoi(s)) : 10;
}

void millionPosts() {
    LMEventLoop loop;
    const int perThread = 12'500 * scale();
    const int threads = 8;
    long long received = 0;
    std::atomic<int> finished = 0;
    std::vector<std::thread> producers;
    for (int t = 0; t < threads; ++t) {
        producers.emplace_back([&] {
            for (int i = 0; i < perThread; ++i) loop.post([&received] { ++received; });
            ++finished;
        });
    }
    const auto start = std::chrono::steady_clock::now();
    loop.runUntil([&] { return finished == threads && received == 1LL * perThread * threads; });
    for (auto& p : producers) p.join();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    expect(received == 1LL * perThread * threads, "all posts delivered");
    std::cout << "posts: " << received << " in " << ms << " ms\n";
}

void thousandsOfTimers() {
    LMEventLoop loop;
    const int count = 500 * scale();
    std::mt19937 rng(42);
    std::uniform_int_distribution<int> delay(0, 50);
    int fired = 0;
    int cancelledFired = 0;
    std::vector<LMTimer> cancelled;
    for (int i = 0; i < count; ++i) {
        loop.postAfter(std::chrono::milliseconds(delay(rng)), [&] { ++fired; });
        cancelled.push_back(loop.after(std::chrono::milliseconds(delay(rng)), [&] { ++cancelledFired; }));
    }
    for (auto& c : cancelled) c.cancel();
    loop.runUntil([&] { return fired == count; });
    loop.runFor(60ms);
    expect(fired == count, "all timers fired");
    expect(cancelledFired == 0, "cancelled timers silent");
}

LMFuture<long long> fanOut(int depth) {
    if (depth == 0) co_return co_await LMRunInPool([] { return 1LL; });
    auto left = fanOut(depth - 1);
    auto right = fanOut(depth - 1);
    co_return co_await left + co_await right;
}

void coroutineTree() {
    LMEventLoop loop;
    const int depth = 10;
    auto result = LMRunUntilReady(loop, fanOut(depth));
    expect(result == (1LL << depth), "coroutine tree sum");
}

void crossThreadSupply() {
    LMEventLoop loop;
    const int rounds = 200 * scale();
    std::atomic<int> supplied = 0;
    int resumed = 0;
    auto body = [&]() -> LMFuture<> {
        for (int i = 0; i < rounds; ++i) {
            LMFuture<int> f;
            std::thread([f, &supplied, i] {
                f.supplyValue(i);
                ++supplied;
            }).detach();
            if (co_await f == i) ++resumed;
        }
    };
    auto task = body();
    LMRunUntilReady(loop, task);
    loop.runUntil([&] { return supplied == rounds; });
    expect(resumed == rounds, "every cross-thread supply resumed in order");
}

void manyLoopsOnManyThreads() {
    std::atomic<int> ok = 0;
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&] {
            LMEventLoop loop;
            auto body = [&]() -> LMFuture<int> {
                int s = 0;
                for (int i = 0; i < 20; ++i) s += co_await LMRunInPool([i] { return i; });
                co_await LMSleep(1ms);
                co_return s;
            };
            if (LMRunUntilReady(loop, body()) == 190) ++ok;
        });
    }
    for (auto& t : threads) t.join();
    expect(ok == 4, "independent loops on threads");
}

}

int main() {
    millionPosts();
    thousandsOfTimers();
    coroutineTree();
    crossThreadSupply();
    manyLoopsOnManyThreads();
    if (gFailures == 0) std::cout << "LMAsyncStress: all tests passed\n";
    return gFailures == 0 ? 0 : 1;
}
