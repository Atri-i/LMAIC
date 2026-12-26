// LMAIC framework
#pragma once

#include "LMAIC/LMDesktop.h"

#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace lmaic::desktop {

struct DesktopBackend {
    DesktopBackend() = default;
    DesktopBackend(const DesktopBackend&) = delete;
    DesktopBackend& operator=(const DesktopBackend&) = delete;
    virtual ~DesktopBackend() = default;

    // false: the system does not tell programs about windows, input goes to whatever is active.
    [[nodiscard]] virtual bool seesWindows() const { return true; }
    [[nodiscard]] virtual std::string windowId(const std::string& window) const = 0;
    [[nodiscard]] virtual std::string active() = 0;
    [[nodiscard]] virtual std::string title(const std::string& window) = 0;
    [[nodiscard]] virtual std::string browser(const std::string& window) = 0;
    [[nodiscard]] virtual std::string browserWindow(const std::string& ignoredDesktop) = 0;
    virtual void activate(const std::string& window) = 0;
    virtual void key(const std::string& shortcut) = 0;
    virtual void scroll(bool up, int amount) = 0;
    virtual void copy(const std::string& text) = 0;
    virtual void restore() = 0;
    virtual void close() = 0;
    virtual void minimize() = 0;
    virtual void maximize() = 0;
    virtual void fullscreen() = 0;
    virtual void floating() = 0;
};

std::string trim(std::string value);
std::string run(const std::vector<std::string>& arguments, std::chrono::milliseconds timeout = std::chrono::seconds(5), std::string input = {});
[[nodiscard]] std::string browserFromClass(std::string_view windowClass);
[[nodiscard]] std::unique_ptr<DesktopBackend> waylandBackend();

}
// LMAIC framework
