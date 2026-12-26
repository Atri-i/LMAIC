// LMAIC framework
#pragma once

#include <LMAIC/LMJson.h>

#include <charconv>
#include <concepts>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <valarray>
#include <map>
#include <optional>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>

template <typename T, typename = void>
struct LMJsonConv;

template <typename T>
struct LMJsonRequiredKeys {
    static void check(const LMJson&) {}
};

template <typename T>
concept LMJsonConvertible = requires(const T& value, const LMJson& json, T& out) {
    { LMJsonConv<T>::toJson(value) } -> std::convertible_to<LMJson>;
    LMJsonConv<T>::fromJson(json, out);
};

template <typename T>
LMJson toLMJson(const T& value) {
    return LMJsonConv<T>::toJson(value);
}

template <typename T>
void fromLMJson(const LMJson& json, T& out) {
    LMJsonConv<T>::fromJson(json, out);
}

template <typename T>
T fromLMJson(const LMJson& json) {
    T out{};
    LMJsonConv<T>::fromJson(json, out);
    return out;
}

template <>
struct LMJsonConv<LMJson> {
    static LMJson toJson(const LMJson& v) { return v; }
    static void fromJson(const LMJson& j, LMJson& out) { out = j; }
};

template <>
struct LMJsonConv<bool> {
    static LMJson toJson(bool v) { return v; }
    static void fromJson(const LMJson& j, bool& out) {
        if (!j.isBool()) throw LMJsonError("expected bool");
        out = j.asBool();
    }
};

template <typename T>
struct LMJsonConv<T, std::enable_if_t<std::is_integral_v<T> && !std::is_same_v<T, bool>>> {
    static LMJson toJson(T v) { return LMJson(v); }
    static void fromJson(const LMJson& j, T& out) {
        if (!j.isNumber()) throw LMJsonError("expected number");
        if (j.isInteger()) {
            const int64_t value = j.asInt();
            if (static_cast<int64_t>(static_cast<T>(value)) != value || (std::is_unsigned_v<T> && value < 0)) {
                throw LMJsonError("number out of range");
            }
            out = static_cast<T>(value);
        } else {
            constexpr double lowest = static_cast<double>(std::numeric_limits<T>::min());
            constexpr double end = static_cast<double>(std::numeric_limits<T>::max() / 2 + 1) * 2;
            const double value = std::trunc(j.asNumber());
            const bool rounded = std::is_unsigned_v<T> && sizeof(T) == sizeof(uint64_t) && value == end;
            if (!(value >= lowest && value < end) && !rounded) throw LMJsonError("number out of range");
            out = rounded ? std::numeric_limits<T>::max() : static_cast<T>(value);
        }
    }
};

template <>
struct LMJsonConv<float> {
    static LMJson toJson(float v) {
        char buffer[32];
        const auto [end, ec] = std::to_chars(buffer, buffer + sizeof(buffer), v);
        double value = v;
        if (ec == std::errc{}) std::from_chars(buffer, end, value);
        return value;
    }
    static void fromJson(const LMJson& j, float& out) {
        if (!j.isNumber()) throw LMJsonError("expected number");
        const double value = j.asNumber();
        if (std::isfinite(value) && std::abs(value) >= 0x1.ffffffp127) throw LMJsonError("number out of range");
        out = static_cast<float>(value);
    }
};

template <typename T>
struct LMJsonConv<std::valarray<T>> {
    static LMJson toJson(const std::valarray<T>& v) {
        LMJson::Array a;
        a.reserve(v.size());
        for (const auto& e : v) a.push_back(toLMJson(e));
        return a;
    }
    static void fromJson(const LMJson& j, std::valarray<T>& out) {
        if (!j.isArray()) throw LMJsonError("expected array");
        out.resize(j.size());
        for (size_t i = 0; i < j.size(); ++i) fromLMJson(j[i], out[i]);
    }
};

template <typename T>
struct LMJsonConv<T, std::enable_if_t<std::is_floating_point_v<T> && !std::is_same_v<T, float>>> {
    static LMJson toJson(T v) { return static_cast<double>(v); }
    static void fromJson(const LMJson& j, T& out) {
        if (!j.isNumber()) throw LMJsonError("expected number");
        out = static_cast<T>(j.asNumber());
    }
};

template <>
struct LMJsonConv<std::string> {
    static LMJson toJson(const std::string& v) { return v; }
    static void fromJson(const LMJson& j, std::string& out) {
        if (!j.isString()) throw LMJsonError("expected string");
        out = j.asString();
    }
};

template <typename T>
struct LMJsonConv<std::optional<T>> {
    static LMJson toJson(const std::optional<T>& v) { return v ? toLMJson(*v) : LMJson(nullptr); }
    static void fromJson(const LMJson& j, std::optional<T>& out) {
        if (j.isNull()) {
            out.reset();
            return;
        }
        T value{};
        fromLMJson(j, value);
        out = std::move(value);
    }
};

template <typename T, typename A>
struct LMJsonConv<std::vector<T, A>> {
    static LMJson toJson(const std::vector<T, A>& v) {
        LMJson::Array a;
        a.reserve(v.size());
        for (const auto& e : v) a.push_back(toLMJson(e));
        return a;
    }
    static void fromJson(const LMJson& j, std::vector<T, A>& out) {
        if (!j.isArray()) throw LMJsonError("expected array");
        out.clear();
        out.reserve(j.size());
        for (const auto& e : j.array()) {
            T value{};
            fromLMJson(e, value);
            out.push_back(std::move(value));
        }
    }
};

namespace lmjson_detail {
template <typename Map>
LMJson mapToJson(const Map& m) {
    LMJson::Object o;
    for (const auto& [k, v] : m) o.emplace_back(std::string(k), toLMJson(v));
    return o;
}
template <typename Map>
void mapFromJson(const LMJson& j, Map& out) {
    if (!j.isObject()) throw LMJsonError("expected object");
    out.clear();
    for (const auto& [k, v] : j.object()) {
        typename Map::mapped_type value{};
        fromLMJson(v, value);
        out.emplace(typename Map::key_type(k), std::move(value));
    }
}
}   // namespace lmjson_detail

template <typename T, typename C, typename A>
struct LMJsonConv<std::map<std::string, T, C, A>> {
    static LMJson toJson(const std::map<std::string, T, C, A>& m) { return lmjson_detail::mapToJson(m); }
    static void fromJson(const LMJson& j, std::map<std::string, T, C, A>& out) { lmjson_detail::mapFromJson(j, out); }
};

template <typename T, typename H, typename E, typename A>
struct LMJsonConv<std::unordered_map<std::string, T, H, E, A>> {
    static LMJson toJson(const std::unordered_map<std::string, T, H, E, A>& m) { return lmjson_detail::mapToJson(m); }
    static void fromJson(const LMJson& j, std::unordered_map<std::string, T, H, E, A>& out) {
        lmjson_detail::mapFromJson(j, out);
    }
};

#define LMJSON_DETAIL_PARENS ()
#define LMJSON_DETAIL_EXPAND(...) LMJSON_DETAIL_EXPAND3(LMJSON_DETAIL_EXPAND3(LMJSON_DETAIL_EXPAND3(LMJSON_DETAIL_EXPAND3(__VA_ARGS__))))
#define LMJSON_DETAIL_EXPAND3(...) LMJSON_DETAIL_EXPAND2(LMJSON_DETAIL_EXPAND2(LMJSON_DETAIL_EXPAND2(LMJSON_DETAIL_EXPAND2(__VA_ARGS__))))
#define LMJSON_DETAIL_EXPAND2(...) LMJSON_DETAIL_EXPAND1(LMJSON_DETAIL_EXPAND1(LMJSON_DETAIL_EXPAND1(LMJSON_DETAIL_EXPAND1(__VA_ARGS__))))
#define LMJSON_DETAIL_EXPAND1(...) __VA_ARGS__
#define LMJSON_DETAIL_FOR_EACH(macro, ...) __VA_OPT__(LMJSON_DETAIL_EXPAND(LMJSON_DETAIL_FOR_EACH_STEP(macro, __VA_ARGS__)))
#define LMJSON_DETAIL_FOR_EACH_STEP(macro, a, ...) macro(a) __VA_OPT__(LMJSON_DETAIL_FOR_EACH_AGAIN LMJSON_DETAIL_PARENS(macro, __VA_ARGS__))
#define LMJSON_DETAIL_FOR_EACH_AGAIN() LMJSON_DETAIL_FOR_EACH_STEP

#define LMJSON_DETAIL_TO(field) lmjsonObject.emplace_back(#field, toLMJson(lmjsonValue.field));
#define LMJSON_DETAIL_FROM(field)                                                              \
    if (const auto& lmjsonField = lmjsonJson[#field]; !lmjsonField.isNull()) {                 \
        try {                                                                                  \
            fromLMJson(lmjsonField, lmjsonOut.field);                                          \
        } catch (const LMJsonError& e) {                                                       \
            throw LMJsonError(std::string(#field ": ") + e.what());                            \
        }                                                                                      \
    }

#define LMJSON_DETAIL_REQUIRE(field)                                                           \
    if (!lmjsonJson.contains(#field)) throw LMJsonError("missing required key: " #field);

#define LMJSON_REQUIRED_KEYS(Type, ...)                                                        \
    template <>                                                                                \
    struct LMJsonRequiredKeys<Type> {                                                          \
        static void check(const LMJson& lmjsonJson) {                                          \
            LMJSON_DETAIL_FOR_EACH(LMJSON_DETAIL_REQUIRE, __VA_ARGS__)                         \
        }                                                                                      \
    };

#define LMJSON_FIELDS(Type, ...)                                                               \
    template <>                                                                                \
    struct LMJsonConv<Type> {                                                                  \
        static LMJson toJson(const Type& lmjsonValue) {                                        \
            LMJson::Object lmjsonObject;                                                       \
            LMJSON_DETAIL_FOR_EACH(LMJSON_DETAIL_TO, __VA_ARGS__)                              \
            return lmjsonObject;                                                               \
        }                                                                                      \
        static void fromJson(const LMJson& lmjsonJson, Type& lmjsonOut) {                      \
            if (!lmjsonJson.isObject()) throw LMJsonError("expected object for " #Type);       \
            LMJsonRequiredKeys<Type>::check(lmjsonJson);                                       \
            LMJSON_DETAIL_FOR_EACH(LMJSON_DETAIL_FROM, __VA_ARGS__)                            \
        }                                                                                      \
    };
// LMAIC framework
