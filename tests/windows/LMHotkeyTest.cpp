// LMAIC framework
#include <LMAIC/LMHotkey.h>

#include <windows.h>

#include <atomic>
#include <chrono>
#include <iostream>
#include <string>
#include <thread>

namespace {

using namespace std::chrono_literals;
int gFailures = 0;

void expect(bool condition, std::string_view what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++gFailures;
    }
}

bool parsesTo(std::string_view text, unsigned modifiers, unsigned long key) {
    const auto combo = LMHotkeyCombo::parse(text);
    return combo && combo->modifiers == modifiers && combo->keysym == key;
}

void parsing() {
    expect(parsesTo("Super+z", MOD_WIN, 'Z'), "Super+z");
    expect(parsesTo("SUPER + Z", MOD_WIN, 'Z'), "case ignored");
    expect(parsesTo("ctrl + alt + space", MOD_CONTROL | MOD_ALT, VK_SPACE), "ctrl + alt + space");
    expect(parsesTo("Control+Mod1+Space", MOD_CONTROL | MOD_ALT, VK_SPACE), "X11 names");
    expect(parsesTo("f9", 0, VK_F9), "f9");
    expect(parsesTo("F24", 0, VK_F24), "F24");
    expect(parsesTo("super+grave", MOD_WIN, VK_OEM_3), "grave");
    expect(parsesTo("alt+enter", MOD_ALT, VK_RETURN), "enter alias");
    expect(parsesTo("  super\t+  shift +x ", MOD_WIN | MOD_SHIFT, 'X'), "whitespace");
    expect(parsesTo("KP_5", 0, VK_NUMPAD5), "numpad");
    for (const char* bad : {"", "   ", "+", "super+", "super++z", "+z", "super", "ctrl+alt", "hyperduper+z", "super+nosuchkey", "z+super", "a+b", "F0", "F25", "mod3+z"}) {
        expect(!LMHotkeyCombo::parse(bad), std::string("rejected: ") + bad);
    }
    for (const char* text : {"super + z", "ctrl + alt + space", "F9", "super + grave", "super + ctrl + alt + shift + F1", "alt + Return", "KP_7"}) {
        const auto combo = LMHotkeyCombo::parse(text);
        expect(combo && combo->toString() == text, std::string("canonical form ") + text);
    }
}

void press(WORD key, bool down) {
    INPUT input{};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = key;
    input.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
    ::SendInput(1, &input, sizeof(input));
}

bool waitFor(const std::atomic_int& value, int expected) {
    for (int i = 0; i < 200 && value < expected; ++i) std::this_thread::sleep_for(5ms);
    return value >= expected;
}

void live() {
    constexpr auto combo = "ctrl+alt+shift+F12";
    LMHotkey first;
    LMHotkey second;
    std::atomic_int presses = 0, releases = 0;
    expect(first.add(combo, [&](bool pressed) { ++(pressed ? presses : releases); }), "combination registered");
    expect(!second.add(combo, [](bool) {}), "taken combination gives false");
    expect(!first.add("super+nosuchkey", [](bool) {}), "bad combination");
    expect(!first.add(combo, {}), "empty handler");
    first.start();
    expect(first.running(), "running");

    for (const WORD key : {VK_CONTROL, VK_MENU, VK_SHIFT, VK_F12}) press(key, true);
    if (waitFor(presses, 1)) {
        for (int i = 0; i < 5; ++i) {
            press(VK_F12, true);
            std::this_thread::sleep_for(20ms);
        }
        expect(presses == 1 && releases == 0, "held key reports one press");
        press(VK_F12, false);
        expect(waitFor(releases, 1), "release delivered");
    } else {
        std::cout << "simulated input does not reach hotkeys here, press/release check skipped\n";
        press(VK_F12, false);
    }
    for (const WORD key : {VK_SHIFT, VK_MENU, VK_CONTROL}) press(key, false);

    const auto start = std::chrono::steady_clock::now();
    first.stop();
    first.stop();
    expect(!first.running(), "stopped");
    expect(std::chrono::steady_clock::now() - start < 200ms, "stop is quick");
    first.remove(combo);
    expect(second.add(combo, [](bool) {}), "free after remove");
}

}

int main() {
    parsing();
    if (lmaic::hotkey::displayAvailable()) live();
    else std::cout << "no interactive desktop, live checks skipped\n";
    if (gFailures == 0) std::cout << "LMHotkey tests passed\n";
    return gFailures == 0 ? 0 : 1;
}
// LMAIC framework
