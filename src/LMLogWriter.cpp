// LMAIC framework
#include "LMAIC/LMLogWriter.h"

#include "LMAIC/LMLogger.h"

LMLogWriter::LMLogWriter(LMLogger& logger, LMLogLevel level, std::string_view tag)
    : mLogger(logger), mLevel(level), mTag(tag) {}

LMLogWriter::~LMLogWriter() {
    mLogger.write(mLevel, mTag, mMessage);
}
// LMAIC framework
