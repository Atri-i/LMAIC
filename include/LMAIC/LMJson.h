// LMAIC framework
#pragma once

#include <LMAIC/LMException.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

class LMJsonError final : public LMException {
public:
    using LMException::LMException;
};

class LMJson final {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };
    using Array = std::vector<LMJson>;
    using Object = std::vector<std::pair<std::string, LMJson>>;

    LMJson();
    LMJson(std::nullptr_t);
    LMJson(bool value);
    LMJson(int value);
    LMJson(int64_t value);
    LMJson(double value);
    LMJson(const char* value);
    LMJson(std::string value);
    LMJson(std::string_view value);
    LMJson(Array value);
    LMJson(Object value);
    LMJson(const void*) = delete;
    LMJson(const LMJson&) = default;
    LMJson(LMJson&&) = default;
    LMJson& operator=(LMJson other) noexcept {
        mValue = std::move(other.mValue);
        return *this;
    }

    template <std::integral T>
        requires(!std::same_as<T, bool> && !std::same_as<T, int> && !std::same_as<T, int64_t>)
    LMJson(T value) {
        if constexpr (std::is_unsigned_v<T>) {
            if (static_cast<uint64_t>(value) > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
                mValue = static_cast<double>(value);
                return;
            }
        }
        mValue = static_cast<int64_t>(value);
    }

    static LMJson parse(std::string_view text);
    static std::optional<LMJson> tryParse(std::string_view text);
    static LMJson load(const std::filesystem::path& path);
    bool save(const std::filesystem::path& path, int indent = 2) const;

    [[nodiscard]] std::string dump(int indent = -1) const;

    [[nodiscard]] Type type() const noexcept;
    [[nodiscard]] bool isNull() const noexcept;
    [[nodiscard]] bool isBool() const noexcept;
    [[nodiscard]] bool isNumber() const noexcept;
    [[nodiscard]] bool isInteger() const noexcept;
    [[nodiscard]] bool isString() const noexcept;
    [[nodiscard]] bool isArray() const noexcept;
    [[nodiscard]] bool isObject() const noexcept;

    [[nodiscard]] bool asBool(bool fallback = false) const noexcept;
    [[nodiscard]] double asNumber(double fallback = 0) const noexcept;
    [[nodiscard]] int64_t asInt(int64_t fallback = 0) const noexcept;
    [[nodiscard]] std::string asString(std::string_view fallback = {}) const;

    [[nodiscard]] const LMJson& operator[](std::string_view key) const&;
    [[nodiscard]] const LMJson& operator[](size_t index) const&;
    LMJson& operator[](std::string_view key) &;
    LMJson& operator[](size_t index) &;
    void push(LMJson value);
    bool erase(std::string_view key);

    [[nodiscard]] bool contains(std::string_view key) const noexcept;
    [[nodiscard]] size_t size() const noexcept;
    [[nodiscard]] const Array& array() const noexcept;
    [[nodiscard]] const Object& object() const noexcept;

    [[nodiscard]] bool operator==(const LMJson& other) const noexcept;

private:
    std::variant<std::nullptr_t, bool, int64_t, double, std::string, Array, Object> mValue{};
};
// LMAIC framework
