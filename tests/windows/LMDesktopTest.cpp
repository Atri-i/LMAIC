// LMAIC framework
#include <LMAIC/LMDesktop.h>

#include <functional>
#include <iostream>
#include <string>

namespace {

int gFailures = 0;

void expectError(const std::function<void()>& operation, const std::string& message) {
    try {
        operation();
    } catch (const LMDesktopError&) {
        return;
    }
    std::cerr << "FAIL: " << message << '\n';
    ++gFailures;
}

}

int main() {
    expectError([] { LMDesktop::scroll(true, 0); }, "zero scroll rejected");
    expectError([] { LMDesktop::scroll(false, 31); }, "oversized scroll rejected");
    expectError([] { LMDesktop::key("--window"); }, "option-like shortcut rejected");
    expectError([] { LMDesktop::key("ctrl+c\nReturn"); }, "newline rejected");
    expectError([] { LMDesktop::key("ctrl+nosuchkey", "0x1"); }, "unknown key rejected");
    expectError([] { LMDesktop::key("ctrl+c", "0x1"); }, "wrong window gets no input");
    expectError([] { LMDesktop::typeText(""); }, "empty text rejected");
    expectError([] { LMDesktop::typeText(std::string("a\0b", 3)); }, "NUL rejected");
    expectError([] { LMDesktop::typeText(std::string(16001, 'a')); }, "oversized text rejected");
    expectError([] { LMDesktop::activateWindow("--sync"); }, "bad window id rejected");
    expectError([] { LMDesktop::activateWindow("0x1"); }, "closed window rejected");
    if (!LMDesktop::browserName("0x1").empty()) ++gFailures;
    static_cast<void>(LMDesktop::browserWindow());
    if (gFailures == 0) std::cout << "LMDesktop tests passed\n";
    return gFailures == 0 ? 0 : 1;
}
// LMAIC framework
