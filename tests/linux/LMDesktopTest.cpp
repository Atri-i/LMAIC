// LMAIC framework
#include <LMAIC/LMDesktop.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <string>
#include <unistd.h>

namespace {

namespace fs = std::filesystem;
int failures = 0;

std::string read(const fs::path& path) {
    std::ifstream stream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), {}};
}

void write(const fs::path& path, const std::string& text) {
    std::ofstream(path, std::ios::binary) << text;
}

void expect(bool condition, const std::string& message) {
    if (!condition) {
        ++failures;
        std::cerr << "FAIL: " << message << '\n';
    }
}

int mock(int argc, char** argv) {
    const fs::path directory = std::getenv("LMAIC_DESKTOP_TEST_DIR");
    const auto name = fs::path(argv[0]).filename().string();
    std::string invocation = name;
    for (int index = 1; index < argc; ++index) invocation += "|" + std::string(argv[index]);
    std::ofstream(directory / "calls", std::ios::app) << invocation << '\n';
    if (name == "bspc" && std::string(argv[argc - 1]) == "-M") return fs::exists(directory / "bspc-dead") ? 1 : 0;
    if (read(directory / "fail") == name) return 7;
    if (read(directory / "fail") == "press" && invocation.find(":1") != std::string::npos) return 7;
    const std::string command = argc > 1 ? argv[1] : "";
    if (name == "xdotool" && command == "getactivewindow") {
        std::cout << read(directory / "active") << '\n';
    } else if (name == "xdotool" && command == "getwindowname") {
        std::cout << read(directory / "title") << '\n';
    } else if (name == "xprop" && fs::exists(directory / ("prop-" + std::string(argv[argc - 1])))) {
        std::cout << read(directory / ("prop-" + std::string(argv[argc - 1]))) << '\n';
    } else if (name == "xprop" && fs::exists(directory / (std::string(argv[argc - 1]) + "-" + argv[argc - 2]))) {
        std::cout << read(directory / (std::string(argv[argc - 1]) + "-" + argv[argc - 2])) << '\n';
    } else if (name == "xprop") {
        std::cout << read(directory / "class") << '\n';
    } else if (name == "bspc" && command == "query") {
        std::cout << read(directory / "hidden") << '\n';
    } else if (name == "bspc" && fs::exists(directory / "bspc-unchanged")) {
        return 1;
    } else if (name == "swaymsg" && std::string(argv[argc - 1]) == "get_tree") {
        std::cout << read(directory / "tree") << '\n';
    } else if (name == "hyprctl") {
        std::cout << (command == "dispatch" ? "ok" : read(directory / ("hypr-" + std::string(argv[argc - 1])))) << '\n';
    } else if (name == "kdotool" && fs::exists(directory / ("kdo-" + command + "-" + argv[argc - 1]))) {
        std::cout << read(directory / ("kdo-" + command + "-" + argv[argc - 1])) << '\n';
    } else if (name == "busctl" && std::string(argv[argc - 1]) == "desktops") {
        std::cout << read(directory / "kde-desktops") << '\n';
    } else if (name == "kdotool") {
        std::cout << read(directory / ("kdo-" + command)) << '\n';
    } else if (name == "wl-copy") {
        write(directory / "clipboard", {std::istreambuf_iterator<char>(std::cin), {}});
    } else if (name == "wl-paste") {
        std::cout << read(directory / "clipboard");
    } else if (name == "xclip") {
        const std::string value{std::istreambuf_iterator<char>(std::cin), {}};
        write(directory / "clipboard", value);
        if (fs::exists(directory / "switch-focus")) write(directory / "active", "456");
    }
    return 0;
}

class Fixture {
public:
    Fixture() {
        std::string pattern = (fs::temp_directory_path() / "lmaic-desktop-test-XXXXXX").string();
        if (!mkdtemp(pattern.data())) throw std::runtime_error("mkdtemp failed");
        directory = pattern;
        const char* path = std::getenv("PATH");
        oldPath = path ? path : "";
        hadPath = path != nullptr;
        for (const auto* name : {"xdotool", "xprop", "xclip", "bspc", "wmctrl", "swaymsg", "hyprctl", "kdotool", "busctl", "wtype", "ydotool", "wl-copy", "wl-paste"}) {
            fs::create_symlink(fs::read_symlink("/proc/self/exe"), directory / name);
        }
        setenv("PATH", directory.c_str(), 1);
        setenv("LMAIC_DESKTOP_TEST_DIR", directory.c_str(), 1);
        reset();
    }

    ~Fixture() {
        if (hadPath) setenv("PATH", oldPath.c_str(), 1);
        else unsetenv("PATH");
        unsetenv("LMAIC_DESKTOP_TEST_DIR");
        std::error_code ignored;
        fs::remove_all(directory, ignored);
    }

    void reset() {
        write(directory / "calls", "");
        write(directory / "fail", "");
        write(directory / "active", "123");
        write(directory / "title", "Sample - YouTube — Mozilla Firefox");
        write(directory / "class", "WM_CLASS(STRING) = \"Navigator\", \"Firefox-esr\"");
        write(directory / "hidden", "0x111\n0x222");
        fs::remove(directory / "switch-focus");
        fs::remove(directory / "bspc-unchanged");
        fs::remove(directory / "bspc-dead");
        for (const auto* name : {"WAYLAND_DISPLAY", "SWAYSOCK", "HYPRLAND_INSTANCE_SIGNATURE", "XDG_CURRENT_DESKTOP", "DISPLAY"}) unsetenv(name);
    }

    bool called(const std::string& invocation) const {
        return read(directory / "calls").find(invocation + '\n') != std::string::npos;
    }

    fs::path directory;
private:
    bool hadPath = false;
    std::string oldPath;
};

void expectError(const std::function<void()>& operation, const std::string& text, const std::string& message) {
    std::string caught = "no error";
    try {
        operation();
    } catch (const LMDesktopError& error) {
        caught = error.what();
    }
    expect(caught == text, message + ": " + caught);
}

void inputTests(Fixture& fixture) {
    expect(LMDesktop::activeWindow() == "0x7b", "active window in hexadecimal form");
    LMDesktop::key("ctrl+c");
    expect(fixture.called("xdotool|key|--clearmodifiers|ctrl+c"), "keyboard shortcut delivered");
    LMDesktop::key("ctrl+shift+p", "123");
    expect(fixture.called("xdotool|key|--clearmodifiers|ctrl+shift+p"), "private window shortcut with expected focus");
    for (const std::string id : {"0x7b", "0x7B", "0x0000007b", "0000000123"}) {
        fixture.reset();
        LMDesktop::key("ctrl+l", id);
        expect(fixture.called("xdotool|key|--clearmodifiers|ctrl+l"), "same window in another form: " + id);
    }
    fixture.reset();
    write(fixture.directory / "active", "0x7b");
    LMDesktop::key("ctrl+l", "123");
    expect(fixture.called("xdotool|key|--clearmodifiers|ctrl+l"), "hexadecimal answer of xdotool");
    fixture.reset();
    for (const std::string id : {"", "0x", "x7b", "-123", "+123", " 123", "123 ", "7b", "4294967419", "0x10000007b", "99999999999999999999999999999999",
                                 "0xffffffffffffffffffffffffffffffffff"}) {
        expectError([&] { LMDesktop::key("ctrl+l", id); }, "invalid window id", "bad window id rejected: " + id);
    }
    expect(read(fixture.directory / "calls").empty(), "bad window ids never reach backend");
    expectError([] { LMDesktop::key("ctrl+c", "456"); }, "the active window has changed", "changed focus rejects shortcut");
    expect(!fixture.called("xdotool|key|--clearmodifiers|ctrl+c"), "changed focus causes no input");
    fixture.reset();
    LMDesktop::scroll(true, 3);
    LMDesktop::scroll(false, 30);
    expect(fixture.called("xdotool|click|--repeat|3|4"), "scroll upward");
    expect(fixture.called("xdotool|click|--repeat|30|5"), "scroll downward");
    fixture.reset();
    expectError([] { LMDesktop::scroll(true, 0); }, "the number of steps must be from 1 to 30", "zero scroll rejected");
    expectError([] { LMDesktop::scroll(false, 31); }, "the number of steps must be from 1 to 30", "oversized scroll rejected");
    expectError([] { LMDesktop::key("--window"); }, "invalid key combination", "option injection rejected");
    expectError([] { LMDesktop::key("ctrl+c\nReturn"); }, "invalid key combination", "newline in shortcut rejected");
    expectError([] { LMDesktop::typeText(""); }, "the text must have 1 to 16000 bytes and no NUL", "empty text rejected");
    expectError([] { LMDesktop::typeText(std::string("a\0b", 3)); }, "the text must have 1 to 16000 bytes and no NUL", "NUL text rejected");
    expectError([] { LMDesktop::typeText(std::string(16001, 'a')); }, "the text must have 1 to 16000 bytes and no NUL", "oversized text rejected");
    expect(read(fixture.directory / "calls").empty(), "invalid arguments never reach backend");
    const std::string text = "Луна, привет!\n$(literal) `literal`";
    LMDesktop::typeText(text);
    expect(read(fixture.directory / "clipboard") == text, "UTF-8 and metacharacters preserved");
    expect(fixture.called("xdotool|key|--clearmodifiers|ctrl+v"), "text pasted");
    fixture.reset();
    write(fixture.directory / "switch-focus", "yes");
    expectError([] { LMDesktop::typeText("test"); }, "the active window has changed", "focus change during clipboard update rejected");
    expect(!fixture.called("xdotool|key|--clearmodifiers|ctrl+v"), "focus change prevents paste");
}

void browserTests(Fixture& fixture) {
    fixture.reset();
    expect(LMDesktop::browserName("123") == "firefox-esr", "case insensitive browser recognition");
    LMDesktop::browserKey("k", true);
    expect(fixture.called("xdotool|key|--clearmodifiers|k"), "YouTube key delivered");
    fixture.reset();
    write(fixture.directory / "class", "WM_CLASS(STRING) = \"terminal\", \"Terminal\"");
    expectError([] { LMDesktop::browserKey("ctrl+t"); }, "the active window is not a browser", "non-browser rejected");
    expect(!fixture.called("xdotool|key|--clearmodifiers|ctrl+t"), "non-browser gets no shortcut");
    fixture.reset();
    write(fixture.directory / "title", "Other page — Mozilla Firefox");
    expectError([] { LMDesktop::browserKey("k", true); }, "the active tab is not a YouTube video", "non-YouTube page rejected");
    expect(!fixture.called("xdotool|key|--clearmodifiers|k"), "non-YouTube page gets no input");
}

void browserWindowTests(Fixture& fixture) {
    fixture.reset();
    const auto window = [&](const std::string& id, const std::string& name, const std::string& desktop) {
        write(fixture.directory / ("WM_CLASS-" + id), "WM_CLASS(STRING) = \"x\", \"" + name + "\"");
        write(fixture.directory / ("_NET_WM_DESKTOP-" + id), "_NET_WM_DESKTOP(CARDINAL) = " + desktop);
    };
    write(fixture.directory / "prop-_NET_CLIENT_LIST_STACKING",
          "_NET_CLIENT_LIST_STACKING(WINDOW): window id # 0xa1, 0xa2, 0xa3, 0xa4");
    write(fixture.directory / "prop-_NET_CURRENT_DESKTOP", "_NET_CURRENT_DESKTOP(CARDINAL) = 1");
    write(fixture.directory / "prop-_NET_DESKTOP_NAMES", "_NET_DESKTOP_NAMES(UTF8_STRING) = \"1\", \"2\", \"0\"");
    window("0xa1", "firefox-esr", "1");
    window("0xa2", "chromium", "0");
    window("0xa3", "firefox-esr", "2");
    window("0xa4", "terminal", "1");
    expect(LMDesktop::browserWindow() == "0xa1", "browser on the current desktop preferred");
    window("0xa1", "terminal", "1");
    expect(LMDesktop::browserWindow() == "0xa3", "topmost browser on another desktop");
    expect(LMDesktop::browserWindow("0") == "0xa2", "ignored desktop skipped by its name");
    window("0xa2", "terminal", "0");
    expect(LMDesktop::browserWindow("0").empty(), "no browser outside the ignored desktop");
    write(fixture.directory / "fail", "xprop");
    expect(LMDesktop::browserWindow().empty(), "missing display means no window");
    write(fixture.directory / "fail", "");
    LMDesktop::activateWindow("0xa2");
    expect(fixture.called("xdotool|windowactivate|--sync|0xa2"), "window activated");
    LMDesktop::activateWindow("0163");
    expect(fixture.called("xdotool|windowactivate|--sync|0xa3"), "leading zero does not mean octal");
    window("0xa1", "firefox-esr", "1");
    write(fixture.directory / "active", "161");
    const auto browser = LMDesktop::browserWindow();
    expect(browser == LMDesktop::activeWindow(), "browser and active window have one form");
    LMDesktop::key("ctrl+t", browser);
    expect(fixture.called("xdotool|key|--clearmodifiers|ctrl+t"), "id of the browser window accepted by key");
    expectError([] { LMDesktop::activateWindow("--sync"); }, "invalid window id", "option injection in window id rejected");
}

void windowTests(Fixture& fixture) {
    fixture.reset();
    LMDesktop::windowClose();
    LMDesktop::windowMinimize();
    LMDesktop::windowMaximize();
    LMDesktop::windowFullscreen();
    LMDesktop::windowFloat();
    LMDesktop::restoreWindow();
    expect(fixture.called("bspc|node|focused|-c"), "window close");
    expect(fixture.called("bspc|node|focused|-g|hidden=on"), "window minimize");
    expect(fixture.called("bspc|node|focused|-t|tiled"), "maximize sets tiled state");
    expect(fixture.called("bspc|desktop|focused|-l|monocle"), "maximize sets monocle layout");
    expect(fixture.called("bspc|node|focused|-t|~fullscreen"), "fullscreen toggled");
    expect(fixture.called("bspc|node|focused|-t|~floating"), "floating toggled");
    expect(fixture.called("bspc|desktop|focused|-l|tiled"), "float restores tiled layout");
    expect(fixture.called("bspc|node|0x222|-g|hidden=off|-f"), "last hidden window restored");
    fixture.reset();
    write(fixture.directory / "hidden", "");
    expectError([] { LMDesktop::restoreWindow(); }, "there are no minimized windows", "no hidden window rejected");
    fixture.reset();
    write(fixture.directory / "fail", "bspc");
    expectError([] { LMDesktop::windowMaximize(); }, "bspc: exit code 7", "backend failure reported");
    expect(!fixture.called("bspc|desktop|focused|-l|monocle"), "failed first step stops compound action");
}

void otherWindowManagerTests(Fixture& fixture) {
    fixture.reset();
    write(fixture.directory / "bspc-unchanged", "yes");
    LMDesktop::windowMaximize();
    expect(fixture.called("bspc|desktop|focused|-l|monocle"), "bspc has nothing to change");
    fixture.reset();
    write(fixture.directory / "prop-_NET_SUPPORTING_WM_CHECK", "_NET_SUPPORTING_WM_CHECK(WINDOW): window id # 0x99");
    write(fixture.directory / "_NET_WM_NAME-0x99", "_NET_WM_NAME(UTF8_STRING) = \"LG3D\"");
    LMDesktop::windowClose();
    expect(fixture.called("bspc|node|focused|-c"), "bspwm with another name for Java programs");
    fixture.reset();
    write(fixture.directory / "bspc-dead", "yes");
    write(fixture.directory / "prop-_NET_CLIENT_LIST_STACKING", "_NET_CLIENT_LIST_STACKING(WINDOW): window id # 0xb1, 0xb2, 0xb3");
    write(fixture.directory / "prop-_NET_CURRENT_DESKTOP", "_NET_CURRENT_DESKTOP(CARDINAL) = 0");
    for (const std::string id : {"0xb1", "0xb2", "0xb3"}) {
        write(fixture.directory / ("_NET_WM_STATE-" + id), id == "0xb3" ? "_NET_WM_STATE(ATOM) = " : "_NET_WM_STATE(ATOM) = _NET_WM_STATE_HIDDEN");
        write(fixture.directory / ("_NET_WM_DESKTOP-" + id), "_NET_WM_DESKTOP(CARDINAL) = " + std::string(id == "0xb2" ? "1" : "0"));
    }
    LMDesktop::windowClose();
    LMDesktop::windowMinimize();
    LMDesktop::windowMaximize();
    LMDesktop::windowFullscreen();
    LMDesktop::windowFloat();
    LMDesktop::restoreWindow();
    for (const std::string call : {"wmctrl|-i|-c|0x7b", "xdotool|windowminimize|0x7b", "wmctrl|-i|-r|0x7b|-b|add,maximized_vert,maximized_horz",
                                   "wmctrl|-i|-r|0x7b|-b|toggle,fullscreen", "wmctrl|-i|-r|0x7b|-b|remove,maximized_vert,maximized_horz",
                                   "xdotool|windowactivate|--sync|0xb1"}) {
        expect(fixture.called(call), "other window managers: " + call);
    }
    expect(read(fixture.directory / "calls").find("bspc|node") == std::string::npos, "bspc is not used outside bspwm");
}

void swayTests(Fixture& fixture) {
    fixture.reset();
    setenv("WAYLAND_DISPLAY", "wayland-1", 1);
    setenv("SWAYSOCK", "/nowhere", 1);
    const auto tree = [&](const std::string& focused, const std::string& hidden) {
        const auto window = [&](const std::string& id, const std::string& name, const std::string& type) {
            return R"({"type":")" + type + R"(","id":)" + id + R"(,"pid":1,"name":"Sample - YouTube","app_id":)" + name + R"(,"focused":)" +
                   (id == focused ? "true" : "false") + R"(,"window_properties":{"class":"Google-chrome"},"nodes":[],"floating_nodes":[]})";
        };
        write(fixture.directory / "tree",
              R"({"type":"root","focus":[2],"nodes":[{"type":"output","id":9,"focus":[],"nodes":[{"type":"workspace","name":"__i3_scratch","id":8,"focus":[],"nodes":[],"floating_nodes":[)" +
                  (hidden.empty() ? "" : window(hidden, "\"foot\"", "floating_con")) +
                  R"(]}]},{"type":"output","id":2,"focus":[4,3],"nodes":[{"type":"workspace","name":"web","id":3,"focus":[12],"nodes":[)" +
                  window("12", "\"org.mozilla.firefox\"", "con") + R"(]},{"type":"workspace","name":"1","id":4,"focus":[10,11],"nodes":[)" +
                  window("11", "null", "con") + "," + window("10", "\"foot\"", "con") + "]}]}]}");
    };
    tree("10", "");
    expect(LMDesktop::activeWindow() == "10", "sway: active window");
    expect(LMDesktop::browserWindow() == "11" && LMDesktop::browserName("11") == "google-chrome", "sway: X11 browser on the current workspace");
    expect(LMDesktop::browserWindow("1") == "12" && LMDesktop::browserName("12") == "firefox", "sway: ignored workspace");
    LMDesktop::key("ctrl+shift+enter");
    expect(fixture.called("wtype|-s|60|-M|ctrl|-M|shift|-k|Return|-m|ctrl|-m|shift"), "sway: key");
    expectError([] { LMDesktop::key("a", "11"); }, "the active window has changed", "sway: other window");
    expectError([] { LMDesktop::browserKey("k"); }, "the active window is not a browser", "sway: no browser");
    expectError([] { LMDesktop::activateWindow("99"); }, "the window is closed", "sway: closed window");
    expectError([] { LMDesktop::activateWindow("1] kill"); }, "invalid window id", "sway: injection");
    expectError([] { LMDesktop::restoreWindow(); }, "there are no minimized windows", "sway: nothing to restore");
    LMDesktop::typeText("Луна");
    expect(read(fixture.directory / "clipboard") == "Луна" && fixture.called("wtype|-s|60|-M|ctrl|-k|v|-m|ctrl"), "sway: text");
    LMDesktop::scroll(true, 2);
    LMDesktop::windowClose();
    LMDesktop::windowMinimize();
    LMDesktop::windowMaximize();
    LMDesktop::windowFullscreen();
    LMDesktop::windowFloat();
    for (const std::string call : {"seat - cursor press button4; seat - cursor press button4", "[con_id=10] kill", "[con_id=10] move scratchpad",
                                   "[con_id=10] floating disable, layout tabbed", "[con_id=10] fullscreen toggle",
                                   "[con_id=10] layout splith, floating toggle"}) {
        expect(fixture.called("swaymsg|--|" + call), "sway: " + call);
    }
    write(fixture.directory / "tree", read(fixture.directory / "tree").replace(read(fixture.directory / "tree").find("Sample"), 6, "\xE9t\xC0\xA2"));
    expect(LMDesktop::activeWindow() == "10", "sway: window title that is not UTF-8");
    tree("20", "20");
    LMDesktop::restoreWindow();
    expect(fixture.called("swaymsg|--|[con_id=20] scratchpad show, floating disable"), "sway: restore");
    write(fixture.directory / "tree", "oops");
    expectError([] { static_cast<void>(LMDesktop::activeWindow()); }, "swaymsg: strange answer", "sway: broken answer");
}

void hyprlandTests(Fixture& fixture) {
    fixture.reset();
    setenv("WAYLAND_DISPLAY", "wayland-1", 1);
    setenv("HYPRLAND_INSTANCE_SIGNATURE", "x", 1);
    write(fixture.directory / "hypr-activewindow", R"({"address":"0x55aa01"})");
    write(fixture.directory / "hypr-activeworkspace", R"({"id":3,"name":"3"})");
    write(fixture.directory / "hypr-clients",
          R"([{"address":"0x55aa03","class":"firefox","title":"x","focusHistoryID":2,"workspace":{"id":5,"name":"5"}},)"
          R"({"address":"0x55aa02","class":"foot","title":"y","focusHistoryID":1,"workspace":{"id":-98,"name":"special:minimized"}},)"
          R"({"address":"0x55aa01","class":"Brave-browser","title":"Sample - YouTube","focusHistoryID":0,"workspace":{"id":3,"name":"3"}}])");
    expect(LMDesktop::browserWindow() == "0x55aa01" && LMDesktop::browserWindow("3") == "0x55aa03", "Hyprland: browsers");
    LMDesktop::browserKey("k", true);
    expect(fixture.called("wtype|-s|60|-k|k"), "Hyprland: YouTube key");
    LMDesktop::activateWindow("0x55AA03");
    LMDesktop::windowMinimize();
    LMDesktop::windowFullscreen();
    LMDesktop::restoreWindow();
    LMDesktop::scroll(false, 3);
    for (const std::string call : {"hyprctl|dispatch|focuswindow|address:0x55aa03", "hyprctl|dispatch|movetoworkspacesilent|special:minimized,address:0x55aa01",
                                   "hyprctl|dispatch|fullscreen|0", "hyprctl|dispatch|movetoworkspace|3,address:0x55aa02",
                                   "ydotool|mousemove|--wheel|-x|0|-y|-3"}) {
        expect(fixture.called(call), "Hyprland: " + call);
    }
    expectError([] { LMDesktop::activateWindow("0x1,exec"); }, "invalid window id", "Hyprland: injection");
    write(fixture.directory / "hypr-activeworkspace", R"({"id":-1337,"name":"Web"})");
    LMDesktop::restoreWindow();
    expect(fixture.called("hyprctl|dispatch|movetoworkspace|name:Web,address:0x55aa02"), "Hyprland: workspace with a name");
}

void plasmaAndGnomeTests(Fixture& fixture) {
    fixture.reset();
    const std::string id = "{0a1b2c3d-0000-1111-2222-333344445555}";
    setenv("WAYLAND_DISPLAY", "wayland-0", 1);
    setenv("XDG_CURRENT_DESKTOP", "KDE", 1);
    setenv("SWAYSOCK", "/nowhere", 1);
    write(fixture.directory / "kdo-getactivewindow", id);
    write(fixture.directory / "kdo-search", id);
    write(fixture.directory / "kdo-getwindowclassname", "org.mozilla.firefox");
    expect(LMDesktop::activeWindow() == id && LMDesktop::browserWindow() == id, "KDE: windows");
    const std::string other = "{0a1b2c3d-0000-1111-2222-333344446666}";
    const std::string everywhere = "{0a1b2c3d-0000-1111-2222-333344447777}";
    write(fixture.directory / "kde-desktops", R"x({"type":"a(uss)","data":[[0,"a","Main"],[1,"b","Web"]]})x");
    write(fixture.directory / "kdo-search", id + "\n" + other);
    write(fixture.directory / "kdo-get_desktop", "1");
    write(fixture.directory / ("kdo-get_desktop_for_window-" + id), "1");
    write(fixture.directory / ("kdo-get_desktop_for_window-" + other), "2");
    expect(LMDesktop::browserWindow() == id, "KDE: browser on the current desktop");
    expect(LMDesktop::browserWindow("Web") == id && LMDesktop::browserWindow("Main") == other, "KDE: ignored desktop");
    write(fixture.directory / "kdo-search", other + "\n" + everywhere);
    write(fixture.directory / ("kdo-get_desktop_for_window-" + everywhere), "undefined");
    expect(LMDesktop::browserWindow("Main") == everywhere, "KDE: window on all desktops");
    LMDesktop::key("ctrl+shift+t", id);
    LMDesktop::windowMaximize();
    expect(fixture.called("ydotool|key|29:1|42:1|20:1|20:0|42:0|29:0"), "KDE: key");
    expect(fixture.called("busctl|--user|call|org.kde.kglobalaccel|/component/kwin|org.kde.kglobalaccel.Component|invokeShortcut|s|Window Maximize"), "KDE: maximize");
    expectError([] { LMDesktop::windowFloat(); }, "KDE Plasma on Wayland does not let programs do this with windows", "KDE: no float");
    fixture.reset();
    setenv("WAYLAND_DISPLAY", "wayland-0", 1);
    setenv("XDG_CURRENT_DESKTOP", "ubuntu:GNOME", 1);
    LMDesktop::typeText("Луна");
    LMDesktop::key("super+F12");
    expect(read(fixture.directory / "clipboard") == "Луна" && fixture.called("ydotool|key|29:1|47:1|47:0|29:0"), "GNOME: text");
    expect(fixture.called("ydotool|key|125:1|88:1|88:0|125:0"), "GNOME: key");
    expectError([] { LMDesktop::key("nosuchkey"); }, "unknown key: nosuchkey", "GNOME: unknown key");
    write(fixture.directory / "fail", "press");
    expectError([] { LMDesktop::key("ctrl+shift+a"); }, "ydotool: exit code 7", "GNOME: failed key");
    expect(fixture.called("ydotool|key|30:0|42:0|29:0"), "GNOME: keys are released after a failure");
    write(fixture.directory / "fail", "");
    expectError([] { static_cast<void>(LMDesktop::activeWindow()); }, "GNOME on Wayland does not let programs do this with windows", "GNOME: no windows");
    expectError([] { LMDesktop::windowClose(); }, "GNOME on Wayland does not let programs do this with windows", "GNOME: no close");
    expect(LMDesktop::browserWindow().empty(), "GNOME: no browser window");
    fixture.reset();
}

void staleWaylandTests(Fixture& fixture) {
    fixture.reset();
    setenv("DISPLAY", ":77", 1);
    setenv("WAYLAND_DISPLAY", "/nonexistent/lmaic", 1);
    setenv("SWAYSOCK", "/nonexistent/sway", 1);
    expect(LMDesktop::activeWindow() == "0x7b", "X11 is used if the Wayland session has ended");
    LMDesktop::windowClose();
    expect(fixture.called("bspc|node|focused|-c"), "windows of X11 if the Wayland session has ended");
    fixture.reset();
}

}

int main(int argc, char** argv) {
    if (std::getenv("LMAIC_DESKTOP_TEST_DIR")) return mock(argc, argv);
    try {
        Fixture fixture;
        inputTests(fixture);
        browserTests(fixture);
        browserWindowTests(fixture);
        windowTests(fixture);
        otherWindowManagerTests(fixture);
        swayTests(fixture);
        hyprlandTests(fixture);
        plasmaAndGnomeTests(fixture);
        staleWaylandTests(fixture);
    } catch (const std::exception& error) {
        std::cerr << "Unexpected error: " << error.what() << '\n';
        return 1;
    }
    if (failures) return 1;
    std::cout << "LMDesktop tests passed\n";
    return 0;
}
// LMAIC framework
