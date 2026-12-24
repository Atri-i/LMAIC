// LMAIC framework
#pragma once

#include <stdexcept>
#include <string>

class LMDesktopError final : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class LMDesktop final {
public:
    LMDesktop() = delete;

    [[nodiscard]] static std::string activeWindow();
    [[nodiscard]] static std::string browserName(const std::string& window);
    [[nodiscard]] static std::string browserWindow(const std::string& ignoredDesktop = {});
    static void activateWindow(const std::string& window);
    static void key(const std::string& shortcut);
    static void key(const std::string& shortcut, const std::string& expectedWindow);
    static void browserKey(const std::string& shortcut, bool youtube = false);
    static void scroll(bool up, int amount = 3);
    static void typeText(const std::string& text);
    static void restoreWindow();
    static void windowClose();
    static void windowMinimize();
    static void windowMaximize();
    static void windowFullscreen();
    static void windowFloat();
};
// LMAIC framework
