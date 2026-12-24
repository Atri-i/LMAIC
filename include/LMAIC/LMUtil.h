// LMAIC framework
#pragma once

#include <LMAIC/LMException.h>

#include <algorithm>
#include <concepts>
#include <cstring>
#include <functional>
#include <type_traits>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#define LM_PP_CAT_IMPL(a, b) a##b
#define LM_PP_CAT(a, b) LM_PP_CAT_IMPL(a, b)
#define LM_PP_STRINGIZE_IMPL(x) #x
#define LM_PP_STRINGIZE(x) LM_PP_STRINGIZE_IMPL(x)

#define LM_ASSERT(cond) if (!(cond)) throw LMException("assertion failed: " #cond)
#define LM_ASSERTX(cond, what) if (!(cond)) throw LMException("assertion failed: " #cond ": " what)
#define LM_DEFER LMDefer LM_PP_CAT(lmDeferAtLine, __LINE__) = [&]
#define LM_DO_ONCE if (static bool lmOnce = false; !lmOnce && (lmOnce = true))

template <typename T>
T& LMRequire(std::optional<T>& value, std::string_view message) {
    if (!value) throw LMException(std::string(message));
    return *value;
}

template <typename T>
const T& LMRequire(const std::optional<T>& value, std::string_view message) {
    if (!value) throw LMException(std::string(message));
    return *value;
}

template <typename T>
T LMRequire(std::optional<T>&& value, std::string_view message) {
    if (!value) throw LMException(std::string(message));
    return std::move(*value);
}

template <typename T>
T* LMRequire(T* pointer, std::string_view message) {
    if (pointer == nullptr) throw LMException(std::string(message));
    return pointer;
}

template <typename T, std::invocable F>
T LMValueOrElse(const std::optional<T>& value, F&& fallback) {
    return value ? *value : static_cast<T>(std::forward<F>(fallback)());
}

template <typename T, std::invocable F>
T LMValueOrElse(std::optional<T>&& value, F&& fallback) {
    return value ? std::move(*value) : static_cast<T>(std::forward<F>(fallback)());
}

template <std::ranges::input_range R, typename V>
bool LMContains(const R& range, const V& value) {
    return std::ranges::find(range, value) != std::ranges::end(range);
}

template <std::invocable F>
class [[nodiscard]] LMDefer {
public:
    LMDefer(F&& callback) : mCallback(std::move(callback)) {}
    LMDefer(const LMDefer&) = delete;
    LMDefer& operator=(const LMDefer&) = delete;
    ~LMDefer() noexcept(false) { mCallback(); }

private:
    F mCallback;
};

template <typename... Fs>
struct LMOverloaded : Fs... {
    using Fs::operator()...;
};

template <typename... Fs>
LMOverloaded(Fs...) -> LMOverloaded<Fs...>;

template <typename F, typename T>
concept LMFactory = std::invocable<F> && std::convertible_to<std::invoke_result_t<F>, T>;

struct LMNonCopyable {
    LMNonCopyable() = default;
    LMNonCopyable(const LMNonCopyable&) = delete;
    LMNonCopyable& operator=(const LMNonCopyable&) = delete;
};

template <typename T>
    requires std::is_trivially_copyable_v<T>
void LMZero(T& value) noexcept {
    std::memset(static_cast<void*>(&value), 0, sizeof(T));
}

template <typename T>
class LMLazy {
public:
    template <LMFactory<T> F>
    LMLazy(F&& initializer) : mInitializer(std::forward<F>(initializer)) {}

    T& get() {
        if (auto* v = std::get_if<T>(&mValue)) return *v;
        if (std::holds_alternative<Evaluating>(mValue)) throw LMException("LMLazy: evaluation loop");
        mValue = Evaluating {};
        try {
            mValue = mInitializer();
        } catch (...) {
            mValue = std::monostate {};
            throw;
        }
        return std::get<T>(mValue);
    }
    const T& get() const { return const_cast<LMLazy*>(this)->get(); }

    T& operator*() { return get(); }
    const T& operator*() const { return get(); }
    T* operator->() { return &get(); }
    const T* operator->() const { return &get(); }

    LMLazy& operator=(T&& value) {
        mValue = std::move(value);
        return *this;
    }
    LMLazy& operator=(const T& value) {
        mValue = value;
        return *this;
    }

    void reset() { mValue = std::monostate {}; }
    bool hasValue() const noexcept { return std::holds_alternative<T>(mValue); }

private:
    struct Evaluating {};
    std::variant<std::monostate, T, Evaluating> mValue;
    std::function<T()> mInitializer;
};
