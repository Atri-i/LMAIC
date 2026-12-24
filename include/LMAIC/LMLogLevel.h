// LMAIC framework
#pragma once

#include <string_view>

enum class LMLogLevel {
    Info,
    Warn,
    Err,
    Debug,
    Trace,
};

constexpr std::string_view lmLogLevelName(LMLogLevel level) noexcept {
    switch (level) {
        case LMLogLevel::Info:  return "INFO";
        case LMLogLevel::Warn:  return "WARN";
        case LMLogLevel::Err:   return "ERR";
        case LMLogLevel::Debug: return "DEBUG";
        case LMLogLevel::Trace: return "TRACE";
    }
    return "UNKNOWN";
}
// LMAIC framework
