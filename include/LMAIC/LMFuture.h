// LMAIC framework
#pragma once

#include <LMAIC/LMEventLoop.h>
#include <LMAIC/LMException.h>
#include <LMAIC/LMLogger.h>

#include <atomic>
#include <coroutine>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

template <typename T = void>
class LMFuture;

struct LMInterrupted {};

namespace lmaic::async {

template <typename T>
using Stored = std::conditional_t<std::is_void_v<T>, std::monostate, T>;

template <typename T>
class SharedState {
public:
    bool isReady() const noexcept { return mReady.load(std::memory_order_acquire); }

    template <typename Fill>
    bool complete(Fill&& fill) {
        std::vector<std::function<void()>> callbacks;
        {
            std::lock_guard lock(mMutex);
            if (mReady.load(std::memory_order_relaxed)) return false;
            std::forward<Fill>(fill)(*this);
            mReady.store(true, std::memory_order_release);
            callbacks.swap(mCallbacks);
        }
        for (auto& callback : callbacks) run(callback);
        return true;
    }

    void onReady(std::function<void()> callback) {
        {
            std::lock_guard lock(mMutex);
            if (!mReady.load(std::memory_order_relaxed)) {
                mCallbacks.push_back(std::move(callback));
                return;
            }
        }
        run(callback);
    }

    std::optional<Stored<T>> value;
    std::exception_ptr error;

private:
    static void run(const std::function<void()>& callback) noexcept {
        try {
            callback();
        } catch (const std::exception& e) {
            try {
                LMLogger::err("LMFuture") << "callback failed: " << e;
            } catch (...) {
            }
        } catch (...) {
        }
    }

    std::mutex mMutex;
    std::atomic_bool mReady = false;
    std::vector<std::function<void()>> mCallbacks;
};

template <typename A>
auto getAwaiter(A&& awaitable) {
    if constexpr (requires { std::forward<A>(awaitable).operator co_await(); }) {
        return std::forward<A>(awaitable).operator co_await();
    } else if constexpr (requires { operator co_await(std::forward<A>(awaitable)); }) {
        return operator co_await(std::forward<A>(awaitable));
    } else {
        return std::decay_t<A>(std::forward<A>(awaitable));
    }
}

template <typename Inner, typename T>
struct InterruptibleAwaiter {
    Inner inner;
    std::weak_ptr<SharedState<T>> state;

    bool await_ready() { return inner.await_ready(); }
    template <typename Handle>
    auto await_suspend(Handle handle) {
        return inner.await_suspend(handle);
    }
    decltype(auto) await_resume() {
        if (state.expired()) throw LMInterrupted {};
        return inner.await_resume();
    }
};

template <typename T>
struct PromiseBase {
    std::shared_ptr<SharedState<T>> initial = std::make_shared<SharedState<T>>();
    std::weak_ptr<SharedState<T>> state = initial;

    LMFuture<T> get_return_object() noexcept;
    std::suspend_never initial_suspend() noexcept { return {}; }
    std::suspend_never final_suspend() noexcept { return {}; }
    void unhandled_exception() noexcept {
        if (auto s = state.lock()) s->complete([e = std::current_exception()](SharedState<T>& st) { st.error = e; });
    }

    template <typename A>
    auto await_transform(A&& awaitable) {
        using Inner = decltype(getAwaiter(std::forward<A>(awaitable)));
        return InterruptibleAwaiter<Inner, T> { getAwaiter(std::forward<A>(awaitable)), state };
    }
};

template <typename T>
struct Promise : PromiseBase<T> {
    template <typename U = T>
        requires std::convertible_to<U&&, T>
    void return_value(U&& v) {
        if (auto s = this->state.lock()) s->complete([&](SharedState<T>& st) { st.value.emplace(std::forward<U>(v)); });
    }
};

template <>
struct Promise<void> : PromiseBase<void> {
    void return_void() {
        if (auto s = state.lock()) s->complete([](SharedState<void>& st) { st.value.emplace(); });
    }
};

}

template <typename T>
class LMFuture {
public:
    using State = lmaic::async::SharedState<T>;
    using promise_type = lmaic::async::Promise<T>;
    using value_type = T;

    LMFuture() : mState(std::make_shared<State>()) {}
    explicit LMFuture(std::shared_ptr<State> state) noexcept : mState(std::move(state)) {}

    template <typename U = T>
        requires(!std::is_void_v<T> && std::convertible_to<U&&, T>)
    static LMFuture fromValue(U&& value) {
        LMFuture f;
        f.supplyValue(std::forward<U>(value));
        return f;
    }

    static LMFuture fromValue()
        requires std::is_void_v<T>
    {
        LMFuture f;
        f.supplyValue();
        return f;
    }

    static LMFuture fromException(std::exception_ptr error) {
        LMFuture f;
        f.supplyException(std::move(error));
        return f;
    }

    bool isReady() const noexcept { return mState->isReady(); }
    bool hasValue() const noexcept { return isReady() && !mState->error; }
    bool hasException() const noexcept { return isReady() && mState->error != nullptr; }

    template <typename U = T>
        requires(!std::is_void_v<T> && std::convertible_to<U&&, T>)
    bool supplyValue(U&& value) const {
        return mState->complete([&](State& s) { s.value.emplace(std::forward<U>(value)); });
    }

    bool supplyValue() const
        requires std::is_void_v<T>
    {
        return mState->complete([](State& s) { s.value.emplace(); });
    }

    bool supplyException(std::exception_ptr error = std::current_exception()) const {
        if (!error) error = std::make_exception_ptr(LMException("LMFuture: empty exception supplied"));
        return mState->complete([&](State& s) { s.error = std::move(error); });
    }

    decltype(auto) value() const {
        requireReady();
        if (mState->error) std::rethrow_exception(mState->error);
        if constexpr (std::is_void_v<T>) {
            return;
        } else {
            return static_cast<T&>(*mState->value);
        }
    }

    decltype(auto) operator*() const { return value(); }
    auto operator->() const
        requires(!std::is_void_v<T>)
    {
        return &value();
    }

    std::exception_ptr exception() const {
        requireReady();
        return mState->error;
    }

    auto take() const {
        requireReady();
        if (mState->error) std::rethrow_exception(mState->error);
        if constexpr (std::is_void_v<T>) {
            return;
        } else if constexpr (!std::is_copy_constructible_v<T>) {
            return T(std::move(*mState->value));
        } else {
            if (onlyOwner()) return T(std::move(*mState->value));
            return T(*mState->value);
        }
    }

    const LMFuture& onReady(std::function<void()> callback) const {
        mState->onReady(std::move(callback));
        return *this;
    }

    template <typename F>
    const LMFuture& onValue(F&& callback) const {
        mState->onReady([state = mState.get(), callback = std::forward<F>(callback)]() mutable {
            if (state->error) return;
            if constexpr (std::is_void_v<T>) {
                callback();
            } else {
                callback(*state->value);
            }
        });
        return *this;
    }

    template <typename F>
    const LMFuture& onError(F&& callback) const {
        mState->onReady([state = mState.get(), callback = std::forward<F>(callback)]() mutable {
            if (state->error) callback(state->error);
        });
        return *this;
    }

    const std::shared_ptr<State>& state() const noexcept { return mState; }

    struct Awaiter {
        LMFuture future;
        bool await_ready() const noexcept { return future.isReady(); }
        void await_suspend(std::coroutine_handle<> handle) {
            std::shared_ptr<LMLoopHandle> loop;
            if (auto* current = LMEventLoop::current()) loop = current->handle();
            future.mState->onReady([handle, loop = std::move(loop)] {
                if (loop) {
                    if (!loop->post([handle] { handle.resume(); })) {
                        LMLogger::err("LMFuture") << "awaiting loop is gone; coroutine dropped";
                    }
                } else {
                    handle.resume();
                }
            });
        }
        auto await_resume() { return future.take(); }
    };

private:
    bool onlyOwner() const noexcept {
        if (mState.use_count() != 1) return false;
        std::shared_ptr<State>(mState).reset();
        return true;
    }
    void requireReady() const {
        if (!mState->isReady()) throw LMException("LMFuture: value requested before the future is ready");
    }

    std::shared_ptr<State> mState;
};

template <typename T>
typename LMFuture<T>::Awaiter operator co_await(const LMFuture<T>& future) {
    return { future };
}

template <typename T>
typename LMFuture<T>::Awaiter operator co_await(LMFuture<T>&& future) {
    return { std::move(future) };
}

template <typename T>
LMFuture<T> lmaic::async::PromiseBase<T>::get_return_object() noexcept {
    return LMFuture<T>(std::move(initial));
}
