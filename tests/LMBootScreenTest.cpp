// LMAIC framework
#include <LMAIC/LMBootScreen.h>

#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>

namespace {

int gFailures = 0;

void expect(bool condition, std::string_view what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++gFailures;
    }
}

std::size_t length(std::string_view s) {
    std::size_t n = 0;
    for (const unsigned char c : s) n += (c & 0xC0) != 0x80;
    return n;
}

std::size_t count(std::string_view text, std::string_view what) {
    std::size_t n = 0;
    for (auto at = text.find(what); at != std::string_view::npos; at = text.find(what, at + what.size())) ++n;
    return n;
}

LMBootFrame sample(LMBootState state, double link) {
    LMBootFrame frame;
    for (std::size_t i = 0; i < LMBootScreen::kMaxFramework; ++i) frame.framework.push_back({"Модуль", "", state, link});
    for (std::size_t i = 0; i < LMBootScreen::kMaxModules; ++i) {
        frame.modules.push_back({"Модуль " + std::to_string(i + 1), "деталь", state, link});
    }
    frame.bus = link;
    frame.label = "LMAIC";
    frame.status = "status";
    return frame;
}

}

int main() {
    for (const auto state : {LMBootState::Waiting, LMBootState::Ready, LMBootState::Off, LMBootState::Failed}) {
        for (const double link : {-1.0, 0.0, 0.1, 0.5, 0.99, 1.0, 5.0}) {
            auto frame = sample(state, link);
            for (auto& module : frame.modules) module.detail = std::string(200, 'x');
            frame.modules[3].title = std::string(200, 'y');
            frame.framework[2].title = std::string(200, 'z');
            frame.time = link * 3 + 3;
            std::istringstream lines(LMBootScreen::render(frame, false));
            std::string line;
            std::size_t rows = 0;
            bool fits = true;
            while (std::getline(lines, line)) {
                ++rows;
                fits = fits && length(line) <= LMBootScreen::kWidth;
            }
            expect(rows == LMBootScreen::kHeight, "constant height");
            expect(fits, "never wider than kWidth");
        }
    }

    const auto waiting = LMBootScreen::render(sample(LMBootState::Waiting, 0), false);
    expect(count(waiting, "○") == 18, "all leds are empty before the start");
    expect(waiting.find("деталь") == std::string::npos, "no details before the start");
    expect(waiting.find('\x1b') == std::string::npos, "no escapes without color");

    const auto ready = LMBootScreen::render(sample(LMBootState::Ready, 1), false);
    expect(count(ready, "●") == 18, "all leds are lit");
    expect(count(ready, "деталь") == 12, "all details are shown");
    expect(count(ready, "┫") == 10 && count(ready, "┣") == 10, "side wires and the bus reach the chips");
    expect(count(ready, "┻") == 3 && count(ready, "┳") == 3, "corner wires reach the chip");
    expect(count(ready, "╌") == 0 && count(ready, "┆") == 0, "no dotted wires left");

    auto half = sample(LMBootState::Ready, 0);
    for (auto& module : half.framework) module.link = 1;
    const auto framework = LMBootScreen::render(half, false);
    expect(count(framework, "●") == 6 && count(framework, "┣") == 0, "the framework comes up before the bus");
    half.bus = 1;
    expect(count(LMBootScreen::render(half, false), "┣") == 4, "the bus reaches the core before its modules");

    const auto off = LMBootScreen::render(sample(LMBootState::Off, 1), false);
    expect(count(off, "●") == 0 && count(off, "┻") == 0, "a switched off module is not connected");
    const auto failed = LMBootScreen::render(sample(LMBootState::Failed, 1), false);
    expect(count(failed, "×") == 18 && count(failed, "┻") == 0, "a failed module is marked and not connected");

    expect(LMBootScreen::render(sample(LMBootState::Ready, 1), true).find("\x1b[38;2;") != std::string::npos, "truecolor");
    auto many = sample(LMBootState::Ready, 1);
    many.modules.resize(40);
    many.framework.resize(40);
    expect(!LMBootScreen::render(many, false).empty(), "extra modules are ignored");
    expect(!LMBootScreen::render({}, false).empty(), "empty frame");
    for (const double strange : {1.7e9, 1e300, -5.0, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
        auto frame = sample(LMBootState::Ready, strange);
        frame.bus = strange;
        frame.time = strange;
        expect(!LMBootScreen::render(frame, true).empty(), "strange numbers are safe");
    }
    auto today = sample(LMBootState::Ready, 1);
    today.time = 1.7e9;
    auto start = today;
    start.time = 0;
    expect(count(LMBootScreen::render(today, true), "38;2;255;255;255m") > 0 && LMBootScreen::render(today, false) == LMBootScreen::render(start, false),
           "time may count from 1970");
    expect(LMBootScreen::renderLine({"Модули", "28", LMBootState::Ready, 1}, false) == "● Модули: 28", "list line");

    if (gFailures == 0) std::cout << "LMBootScreen: all tests passed\n" << ready << framework;
    return gFailures == 0 ? 0 : 1;
}
