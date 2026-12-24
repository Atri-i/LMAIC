// LMAIC framework
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <string>
#include <string_view>
#include <utility>

namespace lmaic::windows {

[[nodiscard]] std::wstring widen(std::string_view text);
[[nodiscard]] std::string narrow(std::wstring_view text);
[[nodiscard]] std::string errorText(DWORD code, const wchar_t* module = nullptr);
[[nodiscard]] bool initSockets() noexcept;

class MessagePump final {
public:
    MessagePump() noexcept;
    ~MessagePump();
    MessagePump(const MessagePump&) = delete;
    MessagePump& operator=(const MessagePump&) = delete;

    [[nodiscard]] static bool active() noexcept;
    static void dispatch() noexcept;
};

class ModalScope final {
public:
    ModalScope() noexcept;
    ~ModalScope();
    ModalScope(const ModalScope&) = delete;
    ModalScope& operator=(const ModalScope&) = delete;
};

class Handle final {
public:
    Handle() = default;
    explicit Handle(HANDLE handle) noexcept : mHandle(handle == INVALID_HANDLE_VALUE ? nullptr : handle) {}
    Handle(Handle&& other) noexcept : mHandle(std::exchange(other.mHandle, nullptr)) {}
    Handle& operator=(Handle&& other) noexcept {
        if (this != &other) reset(std::exchange(other.mHandle, nullptr));
        return *this;
    }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { reset(); }

    [[nodiscard]] HANDLE get() const noexcept { return mHandle; }
    explicit operator bool() const noexcept { return mHandle != nullptr; }
    [[nodiscard]] HANDLE release() noexcept { return std::exchange(mHandle, nullptr); }
    void reset(HANDLE handle = nullptr) noexcept {
        if (mHandle) ::CloseHandle(mHandle);
        mHandle = handle;
    }

private:
    HANDLE mHandle = nullptr;
};

}
// LMAIC framework
