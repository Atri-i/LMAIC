// LMAIC framework
#include <LMAIC/LMHotkey.h>
#include <LMAIC/LMLogger.h>

#include <X11/XKBlib.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>
#ifdef LMAIC_HOTKEY_TEST_HAS_XTEST
#include <X11/extensions/XTest.h>
#endif
#ifdef LMAIC_HOTKEY_TEST_HAS_XI
#include <X11/extensions/XInput2.h>
#endif

#include <dlfcn.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

namespace {

class FakeServer final {
public:
    FakeServer() {
        if (::pipe(mPipe) != 0) std::abort();
        mScreen.root = 1;
        mDisplay.fd = mPipe[0];
        mDisplay.nscreens = 1;
        mDisplay.screens = &mScreen;
        current = this;
    }
    ~FakeServer() {
        current = nullptr;
        ::close(mPipe[0]);
        ::close(mPipe[1]);
    }
    FakeServer(const FakeServer&) = delete;
    FakeServer& operator=(const FakeServer&) = delete;

    void send(int type) {
        std::lock_guard lock(mMutex);
        mEvents.push_back(type);
        if (::write(mPipe[1], "e", 1) != 1) std::abort();
    }

    [[nodiscard]] int pending() {
        std::lock_guard lock(mMutex);
        return static_cast<int>(mEvents.size());
    }

    void next(XEvent& event) {
        std::lock_guard lock(mMutex);
        char byte = 0;
        if (::read(mPipe[0], &byte, 1) != 1) std::abort();
        event.type = mEvents.front();
        event.xkey.keycode = kKeycode;
        event.xkey.state = Mod4Mask;
        mEvents.pop_front();
    }

    [[nodiscard]] Display* display() { return reinterpret_cast<Display*>(&mDisplay); }

    static constexpr KeyCode kKeycode = 75;
    static inline FakeServer* current = nullptr;

private:
    std::remove_pointer_t<_XPrivDisplay> mDisplay{};
    Screen mScreen{};
    int mPipe[2] = {-1, -1};
    std::mutex mMutex;
    std::deque<int> mEvents{};
};

template <typename Function>
Function* real(const char* name) {
    return reinterpret_cast<Function*>(::dlsym(RTLD_NEXT, name));
}

}

#define LMAIC_FAKE_X(result, name, parameters, arguments, fake)                \
    extern "C" result name parameters {                                        \
        if (FakeServer::current) fake;                                         \
        static auto* const original = real<result parameters>(#name);          \
        return original arguments;                                             \
    }

LMAIC_FAKE_X(Display*, XOpenDisplay, (const char* name), (name), return FakeServer::current->display())
LMAIC_FAKE_X(int, XCloseDisplay, (Display* display), (display), return 0)
LMAIC_FAKE_X(int, XSync, (Display* display, Bool discard), (display, discard), return 0)
LMAIC_FAKE_X(int, XGrabKey, (Display* display, int keycode, unsigned modifiers, Window window, Bool owner, int pointer, int keyboard),
             (display, keycode, modifiers, window, owner, pointer, keyboard), return 0)
LMAIC_FAKE_X(int, XUngrabKey, (Display* display, int keycode, unsigned modifiers, Window window), (display, keycode, modifiers, window), return 0)
LMAIC_FAKE_X(int, XPending, (Display* display), (display), return FakeServer::current->pending())
LMAIC_FAKE_X(int, XNextEvent, (Display* display, XEvent* event), (display, event), { FakeServer::current->next(*event); return 0; })
LMAIC_FAKE_X(int, XEventsQueued, (Display* display, int mode), (display, mode), return 0)
LMAIC_FAKE_X(KeyCode, XKeysymToKeycode, (Display* display, KeySym sym), (display, sym), return FakeServer::kKeycode)
LMAIC_FAKE_X(XModifierKeymap*, XGetModifierMapping, (Display* display), (display), return nullptr)
LMAIC_FAKE_X(Bool, XkbSetDetectableAutoRepeat, (Display* display, Bool detectable, Bool* supported), (display, detectable, supported),
             { *supported = True; return True; })

namespace {

int gFailures = 0;

void expect(bool condition, std::string_view what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++gFailures;
    }
}

bool parsesTo(std::string_view text, unsigned modifiers, unsigned long keysym) {
    const auto combo = LMHotkeyCombo::parse(text);
    return combo && combo->modifiers == modifiers && combo->keysym == keysym;
}

std::string shown(std::string_view text) {
    const auto combo = LMHotkeyCombo::parse(text);
    return combo ? combo->toString() : std::string("<invalid>");
}

void parseAcceptsForms() {
    expect(parsesTo("Super+z", Mod4Mask, XK_z), "Super+z");
    expect(parsesTo("super + z", Mod4Mask, XK_z), "super + z");
    expect(parsesTo("SUPER + Z", Mod4Mask, XK_z), "SUPER + Z folds to lower z");
    expect(parsesTo("win+z", Mod4Mask, XK_z), "win alias");
    expect(parsesTo("mod4+z", Mod4Mask, XK_z), "mod4 alias");
    expect(parsesTo("ctrl + alt + space", ControlMask | Mod1Mask, XK_space), "ctrl + alt + space");
    expect(parsesTo("Control+Mod1+Space", ControlMask | Mod1Mask, XK_space), "Control+Mod1+Space");
    expect(parsesTo("F9", 0, XK_F9), "F9");
    expect(parsesTo("f9", 0, XK_F9), "f9");
    expect(parsesTo("super+grave", Mod4Mask, XK_grave), "super+grave");
    expect(parsesTo("shift+Return", ShiftMask, XK_Return), "shift+Return");
    expect(parsesTo("alt+return", Mod1Mask, XK_Return), "alt+return");
    expect(parsesTo("alt+enter", Mod1Mask, XK_Return), "enter alias");
    expect(parsesTo("ctrl+esc", ControlMask, XK_Escape), "esc alias");
    expect(parsesTo("ctrl+alt+shift+F12", ControlMask | Mod1Mask | ShiftMask, XK_F12), "ctrl+alt+shift+F12");
    expect(parsesTo("  super\t+  shift +x ", Mod4Mask | ShiftMask, XK_x), "whitespace everywhere");
    expect(parsesTo("super+1", Mod4Mask, XK_1), "digit key");
    expect(parsesTo("ctrl+ctrl+a", ControlMask, XK_a), "repeated modifier");
}

void parseRejectsGarbage() {
    expect(!LMHotkeyCombo::parse(""), "empty");
    expect(!LMHotkeyCombo::parse("   "), "spaces only");
    expect(!LMHotkeyCombo::parse("+"), "plus only");
    expect(!LMHotkeyCombo::parse("super+"), "trailing plus");
    expect(!LMHotkeyCombo::parse("super++z"), "double plus");
    expect(!LMHotkeyCombo::parse("+z"), "leading plus");
    expect(!LMHotkeyCombo::parse("super"), "modifier only");
    expect(!LMHotkeyCombo::parse("ctrl+alt"), "modifiers only");
    expect(!LMHotkeyCombo::parse("hyperduper+z"), "unknown modifier");
    expect(!LMHotkeyCombo::parse("super+nosuchkey"), "unknown key");
    expect(!LMHotkeyCombo::parse("z+super"), "key before modifier");
    expect(!LMHotkeyCombo::parse("a+b"), "two keys");
}

void toStringRoundTrips() {
    expect(shown("Super+z") == "super + z", "toString super + z");
    expect(shown("shift+alt+ctrl+super+F1") == "super + ctrl + alt + shift + F1", "toString order");
    expect(shown("ctrl + alt + space") == "ctrl + alt + space", "toString space");
    expect(shown("F9") == "F9", "toString F9");
    expect(shown("super+grave") == "super + grave", "toString grave");
    for (const char* text : {"Super+z", "ctrl + alt + space", "F9", "super+grave", "alt+enter", "shift+ctrl+Escape"}) {
        const auto combo = LMHotkeyCombo::parse(text);
        const auto again = combo ? LMHotkeyCombo::parse(combo->toString()) : std::nullopt;
        expect(combo && again && *combo == *again, std::string("round trip ") + text);
    }
}

void handlerExceptionsAreLogged() {
    const auto log = std::filesystem::temp_directory_path() / ("lmhotkey-" + std::to_string(::getpid()) + ".log");
    LMLogger::setLogFileForGlobal(log);
    std::atomic_int presses{0};
    std::atomic_int releases{0};
    {
        FakeServer server;
        LMHotkey hotkey;
        expect(hotkey.add("super+F9", [&](bool pressed) {
            if (pressed) {
                ++presses;
                throw std::runtime_error("press failed");
            }
            ++releases;
            throw 1;
        }), "combination added to the fake server");
        hotkey.start();
        for (int round = 0; round < 2; ++round) {
            server.send(KeyPress);
            server.send(KeyRelease);
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (releases.load() < 2 && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        expect(hotkey.running(), "hotkeys work after an exception");
        hotkey.stop();
    }
    expect(presses.load() == 2 && releases.load() == 2, "handler called again after an exception");
    std::ifstream file(log);
    const std::string text{std::istreambuf_iterator<char>(file), {}};
    expect(text.find("[LMHotkey][ERR]: handler threw: ") != std::string::npos && text.find("press failed\n") != std::string::npos, "exception logged: " + text);
    expect(text.find("handler threw\n") != std::string::npos, "unknown exception logged: " + text);
    std::filesystem::remove(log);
}

void startStopIsQuick() {
    LMHotkey hotkey;
    const auto begin = std::chrono::steady_clock::now();
    hotkey.start();
    expect(hotkey.running(), "running after start");
    hotkey.start();
    hotkey.stop();
    hotkey.stop();
    expect(!hotkey.running(), "not running after stop");
    hotkey.start();
    hotkey.stop();
    const auto elapsed = std::chrono::steady_clock::now() - begin;
    expect(elapsed < std::chrono::milliseconds(300), "start/stop returns promptly");
    expect(!hotkey.add("super+nosuchkey", [](bool) {}), "add rejects bad combo");
    expect(!hotkey.add("ctrl+alt+shift+F12", {}), "add rejects empty handler");
}

void conflictIsReported() {
    LMHotkey first;
    LMHotkey second;
    expect(first.add("ctrl+alt+shift+F12", [](bool) {}), "first instance grabs ctrl+alt+shift+F12");
    expect(!second.add("ctrl+alt+shift+F12", [](bool) {}), "second instance gets BadAccess as false");
    first.remove("ctrl+alt+shift+F12");
    expect(second.add("ctrl+alt+shift+F12", [](bool) {}), "free again after remove");
    expect(first.add("ctrl+alt+shift+1", [](bool) {}) && first.add("ctrl+alt+shift+exclam", [](bool) {}), "two names of one key");
    first.remove("ctrl+alt+shift+exclam");
    expect(!second.add("ctrl+alt+shift+1", [](bool) {}), "the other name keeps the key");
    first.remove("ctrl+alt+shift+1");
    expect(second.add("ctrl+alt+shift+1", [](bool) {}), "free after both names are removed");
}

#ifdef LMAIC_HOTKEY_TEST_HAS_XTEST
struct Counter {
    std::atomic_int presses{0};
    std::atomic_int releases{0};
};

using Check = std::function<void(bool, std::string_view)>;

class Typist final {
public:
    Typist() : mDisplay(XOpenDisplay(nullptr)) {}
    ~Typist() {
        if (mDisplay) {
            XCloseDisplay(mDisplay);
        }
    }

    Typist(const Typist&) = delete;
    Typist& operator=(const Typist&) = delete;

    [[nodiscard]] bool ok() const {
        int event = 0;
        int error = 0;
        int major = 0;
        int minor = 0;
        return mDisplay && XTestQueryExtension(mDisplay, &event, &error, &major, &minor);
    }

    void key(KeySym sym, bool down) {
        XTestFakeKeyEvent(mDisplay, XKeysymToKeycode(mDisplay, sym), down ? True : False, CurrentTime);
        XSync(mDisplay, False);
    }

    [[nodiscard]] bool quiet() const {
        char keys[32] = {};
        XQueryKeymap(mDisplay, keys);
        return std::all_of(std::begin(keys), std::end(keys), [](char bits) { return bits == 0; });
    }

    void waitQuiet() const {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (!quiet() && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }

private:
    Display* mDisplay{};
};

class ForeignInputWatch final {
public:
    ForeignInputWatch() : mDisplay(XOpenDisplay(nullptr)) {
#ifdef LMAIC_HOTKEY_TEST_HAS_XI
        int event = 0;
        int error = 0;
        if (!mDisplay || !XQueryExtension(mDisplay, "XInputExtension", &mOpcode, &event, &error)) {
            return;
        }
        int major = 2;
        int minor = 2;
        if (XIQueryVersion(mDisplay, &major, &minor) != Success) {
            return;
        }
        int count = 0;
        XIDeviceInfo* devices = XIQueryDevice(mDisplay, XIAllDevices, &count);
        for (int index = 0; index < count; ++index) {
            if (devices[index].use == XISlaveKeyboard && std::string_view(devices[index].name).find("XTEST") != std::string_view::npos) {
                mXTestDevices.push_back(devices[index].deviceid);
            }
        }
        XIFreeDeviceInfo(devices);
        unsigned char bits[XIMaskLen(XI_LASTEVENT)] = {};
        XISetMask(bits, XI_RawKeyPress);
        XISetMask(bits, XI_RawKeyRelease);
        XIEventMask mask{XIAllDevices, static_cast<int>(sizeof(bits)), bits};
        XISelectEvents(mDisplay, DefaultRootWindow(mDisplay), &mask, 1);
        XSync(mDisplay, False);
        mActive = !mXTestDevices.empty();
#endif
    }

    ~ForeignInputWatch() {
        if (mDisplay) {
            XCloseDisplay(mDisplay);
        }
    }

    ForeignInputWatch(const ForeignInputWatch&) = delete;
    ForeignInputWatch& operator=(const ForeignInputWatch&) = delete;

    [[nodiscard]] bool active() const { return mActive; }

    void reset() {
        drain();
        mForeign = false;
    }

    [[nodiscard]] bool foreign() {
        drain();
        return mForeign;
    }

private:
    void drain() {
        if (!mActive) {
            return;
        }
#ifdef LMAIC_HOTKEY_TEST_HAS_XI
        XSync(mDisplay, False);
        while (XPending(mDisplay) > 0) {
            XEvent event{};
            XNextEvent(mDisplay, &event);
            XGenericEventCookie& cookie = event.xcookie;
            if (!XGetEventData(mDisplay, &cookie)) {
                continue;
            }
            if (cookie.extension == mOpcode && (cookie.evtype == XI_RawKeyPress || cookie.evtype == XI_RawKeyRelease)) {
                const auto* raw = static_cast<const XIRawEvent*>(cookie.data);
                if (std::find(mXTestDevices.begin(), mXTestDevices.end(), raw->sourceid) == mXTestDevices.end()) {
                    mForeign = true;
                }
            }
            XFreeEventData(mDisplay, &cookie);
        }
#endif
    }

    Display* mDisplay{};
    int mOpcode = 0;
    std::vector<int> mXTestDevices{};
    bool mActive = false;
    bool mForeign = false;
};

void settle() {
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
}

bool waitFor(const std::atomic_int& value, int expected) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (value.load() < expected && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return value.load() >= expected;
}

void runCycle(std::string_view name, Typist& typist, ForeignInputWatch& watch, const std::function<void(const Check&)>& cycle) {
    constexpr int attempts = 5;
    for (int attempt = 1; attempt <= attempts; ++attempt) {
        typist.waitQuiet();
        watch.reset();
        std::vector<std::string> failures;
        cycle([&](bool condition, std::string_view what) {
            if (!condition) {
                failures.emplace_back(what);
            }
        });
        if (watch.foreign()) {
            std::cout << name << ": real keyboard input during attempt " << attempt << ", retrying\n";
            settle();
            continue;
        }
        for (const auto& what : failures) {
            expect(false, std::string(name) + ": " + what);
        }
        return;
    }
    std::cout << name << ": keyboard kept busy, cycle skipped\n";
}

void pushToTalkPressHoldRelease() {
    Typist typist;
    if (!typist.ok()) {
        std::cout << "XTest unavailable, simulated key tests skipped\n";
        return;
    }
    ForeignInputWatch watch;
    if (!watch.active()) {
        std::cout << "XInput2 raw events unavailable, real keyboard input is not filtered out\n";
    }
    LMHotkey hotkey;
    std::cout << "detectable auto-repeat: " << (hotkey.detectableAutoRepeat() ? "yes" : "no") << '\n';
    Counter warmup;
    const bool added = hotkey.add("super+z", [&](bool pressed) {
        (pressed ? warmup.presses : warmup.releases).fetch_add(1);
    });
    expect(added, "super+z is free and grabbed");
    if (!added) {
        return;
    }
    hotkey.start();

    const auto bind = [&](std::string_view combo, Counter& counter) {
        hotkey.remove(combo);
        return hotkey.add(combo, [&counter](bool pressed) {
            (pressed ? counter.presses : counter.releases).fetch_add(1);
        });
    };

    runCycle("hold with repeats", typist, watch, [&](const Check& check) {
        Counter counter;
        check(bind("super+z", counter), "rebind super+z");
        typist.key(XK_Super_L, true);
        typist.key(XK_z, true);
        check(waitFor(counter.presses, 1), "press delivered");
        for (int repeat = 0; repeat < 10; ++repeat) {
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
            typist.key(XK_z, true);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        check(counter.releases.load() == 0, "no release while held");
        typist.key(XK_z, false);
        typist.key(XK_Super_L, false);
        check(waitFor(counter.releases, 1), "release delivered");
        settle();
        check(counter.presses.load() == 1, "exactly one press for a held key");
        check(counter.releases.load() == 1, "exactly one release for a held key");
    });

    runCycle("super released first", typist, watch, [&](const Check& check) {
        Counter counter;
        check(bind("super+z", counter), "rebind super+z");
        typist.key(XK_Super_L, true);
        typist.key(XK_z, true);
        check(waitFor(counter.presses, 1), "press delivered");
        typist.key(XK_Super_L, false);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        check(counter.releases.load() == 0, "modifier release alone does not end the hold");
        typist.key(XK_z, false);
        check(waitFor(counter.releases, 1), "release delivered when modifier was let go first");
        settle();
        check(counter.presses.load() == 1 && counter.releases.load() == 1, "modifier-first cycle counts 1+1");
    });

    runCycle("added while running", typist, watch, [&](const Check& check) {
        Counter counter;
        check(bind("super+alt+z", counter), "add while running");
        typist.key(XK_Super_L, true);
        typist.key(XK_Alt_L, true);
        typist.key(XK_z, true);
        typist.key(XK_z, false);
        typist.key(XK_Alt_L, false);
        typist.key(XK_Super_L, false);
        check(waitFor(counter.releases, 1), "combo added while running fires");
        settle();
        check(counter.presses.load() == 1 && counter.releases.load() == 1, "late combo counts 1+1");
        hotkey.remove("super+alt+z");
    });

    expect(warmup.presses.load() == 0 && warmup.releases.load() == 0, "replaced handler is not called");
    const auto begin = std::chrono::steady_clock::now();
    hotkey.stop();
    expect(std::chrono::steady_clock::now() - begin < std::chrono::milliseconds(200), "stop while grabbed is prompt");
}
#endif

void restartFromHandler() {
    FakeServer server;
    LMHotkey hotkey;
    std::atomic_int presses{0};
    const auto wait = [](const auto& ready) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!ready() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return ready();
    };
    const auto press = [&] {
        server.send(KeyPress);
        server.send(KeyRelease);
    };
    expect(hotkey.add("super+z", [&](bool pressed) {
        if (!pressed) return;
        hotkey.stop();
        hotkey.start();
        ++presses;
    }), "add a restarting handler");
    hotkey.start();
    press();
    expect(wait([&] { return presses == 1 && server.pending() == 0; }), "first press before a restart");
    press();
    expect(wait([&] { return presses == 2; }), "keys work after stop and start in a handler");
    expect(hotkey.running(), "running after a restart in a handler");
    bool everyTime = true;
    for (int count = 3; count <= 30 && everyTime; ++count) {
        press();
        everyTime = wait([&] { return presses == count && server.pending() == 0; });
    }
    expect(everyTime, "restart in a handler works many times in a row");
    for (int count = 31; count <= 60 && everyTime; ++count) {
        hotkey.stop();
        everyTime = !hotkey.running();
        hotkey.start();
        everyTime = everyTime && hotkey.running();
        press();
        everyTime = everyTime && wait([&] { return presses == count && server.pending() == 0; });
    }
    expect(everyTime, "restart from outside works many times in a row");
    hotkey.stop();
    expect(!hotkey.running(), "stopped from outside");

    std::atomic_bool entered{false};
    std::atomic_bool proceed{false};
    expect(hotkey.add("super+z", [&](bool pressed) {
        if (!pressed) return;
        entered = true;
        while (!proceed) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        hotkey.stop();
        hotkey.start();
    }), "replace the handler");
    hotkey.start();
    press();
    expect(wait([&] { return entered.load(); }), "handler entered");
    std::thread release([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        proceed = true;
    });
    hotkey.stop();
    release.join();
    expect(!hotkey.running(), "start in a handler does not cancel a stop from outside");

    expect(hotkey.add("super+z", [&](bool pressed) {
        if (pressed) hotkey.stop();
    }), "add a stopping handler");
    hotkey.start();
    press();
    expect(wait([&] { return !hotkey.running(); }), "stop in a handler ends the calls");
    hotkey.start();
    expect(hotkey.running(), "start from outside after a stop in a handler");
}

void staleWaylandIsIgnored() {
    FakeServer server;
    const char* display = std::getenv("DISPLAY");
    const std::string old = display ? display : "";
    ::setenv("DISPLAY", ":77", 1);
    ::setenv("WAYLAND_DISPLAY", "/nonexistent/lmaic", 1);
    {
        const LMHotkey hotkey;
        expect(hotkey.backend() == "x11", "WAYLAND_DISPLAY of an ended session is ignored: " + hotkey.backend());
    }
    ::unsetenv("WAYLAND_DISPLAY");
    if (display) ::setenv("DISPLAY", old.c_str(), 1);
    else ::unsetenv("DISPLAY");
}

}

int main() {
    ::unsetenv("WAYLAND_DISPLAY");
    ::unsetenv("SWAYSOCK");
    ::setenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent", 1);
    parseAcceptsForms();
    parseRejectsGarbage();
    toStringRoundTrips();
    handlerExceptionsAreLogged();
    restartFromHandler();
    staleWaylandIsIgnored();

    Display* const connection = XOpenDisplay(nullptr);
    if (lmaic::hotkey::displayAvailable()) {
        startStopIsQuick();
        conflictIsReported();
#ifdef LMAIC_HOTKEY_TEST_HAS_XTEST
        pushToTalkPressHoldRelease();
#else
        std::cout << "built without XTest, simulated key tests skipped\n";
#endif
    } else {
        std::cout << "no X display, display tests skipped\n";
    }
    if (connection) XCloseDisplay(connection);

    if (gFailures == 0) {
        std::cout << "LMHotkey tests passed\n";
        return 0;
    }
    std::cerr << gFailures << " LMHotkey test(s) failed\n";
    return 1;
}
// LMAIC framework
