// LMAIC framework
#pragma once

#include <charconv>
#include <cstdint>
#include <format>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace LMString {

std::vector<std::string> split(std::string_view text, std::string_view separator);
std::vector<std::string> split(std::string_view text, char separator);

template <typename Range>
std::string join(const Range& parts, std::string_view separator) {
    std::string out;
    bool first = true;
    for (const auto& part : parts) {
        if (!first) out += separator;
        first = false;
        out += std::string_view(part);
    }
    return out;
}

std::string_view trimLeft(std::string_view text, char symbol = ' ');
std::string_view trimRight(std::string_view text, char symbol = ' ');
std::string_view trim(std::string_view text, char symbol = ' ');

std::string lower(std::string_view text);
std::string upper(std::string_view text);

bool contains(std::string_view text, std::string_view needle) noexcept;
bool contains(std::string_view text, char needle) noexcept;

std::string replaceAll(std::string_view text, std::string_view from, std::string_view to);
std::string& replaceAllIn(std::string& text, std::string_view from, std::string_view to);
std::string& removeAll(std::string& text, std::string_view sequence);

std::optional<std::int32_t> toInt(std::string_view text) noexcept;
std::optional<std::int64_t> toLong(std::string_view text) noexcept;
std::optional<std::uint32_t> toUInt(std::string_view text) noexcept;
std::optional<std::uint64_t> toULong(std::string_view text) noexcept;
std::optional<float> toFloat(std::string_view text) noexcept;
std::optional<double> toDouble(std::string_view text) noexcept;

template <typename T>
    requires std::is_arithmetic_v<std::decay_t<T>>
std::string number(T value) {
    if constexpr (std::is_same_v<bool, std::decay_t<T>>) {
        return value ? "true" : "false";
    } else {
        if constexpr (std::is_floating_point_v<std::decay_t<T>>) {
            char buffer[std::numeric_limits<std::decay_t<T>>::max_exponent10 + 16];
            const auto end = std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::fixed, 6).ptr;
            std::string text(buffer, end);
            if (std::is_same_v<std::decay_t<T>, long double> && text.back() >= '0' && text.back() <= '9') {
                const auto whole = text.find_last_of("0123456789", text.size() - 7) + 1;
                text.replace(whole, text.size() - 6 - whole, ".");
            }
            text.erase(text.find_last_not_of('0') + 1, std::string::npos);
            text.erase(text.find_last_not_of('.') + 1, std::string::npos);
            return text;
        } else {
            return std::to_string(value);
        }
    }
}

std::size_t utf8Length(std::string_view text) noexcept;
std::string utf8Substr(std::string_view text, std::size_t position, std::size_t count = std::string_view::npos);
std::u32string toUtf32(std::string_view text);
std::string fromUtf32(std::u32string_view text);

template <typename... Args>
std::string format(std::string_view pattern, Args&&... args) {
    return std::vformat(pattern, std::make_format_args(args...));
}

using NamedArg = std::pair<std::string_view, std::string_view>;
std::string formatNamed(std::string_view pattern, std::initializer_list<NamedArg> args);

}
