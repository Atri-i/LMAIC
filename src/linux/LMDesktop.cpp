// LMAIC framework
#include "LMDesktopBackend.h"

#include "LMAIC/LMProcess.h"
#include "LMAIC/LMString.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <regex>
#include <system_error>
#include <utility>

namespace lmaic::desktop {

std::string trim(std::string value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    return value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
}

std::string run(const std::vector<std::string>& arguments, std::chrono::milliseconds timeout, std::string input) {
    try {
        const auto result = LMProcess::run(arguments, {.timeout = timeout, .input = std::move(input)});
        if (result.timedOut) throw LMDesktopError(arguments.front() + ": timed out");
        if (!result.ok()) {
            throw LMDesktopError(arguments.front() + ": exit code " + std::to_string(result.exitCode));
        }
        return trim(result.out);
    } catch (const LMProcessError& error) {
        throw LMDesktopError(error.what());
    }
}

std::string browserFromClass(std::string_view windowClass) {
    static constexpr std::array<std::pair<std::string_view, std::string_view>, 11> names{{
        {"firefox", "firefox"},
        {"org.mozilla.firefox", "firefox"},
        {"firefox-esr", "firefox-esr"},
        {"chromium", "chromium"},
        {"chromium-browser", "chromium"},
        {"org.chromium.chromium", "chromium"},
        {"google-chrome", "google-chrome"},
        {"com.google.chrome", "google-chrome"},
        {"brave-browser", "brave-browser"},
        {"com.brave.browser", "brave-browser"},
        {"microsoft-edge", "microsoft-edge"},
    }};
    const auto name = LMString::lower(windowClass);
    if (name == "com.microsoft.edge") return "microsoft-edge";
    for (const auto& [from, to] : names) {
        if (name == from) return std::string(to);
    }
    return {};
}

namespace {

using namespace std::chrono_literals;

std::uint32_t parseWindow(std::string_view window) {
    const int base = window.starts_with("0x") ? 16 : 10;
    if (base == 16) window.remove_prefix(2);
    std::uint32_t id = 0;
    const auto [end, error] = std::from_chars(window.data(), window.data() + window.size(), id, base);
    if (error != std::errc{} || end != window.data() + window.size()) throw LMDesktopError("invalid window id");
    return id;
}

std::string x11Id(std::string_view window) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "0x%lx", static_cast<unsigned long>(parseWindow(window)));
    return buffer;
}

std::string property(const std::vector<std::string>& target, const char* name) {
    try {
        auto arguments = target;
        arguments.insert(arguments.begin(), "xprop");
        arguments.emplace_back(name);
        const auto line = run(arguments);
        const auto separator = line.find_first_of("=#");
        return separator == std::string::npos ? std::string() : trim(line.substr(separator + 1));
    } catch (const LMDesktopError&) {
        return {};
    }
}

std::vector<std::string> matches(const std::string& text, const char* expression, int group) {
    const std::regex pattern(expression);
    std::vector<std::string> result;
    for (std::sregex_iterator match(text.begin(), text.end(), pattern), end; match != end; ++match) {
        result.push_back((*match)[group].str());
    }
    return result;
}

class X11Desktop : public DesktopBackend {
public:
    std::string windowId(const std::string& window) const override { return x11Id(window); }
    std::string active() override { return x11Id(run({"xdotool", "getactivewindow"})); }
    std::string title(const std::string& window) override { return run({"xdotool", "getwindowname", window}); }

    std::string browser(const std::string& window) override {
        const auto classes = LMString::lower(run({"xprop", "-id", x11Id(window), "WM_CLASS"}));
        for (const std::string_view name : {"firefox", "firefox-esr", "chromium", "google-chrome",
                                            "brave-browser", "microsoft-edge"}) {
            if (classes.find("\"" + std::string(name) + "\"") != std::string::npos) {
                return std::string(name);
            }
        }
        return {};
    }

    std::string browserWindow(const std::string& ignoredDesktop) override {
        const auto windows = matches(property({"-root"}, "_NET_CLIENT_LIST_STACKING"), "0x[0-9a-fA-F]+", 0);
        if (windows.empty()) return {};
        const auto current = property({"-root"}, "_NET_CURRENT_DESKTOP");
        std::string ignored;
        if (!ignoredDesktop.empty()) {
            const auto names = matches(property({"-root"}, "_NET_DESKTOP_NAMES"), "\"([^\"]*)\"", 1);
            const auto name = std::find(names.begin(), names.end(), ignoredDesktop);
            if (name != names.end()) ignored = std::to_string(name - names.begin());
        }

        std::string elsewhere;
        for (auto window = windows.rbegin(); window != windows.rend(); ++window) {
            try {
                if (browser(*window).empty()) continue;
            } catch (const LMDesktopError&) {
                continue;
            }
            const auto desktop = property({"-id", *window}, "_NET_WM_DESKTOP");
            if (!ignored.empty() && desktop == ignored) continue;
            if (desktop == current) return x11Id(*window);
            if (elsewhere.empty()) elsewhere = x11Id(*window);
        }
        return elsewhere;
    }

    void activate(const std::string& window) override { run({"xdotool", "windowactivate", "--sync", x11Id(window)}, 2s); }
    void key(const std::string& shortcut) override { run({"xdotool", "key", "--clearmodifiers", shortcut}); }
    void scroll(bool up, int amount) override { run({"xdotool", "click", "--repeat", std::to_string(amount), up ? "4" : "5"}); }
    void copy(const std::string& text) override { run({"xclip", "-selection", "clipboard", "-in", "-loops", "0", "-silent"}, 3s, text); }

    void restore() override {
        const auto windows = matches(property({"-root"}, "_NET_CLIENT_LIST_STACKING"), "0x[0-9a-fA-F]+", 0);
        const auto current = property({"-root"}, "_NET_CURRENT_DESKTOP");
        for (auto window = windows.rbegin(); window != windows.rend(); ++window) {
            if (property({"-id", *window}, "_NET_WM_STATE").find("_NET_WM_STATE_HIDDEN") == std::string::npos) continue;
            if (property({"-id", *window}, "_NET_WM_DESKTOP") != current) continue;
            return activate(*window);
        }
        throw LMDesktopError("there are no minimized windows");
    }
    void close() override { run({"wmctrl", "-i", "-c", active()}); }
    void minimize() override { run({"xdotool", "windowminimize", active()}); }
    void maximize() override { state("add,maximized_vert,maximized_horz"); }
    void fullscreen() override { state("toggle,fullscreen"); }
    void floating() override { state("remove,maximized_vert,maximized_horz"); }

private:
    void state(const std::string& change) { run({"wmctrl", "-i", "-r", active(), "-b", change}); }
};

class BspwmDesktop final : public X11Desktop {
    // bspc fails when there is nothing to change, so ask whether the wanted state is already there.
    static void ensure(const std::vector<std::string>& command, const std::vector<std::string>& query) {
        try {
            run(command);
        } catch (const LMDesktopError&) {
            try {
                if (!run(query).empty()) return;
            } catch (const LMDesktopError&) {
            }
            throw;
        }
    }

    static std::string hiddenWindows() {
        const std::vector<std::string> query{"bspc", "query", "-N", "-d", "focused", "-n", ".hidden"};
        try {
            if (LMProcess::run(query, {.timeout = 5s}).exitCode == 1) return {};
        } catch (const LMProcessError&) {
        }
        return run(query);
    }

public:
    void restore() override {
        const auto hidden = hiddenWindows();
        const auto id = hidden.substr(hidden.find_last_of('\n') + 1);
        static const std::regex pattern("0x[0-9a-fA-F]+");
        if (!std::regex_match(id, pattern)) {
            throw LMDesktopError("there are no minimized windows");
        }
        run({"bspc", "node", id, "-g", "hidden=off", "-f"});
    }
    void close() override {
        run({"bspc", "node", "focused", "-c"});
    }
    void minimize() override {
        run({"bspc", "node", "focused", "-g", "hidden=on"});
    }
    void maximize() override {
        ensure({"bspc", "node", "focused", "-t", "tiled"}, {"bspc", "query", "-N", "-n", "focused.tiled"});
        ensure({"bspc", "desktop", "focused", "-l", "monocle"}, {"bspc", "query", "-D", "-d", "focused.monocle"});
    }
    void fullscreen() override {
        run({"bspc", "node", "focused", "-t", "~fullscreen"});
    }
    void floating() override {
        run({"bspc", "node", "focused", "-t", "~floating"});
        ensure({"bspc", "desktop", "focused", "-l", "tiled"}, {"bspc", "query", "-D", "-d", "focused.tiled"});
    }
};

bool runsBspwm() {
    if (!LMProcess::which("bspc")) return false;
    const auto check = matches(property({"-root"}, "_NET_SUPPORTING_WM_CHECK"), "0x[0-9a-fA-F]+", 0);
    if (check.empty()) return true;
    const auto name = property({"-id", check.front()}, "_NET_WM_NAME");
    return name.empty() || name.find("bspwm") != std::string::npos;
}

std::unique_ptr<DesktopBackend> backend() {
    const char* wayland = std::getenv("WAYLAND_DISPLAY");
    if (wayland && *wayland) return waylandBackend();
    return std::make_unique<X11Desktop>();
}

std::unique_ptr<DesktopBackend> windowBackend() {
    const char* wayland = std::getenv("WAYLAND_DISPLAY");
    if (wayland && *wayland) return waylandBackend();
    if (runsBspwm()) return std::make_unique<BspwmDesktop>();
    return std::make_unique<X11Desktop>();
}

void validateShortcut(const std::string& shortcut) {
    static const std::regex pattern("[A-Za-z0-9_][A-Za-z0-9_+\\-]*");
    if (shortcut.size() > 128 || !std::regex_match(shortcut, pattern)) {
        throw LMDesktopError("invalid key combination");
    }
}

void sendKey(DesktopBackend& desktop, const std::string& shortcut, const std::string& expectedWindow) {
    const auto expected = desktop.windowId(expectedWindow);
    if (desktop.active() != expected) throw LMDesktopError("the active window has changed");
    desktop.key(shortcut);
}

}

}

using namespace lmaic::desktop;

std::string LMDesktop::activeWindow() {
    return backend()->active();
}

std::string LMDesktop::browserName(const std::string& window) {
    const auto desktop = backend();
    return desktop->browser(desktop->windowId(window));
}

std::string LMDesktop::browserWindow(const std::string& ignoredDesktop) {
    return backend()->browserWindow(ignoredDesktop);
}

void LMDesktop::activateWindow(const std::string& window) {
    const auto desktop = backend();
    desktop->activate(desktop->windowId(window));
}

void LMDesktop::key(const std::string& shortcut) {
    validateShortcut(shortcut);
    const auto desktop = backend();
    if (desktop->seesWindows()) sendKey(*desktop, shortcut, desktop->active());
    else desktop->key(shortcut);
}

void LMDesktop::key(const std::string& shortcut, const std::string& expectedWindow) {
    validateShortcut(shortcut);
    sendKey(*backend(), shortcut, expectedWindow);
}

void LMDesktop::browserKey(const std::string& shortcut, bool youtube) {
    validateShortcut(shortcut);
    const auto desktop = backend();
    const auto window = desktop->active();
    if (desktop->browser(window).empty()) {
        throw LMDesktopError("the active window is not a browser");
    }
    if (youtube && desktop->title(window).find(" - YouTube") == std::string::npos) {
        throw LMDesktopError("the active tab is not a YouTube video");
    }
    sendKey(*desktop, shortcut, window);
}

void LMDesktop::scroll(bool up, int amount) {
    if (amount < 1 || amount > 30) throw LMDesktopError("the number of steps must be from 1 to 30");
    backend()->scroll(up, amount);
}

void LMDesktop::typeText(const std::string& text) {
    if (text.empty() || text.size() > 16000 || text.find('\0') != std::string::npos) {
        throw LMDesktopError("the text must have 1 to 16000 bytes and no NUL");
    }
    const auto desktop = backend();
    if (!desktop->seesWindows()) {
        desktop->copy(text);
        desktop->key("ctrl+v");
        return;
    }
    const auto window = desktop->active();
    desktop->copy(text);
    sendKey(*desktop, "ctrl+v", window);
}

void LMDesktop::restoreWindow() { windowBackend()->restore(); }
void LMDesktop::windowClose() { windowBackend()->close(); }
void LMDesktop::windowMinimize() { windowBackend()->minimize(); }
void LMDesktop::windowMaximize() { windowBackend()->maximize(); }
void LMDesktop::windowFullscreen() { windowBackend()->fullscreen(); }
void LMDesktop::windowFloat() { windowBackend()->floating(); }
// LMAIC framework
