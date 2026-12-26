// LMAIC framework
#include "LMHotkeyWayland.h"

#include "LMAIC/LMException.h"
#include "LMAIC/LMLogger.h"

#include <sys/eventfd.h>
#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>

namespace lmaic::hotkey {

namespace {

thread_local const void* tHandling = nullptr;
std::mutex gAppIdMutex;
std::string gAppId;

}

WaylandHotkeys::WaylandHotkeys() : mWake(::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC)) {
    if (mWake < 0) throw LMException("LMHotkey: eventfd failed");
}

WaylandHotkeys::~WaylandHotkeys() {
    finish();
    ::close(mWake);
}

void WaylandHotkeys::launch() {
    mThread = std::thread([this] {
        tHandling = this;
        while (!mFinished.load()) {
            bool alive = false;
            try {
                alive = wait();
            } catch (const std::exception& error) {
                LMLogger::err("LMHotkey") << error;
            }
            if (!alive) {
                if (!mFinished.load()) LMLogger::err("LMHotkey") << "connection to the desktop is lost, hotkeys are off";
                mFinished.store(true);
                mRunning.store(false);
            }
        }
    });
}

void WaylandHotkeys::finish() noexcept {
    mRunning.store(false);
    mFinished.store(true);
    wake();
    if (mThread.joinable()) mThread.join();
}

void WaylandHotkeys::wake() const noexcept {
    const std::uint64_t one = 1;
    [[maybe_unused]] const auto written = ::write(mWake, &one, sizeof(one));
}

void WaylandHotkeys::drainWake() const noexcept {
    std::uint64_t value = 0;
    [[maybe_unused]] const auto got = ::read(mWake, &value, sizeof(value));
}

std::vector<WaylandHotkeys::Binding>::iterator WaylandHotkeys::find(const LMHotkeyCombo& combo) {
    return std::find_if(mBindings.begin(), mBindings.end(), [&](const Binding& binding) { return binding.combo == combo; });
}

bool WaylandHotkeys::add(const LMHotkeyCombo& combo, Handler handler) {
    auto shared = std::make_shared<Handler>(std::move(handler));
    const std::lock_guard lock(mMutex);
    if (const auto existing = find(combo); existing != mBindings.end()) {
        existing->handler = std::move(shared);
        return true;
    }
    if (mFinished.load()) return false;
    Binding binding{mNextId++, combo, std::move(shared)};
    if (!grab(binding)) return false;
    mBindings.push_back(std::move(binding));
    return true;
}

void WaylandHotkeys::remove(const LMHotkeyCombo& combo) {
    const std::lock_guard lock(mMutex);
    const auto existing = find(combo);
    if (existing == mBindings.end()) return;
    const Binding binding = *existing;
    mBindings.erase(existing);
    release(binding);
}

void WaylandHotkeys::start() {
    if (mFinished.load() || mRunning.exchange(true)) return;
    const std::lock_guard lock(mMutex);
    started();
}

void WaylandHotkeys::stop() {
    mRunning.store(false);
    if (tHandling != this) {
        const std::lock_guard calling(mCalling);
        mRunning.store(false);
    }
}

void WaylandHotkeys::event(Calls& calls, Binding& binding, bool pressed) const {
    if (binding.pressed == pressed) return;
    binding.pressed = pressed;
    const bool running = mRunning.load();
    const bool known = std::exchange(binding.told, pressed && running);
    if (running && (pressed || known)) calls.emplace_back(binding.handler, pressed);
}

void WaylandHotkeys::deliver(const Calls& calls) {
    for (const auto& [handler, pressed] : calls) {
        const std::lock_guard calling(mCalling);
        if (!mRunning.load()) return;
        try {
            (*handler)(pressed);
        } catch (const std::exception& error) {
            LMLogger::err("LMHotkey") << "handler threw: " << error;
        } catch (...) {
            LMLogger::err("LMHotkey") << "handler threw";
        }
    }
}

bool waylandSession() {
    const char* display = std::getenv("WAYLAND_DISPLAY");
    return display && *display;
}

std::unique_ptr<WaylandHotkeys> openWayland() {
    if (!waylandSession()) return nullptr;
    if (auto sway = openSway()) return sway;
    return openPortal();
}

void setAppId(std::string id) {
    const std::lock_guard lock(gAppIdMutex);
    gAppId = std::move(id);
}

std::string appId() {
    const std::lock_guard lock(gAppIdMutex);
    return gAppId;
}

}
// LMAIC framework
