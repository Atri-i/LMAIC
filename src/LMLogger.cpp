// LMAIC framework
#include "LMAIC/LMLogger.h"

#include "LMAIC/LMFile.h"
#include "LMPlatform.h"

#include <ctime>
#include <string>

namespace {

bool environmentFlag(const char* name) {
    return lmaic::platform::environment(name).has_value();
}

bool debugEnabledByDefault() {
#ifdef NDEBUG
    return environmentFlag("LMAIC_DEBUG");
#else
    return true;
#endif
}

bool traceEnabledByDefault() {
    return environmentFlag("LMAIC_TRACE");
}

std::string currentTime() {
    const std::time_t now = std::time(nullptr);
    const std::tm local = lmaic::platform::localTime(now);

    char buffer[16];
    const std::size_t length = std::strftime(buffer, sizeof(buffer), "%H:%M:%S", &local);
    return {buffer, length};
}

std::string formatLine(LMLogLevel level, std::string_view tag, std::string_view message) {
    std::string line;
    line.reserve(32 + tag.size() + message.size());

    line += '[';
    line += currentTime();
    line += "][";
    line += lmaic::platform::threadName();
    line += "][";
    if (message.empty()) {
        line += lmLogLevelName(level);
        line += "]: ";
        line += tag;
    } else {
        line += tag;
        line += "][";
        line += lmLogLevelName(level);
        line += "]: ";
        line += message;
    }
    line += '\n';
    return line;
}

}

LMLogger::LMLogger() : mDebug(debugEnabledByDefault()), mTrace(traceEnabledByDefault()) {}

LMLogger::LMLogger(std::filesystem::path logFile) : LMLogger() {
    setLogFile(std::move(logFile));
}

LMLogger& LMLogger::global() {
    static LMLogger& logger = *new LMLogger;
    return logger;
}

void LMLogger::setLogFile(std::filesystem::path path) {
    bool opened = false;
    {
        std::lock_guard lock(mMutex);
        mLogFile.reset(lmaic::platform::openLogFile(path));
        opened = static_cast<bool>(mLogFile);
        mLogFilePath = opened ? std::optional(path) : std::nullopt;
    }

    if (opened) {
        log(LMLogLevel::Info, "Logger") << "Log file: " << LMFile::toUtf8(path);
    } else {
        log(LMLogLevel::Warn, "Logger") << "Unable to open log file: " << LMFile::toUtf8(path);
    }
}

void LMLogger::setLogFileForGlobal(std::filesystem::path path) {
    global().setLogFile(std::move(path));
}

std::optional<std::filesystem::path> LMLogger::logFile() const {
    std::lock_guard lock(mMutex);
    return mLogFilePath;
}

void LMLogger::write(LMLogLevel level, std::string_view tag, std::string_view message) noexcept {
    try {
        std::string line = formatLine(level, tag, message);

        std::lock_guard lock(mMutex);
        if (!mPrefix.empty()) line.insert(0, mPrefix);
        lmaic::platform::writeStdout(line);
        if (mLogFile) {
            writeLine(mLogFile.get(), line);
        }
    } catch (...) {
    }
}

void LMLogger::setPrefix(std::string prefix) {
    std::lock_guard lock(mMutex);
    mPrefix = std::move(prefix);
}

std::string LMLogger::prefix() const {
    std::lock_guard lock(mMutex);
    return mPrefix;
}

void LMLogger::raw(std::string_view text) noexcept {
    try {
        std::lock_guard lock(mMutex);
        lmaic::platform::writeStdout(text);
        if (mLogFile) {
            writeLine(mLogFile.get(), text);
        }
    } catch (...) {
    }
}

void LMLogger::writeLine(std::FILE* target, std::string_view line) noexcept {
    std::fwrite(line.data(), 1, line.size(), target);
    std::fflush(target);
}
// LMAIC framework
