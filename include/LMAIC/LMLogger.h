// LMAIC framework
#pragma once

#include <cstdio>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

#include "LMLogLevel.h"
#include "LMLogWriter.h"

class LMLogger final {
public:
    LMLogger();
    explicit LMLogger(std::filesystem::path logFile);

    LMLogger(const LMLogger&) = delete;
    LMLogger& operator=(const LMLogger&) = delete;

    static LMLogger& global();

    static LMLogWriter info(std::string_view tag)  { return {global(), LMLogLevel::Info, tag}; }
    static LMLogWriter warn(std::string_view tag)  { return {global(), LMLogLevel::Warn, tag}; }
    static LMLogWriter err(std::string_view tag)   { return {global(), LMLogLevel::Err, tag}; }
    static LMLogWriter debug(std::string_view tag) { return {global(), LMLogLevel::Debug, tag}; }
    static LMLogWriter trace(std::string_view tag) { return {global(), LMLogLevel::Trace, tag}; }

    LMLogWriter log(LMLogLevel level, std::string_view tag) { return {*this, level, tag}; }

    void setLogFile(std::filesystem::path path);
    static void setLogFileForGlobal(std::filesystem::path path);
    [[nodiscard]] std::optional<std::filesystem::path> logFile() const;

    void setPrefix(std::string prefix);
    [[nodiscard]] std::string prefix() const;
    void raw(std::string_view text) noexcept;

    void setDebugMode(bool enabled) { global().mDebug = enabled; }
    void setTraceMode(bool enabled) { global().mTrace = enabled; }
    [[nodiscard]] bool isDebug() const { return global().mDebug; }
    [[nodiscard]] bool isTrace() const { return global().mTrace; }

private:
    friend class LMLogWriter;

    struct FileCloser {
        void operator()(std::FILE* file) const noexcept { std::fclose(file); }
    };
    using FileHandle = std::unique_ptr<std::FILE, FileCloser>;

    void write(LMLogLevel level, std::string_view tag, std::string_view message) noexcept;
    void writeLine(std::FILE* target, std::string_view line) noexcept;

    mutable std::mutex mMutex;
    FileHandle mLogFile;
    std::optional<std::filesystem::path> mLogFilePath;
    std::string mPrefix;
    bool mDebug;
    bool mTrace;
};

#define LMLOG_DEBUG(tag)                   \
    if (!LMLogger::global().isDebug()) {   \
    } else                                 \
        LMLogger::debug(tag)

#define LMLOG_TRACE(tag)                   \
    if (!LMLogger::global().isTrace()) {   \
    } else                                 \
        LMLogger::trace(tag)
// LMAIC framework
