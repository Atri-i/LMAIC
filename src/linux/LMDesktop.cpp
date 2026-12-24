// LMAIC framework
#include "LMAIC/LMDesktop.h"

#include "LMAIC/LMProcess.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <regex>
#include <string_view>
#include <vector>

namespace {

using namespace std::chrono_literals;

std::string trim(std::string value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    return value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
}

std::string run(const std::vector<std::string>& arguments,
                std::chrono::milliseconds timeout = 5s, std::string input = {}) {
    try {
        const auto result = LMProcess::run(arguments, {.timeout = timeout, .input = std::move(input)});
        if (result.timedOut) throw LMDesktopError(arguments.front() + ": истекло время ожидания");
        if (!result.ok()) {
            throw LMDesktopError(arguments.front() + ": код выхода " + std::to_string(result.exitCode));
        }
        return trim(result.out);
    } catch (const LMProcessError& error) {
        throw LMDesktopError(error.what());
    }
}

void validateWindow(const std::string& window) {
    static const std::regex pattern("(0x[0-9a-fA-F]+|[0-9]+)");
    if (window.size() > 32 || !std::regex_match(window, pattern)) {
        throw LMDesktopError("Некорректный идентификатор окна.");
    }
}

void validateShortcut(const std::string& shortcut) {
    static const std::regex pattern("[A-Za-z0-9_][A-Za-z0-9_+\\-]*");
    if (shortcut.size() > 128 || !std::regex_match(shortcut, pattern)) {
        throw LMDesktopError("Некорректное сочетание клавиш.");
    }
}

}

std::string LMDesktop::activeWindow() {
    const auto window = run({"xdotool", "getactivewindow"});
    validateWindow(window);
    return window;
}

std::string LMDesktop::browserName(const std::string& window) {
    validateWindow(window);
    auto classes = run({"xprop", "-id", window, "WM_CLASS"});
    std::transform(classes.begin(), classes.end(), classes.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    for (const std::string_view name : {"firefox", "firefox-esr", "chromium", "google-chrome",
                                        "brave-browser", "microsoft-edge"}) {
        if (classes.find("\"" + std::string(name) + "\"") != std::string::npos) {
            return std::string(name);
        }
    }
    return {};
}

std::string LMDesktop::browserWindow(const std::string& ignoredDesktop) {
    const auto property = [](const std::vector<std::string>& target, const char* name) {
        try {
            auto arguments = target;
            arguments.insert(arguments.begin(), "xprop");
            arguments.emplace_back(name);
            const auto line = run(arguments);
            const auto separator = line.find_first_of("=#");
            return separator == std::string::npos ? std::string() : trim(line.substr(separator + 1));
        } catch (const LMDesktopError&) {
            return std::string();
        }
    };
    const auto matches = [](const std::string& text, const char* expression, int group) {
        const std::regex pattern(expression);
        std::vector<std::string> result;
        for (std::sregex_iterator match(text.begin(), text.end(), pattern), end; match != end; ++match) {
            result.push_back((*match)[group].str());
        }
        return result;
    };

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
            if (browserName(*window).empty()) continue;
        } catch (const LMDesktopError&) {
            continue;
        }
        const auto desktop = property({"-id", *window}, "_NET_WM_DESKTOP");
        if (!ignored.empty() && desktop == ignored) continue;
        if (desktop == current) return *window;
        if (elsewhere.empty()) elsewhere = *window;
    }
    return elsewhere;
}

void LMDesktop::activateWindow(const std::string& window) {
    validateWindow(window);
    run({"xdotool", "windowactivate", "--sync", window}, 2s);
}

void LMDesktop::key(const std::string& shortcut) {
    validateShortcut(shortcut);
    key(shortcut, activeWindow());
}

void LMDesktop::key(const std::string& shortcut, const std::string& expectedWindow) {
    validateShortcut(shortcut);
    validateWindow(expectedWindow);
    if (activeWindow() != expectedWindow) throw LMDesktopError("Активное окно сменилось.");
    run({"xdotool", "key", "--clearmodifiers", shortcut});
}

void LMDesktop::browserKey(const std::string& shortcut, bool youtube) {
    validateShortcut(shortcut);
    const auto window = activeWindow();
    if (browserName(window).empty()) {
        throw LMDesktopError("Сначала открой браузер на переднем плане.");
    }
    if (youtube && run({"xdotool", "getwindowname", window}).find(" - YouTube") == std::string::npos) {
        throw LMDesktopError("Сначала открой вкладку с видео YouTube на переднем плане.");
    }
    key(shortcut, window);
}

void LMDesktop::scroll(bool up, int amount) {
    if (amount < 1 || amount > 30) throw LMDesktopError("Количество шагов должно быть от 1 до 30.");
    run({"xdotool", "click", "--repeat", std::to_string(amount), up ? "4" : "5"});
}

void LMDesktop::typeText(const std::string& text) {
    if (text.empty() || text.size() > 16000 || text.find('\0') != std::string::npos) {
        throw LMDesktopError("Укажи непустой текст без NUL размером до 16000 байт.");
    }
    const auto window = activeWindow();
    run({"xclip", "-selection", "clipboard", "-in", "-loops", "0", "-silent"}, 3s, text);
    key("ctrl+v", window);
}

void LMDesktop::restoreWindow() {
    const auto hidden = run({"bspc", "query", "-N", "-d", "focused", "-n", ".hidden"});
    const auto id = hidden.substr(hidden.find_last_of('\n') + 1);
    static const std::regex pattern("0x[0-9a-fA-F]+");
    if (!std::regex_match(id, pattern)) {
        throw LMDesktopError("На рабочем столе нет свёрнутых окон.");
    }
    run({"bspc", "node", id, "-g", "hidden=off", "-f"});
}

void LMDesktop::windowClose() {
    run({"bspc", "node", "focused", "-c"});
}

void LMDesktop::windowMinimize() {
    run({"bspc", "node", "focused", "-g", "hidden=on"});
}

void LMDesktop::windowMaximize() {
    run({"bspc", "node", "focused", "-t", "tiled"});
    run({"bspc", "desktop", "focused", "-l", "monocle"});
}

void LMDesktop::windowFullscreen() {
    run({"bspc", "node", "focused", "-t", "~fullscreen"});
}

void LMDesktop::windowFloat() {
    run({"bspc", "node", "focused", "-t", "~floating"});
    run({"bspc", "desktop", "focused", "-l", "tiled"});
}
// LMAIC framework
