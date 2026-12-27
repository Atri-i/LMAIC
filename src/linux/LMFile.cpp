// LMAIC framework
#include <LMAIC/LMFile.h>

#include "../LMFileReplace.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <fstream>
#include <system_error>

namespace {

std::string describe(std::string_view what, const std::filesystem::path& path) {
    return "LMFile: " + std::string(what) + " " + path.string() + ": " + std::strerror(errno);
}

void writeAll(int fd, std::string_view bytes) {
    std::size_t offset = 0;
    while (offset < bytes.size()) {
        const auto written = ::write(fd, bytes.data() + offset, bytes.size() - offset);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) throw std::system_error(errno, std::generic_category());
        offset += static_cast<std::size_t>(written);
    }
}

void writeWithFlags(const std::filesystem::path& path, std::string_view bytes, int flags, std::string_view what) {
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_CLOEXEC | flags, 0644);
    if (fd < 0) throw LMFileError(describe("cannot open", path));
    try {
        writeAll(fd, bytes);
    } catch (const std::system_error&) {
        ::close(fd);
        throw LMFileError(describe(what, path));
    }
    if (::close(fd) != 0) throw LMFileError(describe("cannot close", path));
}

mode_t currentUmask() {
    std::ifstream status("/proc/self/status");
    std::string line;
    while (std::getline(status, line)) {
        if (line.starts_with("Umask:")) return static_cast<mode_t>(std::stoul(line.substr(6), nullptr, 8));
    }
    return 022;
}

mode_t modeFor(const std::filesystem::path& path) {
    struct stat info {};
    if (::stat(path.c_str(), &info) == 0) return info.st_mode & 07777;
    return 0666 & ~currentUmask();
}

}

namespace LMFile {

std::string read(const std::filesystem::path& path) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) throw LMFileError(describe("cannot open", path));
    struct stat info {};
    std::string bytes;
    std::size_t used = 0;
    bytes.resize(::fstat(fd, &info) == 0 && info.st_size > 0 ? static_cast<std::size_t>(info.st_size) + 1 : 4096);
    while (true) {
        if (used == bytes.size()) bytes.resize(bytes.size() * 2);
        const auto got = ::read(fd, bytes.data() + used, bytes.size() - used);
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) {
            const auto message = describe("cannot read", path);
            ::close(fd);
            throw LMFileError(message);
        }
        if (got == 0) break;
        used += static_cast<std::size_t>(got);
    }
    ::close(fd);
    bytes.resize(used);
    return bytes;
}

void write(const std::filesystem::path& path, std::string_view bytes) {
    writeWithFlags(path, bytes, O_TRUNC, "cannot write");
}

void append(const std::filesystem::path& path, std::string_view bytes) {
    writeWithFlags(path, bytes, O_APPEND, "cannot append to");
}

}

namespace lmaic::file {

bool mayWrite(const std::filesystem::path& path) {
    if (::faccessat(AT_FDCWD, path.c_str(), W_OK, AT_EACCESS) == 0) return true;
    return errno != EACCES && errno != EPERM && errno != EROFS;
}

void replaceAtomically(const std::filesystem::path& link, std::string_view bytes, Mode mode) {
    const auto path = linkTarget(link);
    std::string temporary = path.string() + ".tmp.XXXXXX";
    const int fd = ::mkostemp(temporary.data(), O_CLOEXEC);
    if (fd < 0) {
        const bool full = errno == ENOSPC || errno == EDQUOT;
        const auto message = describe("cannot create temporary file for", path);
        if (full) throw LMFileError(message);
        throw NotReplaceable(message);
    }
    try {
        if (mode == Mode::Keep && ::fchmod(fd, modeFor(path)) != 0) throw std::system_error(errno, std::generic_category());
        writeAll(fd, bytes);
        if (::fsync(fd) != 0) throw std::system_error(errno, std::generic_category());
    } catch (const std::system_error&) {
        const auto message = describe("cannot write", path);
        ::close(fd);
        ::unlink(temporary.c_str());
        throw LMFileError(message);
    }
    if (::close(fd) != 0) {
        const auto message = describe("cannot close", path);
        ::unlink(temporary.c_str());
        throw LMFileError(message);
    }
    std::error_code error;
    std::filesystem::rename(temporary, path, error);
    if (error) {
        ::unlink(temporary.c_str());
        const auto message = "LMFile: cannot rename into " + path.string() + ": " + error.message();
        if (error.value() == EBUSY || error.value() == EPERM || error.value() == EACCES) throw NotReplaceable(message);
        throw LMFileError(message);
    }
}

}
// LMAIC framework
