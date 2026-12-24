// LMAIC framework
#pragma once

#include <cstdint>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace lmaic::platform {

struct SystemInfo {
    std::string os{};
    std::string kernel{};
    std::string arch{};
    std::string cpu{};
    unsigned cores = 0;
    std::uint64_t memoryTotalMib = 0;
    std::uint64_t memoryAvailableMib = 0;
};

[[nodiscard]] SystemInfo systemInfo();

[[nodiscard]] int threadId() noexcept;
[[nodiscard]] std::string threadName();
void setThreadName(const std::string& name) noexcept;

[[nodiscard]] std::tm localTime(std::time_t time) noexcept;
[[nodiscard]] std::tm utcTime(std::time_t time) noexcept;

[[nodiscard]] std::optional<std::string> environment(const char* name);
[[nodiscard]] std::filesystem::path executablePath();

[[nodiscard]] std::FILE* openLogFile(const std::filesystem::path& path) noexcept;
void writeStdout(std::string_view text) noexcept;
[[nodiscard]] bool enableAnsiColors() noexcept;

[[nodiscard]] void* openLibrary(const std::string& path, std::string& error);
[[nodiscard]] void* librarySymbol(void* library, const char* name) noexcept;
void closeLibrary(void* library) noexcept;

}
// LMAIC framework
