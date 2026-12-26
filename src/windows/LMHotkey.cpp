// LMAIC framework
#include "LMAIC/LMHotkey.h"

#include "LMAIC/LMLogger.h"
#include "LMKeys.h"

#include <algorithm>
#include <atomic>
#include <future>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace {

using lmaic::windows::Handle;

constexpr UINT kCommand = WM_APP + 1;
constexpr UINT kReleasePollMs = 10;

std::string_view trim(std::string_view text) {
    const auto space = [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; };
    while (!text.empty() && space(text.front())) text.remove_prefix(1);
    while (!text.empty() && space(text.back())) text.remove_suffix(1);
    return text;
}

}

namespace lmaic::hotkey {

bool displayAvailable() {
    USEROBJECTFLAGS flags{};
    const HWINSTA station = ::GetProcessWindowStation();
    return station && ::GetUserObjectInformationW(station, UOI_FLAGS, &flags, sizeof(flags), nullptr) && (flags.dwFlags & WSF_VISIBLE);
}

void setAppId(std::string) {}

}

std::string LMHotkeyCombo::toString() const {
    constexpr auto names = std::to_array<lmaic::windows::KeyName>({{"super", MOD_WIN}, {"ctrl", MOD_CONTROL}, {"alt", MOD_ALT}, {"shift", MOD_SHIFT}});
    std::string result;
    for (const auto& [name, mask] : names) {
        if (modifiers & mask) {
            result += name;
            result += " + ";
        }
    }
    return result + lmaic::windows::nameOfKey(static_cast<unsigned>(keysym));
}

std::optional<LMHotkeyCombo> LMHotkeyCombo::parse(std::string_view text) {
    LMHotkeyCombo combo;
    for (auto plus = text.find('+'); plus != std::string_view::npos; plus = text.find('+')) {
        const auto modifier = lmaic::windows::modifierFor(trim(text.substr(0, plus)));
        if (!modifier) {
            return std::nullopt;
        }
        combo.modifiers |= *modifier;
        text.remove_prefix(plus + 1);
    }
    const auto key = lmaic::windows::keyFor(trim(text));
    if (!key) {
        return std::nullopt;
    }
    combo.keysym = *key;
    return combo;
}

struct LMHotkey::State {
    using Handler = std::function<void(bool)>;

    struct Binding {
        int id = 0;
        LMHotkeyCombo combo{};
        std::shared_ptr<Handler> handler{};
        bool pressed = false;
    };

    std::thread mThread{};
    DWORD mThreadId = 0;
    std::vector<Binding> mBindings{};
    int mNextId = 1;
    UINT_PTR mTimer = 0;
    std::atomic_bool mRunning{false};

    [[nodiscard]] bool onThread() const noexcept { return ::GetCurrentThreadId() == mThreadId; }

    void call(const std::function<void()>& command) const {
        if (onThread()) {
            command();
            return;
        }
        std::packaged_task<void()> task(command);
        auto done = task.get_future();
        while (!::PostThreadMessageW(mThreadId, kCommand, 0, reinterpret_cast<LPARAM>(&task))) {
            ::Sleep(1);
        }
        done.get();
    }

    static void notify(const std::shared_ptr<Handler>& handler, bool pressed) {
        try {
            (*handler)(pressed);
        } catch (const std::exception& error) {
            LMLogger::err("LMHotkey") << "handler threw: " << error;
        } catch (...) {
            LMLogger::err("LMHotkey") << "handler threw";
        }
    }

    std::vector<Binding>::iterator find(const LMHotkeyCombo& combo) {
        return std::find_if(mBindings.begin(), mBindings.end(), [&](const Binding& binding) { return binding.combo == combo; });
    }

    void press(int id) {
        const auto binding = std::find_if(mBindings.begin(), mBindings.end(), [&](const Binding& entry) { return entry.id == id; });
        if (!mRunning.load() || binding == mBindings.end() || binding->pressed) return;
        binding->pressed = true;
        if (mTimer == 0) mTimer = ::SetTimer(nullptr, 0, kReleasePollMs, nullptr);
        notify(std::shared_ptr(binding->handler), true);
    }

    void checkReleases() {
        std::vector<std::shared_ptr<Handler>> released;
        bool held = false;
        for (auto& binding : mBindings) {
            if (!binding.pressed) continue;
            if (::GetAsyncKeyState(static_cast<int>(binding.combo.keysym)) & 0x8000) {
                held = true;
                continue;
            }
            binding.pressed = false;
            released.push_back(binding.handler);
        }
        if (!held) stopTimer();
        for (const auto& handler : released) {
            if (mRunning.load()) notify(handler, false);
        }
    }

    void stopTimer() {
        if (mTimer != 0) ::KillTimer(nullptr, mTimer);
        mTimer = 0;
    }

    void loop(std::promise<void> ready) {
        MSG message;
        ::PeekMessageW(&message, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
        mThreadId = ::GetCurrentThreadId();
        ready.set_value();
        while (::GetMessageW(&message, nullptr, 0, 0) > 0) {
            if (message.message == kCommand) {
                (*reinterpret_cast<std::packaged_task<void()>*>(message.lParam))();
            } else if (message.message == WM_HOTKEY) {
                press(static_cast<int>(message.wParam));
            } else if (message.message == WM_TIMER && message.wParam == mTimer) {
                checkReleases();
            }
        }
        for (const auto& binding : mBindings) ::UnregisterHotKey(nullptr, binding.id);
        stopTimer();
    }
};

LMHotkey::LMHotkey() : mState(std::make_unique<State>()) {
    if (!lmaic::hotkey::displayAvailable()) {
        throw std::runtime_error("LMHotkey: no interactive desktop");
    }
    std::promise<void> ready;
    auto started = ready.get_future();
    mState->mThread = std::thread([state = mState.get(), promise = std::move(ready)]() mutable { state->loop(std::move(promise)); });
    started.get();
}

LMHotkey::~LMHotkey() {
    mState->mRunning.store(false);
    while (!::PostThreadMessageW(mState->mThreadId, WM_QUIT, 0, 0)) {
        ::Sleep(1);
    }
    mState->mThread.join();
}

bool LMHotkey::add(std::string_view combo, std::function<void(bool pressed)> handler) {
    const auto parsed = LMHotkeyCombo::parse(combo);
    if (!parsed || !handler) {
        return false;
    }
    auto& state = *mState;
    bool added = true;
    auto shared = std::make_shared<State::Handler>(std::move(handler));
    state.call([&] {
        if (const auto existing = state.find(*parsed); existing != state.mBindings.end()) {
            existing->handler = std::move(shared);
            return;
        }
        const int id = state.mNextId++;
        added = ::RegisterHotKey(nullptr, id, parsed->modifiers | MOD_NOREPEAT, static_cast<UINT>(parsed->keysym)) != 0;
        if (added) state.mBindings.push_back({id, *parsed, std::move(shared), false});
    });
    return added;
}

void LMHotkey::remove(std::string_view combo) {
    const auto parsed = LMHotkeyCombo::parse(combo);
    if (!parsed) {
        return;
    }
    auto& state = *mState;
    state.call([&] {
        const auto existing = state.find(*parsed);
        if (existing == state.mBindings.end()) {
            return;
        }
        ::UnregisterHotKey(nullptr, existing->id);
        state.mBindings.erase(existing);
    });
}

void LMHotkey::start() {
    mState->mRunning.store(true);
}

void LMHotkey::stop() {
    auto& state = *mState;
    if (!state.mRunning.exchange(false)) {
        return;
    }
    state.call([&] {
        state.stopTimer();
        for (auto& binding : state.mBindings) binding.pressed = false;
    });
}

bool LMHotkey::running() const {
    return mState->mRunning.load();
}

bool LMHotkey::detectableAutoRepeat() const {
    return true;
}

std::string LMHotkey::backend() const {
    return "windows";
}
// LMAIC framework
