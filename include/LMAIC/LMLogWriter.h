// LMAIC framework
#pragma once

#include <string>
#include <string_view>

#include "LMLogLevel.h"
#include "LMText.h"

class LMLogger;

class LMLogWriter final {
public:
    LMLogWriter(LMLogger& logger, LMLogLevel level, std::string_view tag);
    ~LMLogWriter();

    LMLogWriter(const LMLogWriter&) = delete;
    LMLogWriter& operator=(const LMLogWriter&) = delete;
    LMLogWriter(LMLogWriter&&) = delete;
    LMLogWriter& operator=(LMLogWriter&&) = delete;

    template <lmaic::text::Appendable T>
    LMLogWriter& operator<<(const T& value) {
        lmaic::text::append(mMessage, value);
        return *this;
    }

private:
    LMLogger& mLogger;
    LMLogLevel mLevel;
    std::string mTag;
    std::string mMessage;
};
// LMAIC framework
