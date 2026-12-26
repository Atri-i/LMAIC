// LMAIC framework
#include <LMAIC/LMSignal.h>

#include <atomic>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

int gFailures = 0;

void expect(bool condition, std::string_view what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++gFailures;
    }
}

void basicEmit() {
    LMSignal<int, std::string> signal;
    std::string log;
    auto c = signal.connect([&](int n, const std::string& s) { log += std::to_string(n) + s; });
    auto bare = signal.connect([&] { log += "!"; });
    signal.emit(1, "a");
    signal(2, "b");
    expect(log == "1a!2b!", "emit to all slots in order: " + log);
    expect(signal.connectionCount() == 2, "two connections");
}

void connectionDisconnectsOnDestruction() {
    LMSignal<> signal;
    int calls = 0;
    {
        auto c = signal.connect([&] { ++calls; });
        signal.emit();
    }
    signal.emit();
    expect(calls == 1, "raii disconnect");
    expect(signal.connectionCount() == 0, "no connections left");
    auto kept = signal.connect([&] { ++calls; });
    kept.release();
    signal.emit();
    expect(calls == 2, "released connection stays");
}

void disconnectDuringEmit() {
    LMSignal<> signal;
    std::string log;
    LMConnection second;
    auto first = signal.connect([&] {
        log += "1";
        second.disconnect();
    });
    second = signal.connect([&] { log += "2"; });
    signal.emit();
    expect(log == "1", "slot disconnected mid-emit is skipped");
}

void connectDuringEmit() {
    LMSignal<> signal;
    int added = 0;
    LMConnections bag;
    auto c = signal.connect([&] { bag += signal.connect([&] { ++added; }); });
    signal.emit();
    expect(added == 0, "slot added mid-emit not called in same emit");
    signal.emit();
    expect(added == 1, "added slot called next emit");
    bag.disconnectAll();
}

void signalDiesFirst() {
    LMConnection c;
    {
        LMSignal<int> signal;
        c = signal.connect([](int) {});
    }
    expect(!c.connected(), "signal destruction disconnects");
    c.disconnect();
}

void queuedFromForeignThread() {
    LMEventLoop loop;
    LMSignal<std::string> signal;
    std::thread::id calledOn;
    std::string got;
    auto c = signal.connectQueued([&](const std::string& s) {
        calledOn = std::this_thread::get_id();
        got = s;
    });
    std::thread([&] {
        std::string temp = "hello";
        signal.emit(temp);
        temp = "changed";
    }).join();
    expect(got.empty(), "queued slot not called inline");
    loop.runUntil([&] { return !got.empty(); });
    expect(got == "hello" && calledOn == std::this_thread::get_id(), "queued delivered on loop thread with copy");
}

void queuedDisconnectedBeforeDelivery() {
    LMEventLoop loop;
    LMSignal<int> signal;
    int got = 0;
    auto c = signal.connectQueued([&](int v) { got = v; });
    signal.emit(5);
    c.disconnect();
    loop.iteration();
    expect(got == 0, "disconnect cancels pending queued delivery");
}

struct Reentrant {
    explicit Reentrant(LMSignal<>& target, int& counter) : signal(&target), freed(&counter) {}
    Reentrant(Reentrant&& other) noexcept : signal(std::exchange(other.signal, nullptr)), freed(other.freed) {}
    Reentrant(const Reentrant& other) : signal(nullptr), freed(other.freed) {}
    ~Reentrant() {
        if (!signal) return;
        ++*freed;
        static_cast<void>(signal->connectionCount());
        signal->emit();
        auto extra = signal->connect([] {});
    }
    void operator()() const {}
    LMSignal<>* signal;
    int* freed;
};

void slotUsesSignalWhenFreed() {
    LMSignal<> signal;
    int freed = 0;
    int calls = 0;
    auto counted = signal.connect([&] { ++calls; });
    const auto add = [&] {
        auto slot = std::make_shared<Reentrant>(signal, freed);
        return signal.connect([slot = std::move(slot)] { (*slot)(); });
    };
    add().disconnect();
    expect(freed == 0, "slot is kept until the next emit");
    signal.emit();
    expect(freed == 1, "disconnected slot freed by emit");
    expect(calls == 2 && signal.connectionCount() == 1, "other slots stay: " + std::to_string(calls));
    add().release();
    add().release();
    signal.disconnectAll();
    expect(freed == 3, "disconnectAll frees slots that use the signal");
    expect(!counted.connected() && signal.connectionCount() == 0, "all slots disconnected");
}

void concurrentEmitAndConnect() {
    LMSignal<int> signal;
    std::atomic<int> sum = 0;
    std::vector<LMConnection> conns;
    for (int i = 0; i < 4; ++i) conns.push_back(signal.connect([&](int v) { sum += v; }));
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&] {
            for (int i = 0; i < 2000; ++i) signal.emit(1);
        });
    }
    std::thread churn([&] {
        for (int i = 0; i < 500; ++i) {
            auto temp = signal.connect([](int) {});
        }
    });
    for (auto& t : threads) t.join();
    churn.join();
    expect(sum == 4 * 4 * 2000, "concurrent emits counted");
}

}

int main() {
    basicEmit();
    connectionDisconnectsOnDestruction();
    disconnectDuringEmit();
    connectDuringEmit();
    signalDiesFirst();
    queuedFromForeignThread();
    queuedDisconnectedBeforeDelivery();
    slotUsesSignalWhenFreed();
    concurrentEmitAndConnect();
    if (gFailures == 0) std::cout << "LMSignal: all tests passed\n";
    return gFailures == 0 ? 0 : 1;
}
