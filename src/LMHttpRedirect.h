// LMAIC framework
#pragma once

#include "LMAIC/LMHttp.h"
#include "LMAIC/LMString.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace lmaic::http {

inline constexpr int kMaxRedirects = 30;

[[noreturn]] inline void failRedirects() {
    throw LMHttpError("Maximum (" + std::to_string(kMaxRedirects) + ") redirects followed");
}

// Adds a piece to the size of the body. limit 0: no limit.
inline void countBody(std::uint64_t& received, std::uint64_t piece, std::uint64_t limit) {
    if (limit != 0 && piece > limit - received) throw LMHttpError("the body is longer than " + std::to_string(limit) + " bytes");
    received += piece;
}

inline void checkScheme(std::string_view scheme) {
    const auto name = LMString::lower(scheme);
    if (name == "http" || name == "https") return;
    const bool clean = name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789+-.") == std::string::npos;
    throw LMHttpError("only http and https URLs are supported" + (clean ? ", not " + name : std::string()));
}

inline std::string_view schemeOf(std::string_view url) {
    const auto end = url.find("://");
    return end == std::string_view::npos || url.find_first_of("/?#") < end ? std::string_view{} : url.substr(0, end);
}

inline std::string headerName(std::string_view header) {
    const auto colon = header.find(':');
    return LMString::lower(header.substr(0, colon != std::string_view::npos ? colon : header.find(';')));
}

inline void dropBodyHeaders(std::vector<std::string>& headers) {
    std::erase_if(headers, [](const std::string& header) {
        const auto name = headerName(header);
        return name.starts_with("content-") || name == "transfer-encoding" || name == "expect";
    });
}

inline void dropPrivateHeaders(std::vector<std::string>& headers) {
    static constexpr auto harmless = std::to_array<std::string_view>({
        "accept", "accept-charset", "accept-encoding", "accept-language", "user-agent", "cache-control", "pragma", "expect",
        "content-type", "content-encoding", "content-language", "range", "if-range", "if-match", "if-none-match",
        "if-modified-since", "if-unmodified-since",
    });
    std::erase_if(headers, [](const std::string& header) {
        return header.find_first_of("\r\n") != std::string::npos || std::ranges::find(harmless, headerName(header)) == harmless.end();
    });
}

}
// LMAIC framework
