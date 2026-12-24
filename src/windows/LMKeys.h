// LMAIC framework
#pragma once

#include "LMWindows.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <optional>
#include <string>
#include <string_view>

namespace lmaic::windows {

struct KeyName {
    std::string_view name;
    unsigned code;
};

inline constexpr std::array kKeyNames = std::to_array<KeyName>({
    {"space", VK_SPACE}, {"Return", VK_RETURN}, {"Escape", VK_ESCAPE}, {"Tab", VK_TAB}, {"BackSpace", VK_BACK},
    {"Delete", VK_DELETE}, {"Insert", VK_INSERT}, {"Home", VK_HOME}, {"End", VK_END}, {"Prior", VK_PRIOR}, {"Next", VK_NEXT},
    {"Left", VK_LEFT}, {"Up", VK_UP}, {"Right", VK_RIGHT}, {"Down", VK_DOWN}, {"Print", VK_SNAPSHOT}, {"Pause", VK_PAUSE},
    {"Caps_Lock", VK_CAPITAL}, {"Num_Lock", VK_NUMLOCK}, {"Scroll_Lock", VK_SCROLL}, {"Menu", VK_APPS},
    {"grave", VK_OEM_3}, {"minus", VK_OEM_MINUS}, {"equal", VK_OEM_PLUS}, {"bracketleft", VK_OEM_4}, {"bracketright", VK_OEM_6},
    {"backslash", VK_OEM_5}, {"semicolon", VK_OEM_1}, {"apostrophe", VK_OEM_7}, {"comma", VK_OEM_COMMA}, {"period", VK_OEM_PERIOD},
    {"slash", VK_OEM_2}, {"KP_Add", VK_ADD}, {"KP_Subtract", VK_SUBTRACT}, {"KP_Multiply", VK_MULTIPLY}, {"KP_Divide", VK_DIVIDE},
    {"KP_Decimal", VK_DECIMAL}, {"XF86AudioPlay", VK_MEDIA_PLAY_PAUSE}, {"XF86AudioStop", VK_MEDIA_STOP},
    {"XF86AudioNext", VK_MEDIA_NEXT_TRACK}, {"XF86AudioPrev", VK_MEDIA_PREV_TRACK}, {"XF86AudioRaiseVolume", VK_VOLUME_UP},
    {"XF86AudioLowerVolume", VK_VOLUME_DOWN}, {"XF86AudioMute", VK_VOLUME_MUTE}, {"XF86Back", VK_BROWSER_BACK},
    {"XF86Forward", VK_BROWSER_FORWARD},
    {"enter", VK_RETURN}, {"esc", VK_ESCAPE}, {"del", VK_DELETE}, {"ins", VK_INSERT}, {"pgup", VK_PRIOR}, {"pageup", VK_PRIOR},
    {"page_up", VK_PRIOR}, {"pgdn", VK_NEXT}, {"pgdown", VK_NEXT}, {"pagedown", VK_NEXT}, {"page_down", VK_NEXT},
    {"capslock", VK_CAPITAL}, {"printscreen", VK_SNAPSHOT},
});

[[nodiscard]] inline bool equalNames(std::string_view a, std::string_view b) noexcept {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                      [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
}

[[nodiscard]] inline std::optional<unsigned> modifierFor(std::string_view name) noexcept {
    constexpr auto names = std::to_array<KeyName>({{"super", MOD_WIN}, {"win", MOD_WIN}, {"mod4", MOD_WIN}, {"ctrl", MOD_CONTROL},
                                                   {"control", MOD_CONTROL}, {"alt", MOD_ALT}, {"mod1", MOD_ALT}, {"meta", MOD_ALT},
                                                   {"shift", MOD_SHIFT}});
    for (const auto& entry : names) {
        if (equalNames(entry.name, name)) return entry.code;
    }
    return std::nullopt;
}

[[nodiscard]] inline std::optional<unsigned> keyFor(std::string_view name) noexcept {
    if (name.size() == 1 && std::isalnum(static_cast<unsigned char>(name[0]))) {
        return static_cast<unsigned>(std::toupper(static_cast<unsigned char>(name[0])));
    }
    if (name.size() >= 2 && name.size() <= 3 && (name[0] == 'F' || name[0] == 'f')) {
        unsigned number = 0;
        for (const char digit : name.substr(1)) {
            if (digit < '0' || digit > '9') return std::nullopt;
            number = number * 10 + static_cast<unsigned>(digit - '0');
        }
        if (number >= 1 && number <= 24 && name[1] != '0') return VK_F1 + number - 1;
        return std::nullopt;
    }
    if (name.size() == 4 && equalNames(name.substr(0, 3), "KP_") && name[3] >= '0' && name[3] <= '9') {
        return VK_NUMPAD0 + static_cast<unsigned>(name[3] - '0');
    }
    for (const auto& entry : kKeyNames) {
        if (equalNames(entry.name, name)) return entry.code;
    }
    return std::nullopt;
}

[[nodiscard]] inline std::string nameOfKey(unsigned code) {
    if (code >= 'A' && code <= 'Z') return {static_cast<char>(code - 'A' + 'a')};
    if (code >= '0' && code <= '9') return {static_cast<char>(code)};
    if (code >= VK_F1 && code <= VK_F24) return "F" + std::to_string(code - VK_F1 + 1);
    if (code >= VK_NUMPAD0 && code <= VK_NUMPAD9) return "KP_" + std::to_string(code - VK_NUMPAD0);
    for (const auto& entry : kKeyNames) {
        if (entry.code == code) return std::string(entry.name);
    }
    return "NoSymbol";
}

}
// LMAIC framework
