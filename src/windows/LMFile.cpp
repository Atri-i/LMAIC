// LMAIC framework
#include <LMAIC/LMFile.h>

#include "../LMFileReplace.h"
#include "LMWindows.h"

#include <algorithm>
#include <atomic>

namespace {

using lmaic::windows::Handle;

constexpr DWORD kShareAll = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
constexpr std::size_t kChunk = std::size_t{1} << 26;

std::string describe(std::string_view what, const std::filesystem::path& path, DWORD code) {
    return "LMFile: " + std::string(what) + " " + LMFile::toUtf8(path) + ": " + lmaic::windows::errorText(code);
}

[[noreturn]] void fail(std::string_view what, const std::filesystem::path& path, DWORD code) {
    throw LMFileError(describe(what, path, code));
}

bool writeAll(HANDLE file, std::string_view bytes) noexcept {
    while (!bytes.empty()) {
        DWORD written = 0;
        if (!::WriteFile(file, bytes.data(), static_cast<DWORD>(std::min(bytes.size(), kChunk)), &written, nullptr)) return false;
        bytes.remove_prefix(written);
    }
    return true;
}

void writeWith(const std::filesystem::path& path, std::string_view bytes, DWORD access, DWORD creation, std::string_view what) {
    const Handle file(::CreateFileW(path.c_str(), access, kShareAll, nullptr, creation, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file) fail("cannot open", path, ::GetLastError());
    if (!writeAll(file.get(), bytes)) fail(what, path, ::GetLastError());
}

bool busy(DWORD code) noexcept {
    return code == ERROR_ACCESS_DENIED || code == ERROR_SHARING_VIOLATION || code == ERROR_LOCK_VIOLATION;
}

}

namespace LMFile {

std::string read(const std::filesystem::path& path) {
    const Handle file(::CreateFileW(path.c_str(), GENERIC_READ, kShareAll, nullptr, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (!file) fail("cannot open", path, ::GetLastError());
    LARGE_INTEGER size{};
    std::string bytes;
    std::size_t used = 0;
    bytes.resize(::GetFileSizeEx(file.get(), &size) && size.QuadPart > 0 ? static_cast<std::size_t>(size.QuadPart) + 1 : 4096);
    while (true) {
        if (used == bytes.size()) bytes.resize(bytes.size() * 2);
        DWORD got = 0;
        if (!::ReadFile(file.get(), bytes.data() + used, static_cast<DWORD>(std::min(bytes.size() - used, kChunk)), &got, nullptr)) {
            const DWORD code = ::GetLastError();
            if (code == ERROR_BROKEN_PIPE) break;
            fail("cannot read", path, code);
        }
        if (got == 0) break;
        used += got;
    }
    bytes.resize(used);
    return bytes;
}

void write(const std::filesystem::path& path, std::string_view bytes) {
    writeWith(path, bytes, GENERIC_WRITE, CREATE_ALWAYS, "cannot write");
}

void append(const std::filesystem::path& path, std::string_view bytes) {
    writeWith(path, bytes, FILE_APPEND_DATA | SYNCHRONIZE, OPEN_ALWAYS, "cannot append to");
}

}

namespace lmaic::file {

bool mayWrite(const std::filesystem::path& path) {
    for (int attempt = 0;; ++attempt) {
        const Handle file(::CreateFileW(path.c_str(), GENERIC_WRITE, kShareAll, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (file || ::GetLastError() != ERROR_ACCESS_DENIED) return true;
        const DWORD attributes = ::GetFileAttributesW(path.c_str());
        const bool readOnly = attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY) != 0;
        if (readOnly || attempt == 40) return false;
        ::Sleep(attempt < 10 ? 1 : 10);
    }
}

void replaceAtomically(const std::filesystem::path& link, std::string_view bytes, Mode) {
    const auto path = linkTarget(link);
    static std::atomic<unsigned> counter{0};
    std::filesystem::path temporary;
    Handle file;
    for (int attempt = 0; !file; ++attempt) {
        temporary = path;
        temporary += L".tmp." + std::to_wstring(::GetCurrentProcessId()) + L"." + std::to_wstring(counter.fetch_add(1));
        file = Handle(::CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (file) break;
        const DWORD code = ::GetLastError();
        if (code == ERROR_DISK_FULL || code == ERROR_HANDLE_DISK_FULL) fail("cannot create temporary file for", path, code);
        if (code != ERROR_FILE_EXISTS || attempt == 16) throw NotReplaceable(describe("cannot create temporary file for", path, code));
    }
    if (!writeAll(file.get(), bytes) || !::FlushFileBuffers(file.get())) {
        const DWORD code = ::GetLastError();
        file.reset();
        ::DeleteFileW(temporary.c_str());
        fail("cannot write", path, code);
    }
    file.reset();
    for (int attempt = 0;; ++attempt) {
        if (::MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return;
        const DWORD code = ::GetLastError();
        if (!busy(code) || attempt == 40) {
            ::DeleteFileW(temporary.c_str());
            fail("cannot rename into", path, code);
        }
        ::Sleep(attempt < 10 ? 1 : 10);
    }
}

}
// LMAIC framework
