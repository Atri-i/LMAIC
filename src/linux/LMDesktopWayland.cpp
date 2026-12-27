// LMAIC framework
#include "LMDesktopBackend.h"

#include "LMAIC/LMJson.h"
#include "LMAIC/LMProcess.h"
#include "LMAIC/LMString.h"
#include "LMWaylandSession.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <regex>
#include <thread>
#include <utility>

namespace lmaic::desktop {

namespace {

using namespace std::chrono_literals;
using lmaic::wayland::environment;

struct Shortcut {
    std::vector<std::string> modifiers{};
    std::string key{};
};

Shortcut splitShortcut(const std::string& shortcut) {
    static constexpr std::array<std::pair<std::string_view, std::string_view>, 9> modifiers{{
        {"super", "logo"}, {"win", "logo"}, {"mod4", "logo"}, {"ctrl", "ctrl"}, {"control", "ctrl"},
        {"alt", "alt"}, {"mod1", "alt"}, {"meta", "alt"}, {"shift", "shift"},
    }};
    static constexpr std::array<std::pair<std::string_view, std::string_view>, 20> keys{{
        {"enter", "Return"}, {"return", "Return"}, {"esc", "Escape"}, {"escape", "Escape"}, {"del", "Delete"},
        {"delete", "Delete"}, {"ins", "Insert"}, {"insert", "Insert"}, {"pgup", "Prior"}, {"pageup", "Prior"},
        {"pgdn", "Next"}, {"pgdown", "Next"}, {"pagedown", "Next"}, {"backspace", "BackSpace"}, {"tab", "Tab"},
        {"space", "space"}, {"capslock", "Caps_Lock"}, {"printscreen", "Print"}, {"home", "Home"}, {"end", "End"},
    }};
    Shortcut result;
    auto parts = LMString::split(shortcut, '+');
    result.key = parts.back();
    parts.pop_back();
    for (const auto& part : parts) {
        const auto name = LMString::lower(part);
        const auto known = std::ranges::find(modifiers, name, &std::pair<std::string_view, std::string_view>::first);
        if (known == modifiers.end()) throw LMDesktopError("invalid key combination");
        result.modifiers.emplace_back(known->second);
    }
    if (result.key.empty()) throw LMDesktopError("invalid key combination");
    const auto name = LMString::lower(result.key);
    if (const auto known = std::ranges::find(keys, name, &std::pair<std::string_view, std::string_view>::first); known != keys.end()) {
        result.key = known->second;
    }
    return result;
}

std::optional<int> keyCode(const std::string& key) {
    static constexpr std::array<std::string_view, 5> rows{"1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm", ""};
    static constexpr std::array<int, 4> starts{2, 16, 30, 44};
    static constexpr std::array<std::pair<std::string_view, int>, 45> names{{
        {"escape", 1}, {"minus", 12}, {"equal", 13}, {"backspace", 14}, {"tab", 15}, {"bracketleft", 26}, {"bracketright", 27},
        {"return", 28}, {"semicolon", 39}, {"apostrophe", 40}, {"grave", 41}, {"backslash", 43}, {"comma", 51}, {"period", 52},
        {"slash", 53}, {"space", 57}, {"caps_lock", 58}, {"num_lock", 69}, {"scroll_lock", 70}, {"f11", 87}, {"f12", 88},
        {"print", 99}, {"home", 102}, {"up", 103}, {"prior", 104}, {"left", 105}, {"right", 106}, {"end", 107}, {"down", 108},
        {"next", 109}, {"insert", 110}, {"delete", 111}, {"pause", 119}, {"menu", 127}, {"xf86audiomute", 113},
        {"xf86audiolowervolume", 114}, {"xf86audioraisevolume", 115}, {"xf86audionext", 163}, {"xf86audioplay", 164},
        {"xf86audioprev", 165}, {"xf86audiostop", 166}, {"xf86back", 158}, {"xf86forward", 159}, {"kp_enter", 96}, {"kp_add", 78},
    }};
    const auto name = LMString::lower(key);
    if (name.size() == 1) {
        for (std::size_t row = 0; row < starts.size(); ++row) {
            if (const auto at = rows[row].find(name); at != std::string_view::npos) return starts[row] + static_cast<int>(at);
        }
    }
    if (name.starts_with('f')) {
        if (const auto number = LMString::toInt(std::string_view(name).substr(1))) {
            if (*number >= 1 && *number <= 10) return 58 + *number;
            if (*number >= 13 && *number <= 24) return 170 + *number;
        }
    }
    for (const auto& [known, code] : names) {
        if (name == known) return code;
    }
    return std::nullopt;
}

LMJson parse(const std::string& text, const char* program) {
    try {
        return lmaic::wayland::parseJson(text);
    } catch (const LMJsonError&) {
        throw LMDesktopError(std::string(program) + ": strange answer");
    }
}

class PlainDesktop : public DesktopBackend {
public:
    explicit PlainDesktop(bool virtualKeyboard, std::string desktop = {}) : mVirtualKeyboard(virtualKeyboard), mDesktop(std::move(desktop)) {}

    bool seesWindows() const override { return false; }
    std::string windowId(const std::string&) const override { unsupported(); }
    std::string active() override { unsupported(); }
    std::string title(const std::string&) override { unsupported(); }
    std::string browser(const std::string&) override { unsupported(); }
    std::string browserWindow(const std::string&) override { return {}; }
    void activate(const std::string&) override { unsupported(); }
    void restore() override { unsupported(); }
    void close() override { unsupported(); }
    void minimize() override { unsupported(); }
    void maximize() override { unsupported(); }
    void fullscreen() override { unsupported(); }
    void floating() override { unsupported(); }

    void key(const std::string& shortcut) override {
        const auto parsed = splitShortcut(shortcut);
        std::vector<std::string> arguments;
        if (mVirtualKeyboard && LMProcess::which("wtype")) {
            arguments = {"wtype", "-s", "60"};
            for (const auto& modifier : parsed.modifiers) arguments.insert(arguments.end(), {"-M", modifier});
            arguments.insert(arguments.end(), {"-k", parsed.key});
            for (const auto& modifier : parsed.modifiers) arguments.insert(arguments.end(), {"-m", modifier});
        } else {
            const auto code = keyCode(parsed.key);
            if (!code) throw LMDesktopError("unknown key: " + parsed.key);
            std::vector<int> codes;
            for (const auto& modifier : parsed.modifiers) {
                codes.push_back(modifier == "ctrl" ? 29 : modifier == "shift" ? 42 : modifier == "alt" ? 56 : 125);
            }
            codes.push_back(*code);
            arguments = {"ydotool", "key"};
            std::vector<std::string> release = arguments;
            for (const int held : codes) arguments.push_back(std::to_string(held) + ":1");
            for (auto held = codes.rbegin(); held != codes.rend(); ++held) release.push_back(std::to_string(*held) + ":0");
            arguments.insert(arguments.end(), release.begin() + 2, release.end());
            try {
                run(arguments);
            } catch (const LMDesktopError&) {
                try {
                    run(release, 1s);
                } catch (const LMDesktopError&) {
                }
                throw;
            }
            return;
        }
        run(arguments);
    }

    void scroll(bool up, int amount) override {
        run({"ydotool", "mousemove", "--wheel", "-x", "0", "-y", std::to_string(up ? amount : -amount)});
    }

    void copy(const std::string& text) override {
        run({"wl-copy", "--type", "text/plain"}, 3s, text);
        for (const auto deadline = std::chrono::steady_clock::now() + 2s; pasted() != text;) {
            if (std::chrono::steady_clock::now() >= deadline) throw LMDesktopError("wl-copy: the clipboard did not take the text");
            std::this_thread::sleep_for(10ms);
        }
    }

protected:
    [[noreturn]] void unsupported() const {
        throw LMDesktopError((mDesktop.empty() ? std::string("this Wayland desktop") : mDesktop) + " does not let programs do this with windows");
    }

private:
    static std::string pasted() {
        try {
            return LMProcess::run({"wl-paste", "--no-newline", "--type", "text/plain"}, {.timeout = 2s}).out;
        } catch (const LMProcessError& error) {
            throw LMDesktopError(error.what());
        }
    }

    bool mVirtualKeyboard = false;
    std::string mDesktop{};
};

class SwayDesktop final : public PlainDesktop {
public:
    SwayDesktop() : PlainDesktop(true, "sway") {}

    bool seesWindows() const override { return true; }

    std::string windowId(const std::string& window) const override {
        const auto id = LMString::toLong(window);
        if (!id || *id <= 0) throw LMDesktopError("invalid window id");
        return std::to_string(*id);
    }

    std::string active() override {
        for (const auto& window : windows()) {
            if (window.focused) return window.id;
        }
        throw LMDesktopError("there is no active window");
    }

    std::string title(const std::string& window) override { return find(window).title; }
    std::string browser(const std::string& window) override { return browserFromClass(find(window).windowClass); }

    std::string browserWindow(const std::string& ignoredDesktop) override {
        try {
            const auto list = windows();
            for (const bool here : {true, false}) {
                for (const auto& window : list) {
                    if (window.hidden || window.current != here || browserFromClass(window.windowClass).empty()) continue;
                    if (!ignoredDesktop.empty() && window.workspace == ignoredDesktop) continue;
                    return window.id;
                }
            }
        } catch (const LMDesktopError&) {
        }
        return {};
    }

    void activate(const std::string& window) override {
        const auto found = find(window);
        command("[con_id=" + found.id + "] " + (found.hidden ? "scratchpad show, floating disable" : "focus"));
        for (const auto deadline = std::chrono::steady_clock::now() + 2s; active() != found.id;) {
            if (std::chrono::steady_clock::now() >= deadline) throw LMDesktopError("swaymsg: timed out");
        }
    }

    void scroll(bool up, int amount) override {
        std::string text;
        for (int step = 0; step < amount; ++step) text += (step ? "; " : "") + std::string("seat - cursor press ") + (up ? "button4" : "button5");
        command(text);
    }

    void restore() override {
        for (const auto& window : windows()) {
            if (window.hidden) return activate(window.id);
        }
        throw LMDesktopError("there are no minimized windows");
    }
    void close() override { command(own() + "kill"); }
    void minimize() override { command(own() + "move scratchpad"); }
    void maximize() override { command(own() + "floating disable, layout tabbed"); }
    void fullscreen() override { command(own() + "fullscreen toggle"); }
    void floating() override {
        const auto window = find(active());
        command("[con_id=" + window.id + "] " + (window.floating ? "" : "layout splith, ") + "floating toggle");
    }

private:
    struct Window {
        std::string id{};
        std::string title{};
        std::string windowClass{};
        std::string workspace{};
        bool focused = false;
        bool current = false;
        bool hidden = false;
        bool floating = false;
    };

    [[nodiscard]] std::string own() { return "[con_id=" + active() + "] "; }

    static void command(const std::string& text) { run({"swaymsg", "--", text}); }

    static std::vector<Window> windows() {
        const auto tree = parse(run({"swaymsg", "-r", "-t", "get_tree"}), "swaymsg");
        std::vector<Window> result;
        collect(tree, "", focusedWorkspace(tree), result);
        return result;
    }

    static std::string focusedWorkspace(const LMJson& node) {
        if (node["type"].asString() == "workspace") return node["name"].asString();
        const auto first = node["focus"][std::size_t{0}].asInt(-1);
        for (const auto& child : node["nodes"].array()) {
            if (child["id"].asInt() == first) return focusedWorkspace(child);
        }
        return {};
    }

    static void collect(const LMJson& node, const std::string& workspace, const std::string& current, std::vector<Window>& into) {
        const auto type = node["type"].asString();
        const auto here = type == "workspace" ? node["name"].asString() : workspace;
        const bool window = (type == "con" || type == "floating_con") && node["nodes"].size() == 0 && !node["pid"].isNull();
        if (window) {
            auto name = node["app_id"].asString();
            if (name.empty()) name = node["window_properties"]["class"].asString();
            into.push_back({std::to_string(node["id"].asInt()), node["name"].asString(), name, here, node["focused"].asBool(),
                            here == current, here == "__i3_scratch", type == "floating_con"});
            return;
        }
        std::vector<const LMJson*> children;
        for (const auto* list : {"nodes", "floating_nodes"}) {
            for (const auto& child : node[list].array()) children.push_back(&child);
        }
        const auto& order = node["focus"].array();
        const auto place = [&](const LMJson* child) {
            return std::ranges::find_if(order, [&](const LMJson& id) { return id.asInt() == (*child)["id"].asInt(-1); }) - order.begin();
        };
        std::ranges::stable_sort(children, {}, place);
        for (const auto* child : children) collect(*child, here, current, into);
    }

    static Window find(const std::string& id) {
        for (auto& window : windows()) {
            if (window.id == id) return window;
        }
        throw LMDesktopError("the window is closed");
    }
};

class HyprlandDesktop final : public PlainDesktop {
public:
    HyprlandDesktop() : PlainDesktop(true, "Hyprland") {}

    bool seesWindows() const override { return true; }

    std::string windowId(const std::string& window) const override {
        static const std::regex pattern("0x[0-9a-fA-F]{1,16}");
        if (!std::regex_match(window, pattern)) throw LMDesktopError("invalid window id");
        return LMString::lower(window);
    }

    std::string active() override {
        const auto address = ask("activewindow")["address"].asString();
        if (address.empty()) throw LMDesktopError("there is no active window");
        return address;
    }

    std::string title(const std::string& window) override { return find(window)["title"].asString(); }
    std::string browser(const std::string& window) override { return browserFromClass(find(window)["class"].asString()); }

    std::string browserWindow(const std::string& ignoredDesktop) override {
        try {
            const auto list = clients();
            const auto current = ask("activeworkspace")["id"].asInt();
            for (const bool here : {true, false}) {
                for (const auto& client : list) {
                    const auto& workspace = client["workspace"];
                    if ((workspace["id"].asInt() == current) != here || workspace["name"].asString() == kHidden) continue;
                    if (!ignoredDesktop.empty() && workspace["name"].asString() == ignoredDesktop) continue;
                    if (!browserFromClass(client["class"].asString()).empty()) return client["address"].asString();
                }
            }
        } catch (const LMDesktopError&) {
        }
        return {};
    }

    void activate(const std::string& window) override { dispatch("focuswindow", "address:" + find(window)["address"].asString()); }

    void restore() override {
        for (const auto& client : clients()) {
            if (client["workspace"]["name"].asString() != kHidden) continue;
            const auto workspace = ask("activeworkspace");
            const auto id = workspace["id"].asInt();
            const auto current = id > 0 ? std::to_string(id) : "name:" + workspace["name"].asString();
            const auto address = "address:" + client["address"].asString();
            dispatch("movetoworkspace", current + "," + address);
            dispatch("focuswindow", address);
            return;
        }
        throw LMDesktopError("there are no minimized windows");
    }
    void close() override { dispatch("closewindow", "address:" + active()); }
    void minimize() override { dispatch("movetoworkspacesilent", std::string(kHidden) + ",address:" + active()); }
    void maximize() override { dispatch("fullscreen", "1"); }
    void fullscreen() override { dispatch("fullscreen", "0"); }
    void floating() override { dispatch("togglefloating", "address:" + active()); }

private:
    static constexpr const char* kHidden = "special:minimized";

    static LMJson ask(const char* what) { return parse(run({"hyprctl", "-j", what}), "hyprctl"); }

    static void dispatch(const char* what, const std::string& argument) {
        const auto answer = run({"hyprctl", "dispatch", what, argument});
        if (answer != "ok") throw LMDesktopError("hyprctl: " + answer);
    }

    static LMJson::Array clients() {
        auto list = ask("clients").array();
        std::ranges::stable_sort(list, {}, [](const LMJson& client) {
            const auto order = client["focusHistoryID"].asInt(-1);
            return order < 0 ? std::numeric_limits<std::int64_t>::max() : order;
        });
        return list;
    }

    static LMJson find(const std::string& address) {
        for (const auto& client : clients()) {
            if (client["address"].asString() == address) return client;
        }
        throw LMDesktopError("the window is closed");
    }
};

class PlasmaDesktop final : public PlainDesktop {
public:
    PlasmaDesktop() : PlainDesktop(false, "KDE Plasma on Wayland") {}

    bool seesWindows() const override { return true; }

    std::string windowId(const std::string& window) const override {
        static const std::regex pattern("\\{[0-9a-fA-F]{8}(-[0-9a-fA-F]{4}){3}-[0-9a-fA-F]{12}\\}");
        if (!std::regex_match(window, pattern)) throw LMDesktopError("invalid window id");
        return window;
    }

    std::string active() override {
        const auto window = run({"kdotool", "getactivewindow"});
        if (window.empty()) throw LMDesktopError("there is no active window");
        return windowId(window);
    }
    std::string title(const std::string& window) override { return run({"kdotool", "getwindowname", window}); }
    std::string browser(const std::string& window) override { return browserFromClass(run({"kdotool", "getwindowclassname", window})); }

    std::string browserWindow(const std::string& ignoredDesktop) override {
        std::string elsewhere;
        try {
            const auto found = run({"kdotool", "search", "--class", "firefox|chrom|brave|edge"});
            const auto ignored = ignoredDesktop.empty() ? std::string() : desktopNumber(ignoredDesktop);
            const auto current = run({"kdotool", "get_desktop"});
            const auto lines = LMString::split(found, '\n');
            for (auto line = lines.rbegin(); line != lines.rend(); ++line) {
                const auto window = windowId(trim(*line));
                if (browser(window).empty()) continue;
                const auto desktop = run({"kdotool", "get_desktop_for_window", window});
                const bool everywhere = !LMString::toInt(desktop);
                if (!everywhere && !ignored.empty() && desktop == ignored) continue;
                if (everywhere || desktop == current) return window;
                if (elsewhere.empty()) elsewhere = window;
            }
        } catch (const LMDesktopError&) {
        }
        return elsewhere;
    }

    void activate(const std::string& window) override { run({"kdotool", "windowactivate", window}, 2s); }
    void close() override { invoke("Window Close"); }
    void minimize() override { invoke("Window Minimize"); }
    void maximize() override { invoke("Window Maximize"); }
    void fullscreen() override { invoke("Window Fullscreen"); }

private:
    static std::string desktopNumber(const std::string& name) {
        const auto answer = parse(run({"busctl", "--user", "--json=short", "get-property", "org.kde.KWin", "/VirtualDesktopManager",
                                       "org.kde.KWin.VirtualDesktopManager", "desktops"}),
                                  "busctl");
        for (const auto& desktop : answer["data"].array()) {
            if (desktop[std::size_t{2}].asString() == name) return std::to_string(desktop[std::size_t{0}].asInt() + 1);
        }
        return {};
    }

    static void invoke(const char* action) {
        run({"busctl", "--user", "call", "org.kde.kglobalaccel", "/component/kwin", "org.kde.kglobalaccel.Component", "invokeShortcut", "s", action});
    }
};

}

std::unique_ptr<DesktopBackend> waylandBackend() {
    const auto sway = environment("SWAYSOCK");
    if (lmaic::wayland::listens(sway)) return std::make_unique<SwayDesktop>();
    if (!environment("HYPRLAND_INSTANCE_SIGNATURE").empty()) return std::make_unique<HyprlandDesktop>();
    const auto desktop = environment("XDG_CURRENT_DESKTOP");
    if (desktop.find("KDE") != std::string::npos) return std::make_unique<PlasmaDesktop>();
    if (desktop.find("GNOME") != std::string::npos) return std::make_unique<PlainDesktop>(false, "GNOME on Wayland");
    if (!sway.empty()) return std::make_unique<SwayDesktop>();
    return std::make_unique<PlainDesktop>(true);
}

}
// LMAIC framework
