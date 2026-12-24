// LMAIC framework
#pragma once

#include <span>

#ifdef _WIN32
#include "windows/LMWindows.h"

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>
#else
#include <poll.h>
#endif

namespace lmaic::platform {

#ifdef _WIN32
using PollEntry = WSAPOLLFD;
#else
using PollEntry = pollfd;
#endif

class Waiter final {
public:
    Waiter();
    ~Waiter();
    Waiter(const Waiter&) = delete;
    Waiter& operator=(const Waiter&) = delete;

    void wake() noexcept;
    [[nodiscard]] int wait(std::span<PollEntry> entries, int timeoutMs) noexcept;

private:
#ifdef _WIN32
    [[nodiscard]] static bool openSocket(std::atomic<SOCKET>& target) noexcept;
    static void signalSocket(const std::atomic<SOCKET>& target) noexcept;
    static void drainSocket(const std::atomic<SOCKET>& target) noexcept;
    [[nodiscard]] int waitMessages(std::span<PollEntry> entries, int timeoutMs) noexcept;
    void arm(std::span<const PollEntry> entries);
    void disarm() noexcept;
    void sentinel() noexcept;

    windows::Handle mEvent{};
    windows::Handle mTimer{};
    std::atomic<SOCKET> mSocket{INVALID_SOCKET};
    std::atomic<SOCKET> mInterrupt{INVALID_SOCKET};
    windows::Handle mReady{};
    std::thread mSentinel{};
    std::mutex mMutex{};
    std::condition_variable mChanged{};
    std::vector<PollEntry> mArmed{};
    bool mPolling = false;
    bool mStop = false;
#else
    int mEventFd = -1;
#endif
};

}
// LMAIC framework
