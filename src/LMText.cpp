// LMAIC framework
#include "LMAIC/LMText.h"
#include "LMAIC/LMException.h"

#include "LMPlatform.h"

#ifndef _MSC_VER
#include <cxxabi.h>
#endif

#include <cstdlib>
#include <ctime>
#include <memory>
#include <typeinfo>

namespace lmaic::text {

namespace {

std::string demangledTypeName(const std::type_info& type) {
#ifndef _MSC_VER
    int status = 0;
    std::unique_ptr<char, decltype(&std::free)> demangled(
        abi::__cxa_demangle(type.name(), nullptr, nullptr, &status), &std::free);
    if (status == 0 && demangled) {
        return demangled.get();
    }
#endif
    return type.name();
}

}

void appendTimestamp(std::string& out, std::chrono::system_clock::time_point time) {
    const std::time_t seconds = std::chrono::system_clock::to_time_t(time);
    const std::tm utc = lmaic::platform::utcTime(seconds);

    char buffer[32];
    const std::size_t length = std::strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S", &utc);
    out.append(buffer, length);
}

void appendException(std::string& out, const std::exception& exception) {
    out.append("(");
    out.append(demangledTypeName(typeid(exception)));
    out.append(") ");
    out.append(exception.what());
    const auto* withCause = dynamic_cast<const LMException*>(&exception);
    std::exception_ptr next = withCause ? withCause->cause() : nullptr;
    for (int depth = 0; next && depth < 8; ++depth) {
        out.append("\nCaused by: ");
        std::exception_ptr current = std::move(next);
        next = nullptr;
        try {
            std::rethrow_exception(current);
        } catch (const std::exception& cause) {
            out.append("(").append(demangledTypeName(typeid(cause))).append(") ").append(cause.what());
            if (const auto* nested = dynamic_cast<const LMException*>(&cause)) next = nested->cause();
        } catch (...) {
            out.append("unknown exception");
        }
    }
}

}
// LMAIC framework
