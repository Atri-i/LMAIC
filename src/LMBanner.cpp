// LMAIC framework
#include <LMAIC/LMBanner.h>

#include "LMPlatform.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>

#ifndef LMAIC_VERSION_STRING
#define LMAIC_VERSION_STRING "dev"
#endif
#ifndef LMAIC_MODULES_STRING
#define LMAIC_MODULES_STRING ""
#endif

namespace {

constexpr std::string_view kBaseModules = "Logger File Http Image String Text Util Exception Banner BootScreen";

constexpr std::array<std::string_view, 14> kLogo = {
    "        ▄  ▄  ▄  ▄  ▄  ▄      ",
    "     ▄▄▄█▄▄█▄▄█▄▄█▄▄█▄▄█▄▄▄   ",
    "  ▀▀▀█                    █▀▀▀",
    "  ▀▀▀█   █      █▄    ▄█  █▀▀▀",
    "  ▀▀▀█   █      █ ▀▄▄▀ █  █▀▀▀",
    "  ▀▀▀█   █      █  ▀▀  █  █▀▀▀",
    "  ▀▀▀█   █▄▄▄▄  █      █  █▀▀▀",
    "  ▀▀▀█                    █▀▀▀",
    "  ▀▀▀█   ▄▀▀▄  ▀█▀  ▄▀▀▀  █▀▀▀",
    "  ▀▀▀█   █▄▄█   █   █     █▀▀▀",
    "  ▀▀▀█   █  █  ▄█▄  ▀▄▄▄  █▀▀▀",
    "  ▀▀▀█                    █▀▀▀",
    "     ▀▀▀█▀▀█▀▀█▀▀█▀▀█▀▀█▀▀▀   ",
    "        ▀  ▀  ▀  ▀  ▀  ▀      ",
};
constexpr std::size_t kLogoWidth = 30;
constexpr std::size_t kInnerFrom = 6;
constexpr std::size_t kInnerTo = 26;

struct Rgb {
    int r, g, b;
};

constexpr Rgb kFrame {203, 166, 247};
constexpr Rgb kPins {127, 132, 156};
constexpr Rgb kTop {245, 194, 231};
constexpr Rgb kBottom {137, 220, 235};
constexpr Rgb kKey {203, 166, 247};
constexpr Rgb kTitle {245, 194, 231};
constexpr std::array<Rgb, 8> kPalette = {{
    {243, 139, 168}, {250, 179, 135}, {249, 226, 175}, {166, 227, 161},
    {137, 220, 235}, {137, 180, 250}, {203, 166, 247}, {245, 194, 231},
}};

std::string fg(Rgb c) {
    return "\x1b[38;2;" + std::to_string(c.r) + ";" + std::to_string(c.g) + ";" + std::to_string(c.b) + "m";
}

std::string bg(Rgb c) {
    return "\x1b[48;2;" + std::to_string(c.r) + ";" + std::to_string(c.g) + ";" + std::to_string(c.b) + "m";
}

constexpr std::string_view kReset = "\x1b[0m";
constexpr std::string_view kBold = "\x1b[1m";

Rgb mix(Rgb a, Rgb b, double t) {
    return {static_cast<int>(a.r + (b.r - a.r) * t), static_cast<int>(a.g + (b.g - a.g) * t),
            static_cast<int>(a.b + (b.b - a.b) * t)};
}

std::size_t utf8Length(std::string_view s) {
    std::size_t n = 0;
    for (const unsigned char c : s) n += (c & 0xC0) != 0x80;
    return n;
}

std::vector<std::string_view> utf8Chars(std::string_view s) {
    std::vector<std::string_view> chars;
    for (std::size_t i = 0; i < s.size();) {
        std::size_t len = 1;
        const auto c = static_cast<unsigned char>(s[i]);
        if (c >= 0xF0) len = 4;
        else if (c >= 0xE0) len = 3;
        else if (c >= 0xC0) len = 2;
        chars.push_back(s.substr(i, len));
        i += len;
    }
    return chars;
}

std::string coloredLogoLine(std::size_t row) {
    const auto chars = utf8Chars(kLogo[row]);
    const std::size_t last = kLogo.size() - 1;
    const Rgb letters = mix(kTop, kBottom, static_cast<double>(row) / static_cast<double>(last));
    std::string out;
    std::string current;
    for (std::size_t col = 0; col < chars.size(); ++col) {
        std::string color;
        if (chars[col] != " ") {
            if (row == 0 || row == last) {
                color = fg(kPins);
            } else if (row == 1 || row + 1 == last) {
                color = fg(kFrame);
            } else if (col < kInnerFrom - 1 || col > kInnerTo) {
                color = fg(kPins);
            } else if (col >= kInnerFrom && col < kInnerTo) {
                color = std::string(kBold) + fg(letters);
            } else {
                color = fg(kFrame);
            }
        }
        if (!color.empty() && color != current) {
            out += kReset;
            out += color;
            current = color;
        }
        out += chars[col];
    }
    out += kReset;
    return out;
}

std::string compiler() {
#if defined(__clang__)
    return "clang " + std::to_string(__clang_major__) + "." + std::to_string(__clang_minor__) + "." + std::to_string(__clang_patchlevel__);
#elif defined(_MSC_VER)
    return "msvc " + std::to_string(_MSC_VER / 100) + "." + std::to_string(_MSC_VER % 100);
#elif defined(__GNUC__)
    return "gcc " + std::to_string(__GNUC__) + "." + std::to_string(__GNUC_MINOR__) + "." + std::to_string(__GNUC_PATCHLEVEL__);
#else
    return "unknown";
#endif
}

std::string builtModules() {
    std::string names = " " LMAIC_MODULES_STRING " ";
    [[maybe_unused]] const auto drop = [&](std::string_view name) {
        if (const auto at = names.find(" " + std::string(name) + " "); at != std::string::npos) names.erase(at, name.size() + 1);
    };
#ifndef LMAIC_HAS_AUDIO
    drop("Audio");
#endif
#ifndef LMAIC_HAS_HOTKEY
    drop("Hotkey");
#endif
    return names.size() > 2 ? names.substr(1, names.size() - 2) : std::string();
}

}

namespace LMBanner {

std::string_view version() {
    return LMAIC_VERSION_STRING;
}

std::string_view modules() {
    static const std::string names = builtModules();
    return names;
}

std::vector<LMBannerField> systemFields() {
    std::vector<LMBannerField> fields;
    const auto info = lmaic::platform::systemInfo();
    if (!info.os.empty()) fields.push_back({"OS", info.os});
    if (!info.kernel.empty()) fields.push_back({"Kernel", info.kernel});
    if (!info.arch.empty()) fields.push_back({"Arch", info.arch});
    if (!info.cpu.empty()) fields.push_back({"CPU", info.cpu + " (" + std::to_string(info.cores) + ")"});
    if (info.memoryTotalMib > 0) {
        fields.push_back({"Memory", std::to_string(info.memoryTotalMib - info.memoryAvailableMib) + " MiB / " +
                                        std::to_string(info.memoryTotalMib) + " MiB"});
    }
    fields.push_back({"Compiler", compiler()});
    std::string framework = "LMAIC " + std::string(version());
    fields.push_back({"Framework", framework});
    std::string mods(kBaseModules);
    if (!modules().empty()) mods += " " + std::string(modules());
    fields.push_back({"Modules", mods});
    return fields;
}

std::string render(std::string_view title, const std::vector<LMBannerField>& fields, bool color) {
    std::vector<std::string> right;
    std::vector<std::size_t> rightWidth;
    const auto add = [&](std::string plain, std::string styled) {
        rightWidth.push_back(utf8Length(plain));
        right.push_back(color ? std::move(styled) : std::move(plain));
    };
    add(std::string(title), std::string(kBold) + fg(kTitle) + std::string(title) + std::string(kReset));
    add(std::string(utf8Length(title), '-'), std::string(utf8Length(title), '-'));
    for (const auto& field : fields) {
        add(field.key + ": " + field.value,
            std::string(kBold) + fg(kKey) + field.key + std::string(kReset) + ": " + field.value);
    }
    add("", "");
    std::string blocks;
    for (const auto& c : kPalette) blocks += bg(c) + "   ";
    blocks += kReset;
    add(std::string(24, ' '), blocks);

    const std::size_t rows = std::max(kLogo.size(), right.size());
    const std::size_t logoTop = rows > kLogo.size() ? (rows - kLogo.size()) / 2 : 0;
    const std::size_t rightTop = rows > right.size() ? (rows - right.size()) / 2 : 0;
    std::string out = "\n";
    for (std::size_t row = 0; row < rows; ++row) {
        std::string line;
        if (row >= logoTop && row - logoTop < kLogo.size()) {
            line += color ? coloredLogoLine(row - logoTop) : std::string(kLogo[row - logoTop]);
        } else {
            line += std::string(kLogoWidth, ' ');
        }
        line += "   ";
        if (row >= rightTop && row - rightTop < right.size()) line += right[row - rightTop];
        while (!line.empty() && line.back() == ' ') line.pop_back();
        out += line;
        out += '\n';
    }
    out += '\n';
    return out;
}

bool colorWanted() {
    using lmaic::platform::environment;
    if (environment("NO_COLOR")) return false;
    const bool supported = lmaic::platform::enableAnsiColors();
    if (environment("LMAIC_COLOR")) return true;
    if (const auto term = environment("TERM"); term && *term == "dumb") return false;
    return supported;
}

}
// LMAIC framework
