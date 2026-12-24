// LMAIC framework
#pragma once

#include <chrono>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

struct LMProcessOptions {
    std::chrono::milliseconds timeout{0};
    std::string input{};
    std::vector<std::string> env{};
    std::filesystem::path workdir{};
};

struct LMProcessResult {
    int exitCode = -1;
    std::string out{};
    std::string err{};
    bool timedOut = false;

    [[nodiscard]] bool ok() const noexcept { return exitCode == 0 && !timedOut; }
};

class LMProcessError final : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class LMProcess final {
public:
    LMProcess() = delete;

    static LMProcessResult run(const std::vector<std::string>& argv, const LMProcessOptions& options = {});
    static bool spawnDetached(const std::vector<std::string>& argv);
    [[nodiscard]] static std::optional<std::filesystem::path> which(std::string_view program);
};
// LMAIC framework
