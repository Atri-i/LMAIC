// LMAIC framework
#include <LMAIC/LMString.h>

#include <LMAIC/LMException.h>

#include <algorithm>
#include <charconv>
#include <limits>
#include <type_traits>

namespace {

template <typename T>
std::optional<T> parseInteger(std::string_view text) noexcept {
    int base = 10;
    bool negative = false;
    if (text.starts_with("0x") || text.starts_with("0X")) {
        text.remove_prefix(2);
        base = 16;
    } else if (text.starts_with('-')) {
        text.remove_prefix(1);
        negative = true;
    }
    std::uint64_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value, base);
    if (error != std::errc{} || end != text.data() + text.size()) return std::nullopt;
    auto limit = static_cast<std::uint64_t>(std::numeric_limits<T>::max());
    if (negative) limit = std::is_signed_v<T> ? limit + 1 : 0;
    if (value > limit) return std::nullopt;
    return static_cast<T>(negative ? 0 - value : value);
}

template <typename T>
std::optional<T> parseReal(std::string_view text) noexcept {
    if (text.empty()) return std::nullopt;
    const auto digits = text.substr(text.starts_with('-') ? 1 : 0);
    const auto point = digits.find('.');
    if (digits.find_first_not_of("0123456789.") != std::string_view::npos) {
        return std::nullopt;
    }
    const auto whole = digits.substr(0, point);
    const auto fraction = point == std::string_view::npos ? std::string_view{} : digits.substr(point + 1);
    if (fraction.find('.') != std::string_view::npos) return std::nullopt;
    T value = 0;
    if (whole.empty() && fraction.empty()) return std::nullopt;
    const T zero = text.starts_with('-') ? -T{0} : T{0};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value, std::chars_format::fixed);
    if (error == std::errc::result_out_of_range) {
        return whole.find_first_not_of('0') == std::string_view::npos ? std::optional<T>(zero) : std::nullopt;
    }
    if (error != std::errc{} || end != text.data() + text.size()) return std::nullopt;
    return value;
}

std::size_t sequenceLength(unsigned char lead) noexcept {
    if (lead < 0x80) return 1;
    if ((lead >> 5) == 0x6) return 2;
    if ((lead >> 4) == 0xE) return 3;
    if ((lead >> 3) == 0x1E) return 4;
    return 1;
}

}

namespace LMString {

std::vector<std::string> split(std::string_view text, std::string_view separator) {
    std::vector<std::string> parts;
    if (text.empty()) return parts;
    if (separator.empty()) {
        parts.emplace_back(text);
        return parts;
    }
    for (std::size_t start = 0;;) {
        const auto next = text.find(separator, start);
        if (next == std::string_view::npos) {
            parts.emplace_back(text.substr(start));
            break;
        }
        parts.emplace_back(text.substr(start, next - start));
        start = next + separator.size();
    }
    return parts;
}

std::vector<std::string> split(std::string_view text, char separator) {
    return split(text, std::string_view(&separator, 1));
}

std::string_view trimLeft(std::string_view text, char symbol) {
    const auto at = text.find_first_not_of(symbol);
    return at == std::string_view::npos ? std::string_view {} : text.substr(at);
}

std::string_view trimRight(std::string_view text, char symbol) {
    const auto at = text.find_last_not_of(symbol);
    return at == std::string_view::npos ? std::string_view {} : text.substr(0, at + 1);
}

std::string_view trim(std::string_view text, char symbol) {
    return trimRight(trimLeft(text, symbol), symbol);
}

std::string lower(std::string_view text) {
    std::string out(text);
    for (auto& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

std::string upper(std::string_view text) {
    std::string out(text);
    for (auto& c : out) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    return out;
}

bool contains(std::string_view text, std::string_view needle) noexcept {
    return text.find(needle) != std::string_view::npos;
}

bool contains(std::string_view text, char needle) noexcept {
    return text.find(needle) != std::string_view::npos;
}

std::string replaceAll(std::string_view text, std::string_view from, std::string_view to) {
    std::string out(text);
    replaceAllIn(out, from, to);
    return out;
}

std::string& replaceAllIn(std::string& text, std::string_view from, std::string_view to) {
    if (from.empty()) return text;
    std::string out;
    out.reserve(text.size());
    std::size_t start = 0;
    for (;;) {
        const auto next = text.find(from, start);
        if (next == std::string::npos) break;
        out.append(text, start, next - start);
        out.append(to);
        start = next + from.size();
    }
    out.append(text, start, std::string::npos);
    text = std::move(out);
    return text;
}

std::string& removeAll(std::string& text, std::string_view sequence) {
    return replaceAllIn(text, sequence, {});
}

std::optional<std::int32_t> toInt(std::string_view text) noexcept { return parseInteger<std::int32_t>(text); }
std::optional<std::int64_t> toLong(std::string_view text) noexcept { return parseInteger<std::int64_t>(text); }
std::optional<std::uint32_t> toUInt(std::string_view text) noexcept { return parseInteger<std::uint32_t>(text); }
std::optional<std::uint64_t> toULong(std::string_view text) noexcept { return parseInteger<std::uint64_t>(text); }
std::optional<float> toFloat(std::string_view text) noexcept { return parseReal<float>(text); }
std::optional<double> toDouble(std::string_view text) noexcept { return parseReal<double>(text); }

std::size_t utf8Length(std::string_view text) noexcept {
    std::size_t count = 0;
    for (const unsigned char c : text) count += (c & 0xC0) != 0x80;
    return count;
}

std::string utf8Substr(std::string_view text, std::size_t position, std::size_t count) {
    std::size_t index = 0;
    std::size_t point = 0;
    while (index < text.size() && point < position) {
        index += sequenceLength(static_cast<unsigned char>(text[index]));
        ++point;
    }
    const auto begin = std::min(index, text.size());
    std::size_t taken = 0;
    while (index < text.size() && taken < count) {
        index += sequenceLength(static_cast<unsigned char>(text[index]));
        ++taken;
    }
    return std::string(text.substr(begin, std::min(index, text.size()) - begin));
}

std::u32string toUtf32(std::string_view text) {
    std::u32string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) {
        const auto lead = static_cast<unsigned char>(text[i]);
        const auto length = sequenceLength(lead);
        const auto present = std::min(length, text.size() - i);
        char32_t point = 0;
        bool valid = true;
        switch (length) {
            case 1: point = lead; break;
            case 2: point = lead & 0x1F; break;
            case 3: point = lead & 0x0F; break;
            default: point = lead & 0x07; break;
        }
        for (std::size_t k = 1; k < present; ++k) {
            const auto c = static_cast<unsigned char>(text[i + k]);
            if ((c & 0xC0) != 0x80) {
                valid = false;
                break;
            }
            point = (point << 6) | (c & 0x3F);
        }
        if (!valid || (length == 1 && lead >= 0x80)) {
            out.push_back(U'�');
            i += 1;
            continue;
        }
        // Cut off by the end of the text, half of a surrogate pair or outside Unicode.
        if (present < length || (point >= 0xD800 && point <= 0xDFFF) || point > 0x10FFFF) {
            point = U'�';
        }
        out.push_back(point);
        i += length;
    }
    return out;
}

std::string fromUtf32(std::u32string_view text) {
    std::string out;
    out.reserve(text.size());
    for (char32_t point : text) {
        if (point > 0x10FFFF || (point >= 0xD800 && point <= 0xDFFF)) point = 0xFFFD;
        if (point < 0x80) {
            out += static_cast<char>(point);
        } else if (point < 0x800) {
            out += static_cast<char>(0xC0 | (point >> 6));
            out += static_cast<char>(0x80 | (point & 0x3F));
        } else if (point < 0x10000) {
            out += static_cast<char>(0xE0 | (point >> 12));
            out += static_cast<char>(0x80 | ((point >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (point & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (point >> 18));
            out += static_cast<char>(0x80 | ((point >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((point >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (point & 0x3F));
        }
    }
    return out;
}

std::string formatNamed(std::string_view pattern, std::initializer_list<NamedArg> args) {
    std::string out;
    out.reserve(pattern.size());
    for (std::size_t i = 0; i < pattern.size(); ++i) {
        const char c = pattern[i];
        if (c == '{') {
            if (i + 1 < pattern.size() && pattern[i + 1] == '{') {
                out += '{';
                ++i;
                continue;
            }
            const auto close = pattern.find('}', i + 1);
            if (close == std::string_view::npos) throw LMException("LMString::formatNamed: unmatched '{'");
            const auto name = pattern.substr(i + 1, close - i - 1);
            const auto found = std::find_if(args.begin(), args.end(), [&](const NamedArg& arg) { return arg.first == name; });
            if (found == args.end()) throw LMException("LMString::formatNamed: unknown argument '" + std::string(name) + "'");
            out += found->second;
            i = close;
        } else if (c == '}') {
            if (i + 1 < pattern.size() && pattern[i + 1] == '}') {
                out += '}';
                ++i;
                continue;
            }
            throw LMException("LMString::formatNamed: unmatched '}'");
        } else {
            out += c;
        }
    }
    return out;
}

}
