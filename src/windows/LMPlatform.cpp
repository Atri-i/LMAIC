// LMAIC framework
#include "../LMPlatform.h"

#include "LMWindows.h"

#include <fcntl.h>
#include <io.h>

#include <algorithm>
#include <vector>

namespace lmaic::windows {

std::wstring widen(std::string_view text) {
    if (text.empty()) return {};
    const int size = static_cast<int>(text.size());
    std::wstring result(static_cast<std::size_t>(::MultiByteToWideChar(CP_UTF8, 0, text.data(), size, nullptr, 0)), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, text.data(), size, result.data(), static_cast<int>(result.size()));
    return result;
}

std::string narrow(std::wstring_view text) {
    if (text.empty()) return {};
    const int size = static_cast<int>(text.size());
    std::string result(static_cast<std::size_t>(::WideCharToMultiByte(CP_UTF8, 0, text.data(), size, nullptr, 0, nullptr, nullptr)), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, text.data(), size, result.data(), static_cast<int>(result.size()), nullptr, nullptr);
    return result;
}

std::string errorText(DWORD code, const wchar_t* module) {
    wchar_t buffer[512];
    const HMODULE source = module ? ::GetModuleHandleW(module) : nullptr;
    const DWORD flags = FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS | (source ? FORMAT_MESSAGE_FROM_HMODULE : 0);
    DWORD length = ::FormatMessageW(flags, source, code, 0, buffer, static_cast<DWORD>(std::size(buffer)), nullptr);
    while (length > 0 && (buffer[length - 1] <= L' ' || buffer[length - 1] == L'.')) --length;
    const std::string number = "error " + std::to_string(code);
    return length == 0 ? number : narrow({buffer, length}) + " (" + number + ")";
}

bool initSockets() noexcept {
    static const bool ready = [] {
        WSADATA data;
        return ::WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    return ready;
}

}

namespace lmaic::platform {

namespace {

std::string registryText(const wchar_t* key, const wchar_t* value) {
    wchar_t buffer[256];
    DWORD size = sizeof(buffer);
    if (::RegGetValueW(HKEY_LOCAL_MACHINE, key, value, RRF_RT_REG_SZ, nullptr, buffer, &size) != ERROR_SUCCESS) return {};
    std::string text = windows::narrow(buffer);
    const auto begin = text.find_first_not_of(' ');
    return begin == std::string::npos ? std::string{} : text.substr(begin, text.find_last_not_of(' ') - begin + 1);
}

bool consoleMode(HANDLE output, DWORD& mode) noexcept {
    return output && output != INVALID_HANDLE_VALUE && ::GetConsoleMode(output, &mode);
}

}

SystemInfo systemInfo() {
    SystemInfo info;
    constexpr auto versionKey = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    info.os = registryText(versionKey, L"ProductName");
    const std::string build = registryText(versionKey, L"CurrentBuildNumber");
    if (!build.empty() && std::all_of(build.begin(), build.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        const auto ten = info.os.find("Windows 10");
        if (ten != std::string::npos && build.size() < 7 && std::stoi(build) >= 22000) info.os.replace(ten, 10, "Windows 11");
        info.kernel = "NT 10.0." + build;
    }
    SYSTEM_INFO system{};
    ::GetNativeSystemInfo(&system);
    info.arch = system.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64   ? "x86_64"
                : system.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64 ? "arm64"
                                                                                : "x86";
    info.cpu = registryText(L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"ProcessorNameString");
    info.cores = ::GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    if (::GlobalMemoryStatusEx(&memory)) {
        info.memoryTotalMib = memory.ullTotalPhys >> 20;
        info.memoryAvailableMib = memory.ullAvailPhys >> 20;
    }
    return info;
}

// The headers of older MinGW-w64 do not declare these two functions, and Windows before 1607 does not have them.
template <typename Function>
Function* kernelFunction(const char* name) noexcept {
    const HMODULE kernel = ::GetModuleHandleW(L"kernel32.dll");
    return kernel ? reinterpret_cast<Function*>(reinterpret_cast<void*>(::GetProcAddress(kernel, name))) : nullptr;
}

using GetDescription = HRESULT WINAPI(HANDLE, PWSTR*);
using SetDescription = HRESULT WINAPI(HANDLE, PCWSTR);

int threadId() noexcept { return static_cast<int>(::GetCurrentThreadId()); }

std::string threadName() {
    PWSTR description = nullptr;
    std::string name;
    static auto* const getDescription = kernelFunction<GetDescription>("GetThreadDescription");
    if (getDescription && SUCCEEDED(getDescription(::GetCurrentThread(), &description)) && description) {
        name = windows::narrow(description);
        ::LocalFree(description);
    }
    if (!name.empty()) return name;
    static const std::string program = windows::narrow(executablePath().stem().wstring().substr(0, 15));
    return program.empty() ? "?" : program;
}

void setThreadName(const std::string& name) noexcept {
    try {
        static auto* const setDescription = kernelFunction<SetDescription>("SetThreadDescription");
        if (setDescription) setDescription(::GetCurrentThread(), windows::widen(name).c_str());
    } catch (...) {
    }
}

std::tm localTime(std::time_t time) noexcept {
    std::tm result{};
    ::localtime_s(&result, &time);
    return result;
}

std::tm utcTime(std::time_t time) noexcept {
    std::tm result{};
    ::gmtime_s(&result, &time);
    return result;
}

std::optional<std::string> environment(const char* name) {
    const std::wstring key = windows::widen(name);
    std::wstring value(256, L'\0');
    while (true) {
        ::SetLastError(ERROR_SUCCESS);
        const DWORD length = ::GetEnvironmentVariableW(key.c_str(), value.data(), static_cast<DWORD>(value.size()));
        if (length == 0 && ::GetLastError() != ERROR_SUCCESS) return std::nullopt;
        const bool fits = length < value.size();
        value.resize(length);
        if (fits) return windows::narrow(value);
    }
}

std::filesystem::path executablePath() {
    std::wstring path(MAX_PATH, L'\0');
    while (true) {
        const DWORD length = ::GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (length == 0) return {};
        if (length < path.size()) {
            path.resize(length);
            return path;
        }
        path.resize(path.size() * 2);
    }
}

std::FILE* openLogFile(const std::filesystem::path& path) noexcept {
    const HANDLE file = ::CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return nullptr;
    const int descriptor = ::_open_osfhandle(reinterpret_cast<intptr_t>(file), _O_WRONLY | _O_BINARY);
    if (descriptor < 0) {
        ::CloseHandle(file);
        return nullptr;
    }
    std::FILE* stream = ::_fdopen(descriptor, "wb");
    if (!stream) ::_close(descriptor);
    return stream;
}

void writeStdout(std::string_view text) noexcept {
    const HANDLE output = ::GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (consoleMode(output, mode)) {
        try {
            const std::wstring wide = windows::widen(text);
            std::fflush(stdout);
            std::size_t offset = 0;
            while (offset < wide.size()) {
                const auto chunk = static_cast<DWORD>(std::min<std::size_t>(wide.size() - offset, 8192));
                DWORD written = 0;
                if (!::WriteConsoleW(output, wide.data() + offset, chunk, &written, nullptr) || written == 0) return;
                offset += written;
            }
        } catch (...) {
        }
        return;
    }
    std::fwrite(text.data(), 1, text.size(), stdout);
    std::fflush(stdout);
}

bool enableAnsiColors() noexcept {
    const HANDLE output = ::GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (!consoleMode(output, mode)) return true;
    return (mode & ENABLE_VIRTUAL_TERMINAL_PROCESSING) || ::SetConsoleMode(output, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
}

void* openLibrary(const std::string& path, std::string& error) {
    std::filesystem::path file(windows::widen(path));
    file.make_preferred();
    const DWORD flags = file.is_absolute() ? LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS
                                           : LOAD_LIBRARY_SEARCH_DEFAULT_DIRS;
    const HMODULE library = ::LoadLibraryExW(file.c_str(), nullptr, flags);
    if (!library) error = windows::errorText(::GetLastError());
    return library;
}

void* librarySymbol(void* library, const char* name) noexcept {
    return reinterpret_cast<void*>(::GetProcAddress(static_cast<HMODULE>(library), name));
}

void closeLibrary(void* library) noexcept { ::FreeLibrary(static_cast<HMODULE>(library)); }

}
// LMAIC framework
