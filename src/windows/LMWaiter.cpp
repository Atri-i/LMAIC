// LMAIC framework
#include "../LMWaiter.h"

#include <LMAIC/LMException.h>

#include <algorithm>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

namespace lmaic::windows {
namespace {
thread_local int tPumps = 0;
thread_local int tModal = 0;
constexpr int kMaxMessages = 128;
}

MessagePump::MessagePump() noexcept { ++tPumps; }
MessagePump::~MessagePump() { --tPumps; }
ModalScope::ModalScope() noexcept { ++tModal; }
ModalScope::~ModalScope() { --tModal; }

bool MessagePump::active() noexcept { return tPumps > 0 && tModal == 0; }

void MessagePump::dispatch() noexcept {
    MSG message;
    for (int i = 0; i < kMaxMessages && ::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE); ++i) {
        if (message.message == WM_QUIT) continue;
        ::TranslateMessage(&message);
        ::DispatchMessageW(&message);
    }
}

}

namespace lmaic::platform {

Waiter::Waiter() : mEvent(::CreateEventW(nullptr, FALSE, FALSE, nullptr)) {
    if (!mEvent) throw LMException("LMEventLoop: CreateEvent failed");
    mTimer.reset(::CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS));
}

Waiter::~Waiter() {
    if (mSentinel.joinable()) {
        {
            std::lock_guard lock(mMutex);
            mStop = true;
        }
        mChanged.notify_all();
        signalSocket(mInterrupt);
        mSentinel.join();
    }
    for (const auto* target : {&mSocket, &mInterrupt}) {
        if (const SOCKET socket = target->load(); socket != INVALID_SOCKET) ::closesocket(socket);
    }
}

void Waiter::signalSocket(const std::atomic<SOCKET>& target) noexcept {
    if (const SOCKET socket = target.load(); socket != INVALID_SOCKET) {
        const char byte = 'w';
        ::send(socket, &byte, 1, 0);
    }
}

void Waiter::drainSocket(const std::atomic<SOCKET>& target) noexcept {
    char buffer[64];
    while (::recv(target.load(), buffer, sizeof(buffer), 0) > 0) {}
}

void Waiter::sentinel() noexcept {
    std::unique_lock lock(mMutex);
    while (true) {
        mChanged.wait(lock, [this] { return mStop || mPolling; });
        if (mStop) return;
        auto entries = mArmed;
        lock.unlock();
        ::WSAPoll(entries.data(), static_cast<ULONG>(entries.size()), -1);
        lock.lock();
        if (entries[0].revents != 0) drainSocket(mInterrupt);
        mPolling = false;
        ::SetEvent(mReady.get());
        mChanged.notify_all();
    }
}

void Waiter::arm(std::span<const PollEntry> entries) {
    std::unique_lock lock(mMutex);
    const auto same = [&] {
        return mArmed.size() == entries.size() && std::equal(entries.begin() + 1, entries.end(), mArmed.begin() + 1,
            [](const auto& a, const auto& b) { return a.fd == b.fd && a.events == b.events; });
    };
    if (mPolling) {
        if (same()) return;
        signalSocket(mInterrupt);
        mChanged.wait(lock, [this] { return !mPolling; });
    }
    ::ResetEvent(mReady.get());
    mArmed.assign(entries.begin(), entries.end());
    mArmed[0] = {.fd = mInterrupt.load(), .events = POLLRDNORM, .revents = 0};
    mPolling = true;
    mChanged.notify_all();
}

void Waiter::disarm() noexcept {
    std::unique_lock lock(mMutex);
    if (!mPolling) return;
    signalSocket(mInterrupt);
    mChanged.wait(lock, [this] { return !mPolling; });
}

int Waiter::waitMessages(std::span<PollEntry> entries, int timeoutMs) noexcept {
    HANDLE handles[3] = {mEvent.get()};
    DWORD count = 1;
    const bool sockets = entries.size() > 1;
    const auto watched = entries.subspan(1);
    int ready = 0;
    if (sockets) {
        if (!openSocket(mInterrupt)) return -1;
        ready = ::WSAPoll(watched.data(), static_cast<ULONG>(watched.size()), 0);
        if (ready < 0) return -1;
        if (ready > 0) timeoutMs = 0;
        if (timeoutMs != 0) {
            try {
                if (!mReady) mReady.reset(::CreateEventW(nullptr, FALSE, FALSE, nullptr));
                if (!mReady) return -1;
                if (!mSentinel.joinable()) mSentinel = std::thread([this] { sentinel(); });
                arm(entries);
            } catch (...) {
                return -1;
            }
            handles[count++] = mReady.get();
        }
    } else if (mSentinel.joinable()) {
        disarm();
    }
    DWORD limit = timeoutMs < 0 ? INFINITE : static_cast<DWORD>(timeoutMs);
    if (timeoutMs > 0 && mTimer) {
        LARGE_INTEGER due;
        due.QuadPart = -10000LL * timeoutMs;
        if (::SetWaitableTimer(mTimer.get(), &due, 0, nullptr, nullptr, FALSE)) {
            handles[count++] = mTimer.get();
            limit = INFINITE;
        }
    }
    const DWORD result = ::MsgWaitForMultipleObjectsEx(count, handles, limit, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    if (result == WAIT_FAILED) return -1;
    windows::MessagePump::dispatch();
    if (sockets) {
        ready = ::WSAPoll(watched.data(), static_cast<ULONG>(watched.size()), 0);
        if (ready < 0) return -1;
    }
    return ready + (result == WAIT_OBJECT_0 ? 1 : 0);
}

void Waiter::wake() noexcept {
    ::SetEvent(mEvent.get());
    signalSocket(mSocket);
}

bool Waiter::openSocket(std::atomic<SOCKET>& target) noexcept {
    if (target.load() != INVALID_SOCKET) return true;
    if (!windows::initSockets()) return false;
    const SOCKET socket = ::WSASocketW(AF_INET, SOCK_DGRAM, IPPROTO_UDP, nullptr, 0, WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
    if (socket == INVALID_SOCKET) return false;
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = ::htonl(INADDR_LOOPBACK);
    auto* raw = reinterpret_cast<sockaddr*>(&address);
    int length = sizeof(address);
    u_long nonBlocking = 1;
    if (::bind(socket, raw, sizeof(address)) != 0 || ::getsockname(socket, raw, &length) != 0 ||
        ::connect(socket, raw, sizeof(address)) != 0 || ::ioctlsocket(socket, FIONBIO, &nonBlocking) != 0) {
        ::closesocket(socket);
        return false;
    }
    target.store(socket);
    return true;
}

int Waiter::wait(std::span<PollEntry> entries, int timeoutMs) noexcept {
    if (windows::MessagePump::active()) return waitMessages(entries, timeoutMs);
    if (entries.size() == 1) {
        const HANDLE handles[] = {mEvent.get(), mTimer.get()};
        DWORD count = 1;
        DWORD limit = timeoutMs < 0 ? INFINITE : static_cast<DWORD>(timeoutMs);
        if (timeoutMs > 0 && mTimer) {
            LARGE_INTEGER due;
            due.QuadPart = -10000LL * timeoutMs;
            if (::SetWaitableTimer(mTimer.get(), &due, 0, nullptr, nullptr, FALSE)) {
                count = 2;
                limit = INFINITE;
            }
        }
        const DWORD result = ::WaitForMultipleObjects(count, handles, FALSE, limit);
        if (result == WAIT_FAILED) return -1;
        return result == WAIT_OBJECT_0 ? 1 : 0;
    }

    const bool opened = mSocket.load() == INVALID_SOCKET;
    if (!openSocket(mSocket)) return -1;
    if (opened && ::WaitForSingleObject(mEvent.get(), 0) == WAIT_OBJECT_0) timeoutMs = 0;
    entries[0] = {.fd = mSocket.load(), .events = POLLRDNORM, .revents = 0};
    const int ready = ::WSAPoll(entries.data(), static_cast<ULONG>(entries.size()), timeoutMs);
    if (ready < 0) return -1;
    if (entries[0].revents != 0) {
        drainSocket(mSocket);
        ::ResetEvent(mEvent.get());
    }
    return ready;
}

}
// LMAIC framework
