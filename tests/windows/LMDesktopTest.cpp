// LMAIC framework
#include <LMAIC/LMDesktop.h>

#include <functional>
#include <iostream>
#include <string>

namespace {

int gFailures = 0;

void expectError(const std::function<void()>& operation, const std::string& message, const std::string& text = {}) {
    std::string caught = "no error";
    try {
        operation();
    } catch (const LMDesktopError& error) {
        caught = error.what();
        if (text.empty() || caught == text) return;
    }
    std::cerr << "FAIL: " << message << ": " << caught << '\n';
    ++gFailures;
}

}

int main() {
    expectError([] { LMDesktop::scroll(true, 0); }, "zero scroll rejected", "the number of steps must be from 1 to 30");
    expectError([] { LMDesktop::scroll(false, 31); }, "oversized scroll rejected", "the number of steps must be from 1 to 30");
    expectError([] { LMDesktop::key("--window"); }, "option-like shortcut rejected", "invalid key combination");
    expectError([] { LMDesktop::key("ctrl+c\nReturn"); }, "newline rejected", "invalid key combination");
    expectError([] { LMDesktop::key("ctrl+nosuchkey", "0x1"); }, "unknown key rejected", "unknown key: nosuchkey");
    expectError([] { LMDesktop::key("ctrl+c", "0x1"); }, "wrong window gets no input");
    expectError([] { LMDesktop::typeText(""); }, "empty text rejected", "the text must have 1 to 16000 bytes and no NUL");
    expectError([] { LMDesktop::typeText(std::string("a\0b", 3)); }, "NUL rejected", "the text must have 1 to 16000 bytes and no NUL");
    expectError([] { LMDesktop::typeText(std::string(16001, 'a')); }, "oversized text rejected", "the text must have 1 to 16000 bytes and no NUL");
    expectError([] { LMDesktop::activateWindow("--sync"); }, "bad window id rejected", "invalid window id");
    expectError([] { LMDesktop::activateWindow("0x1"); }, "closed window rejected", "the window is closed");
    if (!LMDesktop::browserName("0x1").empty()) ++gFailures;
    static_cast<void>(LMDesktop::browserWindow());
    if (gFailures == 0) std::cout << "LMDesktop tests passed\n";
    return gFailures == 0 ? 0 : 1;
}
// LMAIC framework
