// LMAIC framework
#include "../LMWaiter.h"

#include <LMAIC/LMException.h>

#include <cerrno>
#include <cstdint>

#include <sys/eventfd.h>
#include <unistd.h>

namespace lmaic::platform {

Waiter::Waiter() : mEventFd(::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC)) {
    if (mEventFd < 0) throw LMException("LMEventLoop: eventfd failed");
}

Waiter::~Waiter() { ::close(mEventFd); }

void Waiter::wake() noexcept {
    const std::uint64_t one = 1;
    while (::write(mEventFd, &one, sizeof(one)) < 0 && errno == EINTR) {}
}

int Waiter::wait(std::span<PollEntry> entries, int timeoutMs) noexcept {
    entries[0] = {.fd = mEventFd, .events = POLLIN, .revents = 0};
    const int ready = ::poll(entries.data(), entries.size(), timeoutMs);
    if (ready < 0) return errno == EINTR ? 0 : -1;
    if (entries[0].revents & POLLIN) {
        std::uint64_t value;
        while (::read(mEventFd, &value, sizeof(value)) < 0 && errno == EINTR) {}
    }
    return ready;
}

}
// LMAIC framework
