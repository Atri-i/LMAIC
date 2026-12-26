// LMAIC framework
#pragma once

#include "LMAIC/LMHotkey.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace lmaic::hotkey {

class WaylandHotkeys {
public:
    using Handler = std::function<void(bool)>;

    WaylandHotkeys();
    virtual ~WaylandHotkeys();
    WaylandHotkeys(const WaylandHotkeys&) = delete;
    WaylandHotkeys& operator=(const WaylandHotkeys&) = delete;

    [[nodiscard]] virtual std::string name() const = 0;
    bool add(const LMHotkeyCombo& combo, Handler handler);
    void remove(const LMHotkeyCombo& combo);
    void start();
    void stop();
    [[nodiscard]] bool running() const noexcept { return mRunning.load(); }

protected:
    struct Binding {
        unsigned id = 0;
        LMHotkeyCombo combo{};
        std::shared_ptr<Handler> handler{};
        bool pressed = false;
        bool told = false;
        bool noRepeat = false;
    };
    using Calls = std::vector<std::pair<std::shared_ptr<Handler>, bool>>;

    // grab, release and event collection are called with mMutex locked.
    virtual bool grab(Binding& binding) = 0;
    virtual void release(const Binding& binding) = 0;
    virtual void started() {}
    // Runs on the thread of the object: waits for events, wake() ends the wait. false: the connection is lost.
    virtual bool wait() = 0;

    void launch();
    void finish() noexcept;
    void wake() const noexcept;
    void drainWake() const noexcept;
    void event(Calls& calls, Binding& binding, bool pressed) const;
    void deliver(const Calls& calls);

    std::mutex mMutex{};
    std::vector<Binding> mBindings{};
    std::atomic_bool mRunning{false};
    std::atomic_bool mFinished{false};
    int mWake = -1;

private:
    std::vector<Binding>::iterator find(const LMHotkeyCombo& combo);

    std::mutex mCalling{};
    std::thread mThread{};
    unsigned mNextId = 1;
};

[[nodiscard]] std::string keyName(const LMHotkeyCombo& combo);
[[nodiscard]] std::unique_ptr<WaylandHotkeys> openSway();
[[nodiscard]] std::unique_ptr<WaylandHotkeys> openPortal();
[[nodiscard]] std::unique_ptr<WaylandHotkeys> openWayland();
[[nodiscard]] bool waylandSession();
[[nodiscard]] std::string appId();

}
// LMAIC framework
