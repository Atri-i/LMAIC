// LMAIC framework
#pragma once

#include "LMAIC/LMJson.h"

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <string>

namespace lmaic::wayland {

[[nodiscard]] inline std::string environment(const char* name) {
    const char* value = std::getenv(name);
    return value ? value : "";
}

[[nodiscard]] inline bool listens(const std::string& path) {
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (path.empty() || path.size() >= sizeof(address.sun_path)) return false;
    std::memcpy(address.sun_path, path.data(), path.size());
    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) return false;
    const bool alive = ::connect(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0 || errno == EAGAIN;
    ::close(fd);
    return alive;
}

[[nodiscard]] inline bool session() {
    const auto display = environment("WAYLAND_DISPLAY");
    if (display.empty()) return false;
    if (environment("DISPLAY").empty()) return true;
    return listens(display.starts_with('/') ? display : environment("XDG_RUNTIME_DIR") + "/" + display);
}

[[nodiscard]] inline LMJson parseJson(const std::string& text) {
    return LMJson::parse(LMJson::parse(LMJson(text).dump()).asString());
}

}
// LMAIC framework
