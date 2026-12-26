// LMAIC framework
#include <LMAIC/LMBanner.h>
#include <LMAIC/LMLogger.h>

#include "LMTestPlatform.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace {

int gFailures = 0;

void expect(bool condition, std::string_view what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++gFailures;
    }
}

bool hasWord(std::string_view text, std::string_view word) {
    return (" " + std::string(text) + " ").find(" " + std::string(word) + " ") != std::string::npos;
}

std::string readFile(const std::filesystem::path& path) {
    std::ifstream file(path);
    std::stringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

}

int main() {
    const std::vector<LMBannerField> fields = {{"Core", "Test 1.0"}, {"by", "tester"}};
    const auto plain = LMBanner::render("user@host", fields, false);
    expect(plain.find("Core: Test 1.0") != std::string::npos, "field rendered");
    expect(plain.find("by: tester") != std::string::npos, "by rendered");
    expect(plain.find("user@host\n") != std::string::npos || plain.find("user@host") != std::string::npos, "title rendered");
    expect(plain.find("---------") != std::string::npos, "underline rendered");
    expect(plain.find('\x1b') == std::string::npos, "no escapes without color");
    expect(plain.find("▄▄▄█▄▄█") != std::string::npos, "logo rendered");

    std::istringstream lines(plain);
    std::string line;
    bool aligned = true;
    while (std::getline(lines, line)) {
        if (const auto at = line.find("Core:"); at != std::string::npos) {
            std::size_t width = 0;
            for (std::size_t i = 0; i < at; ++i) width += (static_cast<unsigned char>(line[i]) & 0xC0) != 0x80;
            aligned = width == 33;
        }
    }
    expect(aligned, "info column starts after logo");

    const auto colored = LMBanner::render("user@host", fields, true);
    expect(colored.find("\x1b[38;2;") != std::string::npos, "truecolor escapes");
    expect(colored.find("\x1b[0m") != std::string::npos, "reset escapes");

    expect(!LMBanner::version().empty(), "version");
    bool hasFramework = false;
    for (const auto& field : LMBanner::systemFields()) hasFramework |= field.key == "Framework";
    expect(hasFramework, "framework field");

    std::string modules;
    for (const auto& field : LMBanner::systemFields()) {
        if (field.key == "Modules") modules = field.value;
    }
    for (const char* name : {"Logger", "File", "Http", "Image", "String", "Text", "Util", "Exception", "Banner", "BootScreen"}) {
        expect(hasWord(modules, name), std::string("base module listed: ") + name);
    }
    expect(modules.ends_with(LMBanner::modules()), "optional modules listed");
#ifndef LMAIC_HAS_AUDIO
    expect(!hasWord(modules, "Audio"), "skipped Audio module not listed");
#endif
#ifndef LMAIC_HAS_HOTKEY
    expect(!hasWord(modules, "Hotkey"), "skipped Hotkey module not listed");
#endif

    const auto path = std::filesystem::temp_directory_path() / ("lmbanner-" + std::to_string(lmtest::processId()) + ".log");
    {
        LMLogger logger(path);
        logger.setPrefix("[tester]");
        logger.log(LMLogLevel::Info, "Tag") << "hello";
        logger.raw("RAW\n");
        logger.setPrefix("");
        logger.log(LMLogLevel::Info, "Tag") << "plain";
    }
    const auto content = readFile(path);
    expect(content.find("[tester][") != std::string::npos, "prefix at line start");
    expect(content.find("[Tag][INFO]: hello\n") != std::string::npos, "message intact");
    expect(content.find("\nRAW\n") != std::string::npos, "raw text without prefix");
    expect(content.find("\n[tester]RAW") == std::string::npos, "raw not prefixed");
    std::filesystem::remove(path);

    if (gFailures == 0) std::cout << "LMBanner: all tests passed\n" << LMBanner::render("demo@lmaic", LMBanner::systemFields(), LMBanner::colorWanted());
    return gFailures == 0 ? 0 : 1;
}
