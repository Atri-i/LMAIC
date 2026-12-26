// LMAIC framework
#include <LMAIC/LMFile.h>

#include "LMFileReplace.h"

#include <system_error>

namespace {

constexpr std::string_view kAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

constexpr int kMaxLinks = 40;

int decodeChar(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+' || c == '-') return 62;
    if (c == '/' || c == '_') return 63;
    return -1;
}

}

namespace lmaic::file {

std::filesystem::path linkTarget(std::filesystem::path path) {
    const auto start = path;
    std::error_code error;
    for (int depth = 0; std::filesystem::is_symlink(path, error); ++depth) {
        auto next = std::filesystem::read_symlink(path, error);
        if (!error && depth == kMaxLinks) error = std::make_error_code(std::errc::too_many_symbolic_link_levels);
        if (error) throw LMFileError("LMFile: cannot follow the link " + LMFile::toUtf8(start) + ": " + error.message());
        path = path.parent_path() / next;
    }
    return path;
}

}

namespace LMFile {

std::optional<std::string> tryRead(const std::filesystem::path& path) {
    try {
        return read(path);
    } catch (const LMFileError&) {
        return std::nullopt;
    }
}

void writeAtomic(const std::filesystem::path& path, std::string_view bytes) {
    lmaic::file::replaceAtomically(path, bytes, lmaic::file::Mode::Keep);
}

std::string toUtf8(const std::filesystem::path& path) {
    const auto text = path.u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

std::filesystem::path fromUtf8(std::string_view text) {
    return std::u8string_view(reinterpret_cast<const char8_t*>(text.data()), text.size());
}

std::string toBase64(std::string_view bytes) {
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    std::size_t i = 0;
    for (; i + 2 < bytes.size(); i += 3) {
        const unsigned v = (static_cast<unsigned char>(bytes[i]) << 16) |
                           (static_cast<unsigned char>(bytes[i + 1]) << 8) |
                           static_cast<unsigned char>(bytes[i + 2]);
        out += kAlphabet[(v >> 18) & 63];
        out += kAlphabet[(v >> 12) & 63];
        out += kAlphabet[(v >> 6) & 63];
        out += kAlphabet[v & 63];
    }
    if (const auto rest = bytes.size() - i; rest > 0) {
        unsigned v = static_cast<unsigned char>(bytes[i]) << 16;
        if (rest == 2) v |= static_cast<unsigned char>(bytes[i + 1]) << 8;
        out += kAlphabet[(v >> 18) & 63];
        out += kAlphabet[(v >> 12) & 63];
        out += rest == 2 ? kAlphabet[(v >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}

std::optional<std::string> fromBase64(std::string_view text) {
    std::string out;
    out.reserve(text.size() / 4 * 3);
    unsigned buffer = 0;
    int bits = 0;
    bool padding = false;
    for (const char c : text) {
        if (c == ' ' || c == '\n' || c == '\r' || c == '\t') continue;
        if (c == '=') {
            padding = true;
            continue;
        }
        const int value = decodeChar(c);
        if (value < 0 || padding) return std::nullopt;
        buffer = (buffer << 6) | static_cast<unsigned>(value);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += static_cast<char>((buffer >> bits) & 0xFF);
        }
    }
    if (bits >= 6) return std::nullopt;
    return out;
}

}
