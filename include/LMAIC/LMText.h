// LMAIC framework
#pragma once

#include <chrono>
#include <concepts>
#include <exception>
#include <ostream>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>

namespace lmaic::text {

template <typename T>
concept StringLike = std::is_constructible_v<std::string_view, const T&>;

template <typename T>
concept ConvertibleToStdString = requires(const T& value) {
    { value.toStdString() } -> std::convertible_to<std::string>;
};

template <typename T>
concept WallClockDuration = std::same_as<T, std::chrono::seconds> ||
                            std::same_as<T, std::chrono::minutes> ||
                            std::same_as<T, std::chrono::hours>;

template <typename T>
concept OstreamWritable = requires(std::ostream& stream, const T& value) {
    stream << value;
};

template <typename T>
concept Exception = std::derived_from<T, std::exception>;

template <typename T>
concept Appendable = StringLike<T> || ConvertibleToStdString<T> || WallClockDuration<T> ||
                     OstreamWritable<T> || Exception<T>;

void appendTimestamp(std::string& out, std::chrono::system_clock::time_point time);
void appendException(std::string& out, const std::exception& exception);

template <Appendable T>
void append(std::string& out, const T& value) {
    if constexpr (std::is_pointer_v<T> && StringLike<T>) {
        out.append(value ? std::string_view(value) : std::string_view("(null)"));
    } else if constexpr (StringLike<T>) {
        out.append(std::string_view(value));
    } else if constexpr (ConvertibleToStdString<T>) {
        out.append(value.toStdString());
    } else if constexpr (WallClockDuration<T>) {
        appendTimestamp(out, std::chrono::system_clock::time_point(value));
    } else if constexpr (OstreamWritable<T>) {
        std::ostringstream stream;
        stream << value;
        out.append(std::move(stream).str());
    } else {
        appendException(out, value);
    }
}

}
// LMAIC framework
