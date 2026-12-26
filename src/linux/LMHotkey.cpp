// LMAIC framework
#include "LMAIC/LMHotkey.h"

#include "LMAIC/LMLogger.h"
#include "LMHotkeyWayland.h"

#include <X11/XKBlib.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace lmaic::hotkey {

namespace {

constexpr unsigned kModifierBits = ShiftMask | LockMask | ControlMask | Mod1Mask | Mod2Mask | Mod3Mask | Mod4Mask | Mod5Mask;

std::mutex gErrorMutex;
std::vector<Display*> gDisplays;
XErrorHandler gPrevious = nullptr;
thread_local Display* tCaptureDisplay = nullptr;
thread_local int tCaptureError = 0;
thread_local const void* tHandling = nullptr;

int onXError(Display* display, XErrorEvent* event) {
    if (display == tCaptureDisplay) {
        if (tCaptureError == 0) {
            tCaptureError = event->error_code;
        }
        return 0;
    }
    XErrorHandler previous = nullptr;
    {
        std::lock_guard lock(gErrorMutex);
        if (std::find(gDisplays.begin(), gDisplays.end(), display) != gDisplays.end()) {
            return 0;
        }
        previous = gPrevious;
    }
    return previous ? previous(display, event) : 0;
}

void registerDisplay(Display* display) {
    std::lock_guard lock(gErrorMutex);
    if (gDisplays.empty()) {
        gPrevious = XSetErrorHandler(onXError);
    }
    gDisplays.push_back(display);
}

void unregisterDisplay(Display* display) {
    std::lock_guard lock(gErrorMutex);
    std::erase(gDisplays, display);
    if (gDisplays.empty()) {
        const XErrorHandler current = XSetErrorHandler(gPrevious);
        if (current != onXError) {
            XSetErrorHandler(current);
        }
    }
}

class ErrorCapture final {
public:
    explicit ErrorCapture(Display* display) : mDisplay(display) {
        XSync(mDisplay, False);
        tCaptureDisplay = mDisplay;
        tCaptureError = 0;
    }

    ~ErrorCapture() { tCaptureDisplay = nullptr; }

    ErrorCapture(const ErrorCapture&) = delete;
    ErrorCapture& operator=(const ErrorCapture&) = delete;

    [[nodiscard]] int finish() {
        XSync(mDisplay, False);
        return tCaptureError;
    }

private:
    Display* mDisplay{};
};

std::string lower(std::string_view text) {
    std::string result(text);
    for (auto& c : result) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return result;
}

std::string_view trim(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) {
        text.remove_suffix(1);
    }
    return text;
}

std::optional<unsigned> modifierFor(const std::string& name) {
    if (name == "super" || name == "win" || name == "mod4") {
        return Mod4Mask;
    }
    if (name == "ctrl" || name == "control") {
        return ControlMask;
    }
    if (name == "alt" || name == "mod1" || name == "meta") {
        return Mod1Mask;
    }
    if (name == "shift") {
        return ShiftMask;
    }
    if (name == "mod3") {
        return Mod3Mask;
    }
    if (name == "mod5") {
        return Mod5Mask;
    }
    return std::nullopt;
}

std::string aliasFor(const std::string& name) {
    static const std::array<std::pair<std::string_view, std::string_view>, 12> aliases{{
        {"enter", "Return"},
        {"esc", "Escape"},
        {"del", "Delete"},
        {"ins", "Insert"},
        {"pgup", "Prior"},
        {"pageup", "Prior"},
        {"pgdn", "Next"},
        {"pgdown", "Next"},
        {"pagedown", "Next"},
        {"backspace", "BackSpace"},
        {"capslock", "Caps_Lock"},
        {"printscreen", "Print"},
    }};
    for (const auto& [from, to] : aliases) {
        if (name == from) {
            return std::string(to);
        }
    }
    return {};
}

KeySym lookupKeysym(std::string_view name) {
    const std::string exact(name);
    KeySym sym = XStringToKeysym(exact.c_str());
    if (sym != NoSymbol) {
        return sym;
    }
    std::string candidate = lower(name);
    sym = XStringToKeysym(candidate.c_str());
    if (sym != NoSymbol) {
        return sym;
    }
    candidate[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(candidate[0])));
    sym = XStringToKeysym(candidate.c_str());
    if (sym != NoSymbol) {
        return sym;
    }
    const std::string alias = aliasFor(lower(name));
    return alias.empty() ? NoSymbol : XStringToKeysym(alias.c_str());
}

unsigned maskForKeysym(Display* display, KeySym sym) {
    const KeyCode code = XKeysymToKeycode(display, sym);
    if (code == 0) {
        return 0;
    }
    XModifierKeymap* map = XGetModifierMapping(display);
    if (!map) {
        return 0;
    }
    unsigned result = 0;
    for (int modifier = 0; modifier < 8; ++modifier) {
        for (int index = 0; index < map->max_keypermod; ++index) {
            if (map->modifiermap[modifier * map->max_keypermod + index] == code) {
                result |= 1U << modifier;
            }
        }
    }
    XFreeModifiermap(map);
    return result;
}

}

bool displayAvailable() {
    if (Display* display = XOpenDisplay(nullptr)) {
        XCloseDisplay(display);
        return true;
    }
    return openWayland() != nullptr;
}

std::string keyName(const LMHotkeyCombo& combo) {
    const char* name = XKeysymToString(static_cast<KeySym>(combo.keysym));
    return name ? name : "NoSymbol";
}

}

using namespace lmaic::hotkey;

std::string LMHotkeyCombo::toString() const {
    static const std::array<std::pair<unsigned, std::string_view>, 6> names{{
        {Mod4Mask, "super"},
        {ControlMask, "ctrl"},
        {Mod1Mask, "alt"},
        {ShiftMask, "shift"},
        {Mod3Mask, "mod3"},
        {Mod5Mask, "mod5"},
    }};
    std::string result;
    for (const auto& [mask, name] : names) {
        if (modifiers & mask) {
            result += name;
            result += " + ";
        }
    }
    return result + keyName(*this);
}

std::optional<LMHotkeyCombo> LMHotkeyCombo::parse(std::string_view text) {
    std::vector<std::string_view> parts;
    while (true) {
        const auto plus = text.find('+');
        if (plus == std::string_view::npos) {
            parts.push_back(trim(text));
            break;
        }
        parts.push_back(trim(text.substr(0, plus)));
        text.remove_prefix(plus + 1);
    }
    LMHotkeyCombo combo;
    for (size_t index = 0; index + 1 < parts.size(); ++index) {
        if (parts[index].empty()) {
            return std::nullopt;
        }
        const auto modifier = modifierFor(lower(parts[index]));
        if (!modifier) {
            return std::nullopt;
        }
        combo.modifiers |= *modifier;
    }
    const std::string_view key = parts.back();
    if (key.empty() || modifierFor(lower(key))) {
        return std::nullopt;
    }
    const KeySym sym = lookupKeysym(key);
    if (sym == NoSymbol) {
        return std::nullopt;
    }
    KeySym lowerSym = NoSymbol;
    KeySym upperSym = NoSymbol;
    XConvertCase(sym, &lowerSym, &upperSym);
    combo.keysym = lowerSym != NoSymbol ? lowerSym : sym;
    return combo;
}

struct LMHotkey::State {
    struct Binding {
        LMHotkeyCombo combo{};
        unsigned keycode = 0;
        std::shared_ptr<std::function<void(bool)>> handler{};
        bool pressed = false;
    };

    using Calls = std::vector<std::pair<std::shared_ptr<std::function<void(bool)>>, bool>>;

    std::unique_ptr<WaylandHotkeys> mWayland{};
    Display* mDisplay{};
    Window mRoot{};
    int mWakeRead = -1;
    int mWakeWrite = -1;
    unsigned mIgnoredMask = 0;
    std::vector<unsigned> mLockVariants{};
    bool mDetectable = false;

    mutable std::mutex mMutex;
    std::vector<Binding> mBindings{};
    std::thread mThread{};
    std::atomic_bool mRunning{false};
    std::atomic_bool mStopRequested{false};
    bool mEnding = false;

    void wake() const {
        const char byte = 'w';
        [[maybe_unused]] const auto written = ::write(mWakeWrite, &byte, 1);
    }

    void drainWake() const {
        char buffer[64];
        while (::read(mWakeRead, buffer, sizeof(buffer)) > 0) {
        }
    }

    bool grab(const Binding& binding) {
        ErrorCapture capture(mDisplay);
        for (const unsigned variant : mLockVariants) {
            XGrabKey(mDisplay, static_cast<int>(binding.keycode), binding.combo.modifiers | variant, mRoot, False,
                     GrabModeAsync, GrabModeAsync);
        }
        if (capture.finish() == 0) {
            return true;
        }
        ungrab(binding);
        return false;
    }

    void ungrab(const Binding& binding) {
        ErrorCapture capture(mDisplay);
        for (const unsigned variant : mLockVariants) {
            XUngrabKey(mDisplay, static_cast<int>(binding.keycode), binding.combo.modifiers | variant, mRoot);
        }
        [[maybe_unused]] const int error = capture.finish();
    }

    void dispatch(Calls& calls) {
        while (XPending(mDisplay) > 0) {
            XEvent event{};
            XNextEvent(mDisplay, &event);
            if (event.type == MappingNotify) {
                XRefreshKeyboardMapping(&event.xmapping);
                continue;
            }
            if (event.type == KeyPress) {
                const unsigned state = event.xkey.state & kModifierBits & ~mIgnoredMask;
                for (auto& binding : mBindings) {
                    if (binding.keycode == event.xkey.keycode && binding.combo.modifiers == state && !binding.pressed) {
                        binding.pressed = true;
                        calls.emplace_back(binding.handler, true);
                    }
                }
                continue;
            }
            if (event.type != KeyRelease) {
                continue;
            }
            if (!mDetectable && XEventsQueued(mDisplay, QueuedAfterReading) > 0) {
                XEvent next{};
                XPeekEvent(mDisplay, &next);
                if (next.type == KeyPress && next.xkey.keycode == event.xkey.keycode && next.xkey.time == event.xkey.time) {
                    XNextEvent(mDisplay, &next);
                    continue;
                }
            }
            for (auto& binding : mBindings) {
                if (binding.keycode == event.xkey.keycode && binding.pressed) {
                    binding.pressed = false;
                    calls.emplace_back(binding.handler, false);
                }
            }
        }
    }

    static void notify(const std::function<void(bool)>& handler, bool pressed) {
        try {
            handler(pressed);
        } catch (const std::exception& error) {
            LMLogger::err("LMHotkey") << "handler threw: " << error;
        } catch (...) {
            LMLogger::err("LMHotkey") << "handler threw";
        }
    }

    void run() {
        tHandling = this;
        std::array<pollfd, 2> fds{{
            {ConnectionNumber(mDisplay), POLLIN, 0},
            {mWakeRead, POLLIN, 0},
        }};
        while (!mStopRequested.load()) {
            Calls calls;
            {
                std::lock_guard lock(mMutex);
                dispatch(calls);
            }
            for (const auto& [handler, pressed] : calls) {
                notify(*handler, pressed);
            }
            if (mStopRequested.load()) {
                break;
            }
            if (!calls.empty()) {
                continue;
            }
            fds[0].revents = 0;
            fds[1].revents = 0;
            ::poll(fds.data(), fds.size(), -1);
            if (fds[1].revents & POLLIN) {
                drainWake();
            }
        }
        mRunning.store(false);
    }

    std::vector<Binding>::iterator find(const LMHotkeyCombo& combo) {
        return std::find_if(mBindings.begin(), mBindings.end(),
                            [&](const Binding& binding) { return binding.combo == combo; });
    }
};

LMHotkey::LMHotkey() : mState(std::make_unique<State>()) {
    auto& state = *mState;
    state.mWayland = openWayland();
    if (state.mWayland) {
        return;
    }
    state.mDisplay = XOpenDisplay(nullptr);
    if (state.mDisplay && waylandSession()) {
        LMLogger::warn("LMHotkey") << "this Wayland desktop gives no global hotkeys, only windows of X11 programs will react";
    }
    if (!state.mDisplay) {
        throw std::runtime_error("LMHotkey: cannot open X display and Wayland gives no hotkeys");
    }
    int pipeFds[2] = {-1, -1};
    if (::pipe2(pipeFds, O_NONBLOCK | O_CLOEXEC) != 0) {
        XCloseDisplay(state.mDisplay);
        throw std::runtime_error("LMHotkey: pipe2 failed");
    }
    state.mWakeRead = pipeFds[0];
    state.mWakeWrite = pipeFds[1];
    registerDisplay(state.mDisplay);
    state.mRoot = DefaultRootWindow(state.mDisplay);

    Bool supported = False;
    state.mDetectable = XkbSetDetectableAutoRepeat(state.mDisplay, True, &supported) && supported;

    std::vector<unsigned> locks{LockMask};
    for (const unsigned mask : {maskForKeysym(state.mDisplay, XK_Num_Lock), maskForKeysym(state.mDisplay, XK_Scroll_Lock)}) {
        if (mask != 0 && std::find(locks.begin(), locks.end(), mask) == locks.end()) {
            locks.push_back(mask);
        }
    }
    for (const unsigned mask : locks) {
        state.mIgnoredMask |= mask;
    }
    for (unsigned subset = 0; subset < (1U << locks.size()); ++subset) {
        unsigned variant = 0;
        for (size_t bit = 0; bit < locks.size(); ++bit) {
            if (subset & (1U << bit)) {
                variant |= locks[bit];
            }
        }
        state.mLockVariants.push_back(variant);
    }
}

LMHotkey::~LMHotkey() {
    if (mState->mWayland) {
        return;
    }
    stop();
    auto& state = *mState;
    if (state.mThread.joinable()) {
        state.mThread.detach();
    }
    {
        std::lock_guard lock(state.mMutex);
        for (const auto& binding : state.mBindings) {
            state.ungrab(binding);
        }
        state.mBindings.clear();
        XCloseDisplay(state.mDisplay);
    }
    unregisterDisplay(state.mDisplay);
    ::close(state.mWakeRead);
    ::close(state.mWakeWrite);
}

bool LMHotkey::add(std::string_view combo, std::function<void(bool pressed)> handler) {
    const auto parsed = LMHotkeyCombo::parse(combo);
    if (!parsed || !handler) {
        return false;
    }
    auto& state = *mState;
    if (state.mWayland) {
        return state.mWayland->add(*parsed, std::move(handler));
    }
    auto shared = std::make_shared<std::function<void(bool)>>(std::move(handler));
    {
        std::lock_guard lock(state.mMutex);
        if (const auto existing = state.find(*parsed); existing != state.mBindings.end()) {
            existing->handler = std::move(shared);
            return true;
        }
        const KeyCode keycode = XKeysymToKeycode(state.mDisplay, static_cast<KeySym>(parsed->keysym));
        if (keycode == 0) {
            return false;
        }
        State::Binding binding{*parsed, keycode, std::move(shared), false};
        if (!state.grab(binding)) {
            return false;
        }
        state.mBindings.push_back(std::move(binding));
    }
    state.wake();
    return true;
}

void LMHotkey::remove(std::string_view combo) {
    const auto parsed = LMHotkeyCombo::parse(combo);
    if (!parsed) {
        return;
    }
    auto& state = *mState;
    if (state.mWayland) {
        state.mWayland->remove(*parsed);
        return;
    }
    {
        std::lock_guard lock(state.mMutex);
        const auto existing = state.find(*parsed);
        if (existing == state.mBindings.end()) {
            return;
        }
        const auto binding = *existing;
        state.mBindings.erase(existing);
        // "1" and "exclam" are one key: the X server keeps one grab for both.
        const bool shared = std::any_of(state.mBindings.begin(), state.mBindings.end(), [&](const State::Binding& other) {
            return other.keycode == binding.keycode && other.combo.modifiers == binding.combo.modifiers;
        });
        if (!shared) {
            state.ungrab(binding);
        }
    }
    state.wake();
}

void LMHotkey::start() {
    auto& state = *mState;
    if (state.mWayland) {
        state.mWayland->start();
        return;
    }
    if (tHandling == &state) {
        std::lock_guard lock(state.mMutex);
        if (!state.mEnding) {
            state.mStopRequested.store(false);
        }
        return;
    }
    if (state.mRunning.load() && !state.mStopRequested.load()) {
        return;
    }
    stop();
    state.drainWake();
    state.mEnding = false;
    state.mStopRequested.store(false);
    state.mRunning.store(true);
    state.mThread = std::thread([&state] { state.run(); });
}

void LMHotkey::stop() {
    auto& state = *mState;
    if (state.mWayland) {
        state.mWayland->stop();
        return;
    }
    const bool inside = tHandling == &state;
    if (!inside && !state.mThread.joinable()) {
        return;
    }
    {
        std::lock_guard lock(state.mMutex);
        state.mStopRequested.store(true);
        state.mEnding = state.mEnding || !inside;
    }
    state.wake();
    if (inside) {
        return;
    }
    state.mThread.join();
    state.mRunning.store(false);
}

bool LMHotkey::running() const {
    return mState->mWayland ? mState->mWayland->running() : mState->mRunning.load();
}

bool LMHotkey::detectableAutoRepeat() const {
    return mState->mWayland || mState->mDetectable;
}

std::string LMHotkey::backend() const {
    if (mState->mWayland) {
        return mState->mWayland->name();
    }
    return waylandSession() ? "xwayland" : "x11";
}
// LMAIC framework
