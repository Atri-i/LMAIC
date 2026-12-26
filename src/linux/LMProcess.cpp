// LMAIC framework
#include "LMAIC/LMProcess.h"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <limits>
#include <system_error>
#include <thread>

extern char** environ;

namespace lmaic::process {

class Fd final {
public:
    Fd() = default;
    explicit Fd(int fd) noexcept : mFd(fd) {}
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    Fd(Fd&& other) noexcept : mFd(other.release()) {}
    Fd& operator=(Fd&& other) noexcept {
        if (this != &other) {
            reset(other.release());
        }
        return *this;
    }
    ~Fd() { reset(); }

    [[nodiscard]] int get() const noexcept { return mFd; }
    [[nodiscard]] bool valid() const noexcept { return mFd >= 0; }
    int release() noexcept {
        const int fd = mFd;
        mFd = -1;
        return fd;
    }
    void reset(int fd = -1) noexcept {
        if (mFd >= 0) {
            ::close(mFd);
        }
        mFd = fd;
    }

private:
    int mFd = -1;
};

struct Pipe {
    Fd read{};
    Fd write{};
};

[[nodiscard]] std::string errnoText(int code) {
    return std::error_code(code, std::generic_category()).message();
}

Pipe makePipe(bool parentReads) {
    int fds[2];
    if (::pipe2(fds, O_CLOEXEC) != 0) {
        throw LMProcessError("pipe failed: " + errnoText(errno));
    }
    Pipe pipe{Fd(fds[0]), Fd(fds[1])};
    const int parentEnd = parentReads ? pipe.read.get() : pipe.write.get();
    ::fcntl(parentEnd, F_SETFL, ::fcntl(parentEnd, F_GETFL) | O_NONBLOCK);
    return pipe;
}

class SpawnSetup final {
public:
    SpawnSetup() {
        posix_spawn_file_actions_init(&mActions);
        posix_spawnattr_init(&mAttr);
    }
    SpawnSetup(const SpawnSetup&) = delete;
    SpawnSetup& operator=(const SpawnSetup&) = delete;
    ~SpawnSetup() {
        posix_spawnattr_destroy(&mAttr);
        posix_spawn_file_actions_destroy(&mActions);
    }

    void prepare(short extraFlags) {
        sigset_t empty;
        sigemptyset(&empty);
        sigset_t all;
        sigfillset(&all);
        posix_spawnattr_setsigmask(&mAttr, &empty);
        posix_spawnattr_setsigdefault(&mAttr, &all);
        posix_spawnattr_setflags(&mAttr, static_cast<short>(POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF | extraFlags));
    }

    [[nodiscard]] posix_spawn_file_actions_t* actions() noexcept { return &mActions; }
    [[nodiscard]] posix_spawnattr_t* attr() noexcept { return &mAttr; }

private:
    posix_spawn_file_actions_t mActions{};
    posix_spawnattr_t mAttr{};
};

[[nodiscard]] std::vector<char*> cArgv(const std::vector<std::string>& argv) {
    std::vector<char*> result;
    result.reserve(argv.size() + 1);
    for (const auto& arg : argv) {
        result.push_back(const_cast<char*>(arg.c_str()));
    }
    result.push_back(nullptr);
    return result;
}

[[nodiscard]] std::string_view envKey(std::string_view entry) {
    return entry.substr(0, entry.find('='));
}

[[nodiscard]] std::vector<char*> mergedEnv(const std::vector<std::string>& extra) {
    std::vector<char*> result;
    for (char** entry = environ; entry && *entry; ++entry) {
        const auto key = envKey(*entry);
        bool overridden = false;
        for (const auto& add : extra) {
            if (envKey(add) == key) {
                overridden = true;
                break;
            }
        }
        if (!overridden) {
            result.push_back(*entry);
        }
    }
    for (auto add = extra.begin(); add != extra.end(); ++add) {
        const bool repeated = std::any_of(add + 1, extra.end(), [&](const auto& later) { return envKey(later) == envKey(*add); });
        if (!repeated) {
            result.push_back(const_cast<char*>(add->c_str()));
        }
    }
    result.push_back(nullptr);
    return result;
}

[[nodiscard]] Fd openPidFd(pid_t pid) noexcept {
    return Fd(static_cast<int>(::syscall(SYS_pidfd_open, pid, 0)));
}

[[nodiscard]] int decodeStatus(int status) noexcept {
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

int reap(pid_t pid, bool block) noexcept {
    int status = 0;
    while (true) {
        const pid_t done = ::waitpid(pid, &status, block ? 0 : WNOHANG);
        if (done == pid) {
            return decodeStatus(status);
        }
        if (done == 0) {
            return -2;
        }
        if (errno != EINTR) {
            return -1;
        }
    }
}

void drain(Fd& fd, std::string& into) {
    constexpr size_t limit = 1024 * 1024;
    const auto before = into.size();
    char buffer[65536];
    while (into.size() - before < limit) {
        const auto got = ::read(fd.get(), buffer, sizeof(buffer));
        if (got > 0) {
            into.append(buffer, static_cast<size_t>(got));
            continue;
        }
        if (got < 0 && errno == EINTR) {
            continue;
        }
        if (got == 0 || errno != EAGAIN) {
            fd.reset();
        }
        return;
    }
}

class SigpipeGuard final {
public:
    explicit SigpipeGuard(bool active) : mActive(active) {
        if (!mActive) {
            return;
        }
        sigset_t pending;
        sigemptyset(&pending);
        sigpending(&pending);
        mWasPending = sigismember(&pending, SIGPIPE) == 1;
        sigset_t block;
        sigemptyset(&block);
        sigaddset(&block, SIGPIPE);
        pthread_sigmask(SIG_BLOCK, &block, &mOld);
    }
    SigpipeGuard(const SigpipeGuard&) = delete;
    SigpipeGuard& operator=(const SigpipeGuard&) = delete;
    ~SigpipeGuard() {
        if (!mActive) {
            return;
        }
        if (!mWasPending) {
            sigset_t pipeOnly;
            sigemptyset(&pipeOnly);
            sigaddset(&pipeOnly, SIGPIPE);
            const timespec zero{};
            while (sigtimedwait(&pipeOnly, nullptr, &zero) == -1 && errno == EINTR) {
            }
        }
        pthread_sigmask(SIG_SETMASK, &mOld, nullptr);
    }

private:
    bool mActive = false;
    bool mWasPending = false;
    sigset_t mOld{};
};

[[nodiscard]] std::string spawnErrorText(const std::string& program, int code) {
    if (code == ENOENT) {
        return "program not found: " + program;
    }
    if (code == EACCES) {
        return "program not executable: " + program;
    }
    return "cannot start " + program + ": " + errnoText(code);
}

[[nodiscard]] bool isExecutableFile(const std::filesystem::path& path) {
    struct stat info{};
    return ::stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode) && ::access(path.c_str(), X_OK) == 0;
}

using Clock = std::chrono::steady_clock;

[[nodiscard]] Clock::time_point deadlineAfter(Clock::time_point start, std::chrono::milliseconds timeout) noexcept {
    const auto longest = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::time_point::max() - start);
    return start + std::min(timeout, longest);
}

[[nodiscard]] int pollWait(Clock::time_point until, bool hasLimit, int cap) {
    if (!hasLimit) {
        return cap;
    }
    const auto left = std::chrono::ceil<std::chrono::milliseconds>(until - Clock::now()).count();
    const int ms = static_cast<int>(std::clamp<long long>(left, 0, std::numeric_limits<int>::max()));
    return cap < 0 ? ms : std::min(ms, cap);
}

}

LMProcessResult LMProcess::run(const std::vector<std::string>& argv, const LMProcessOptions& options) {
    using namespace lmaic::process;
    if (argv.empty() || argv.front().empty()) {
        throw LMProcessError("empty argv");
    }
    if (!options.workdir.empty()) {
        std::error_code error;
        if (!std::filesystem::is_directory(options.workdir, error)) {
            throw LMProcessError("workdir not found: " + options.workdir.string());
        }
    }

    const bool feedInput = !options.input.empty();
    SigpipeGuard sigpipeGuard(feedInput);

    Pipe outPipe = makePipe(true);
    Pipe errPipe = makePipe(true);
    Pipe inPipe;
    if (feedInput) {
        inPipe = makePipe(false);
    }

    SpawnSetup setup;
    setup.prepare(POSIX_SPAWN_SETPGROUP);
    posix_spawnattr_setpgroup(setup.attr(), 0);
    if (feedInput) {
        posix_spawn_file_actions_adddup2(setup.actions(), inPipe.read.get(), STDIN_FILENO);
    } else {
        posix_spawn_file_actions_addopen(setup.actions(), STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    }
    posix_spawn_file_actions_adddup2(setup.actions(), outPipe.write.get(), STDOUT_FILENO);
    posix_spawn_file_actions_adddup2(setup.actions(), errPipe.write.get(), STDERR_FILENO);
    posix_spawn_file_actions_addclosefrom_np(setup.actions(), 3);
    if (!options.workdir.empty()) {
        posix_spawn_file_actions_addchdir_np(setup.actions(), options.workdir.c_str());
    }

    auto args = cArgv(argv);
    auto env = options.env.empty() ? std::vector<char*>{} : mergedEnv(options.env);
    pid_t pid = -1;
    const int spawnError =
        posix_spawnp(&pid, args[0], setup.actions(), setup.attr(), args.data(), env.empty() ? environ : env.data());
    if (spawnError != 0) {
        throw LMProcessError(spawnErrorText(argv.front(), spawnError));
    }
    const auto start = Clock::now();

    outPipe.write.reset();
    errPipe.write.reset();
    inPipe.read.reset();

    Fd pidFd = openPidFd(pid);
    LMProcessResult result;
    size_t written = 0;

    const bool hasLimit = options.timeout.count() > 0;
    auto deadline = deadlineAfter(start, options.timeout);
    bool termSent = false;
    bool killSent = false;
    int exitCode = -2;

    while (exitCode == -2) {
        pollfd fds[4]{};
        nfds_t count = 0;
        int outIndex = -1;
        int errIndex = -1;
        int inIndex = -1;
        int pidIndex = -1;
        if (outPipe.read.valid()) {
            outIndex = static_cast<int>(count);
            fds[count++] = {outPipe.read.get(), POLLIN, 0};
        }
        if (errPipe.read.valid()) {
            errIndex = static_cast<int>(count);
            fds[count++] = {errPipe.read.get(), POLLIN, 0};
        }
        if (inPipe.write.valid()) {
            inIndex = static_cast<int>(count);
            fds[count++] = {inPipe.write.get(), POLLOUT, 0};
        }
        if (pidFd.valid()) {
            pidIndex = static_cast<int>(count);
            fds[count++] = {pidFd.get(), POLLIN, 0};
        }

        int cap = -1;
        if (!pidFd.valid()) {
            cap = (outPipe.read.valid() || errPipe.read.valid()) ? 20 : 2;
        }
        const bool limitActive = hasLimit && !killSent;
        const int waitMs = pollWait(deadline, limitActive, cap);
        const int ready = ::poll(fds, count, waitMs);
        if (ready < 0 && errno != EINTR) {
            const int code = errno;
            ::kill(-pid, SIGKILL);
            reap(pid, true);
            throw LMProcessError("poll failed: " + errnoText(code));
        }

        if (ready > 0) {
            if (outIndex >= 0 && fds[outIndex].revents) {
                drain(outPipe.read, result.out);
            }
            if (errIndex >= 0 && fds[errIndex].revents) {
                drain(errPipe.read, result.err);
            }
            if (inIndex >= 0 && fds[inIndex].revents) {
                if (fds[inIndex].revents & (POLLERR | POLLHUP)) {
                    inPipe.write.reset();
                } else {
                    while (written < options.input.size()) {
                        const auto put = ::write(inPipe.write.get(), options.input.data() + written,
                                                 options.input.size() - written);
                        if (put > 0) {
                            written += static_cast<size_t>(put);
                        } else if (put < 0 && errno == EINTR) {
                            continue;
                        } else {
                            if (put < 0 && errno != EAGAIN) {
                                inPipe.write.reset();
                            }
                            break;
                        }
                    }
                    if (written >= options.input.size()) {
                        inPipe.write.reset();
                    }
                }
            }
        }

        const bool pidReady = pidIndex >= 0 && ready > 0 && fds[pidIndex].revents;
        if (pidReady || !pidFd.valid()) {
            exitCode = reap(pid, pidReady);
            if (exitCode != -2) {
                break;
            }
        }

        if (limitActive && Clock::now() >= deadline) {
            if (!termSent) {
                ::kill(-pid, SIGTERM);
                termSent = true;
                result.timedOut = true;
                deadline = Clock::now() + std::chrono::milliseconds(200);
            } else {
                ::kill(-pid, SIGKILL);
                killSent = true;
            }
        }
    }

    const auto drainRest = [&] {
        if (outPipe.read.valid()) {
            drain(outPipe.read, result.out);
        }
        if (errPipe.read.valid()) {
            drain(errPipe.read, result.err);
        }
    };
    while (termSent && !killSent && ::kill(-pid, 0) == 0) {
        if (Clock::now() >= deadline) {
            ::kill(-pid, SIGKILL);
            killSent = true;
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        drainRest();
    }
    drainRest();
    result.exitCode = exitCode;
    return result;
}

bool LMProcess::spawnDetached(const std::vector<std::string>& argv) {
    using namespace lmaic::process;
    if (argv.empty() || argv.front().empty()) {
        return false;
    }
    SpawnSetup setup;
    setup.prepare(POSIX_SPAWN_SETSID);
    posix_spawn_file_actions_addopen(setup.actions(), STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(setup.actions(), STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(setup.actions(), STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addclosefrom_np(setup.actions(), 3);

    auto args = cArgv(argv);
    pid_t pid = -1;
    if (posix_spawnp(&pid, args[0], setup.actions(), setup.attr(), args.data(), environ) != 0) {
        return false;
    }
    try {
        std::thread([pid] { reap(pid, true); }).detach();
    } catch (const std::system_error&) {
        reap(pid, false);
    }
    return true;
}

std::optional<std::filesystem::path> LMProcess::which(std::string_view program) {
    using namespace lmaic::process;
    if (program.empty()) {
        return std::nullopt;
    }
    if (program.find('/') != std::string_view::npos) {
        std::filesystem::path path(program);
        if (isExecutableFile(path)) {
            return path;
        }
        return std::nullopt;
    }
    const char* rawPath = std::getenv("PATH");
    std::string_view search = rawPath ? rawPath : "/usr/local/bin:/usr/bin:/bin";
    while (true) {
        const auto colon = search.find(':');
        const auto dir = search.substr(0, colon);
        std::filesystem::path candidate = dir.empty() ? std::filesystem::path(".") : std::filesystem::path(dir);
        candidate /= program;
        if (isExecutableFile(candidate)) {
            return candidate;
        }
        if (colon == std::string_view::npos) {
            break;
        }
        search.remove_prefix(colon + 1);
    }
    return std::nullopt;
}
// LMAIC framework
