// LMAIC framework
#include <LMAIC/LMLogger.h>

#include "LMTestPlatform.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

namespace {

int gFailures = 0;

void expect(bool condition, std::string_view what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++gFailures;
    }
}

std::string readFile(const std::filesystem::path& path) {
    std::ifstream file(path);
    std::stringstream content;
    content << file.rdbuf();
    return content.str();
}

std::filesystem::path temporaryLogPath(std::string_view name) {
    return std::filesystem::temp_directory_path() /
           ("lmaic_test_" + std::to_string(lmtest::processId()) + "_" + std::string(name) + ".log");
}

struct FakeString {
    std::string value;
    std::string toStdString() const { return value; }
};

struct Point {
    int x;
    int y;
};

std::ostream& operator<<(std::ostream& stream, const Point& point) {
    return stream << '(' << point.x << ", " << point.y << ')';
}

void writesTaggedLineToFile() {
    const auto path = temporaryLogPath("tagged");
    {
        LMLogger logger(path);
        logger.log(LMLogLevel::Warn, "Tag") << "value=" << 42;
    }
    const std::string content = readFile(path);
    expect(content.find("[Logger][INFO]: Log file: ") != std::string::npos, "log file header");
    expect(content.find("[Tag][WARN]: value=42\n") != std::string::npos, "tagged warn line");
    std::filesystem::remove(path);
}

void convertsEveryKindOfValue() {
    const auto path = temporaryLogPath("values");
    {
        LMLogger logger(path);
        logger.log(LMLogLevel::Info, "Values")
            << std::string("s") << ' ' << std::string_view("v") << ' ' << FakeString{"text"} << ' '
            << Point{1, 2} << ' ' << 3.5 << ' ' << std::runtime_error("boom");
        logger.log(LMLogLevel::Info, "Time") << std::chrono::seconds(0);
        const char* nothing = nullptr;
        logger.log(LMLogLevel::Info, "Null") << nothing << "!";
    }
    const std::string content = readFile(path);
    expect(content.find("[Values][INFO]: s v text (1, 2) 3.5 (std::runtime_error) boom\n") != std::string::npos,
           "value conversion");
    expect(content.find("[Null][INFO]: (null)!\n") != std::string::npos, "a null pointer is not read");
    expect(content.find("[Time][INFO]: 1970-01-01 00:00:00\n") != std::string::npos, "seconds as timestamp");
    std::filesystem::remove(path);
}

void emptyMessagePrintsTagAsMessage() {
    const auto path = temporaryLogPath("empty");
    {
        LMLogger logger(path);
        logger.log(LMLogLevel::Err, "only tag");
    }
    expect(readFile(path).find("[ERR]: only tag\n") != std::string::npos, "empty message layout");
    std::filesystem::remove(path);
}

void staticCallsGoToGlobal() {
    const auto path = temporaryLogPath("global");
    LMLogger::setLogFileForGlobal(path);
    LMLogger::info("Global") << "hello";
    expect(LMLogger::global().logFile() == path, "global log file path");
    expect(readFile(path).find("[Global][INFO]: hello\n") != std::string::npos, "static info goes to global");
    std::filesystem::remove(path);
}

void macrosRespectFlags() {
    const auto path = temporaryLogPath("macros");
    LMLogger::setLogFileForGlobal(path);
    auto& global = LMLogger::global();

    global.setTraceMode(false);
    LMLOG_TRACE("Macro") << "hidden";
    global.setTraceMode(true);
    LMLOG_TRACE("Macro") << "shown";
    global.setDebugMode(false);
    LMLOG_DEBUG("Macro") << "hidden debug";

    const std::string content = readFile(path);
    expect(content.find("hidden") == std::string::npos, "disabled levels are skipped");
    expect(content.find("[Macro][TRACE]: shown\n") != std::string::npos, "enabled trace is written");
    std::filesystem::remove(path);
}

void linesStayWholeAcrossThreads() {
    const auto path = temporaryLogPath("threads");
    constexpr int threadCount = 8;
    constexpr int linesPerThread = 200;
    {
        LMLogger logger(path);
        std::vector<std::thread> threads;
        for (int t = 0; t < threadCount; ++t) {
            threads.emplace_back([&logger, t] {
                for (int i = 0; i < linesPerThread; ++i) {
                    logger.log(LMLogLevel::Info, "Thread") << "t" << t << "-" << i << "-end";
                }
            });
        }
        for (auto& thread : threads) {
            thread.join();
        }
    }
    std::istringstream file(readFile(path));
    int wholeLines = 0;
    for (std::string line; std::getline(file, line);) {
        if (line.find("[Thread][INFO]: t") != std::string::npos && line.ends_with("-end")) {
            ++wholeLines;
        }
    }
    expect(wholeLines == threadCount * linesPerThread, "every line from every thread is whole");
    std::filesystem::remove(path);
}

struct LastWords {
    std::filesystem::path path = temporaryLogPath("exit");
    ~LastWords() {
        LMLogger::info("Exit") << "still here";
        const bool written = readFile(path).find("[Exit][INFO]: still here\n") != std::string::npos;
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
        if (written) return;
        std::cerr << "FAIL: the log works until the end of the program\n";
        std::_Exit(1);
    }
};

}

int main() {
    static const LastWords last;
    writesTaggedLineToFile();
    convertsEveryKindOfValue();
    emptyMessagePrintsTagAsMessage();
    staticCallsGoToGlobal();
    macrosRespectFlags();
    linesStayWholeAcrossThreads();
    LMLogger::setLogFileForGlobal(last.path);
    LMLogger::global().setPrefix(std::string(100, '-'));

    if (gFailures == 0) {
        std::cout << "LMAIC tests passed\n";
        return 0;
    }
    std::cerr << gFailures << " LMAIC test(s) failed\n";
    return 1;
}
// LMAIC framework
