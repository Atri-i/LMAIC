// LMAIC framework
#include <LMAIC/LMFile.h>

#include "LMTestPlatform.h"

#include <filesystem>
#include <iostream>
#include <string>

namespace {

int gFailures = 0;

void expect(bool condition, std::string_view what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++gFailures;
    }
}

}

int main() {
    namespace fs = std::filesystem;
    const auto dir = fs::temp_directory_path() / ("lmfile-test-" + std::to_string(lmtest::processId()));
    fs::create_directories(dir);
    const auto file = dir / "a.bin";

    std::string binary("a\0b\xff\n", 5);
    LMFile::write(file, binary);
    expect(LMFile::read(file) == binary, "binary round trip");

    LMFile::append(file, "tail");
    expect(LMFile::read(file) == binary + "tail", "append");

    LMFile::write(file, "short");
    expect(LMFile::read(file) == "short", "write truncates");

    LMFile::writeAtomic(file, "atomic");
    expect(LMFile::read(file) == "atomic", "atomic write");
#ifndef _WIN32
    fs::permissions(file, fs::perms::owner_read | fs::perms::owner_write | fs::perms::group_read | fs::perms::group_write);
    LMFile::writeAtomic(file, "atomic");
    expect(fs::status(file).permissions() == (fs::perms::owner_read | fs::perms::owner_write | fs::perms::group_read | fs::perms::group_write), "atomic write keeps mode");
#endif
    LMFile::writeAtomic(dir / "fresh.txt", "x");
    expect((fs::status(dir / "fresh.txt").permissions() & fs::perms::owner_write) != fs::perms::none, "atomic write new file writable");
    std::error_code linkError;
    fs::create_symlink(file, dir / "link", linkError);
    if (!linkError) {
        LMFile::writeAtomic(dir / "link", "through link");
        expect(fs::is_symlink(dir / "link"), "symlink kept");
        expect(LMFile::read(file) == "through link", "write through symlink");
        fs::create_directories(dir / "deep" / "er");
        fs::create_symlink(fs::path("..") / "target.txt", dir / "deep" / "er" / "second");
        fs::create_symlink(fs::path("deep") / "er" / "second", dir / "first");
        LMFile::writeAtomic(dir / "first", "created");
        expect(fs::is_symlink(dir / "first") && fs::is_symlink(dir / "deep" / "er" / "second"), "dangling link chain kept");
        expect(LMFile::tryRead(dir / "deep" / "target.txt") == std::optional<std::string>("created"), "dangling link target created");
        LMFile::writeAtomic(dir / "first", "again");
        expect(LMFile::tryRead(dir / "deep" / "target.txt") == std::optional<std::string>("again"), "link chain followed");
        fs::create_symlink("loop-b", dir / "loop-a");
        fs::create_symlink("loop-a", dir / "loop-b");
        bool refused = false;
        try {
            LMFile::writeAtomic(dir / "loop-a", "x");
        } catch (const LMFileError&) {
            refused = true;
        } catch (const std::exception&) {
        }
        expect(refused && fs::is_symlink(dir / "loop-a"), "link loop throws LMFileError");
    } else {
        std::cout << "symlinks unavailable, link checks skipped\n";
    }
    int leftovers = 0;
    for (const auto& entry : fs::directory_iterator(dir)) leftovers += entry.path().filename().string().starts_with("a.bin.tmp");
    expect(leftovers == 0, "no temporary file left");

    LMFile::append(dir / "new.txt", "x");
    expect(LMFile::read(dir / "new.txt") == "x", "append creates file");

    expect(!LMFile::tryRead(dir / "missing").has_value(), "tryRead missing");
    expect(!LMFile::tryRead(dir).has_value(), "tryRead directory");

    const auto cyrillic = dir / LMFile::fromUtf8("Луна 月.txt");
    LMFile::writeAtomic(cyrillic, "мяу");
    expect(LMFile::read(cyrillic) == "мяу", "unicode file name");
    expect(LMFile::toUtf8(cyrillic.filename()) == "Луна 月.txt", "path to utf-8 and back");
    std::string message;
    try {
        (void)LMFile::read(dir / LMFile::fromUtf8("нет"));
    } catch (const LMFileError& error) {
        message = error.what();
    }
    expect(message.find("нет") != std::string::npos, "error text keeps utf-8 path");

    std::string large(3 * 1024 * 1024 + 7, 'x');
    large[1000] = '\r';
    large[1001] = '\n';
    LMFile::write(file, large);
    expect(LMFile::read(file) == large, "large file round trip, no newline translation");
    bool threw = false;
    try {
        (void)LMFile::read(dir / "missing");
    } catch (const LMFileError&) {
        threw = true;
    }
    expect(threw, "read missing throws LMFileError");
    threw = false;
    try {
        LMFile::write(dir / "no" / "such" / "dir", "x");
    } catch (const LMFileError&) {
        threw = true;
    }
    expect(threw, "write into missing dir throws");

    expect(LMFile::toBase64("") == "", "base64 empty");
    expect(LMFile::toBase64("f") == "Zg==", "base64 1");
    expect(LMFile::toBase64("fo") == "Zm8=", "base64 2");
    expect(LMFile::toBase64("foo") == "Zm9v", "base64 3");
    expect(LMFile::toBase64("foobar") == "Zm9vYmFy", "base64 6");
    expect(LMFile::fromBase64("Zm9vYmFy") == std::optional<std::string>("foobar"), "unbase64");
    expect(LMFile::fromBase64("Zg==") == std::optional<std::string>("f"), "unbase64 pad 2");
    expect(LMFile::fromBase64("Zm8=") == std::optional<std::string>("fo"), "unbase64 pad 1");
    expect(LMFile::fromBase64("Zm9v\nYmFy") == std::optional<std::string>("foobar"), "unbase64 newline");
    expect(!LMFile::fromBase64("Zm9v!").has_value(), "unbase64 bad char");
    expect(!LMFile::fromBase64("Z").has_value(), "unbase64 truncated");
    std::string all;
    for (int i = 0; i < 256; ++i) all += static_cast<char>(i);
    expect(LMFile::fromBase64(LMFile::toBase64(all)) == std::optional<std::string>(all), "unbase64 all bytes");

    fs::remove_all(dir);
    if (gFailures == 0) std::cout << "LMFile: all tests passed\n";
    return gFailures == 0 ? 0 : 1;
}
