// LMAIC framework
#pragma once

#include <LMAIC/LMEventLoop.h>
#include <LMAIC/LMException.h>

#include <atomic>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace lmaic::async {
struct SlotBase {
    std::atomic_bool connected = true;
};
}

class [[nodiscard]] LMConnection {
public:
    LMConnection() = default;
    explicit LMConnection(std::shared_ptr<lmaic::async::SlotBase> slot) noexcept : mSlot(std::move(slot)) {}
    LMConnection(LMConnection&&) noexcept = default;
    LMConnection& operator=(LMConnection&& other) noexcept {
        if (this != &other) {
            disconnect();
            mSlot = std::move(other.mSlot);
        }
        return *this;
    }
    LMConnection(const LMConnection&) = delete;
    LMConnection& operator=(const LMConnection&) = delete;
    ~LMConnection() { disconnect(); }

    void disconnect() noexcept {
        if (mSlot) mSlot->connected = false;
        mSlot.reset();
    }
    void release() noexcept { mSlot.reset(); }
    bool connected() const noexcept { return mSlot && mSlot->connected; }

private:
    std::shared_ptr<lmaic::async::SlotBase> mSlot;
};

class LMConnections {
public:
    LMConnections& operator+=(LMConnection connection) {
        mConnections.push_back(std::move(connection));
        return *this;
    }
    void disconnectAll() noexcept { mConnections.clear(); }
    std::size_t size() const noexcept { return mConnections.size(); }

private:
    std::vector<LMConnection> mConnections;
};

template <typename... Args>
class LMSignal {
public:
    using Function = std::function<void(const Args&...)>;

    LMSignal() = default;
    LMSignal(const LMSignal&) = delete;
    LMSignal& operator=(const LMSignal&) = delete;
    ~LMSignal() { disconnectAll(); }

    template <typename F>
    LMConnection connect(F&& function) {
        auto slot = std::make_shared<Slot>();
        if constexpr (std::is_invocable_v<F&, const Args&...>) {
            slot->function = std::forward<F>(function);
        } else {
            static_assert(std::is_invocable_v<F&>, "slot must take the signal arguments or nothing");
            slot->function = [f = std::forward<F>(function)](const Args&...) mutable { f(); };
        }
        add(slot);
        return LMConnection(std::move(slot));
    }

    template <typename F>
    LMConnection connectQueued(F&& function) {
        auto* loop = LMEventLoop::current();
        if (!loop) throw LMException("LMSignal::connectQueued: no event loop on this thread");
        return connectQueued(*loop, std::forward<F>(function));
    }

    template <typename F>
    LMConnection connectQueued(LMEventLoop& loop, F&& function) {
        auto slot = std::make_shared<Slot>();
        auto target = std::make_shared<std::decay_t<F>>(std::forward<F>(function));
        std::weak_ptr<Slot> weak = slot;
        slot->function = [handle = loop.handle(), target, weak](const Args&... args) {
            handle->post([target, weak, values = std::make_tuple(std::decay_t<Args>(args)...)]() {
                auto alive = weak.lock();
                if (!alive || !alive->connected) return;
                if constexpr (std::is_invocable_v<std::decay_t<F>&, const Args&...>) {
                    std::apply(*target, values);
                } else {
                    (*target)();
                }
            });
        };
        add(slot);
        return LMConnection(std::move(slot));
    }

    void emit(const Args&... args) const {
        std::vector<std::shared_ptr<Slot>> snapshot;
        std::vector<std::shared_ptr<Slot>> dropped;
        {
            std::lock_guard lock(mMutex);
            snapshot.reserve(mSlots.size());
            for (const auto& slot : mSlots) {
                if (slot->connected) snapshot.push_back(slot);
            }
            if (snapshot.size() != mSlots.size()) {
                dropped = snapshot;
                dropped.swap(mSlots);
            }
        }
        dropped.clear();
        for (const auto& slot : snapshot) {
            if (slot->connected) slot->function(args...);
        }
    }

    void operator()(const Args&... args) const { emit(args...); }

    std::size_t connectionCount() const {
        std::lock_guard lock(mMutex);
        std::size_t n = 0;
        for (const auto& s : mSlots) n += s->connected ? 1 : 0;
        return n;
    }

    void disconnectAll() noexcept {
        std::vector<std::shared_ptr<Slot>> dropped;
        std::lock_guard lock(mMutex);
        for (auto& s : mSlots) s->connected = false;
        dropped.swap(mSlots);
    }

private:
    struct Slot : lmaic::async::SlotBase {
        Function function;
    };

    void add(std::shared_ptr<Slot> slot) {
        std::lock_guard lock(mMutex);
        mSlots.push_back(std::move(slot));
    }

    mutable std::mutex mMutex;
    mutable std::vector<std::shared_ptr<Slot>> mSlots;
};
