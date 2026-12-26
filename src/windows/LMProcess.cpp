// LMAIC framework
#include "LMAIC/LMProcess.h"

#include "LMAIC/LMFile.h"
#include "../LMPlatform.h"
#include "LMWindows.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cwctype>
#include <memory>
#include <system_error>

namespace lmaic::process {

using windows::Handle;
using windows::narrow;
using windows::widen;
using Clock = std::chrono::steady_clock;

[[nodiscard]] Clock::time_point deadlineAfter(Clock::time_point start, std::chrono::milliseconds timeout) noexcept {
    const auto longest = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::time_point::max() - start);
    return start + std::min(timeout, longest);
}

struct Pipe {
    Handle parent{};
    Handle child{};
};

[[noreturn]] void failLast(const std::string& what) {
    const DWORD code = ::GetLastError();
    throw LMProcessError(what + ": " + windows::errorText(code));
}

Pipe makePipe(bool parentReads) {
    static std::atomic<unsigned> counter{0};
    const std::wstring name = L"\\\\.\\pipe\\lmaic-" + std::to_wstring(::GetCurrentProcessId()) + L"-" +
                              std::to_wstring(counter.fetch_add(1)) + L"-" + std::to_wstring(::GetTickCount64());
    const DWORD direction = parentReads ? PIPE_ACCESS_INBOUND : PIPE_ACCESS_OUTBOUND;
    Pipe pipe;
    pipe.parent = Handle(::CreateNamedPipeW(name.c_str(), direction | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
                                            65536, 65536, 0, nullptr));
    if (!pipe.parent) failLast("pipe failed");
    SECURITY_ATTRIBUTES inheritable{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    pipe.child = Handle(::CreateFileW(name.c_str(), parentReads ? GENERIC_WRITE | FILE_READ_ATTRIBUTES : GENERIC_READ, 0,
                                      &inheritable, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!pipe.child) failLast("pipe failed");
    return pipe;
}

Handle openNul(DWORD access) {
    SECURITY_ATTRIBUTES inheritable{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    Handle nul(::CreateFileW(L"NUL", access, FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritable, OPEN_EXISTING, 0, nullptr));
    if (!nul) failLast("cannot open NUL");
    return nul;
}

class Channel {
public:
    explicit Channel(Handle pipe) : mPipe(std::move(pipe)), mEvent(::CreateEventW(nullptr, TRUE, FALSE, nullptr)) {
        if (!mEvent) failLast("CreateEvent failed");
        mOperation.hEvent = mEvent.get();
    }
    Channel(const Channel&) = delete;
    Channel& operator=(const Channel&) = delete;
    ~Channel() {
        if (mPending) {
            ::CancelIoEx(mPipe.get(), &mOperation);
            DWORD ignored = 0;
            ::GetOverlappedResult(mPipe.get(), &mOperation, &ignored, TRUE);
        }
    }

    [[nodiscard]] bool pending() const noexcept { return mPending; }
    [[nodiscard]] HANDLE event() const noexcept { return mEvent.get(); }

protected:
    void started(BOOL ok) noexcept {
        mPending = ok || ::GetLastError() == ERROR_IO_PENDING;
        if (!mPending) mPipe.reset();
    }
    [[nodiscard]] bool collect(DWORD& count, bool block) noexcept {
        const bool ok = ::GetOverlappedResult(mPipe.get(), &mOperation, &count, block);
        mPending = false;
        return ok;
    }
    [[nodiscard]] bool signaled() const noexcept { return ::WaitForSingleObject(mEvent.get(), 0) == WAIT_OBJECT_0; }

    Handle mPipe{};
    Handle mEvent{};
    OVERLAPPED mOperation{};
    bool mPending = false;
};

class Reader final : public Channel {
public:
    Reader(Handle pipe, std::string& into) : Channel(std::move(pipe)), mInto(into) { begin(); }

    void pump() {
        while (mPending && signaled()) take(false);
    }
    void finish() {
        while (mPending) {
            if (!signaled()) ::CancelIoEx(mPipe.get(), &mOperation);
            take(true);
        }
    }

private:
    void begin() { started(::ReadFile(mPipe.get(), mBuffer->data(), static_cast<DWORD>(mBuffer->size()), nullptr, &mOperation)); }
    void take(bool block) {
        DWORD count = 0;
        if (!collect(count, block)) {
            mPipe.reset();
            return;
        }
        mInto.append(mBuffer->data(), count);
        begin();
    }

    std::string& mInto;
    std::unique_ptr<std::array<char, 65536>> mBuffer = std::make_unique<std::array<char, 65536>>();
};

class Writer final : public Channel {
public:
    Writer(Handle pipe, std::string_view text) : Channel(std::move(pipe)), mLeft(text) { begin(); }

    void pump() {
        while (mPending && signaled()) {
            DWORD count = 0;
            if (!collect(count, false)) {
                mPipe.reset();
                return;
            }
            mLeft.remove_prefix(count);
            begin();
        }
    }

private:
    void begin() {
        if (mLeft.empty()) {
            mPipe.reset();
            return;
        }
        started(::WriteFile(mPipe.get(), mLeft.data(), static_cast<DWORD>(std::min<std::size_t>(mLeft.size(), 65536)), nullptr, &mOperation));
    }

    std::string_view mLeft;
};

[[nodiscard]] bool sameIgnoringCase(std::wstring_view a, std::wstring_view b) noexcept {
    return ::CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

[[nodiscard]] std::vector<std::wstring> split(std::wstring_view text) {
    std::vector<std::wstring> parts;
    while (true) {
        const auto end = text.find(L';');
        std::wstring part(text.substr(0, end));
        std::erase(part, L'"');
        if (!part.empty()) parts.push_back(std::move(part));
        if (end == std::wstring_view::npos) return parts;
        text.remove_prefix(end + 1);
    }
}

[[nodiscard]] std::vector<std::wstring> executableExtensions() {
    auto extensions = split(widen(platform::environment("PATHEXT").value_or("")));
    if (extensions.empty()) extensions = {L".COM", L".EXE", L".BAT", L".CMD"};
    return extensions;
}

[[nodiscard]] bool isFile(const std::filesystem::path& path) noexcept {
    const DWORD attributes = ::GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

[[nodiscard]] std::optional<std::filesystem::path> withExtension(const std::filesystem::path& path,
                                                                  const std::vector<std::wstring>& extensions) {
    const auto own = path.extension().wstring();
    if (std::ranges::any_of(extensions, [&](const auto& extension) { return sameIgnoringCase(own, extension); }) && isFile(path)) return path;
    for (const auto& extension : extensions) {
        auto candidate = path;
        candidate += extension;
        if (isFile(candidate)) return candidate;
    }
    return std::nullopt;
}

[[nodiscard]] bool isExplicitPath(std::string_view program) noexcept { return program.find_first_of("/\\:") != std::string_view::npos; }

[[nodiscard]] std::filesystem::path resolve(const std::string& program, const std::filesystem::path& workdir) {
    if (!isExplicitPath(program)) {
        if (auto found = LMProcess::which(program)) return *found;
        throw LMProcessError("program not found: " + program);
    }
    auto path = LMFile::fromUtf8(program);
    if (path.is_relative() && !workdir.empty()) path = workdir / path;
    std::error_code error;
    path = std::filesystem::absolute(path, error);
    if (auto found = withExtension(path, executableExtensions())) return *found;
    throw LMProcessError((isFile(path) ? "program not executable: " : "program not found: ") + program);
}

void appendArgument(std::wstring& line, std::wstring_view argument) {
    if (!line.empty()) line += L' ';
    if (!argument.empty() && argument.find_first_of(L" \t\n\v\"") == std::wstring_view::npos) {
        line += argument;
        return;
    }
    line += L'"';
    std::size_t slashes = 0;
    for (const wchar_t character : argument) {
        if (character == L'\\') {
            ++slashes;
            continue;
        }
        line.append(character == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        slashes = 0;
        line += character;
    }
    line.append(slashes * 2, L'\\');
    line += L'"';
}

struct Command {
    std::wstring application{};
    std::wstring line{};
};

[[nodiscard]] Command batchCommand(const std::filesystem::path& script, const std::vector<std::string>& argv) {
    wchar_t system[MAX_PATH];
    if (::GetSystemDirectoryW(system, MAX_PATH) == 0) failLast("GetSystemDirectory failed");
    Command command;
    command.application = std::wstring(system) + L"\\cmd.exe";
    command.line = L"\"" + command.application + L"\" /d /v:off /s /c \"";
    const auto add = [&](const std::wstring& text) {
        if (text.find_first_of(L"\"%\r\n") != std::wstring::npos) {
            throw LMProcessError("unsafe argument for batch file: " + argv.front());
        }
        command.line += L"\"" + text + L"\" ";
    };
    add(script.wstring());
    for (std::size_t index = 1; index < argv.size(); ++index) add(widen(argv[index]));
    command.line.back() = L'"';
    return command;
}

[[nodiscard]] Command makeCommand(const std::vector<std::string>& argv, const std::filesystem::path& workdir) {
    if (std::ranges::any_of(argv, [](const auto& argument) { return argument.find('\0') != std::string::npos; })) {
        throw LMProcessError("argument contains NUL: " + argv.front());
    }
    const auto program = resolve(argv.front(), workdir);
    const auto extension = program.extension().wstring();
    if (sameIgnoringCase(extension, L".bat") || sameIgnoringCase(extension, L".cmd")) return batchCommand(program, argv);
    Command command{program.wstring(), {}};
    for (const auto& argument : argv) appendArgument(command.line, widen(argument));
    return command;
}

[[nodiscard]] std::wstring_view environmentKey(std::wstring_view entry) noexcept { return entry.substr(0, entry.find(L'=', 1)); }

[[nodiscard]] std::wstring environmentBlock(const std::vector<std::string>& extra) {
    std::vector<std::wstring> entries;
    if (wchar_t* current = ::GetEnvironmentStringsW()) {
        for (const wchar_t* entry = current; *entry; entry += std::wstring_view(entry).size() + 1) entries.emplace_back(entry);
        ::FreeEnvironmentStringsW(current);
    }
    for (const auto& add : extra) {
        auto entry = widen(add);
        std::erase_if(entries, [&](const auto& old) { return sameIgnoringCase(environmentKey(old), environmentKey(entry)); });
        entries.push_back(std::move(entry));
    }
    std::ranges::sort(entries, [](const auto& a, const auto& b) {
        const auto left = environmentKey(a), right = environmentKey(b);
        return ::CompareStringOrdinal(left.data(), static_cast<int>(left.size()), right.data(), static_cast<int>(right.size()), TRUE) == CSTR_LESS_THAN;
    });
    std::wstring block;
    for (const auto& entry : entries) block.append(entry).push_back(L'\0');
    block.push_back(L'\0');
    return block;
}

class AttributeList final {
public:
    explicit AttributeList(std::vector<HANDLE>& inherited) {
        std::ranges::sort(inherited);
        inherited.erase(std::unique(inherited.begin(), inherited.end()), inherited.end());
        SIZE_T size = 0;
        ::InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        mStorage.resize(size);
        if (!::InitializeProcThreadAttributeList(get(), 1, 0, &size)) failLast("InitializeProcThreadAttributeList failed");
        if (!::UpdateProcThreadAttribute(get(), 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited.data(),
                                         inherited.size() * sizeof(HANDLE), nullptr, nullptr)) {
            const DWORD code = ::GetLastError();
            ::DeleteProcThreadAttributeList(get());
            ::SetLastError(code);
            failLast("UpdateProcThreadAttribute failed");
        }
    }
    AttributeList(const AttributeList&) = delete;
    AttributeList& operator=(const AttributeList&) = delete;
    ~AttributeList() { ::DeleteProcThreadAttributeList(get()); }

    [[nodiscard]] LPPROC_THREAD_ATTRIBUTE_LIST get() noexcept { return reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(mStorage.data()); }

private:
    std::vector<std::byte> mStorage{};
};

struct Child {
    Handle process{};
    Handle job{};

    void kill() const noexcept {
        if (!job || !::TerminateJobObject(job.get(), 1)) ::TerminateProcess(process.get(), 1);
    }
};

[[nodiscard]] Child launch(const std::vector<std::string>& argv, const LMProcessOptions& options, HANDLE in, HANDLE out,
                           HANDLE err, bool grouped) {
    Command command = makeCommand(argv, options.workdir);
    std::vector<HANDLE> inherited{in, out, err};
    AttributeList attributes(inherited);
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = in;
    startup.StartupInfo.hStdOutput = out;
    startup.StartupInfo.hStdError = err;
    startup.lpAttributeList = attributes.get();
    std::wstring environment = options.env.empty() ? std::wstring{} : environmentBlock(options.env);
    const std::wstring workdir = options.workdir.wstring();

    Child child;
    if (grouped) child.job = Handle(::CreateJobObjectW(nullptr, nullptr));
    const DWORD flags = CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT |
                        (child.job ? CREATE_SUSPENDED : 0);
    PROCESS_INFORMATION info{};
    if (!::CreateProcessW(command.application.c_str(), command.line.data(), nullptr, nullptr, TRUE, flags,
                          environment.empty() ? nullptr : environment.data(), workdir.empty() ? nullptr : workdir.c_str(),
                          &startup.StartupInfo, &info)) {
        const DWORD code = ::GetLastError();
        if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND) throw LMProcessError("program not found: " + argv.front());
        if (code == ERROR_BAD_EXE_FORMAT || code == ERROR_ACCESS_DENIED) throw LMProcessError("program not executable: " + argv.front());
        throw LMProcessError("cannot start " + argv.front() + ": " + windows::errorText(code));
    }
    child.process = Handle(info.hProcess);
    const Handle thread(info.hThread);
    if (child.job) {
        if (!::AssignProcessToJobObject(child.job.get(), info.hProcess)) child.job.reset();
        ::ResumeThread(thread.get());
    }
    return child;
}

[[nodiscard]] int decodeExit(DWORD code) noexcept {
    return code >= 0xC0000000 && code < 0xD0000000 ? -1 : static_cast<int>(code);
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
            throw LMProcessError("workdir not found: " + LMFile::toUtf8(options.workdir));
        }
    }

    Pipe outPipe = makePipe(true);
    Pipe errPipe = makePipe(true);
    Pipe inPipe;
    if (options.input.empty()) {
        inPipe.child = openNul(GENERIC_READ);
    } else {
        inPipe = makePipe(false);
    }
    const Child child = launch(argv, options, inPipe.child.get(), outPipe.child.get(), errPipe.child.get(), true);
    const auto start = Clock::now();
    outPipe.child.reset();
    errPipe.child.reset();
    inPipe.child.reset();

    LMProcessResult result;
    try {
        Reader out(std::move(outPipe.parent), result.out);
        Reader err(std::move(errPipe.parent), result.err);
        std::optional<Writer> in;
        if (inPipe.parent) in.emplace(std::move(inPipe.parent), options.input);

        const bool hasLimit = options.timeout.count() > 0;
        const auto deadline = deadlineAfter(start, options.timeout);
        while (true) {
            HANDLE handles[4] = {child.process.get()};
            DWORD count = 1;
            if (out.pending()) handles[count++] = out.event();
            if (err.pending()) handles[count++] = err.event();
            if (in && in->pending()) handles[count++] = in->event();
            DWORD limit = INFINITE;
            if (hasLimit && !result.timedOut) {
                const auto left = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now()).count();
                limit = static_cast<DWORD>(std::clamp<long long>(left, 0, 0x7FFFFFFF));
            }
            if (::WaitForMultipleObjects(count, handles, FALSE, limit) == WAIT_FAILED) failLast("wait failed");
            out.pump();
            err.pump();
            if (in) in->pump();
            if (::WaitForSingleObject(child.process.get(), 0) == WAIT_OBJECT_0) break;
            if (hasLimit && !result.timedOut && Clock::now() >= deadline) {
                result.timedOut = true;
                child.kill();
            }
        }
        out.finish();
        err.finish();
    } catch (...) {
        child.kill();
        throw;
    }
    DWORD code = 0;
    if (!result.timedOut && ::GetExitCodeProcess(child.process.get(), &code)) result.exitCode = decodeExit(code);
    return result;
}

bool LMProcess::spawnDetached(const std::vector<std::string>& argv) {
    using namespace lmaic::process;
    if (argv.empty() || argv.front().empty()) {
        return false;
    }
    try {
        const Handle in = openNul(GENERIC_READ);
        const Handle out = openNul(GENERIC_WRITE);
        static_cast<void>(launch(argv, {}, in.get(), out.get(), out.get(), false));
        return true;
    } catch (const LMProcessError&) {
        return false;
    }
}

std::optional<std::filesystem::path> LMProcess::which(std::string_view program) {
    using namespace lmaic::process;
    if (program.empty()) {
        return std::nullopt;
    }
    const auto extensions = executableExtensions();
    const auto name = LMFile::fromUtf8(program);
    if (isExplicitPath(program)) {
        return withExtension(name, extensions);
    }
    for (const auto& directory : split(widen(lmaic::platform::environment("PATH").value_or("")))) {
        if (auto found = withExtension(std::filesystem::path(directory) / name, extensions)) {
            return found;
        }
    }
    return std::nullopt;
}
// LMAIC framework
