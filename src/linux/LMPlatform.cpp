// LMAIC framework
#include "../LMPlatform.h"

#include <cstdlib>
#include <fstream>
#include <system_error>

#include <dlfcn.h>
#include <pthread.h>
#include <sys/syscall.h>
#include <sys/utsname.h>
#include <unistd.h>

namespace lmaic::platform {

namespace {

std::string firstLine(const char* path, std::string_view prefix) {
    std::ifstream file(path);
    std::string line;
    while (std::getline(file, line)) {
        if (!line.starts_with(prefix)) continue;
        const auto begin = line.find_first_not_of(" \t\"", prefix.size());
        if (begin == std::string::npos) return {};
        return line.substr(begin, line.find_last_not_of(" \t\"") - begin + 1);
    }
    return {};
}

}

SystemInfo systemInfo() {
    SystemInfo info;
    info.os = firstLine("/etc/os-release", "PRETTY_NAME=");
    utsname name {};
    if (::uname(&name) == 0) {
        info.kernel = name.release;
        info.arch = name.machine;
    }
    info.cpu = firstLine("/proc/cpuinfo", "model name\t: ");
    info.cores = static_cast<unsigned>(::sysconf(_SC_NPROCESSORS_ONLN));
    std::ifstream memory("/proc/meminfo");
    std::string key, unit;
    std::uint64_t value = 0;
    while (memory >> key >> value >> unit) {
        if (key == "MemTotal:") info.memoryTotalMib = value / 1024;
        if (key == "MemAvailable:") info.memoryAvailableMib = value / 1024;
    }
    return info;
}

int threadId() noexcept { return static_cast<int>(::syscall(SYS_gettid)); }

std::string threadName() {
    char buffer[17] = {};
    if (::pthread_getname_np(::pthread_self(), buffer, sizeof(buffer)) != 0 || buffer[0] == '\0') return "?";
    return buffer;
}

void setThreadName(const std::string& name) noexcept { ::pthread_setname_np(::pthread_self(), name.c_str()); }

std::tm localTime(std::time_t time) noexcept {
    std::tm result{};
    ::localtime_r(&time, &result);
    return result;
}

std::tm utcTime(std::time_t time) noexcept {
    std::tm result{};
    ::gmtime_r(&time, &result);
    return result;
}

std::optional<std::string> environment(const char* name) {
    const char* value = std::getenv(name);
    return value ? std::optional<std::string>(value) : std::nullopt;
}

std::filesystem::path executablePath() {
    std::error_code error;
    auto path = std::filesystem::read_symlink("/proc/self/exe", error);
    return error ? std::filesystem::path{} : path;
}

std::FILE* openLogFile(const std::filesystem::path& path) noexcept { return std::fopen(path.c_str(), "we"); }

void writeStdout(std::string_view text) noexcept {
    std::fwrite(text.data(), 1, text.size(), stdout);
    std::fflush(stdout);
}

bool enableAnsiColors() noexcept { return true; }

void* openLibrary(const std::string& path, std::string& error) {
    void* library = ::dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!library) {
        const char* text = ::dlerror();
        error = text ? text : "dlopen failed";
    }
    return library;
}

void* librarySymbol(void* library, const char* name) noexcept { return ::dlsym(library, name); }

void closeLibrary(void* library) noexcept { ::dlclose(library); }

}
// LMAIC framework
