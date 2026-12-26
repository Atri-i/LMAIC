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
    if (read(directory / "fail") == name) return 7;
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
        for (const auto* name : {"xdotool", "xprop", "xclip", "bspc"}) {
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

}

int main(int argc, char** argv) {
    if (std::getenv("LMAIC_DESKTOP_TEST_DIR")) return mock(argc, argv);
    try {
        Fixture fixture;
        inputTests(fixture);
        browserTests(fixture);
        browserWindowTests(fixture);
        windowTests(fixture);
    } catch (const std::exception& error) {
        std::cerr << "Unexpected error: " << error.what() << '\n';
        return 1;
    }
    if (failures) return 1;
    std::cout << "LMDesktop tests passed\n";
    return 0;
}
// LMAIC framework
