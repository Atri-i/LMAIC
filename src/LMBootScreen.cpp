// LMAIC framework
#include <LMAIC/LMBootScreen.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string_view>

namespace {

struct Rgb {
    int r, g, b;
    bool operator==(const Rgb&) const = default;
};

struct Cell {
    std::string text = " ";
    std::optional<Rgb> color;
    bool bold = false;
};

struct Point {
    int x, y;
    std::string_view lit;
    std::string_view dim;
};

struct Slot {
    std::vector<Point> path;
    int ledX, ledY;
    int textX;
    bool alignRight;
    int textWidth;
    bool inlineDetail;
};

using Grid = std::vector<std::vector<Cell>>;

constexpr int kTopEdge = 2;
constexpr int kBottomEdge = 15;
constexpr int kFrameworkLeft = 12;
constexpr int kFrameworkRight = 26;
constexpr int kCoreLeft = 32;
constexpr int kCoreRight = 56;
constexpr std::array<int, 4> kBusRows = {7, 8, 9, 10};

constexpr Rgb kDim {88, 91, 112};
constexpr Rgb kText {205, 214, 244};
constexpr Rgb kSoft {147, 153, 178};
constexpr Rgb kWhite {255, 255, 255};
constexpr Rgb kFail {243, 139, 168};
constexpr Rgb kFrame {203, 166, 247};
constexpr Rgb kTop {245, 194, 231};
constexpr Rgb kBottom {137, 220, 235};
constexpr std::array<Rgb, 7> kPalette = {{
    {203, 166, 247}, {137, 180, 250}, {137, 220, 235}, {166, 227, 161},
    {249, 226, 175}, {250, 179, 135}, {245, 194, 231},
}};

constexpr std::array<std::string_view, 3> kCoreLetters = {
    "   █▀▀ █▀█ █▀█ █▀▀   ",
    "   █   █ █ █▀▄ █▀▀   ",
    "   ▀▀▀ ▀▀▀ ▀ ▀ ▀▀▀   ",
};
constexpr std::array<std::string_view, 7> kFrameworkLetters = {
    " █   █▄ ▄█ ",
    " █   █ ▀ █ ",
    " ▀▀▀ ▀   ▀ ",
    "           ",
    "█▀█ ▀█▀ █▀▀",
    "█▀█  █  █  ",
    "▀ ▀ ▀▀▀ ▀▀▀",
};

Rgb mix(Rgb a, Rgb b, double t) {
    t = std::clamp(t, 0.0, 1.0);
    return {static_cast<int>(a.r + (b.r - a.r) * t), static_cast<int>(a.g + (b.g - a.g) * t),
            static_cast<int>(a.b + (b.b - a.b) * t)};
}

std::vector<std::string> utf8Chars(std::string_view s) {
    std::vector<std::string> chars;
    for (std::size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        const std::size_t len = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        chars.emplace_back(s.substr(i, len));
        i += len;
    }
    return chars;
}

std::string escape(const Cell& cell) {
    std::string out = "\x1b[0m";
    if (cell.bold) out += "\x1b[1m";
    if (cell.color) {
        out += "\x1b[38;2;" + std::to_string(cell.color->r) + ";" + std::to_string(cell.color->g) + ";" +
               std::to_string(cell.color->b) + "m";
    }
    return out;
}

void put(Grid& grid, int x, int y, std::string_view text, Rgb color, bool bold = false) {
    if (y < 0 || y >= static_cast<int>(grid.size()) || x < 0 || x >= static_cast<int>(grid[0].size())) return;
    grid[y][x] = {std::string(text), color, bold};
}

void write(Grid& grid, int x, int y, std::string_view text, int width, bool alignRight, Rgb color, bool bold) {
    auto chars = utf8Chars(text);
    if (static_cast<int>(chars.size()) > width) {
        chars.resize(static_cast<std::size_t>(width - 1));
        chars.emplace_back("…");
    }
    const int from = alignRight ? x - static_cast<int>(chars.size()) + 1 : x;
    for (std::size_t i = 0; i < chars.size(); ++i) put(grid, from + static_cast<int>(i), y, chars[i], color, bold);
}

Slot cornerSlot(bool top, int led, int row, int bend) {
    const bool left = led < bend;
    const int step = left ? 1 : -1;
    const int edge = top ? kTopEdge : kBottomEdge;
    Slot slot {{}, led, row, led - 2 * step, left, left ? 31 : 25, left};
    for (int x = led + step; x != bend; x += step) slot.path.push_back({x, row, "━", "╌"});
    slot.path.push_back({bend, row, top ? (left ? "┓" : "┏") : (left ? "┛" : "┗"),
                         top ? (left ? "┐" : "┌") : (left ? "┘" : "└")});
    for (int y = row + (top ? 1 : -1); y != edge; y += top ? 1 : -1) slot.path.push_back({bend, y, "┃", "┆"});
    slot.path.push_back({bend, edge, top ? "┻" : "┳", top ? "┴" : "┬"});
    return slot;
}

Slot sideSlot(bool left, int index) {
    const int y = kTopEdge + 1 + index * 2;
    const int led = left ? 8 : 60;
    const int step = left ? 1 : -1;
    const int edge = left ? kFrameworkLeft : kCoreRight;
    Slot slot {{}, led, y, led - 2 * step, left, left ? 7 : 17, false};
    for (int x = led + step; x != edge; x += step) slot.path.push_back({x, y, "━", "╌"});
    slot.path.push_back({edge, y, left ? "┫" : "┣", left ? "┤" : "├"});
    return slot;
}

const std::vector<Slot>& coreSlots() {
    static const std::vector<Slot> all = [] {
        std::vector<Slot> result {
            cornerSlot(true, 53, 0, 49),  cornerSlot(false, 53, 17, 49), cornerSlot(true, 33, 0, 43),
            cornerSlot(true, 33, 1, 37),  cornerSlot(false, 33, 16, 37), cornerSlot(false, 33, 17, 43),
        };
        for (int i = 0; i < 6; ++i) result.push_back(sideSlot(false, i));
        return result;
    }();
    return all;
}

const std::vector<Slot>& frameworkSlots() {
    static const std::vector<Slot> all = [] {
        std::vector<Slot> result;
        for (int i = 0; i < 6; ++i) result.push_back(sideSlot(true, i));
        return result;
    }();
    return all;
}

// NaN counts as 0.
double part01(double value) {
    return value > 0 ? std::min(value, 1.0) : 0;
}

// The step of an animation that repeats after the given number of steps, for any time.
int stepOf(double steps, int cycle) {
    return std::isfinite(steps) ? static_cast<int>(std::fmod(steps, cycle)) : 0;
}

double linked(const LMBootModule& module) {
    return part01(module.link);
}

double share(const std::vector<LMBootModule>& modules, std::size_t limit) {
    const std::size_t count = std::min(modules.size(), limit);
    double sum = 0;
    for (std::size_t i = 0; i < count; ++i) sum += linked(modules[i]);
    return count == 0 ? 0 : sum / static_cast<double>(count);
}

void drawModule(Grid& grid, const Slot& slot, const LMBootModule& module, Rgb accent, const LMBootFrame& frame) {
    const double link = linked(module);
    const bool started = link > 0;
    const bool done = link >= 1;
    const bool ready = module.state == LMBootState::Ready;
    const bool failed = module.state == LMBootState::Failed;
    const auto length = static_cast<int>(slot.path.size());
    const int filled = ready ? static_cast<int>(std::floor(link * length)) : 0;
    const int pulse = ready && done && !frame.still ? stepOf(frame.time * 9, length + 14) : -1;
    for (int i = 0; i < length; ++i) {
        const auto& p = slot.path[static_cast<std::size_t>(i)];
        const bool lit = i < filled;
        const bool head = ready && started && !done && i == filled;
        const Rgb color = head || i == pulse ? kWhite : lit ? accent : failed && done ? mix(kDim, kFail, 0.6) : kDim;
        put(grid, p.x, p.y, lit || head ? p.lit : p.dim, color, lit || head);
    }
    if (ready && started) put(grid, slot.ledX, slot.ledY, "●", done ? accent : kWhite, true);
    else if (failed && started) put(grid, slot.ledX, slot.ledY, "×", kFail, true);
    else put(grid, slot.ledX, slot.ledY, "○", kDim);

    const Rgb title = !started ? kDim : ready ? kText : failed ? kFail : kSoft;
    const Rgb detail = ready ? mix(kDim, accent, 0.75) : failed ? kFail : kDim;
    const bool detailed = done && !module.detail.empty();
    if (slot.inlineDetail && detailed) {
        auto chars = utf8Chars(module.detail);
        const int room = slot.textWidth - static_cast<int>(utf8Chars(module.title).size()) - 3;
        if (room > 1) {
            write(grid, slot.textX, slot.ledY, module.detail, room, true, detail, false);
            const int used = std::min(room, static_cast<int>(chars.size()));
            put(grid, slot.textX - used - 1, slot.ledY, "·", kDim);
            write(grid, slot.textX - used - 3, slot.ledY, module.title, slot.textWidth, true, title, ready);
            return;
        }
    }
    write(grid, slot.textX, slot.ledY, module.title, slot.textWidth, slot.alignRight, title, ready && started);
    if (detailed && !slot.inlineDetail) {
        write(grid, slot.textX, slot.ledY + 1, module.detail, slot.textWidth, slot.alignRight, detail, false);
    }
}

void drawBox(Grid& grid, int left, int right, double glow) {
    const Rgb edge = mix(kDim, kFrame, glow);
    for (int x = left + 1; x < right; ++x) {
        put(grid, x, kTopEdge, "━", edge);
        put(grid, x, kBottomEdge, "━", edge);
    }
    for (int y = kTopEdge + 1; y < kBottomEdge; ++y) {
        put(grid, left, y, "┃", edge);
        put(grid, right, y, "┃", edge);
    }
    put(grid, left, kTopEdge, "┏", edge);
    put(grid, right, kTopEdge, "┓", edge);
    put(grid, left, kBottomEdge, "┗", edge);
    put(grid, right, kBottomEdge, "┛", edge);
}

template <std::size_t N>
void drawLetters(Grid& grid, int x, int y, const std::array<std::string_view, N>& letters, double part, const LMBootFrame& frame) {
    const auto width = static_cast<int>(utf8Chars(letters[0]).size());
    const double glint = std::fmod(frame.time * 16, 56) - 6;
    for (std::size_t row = 0; row < N; ++row) {
        const auto chars = utf8Chars(letters[row]);
        for (int col = 0; col < static_cast<int>(chars.size()); ++col) {
            if (chars[static_cast<std::size_t>(col)] == " ") continue;
            const double across = static_cast<double>(col) / (width - 1);
            const bool lit = part > 0 && across <= part;
            Rgb color = lit ? mix(kTop, kBottom, across) : kDim;
            if (lit && !frame.still && std::abs(col + static_cast<int>(row) - glint) < 1.5) color = kWhite;
            put(grid, x + col, y + static_cast<int>(row), chars[static_cast<std::size_t>(col)], color, lit);
        }
    }
}

void drawBar(Grid& grid, int x, int y, int width, double part) {
    const int filled = static_cast<int>(std::lround(part * width));
    for (int i = 0; i < width; ++i) {
        const bool lit = i < filled;
        put(grid, x + i, y, lit ? "━" : "─", lit ? mix(kTop, kBottom, static_cast<double>(i) / (width - 1)) : kDim, lit);
    }
}

void drawBus(Grid& grid, const LMBootFrame& frame) {
    const double bus = part01(frame.bus);
    constexpr int length = kCoreLeft - kFrameworkRight + 1;
    for (std::size_t line = 0; line < kBusRows.size(); ++line) {
        const double own = std::clamp(bus * 1.6 - 0.2 * static_cast<double>(line), 0.0, 1.0);
        const int filled = static_cast<int>(std::floor(own * length));
        const int pulse = own >= 1 && !frame.still
                              ? stepOf(frame.time * 10 + static_cast<double>(line) * 5, length + 13) : -1;
        const Rgb color = mix(kTop, kBottom, static_cast<double>(line) / (kBusRows.size() - 1));
        for (int i = 0; i < length; ++i) {
            const bool lit = i < filled;
            const bool head = own > 0 && own < 1 && i == filled;
            const bool first = i == 0, last = i == length - 1;
            const std::string_view on = first ? "┣" : last ? "┫" : "━";
            const std::string_view off = first ? "├" : last ? "┤" : "╌";
            put(grid, kFrameworkRight + i, kBusRows[line], lit || head ? on : off,
                head || i == pulse ? kWhite : lit ? color : kDim, lit || head);
        }
    }
}

std::string flatten(const Grid& grid, bool color) {
    std::string out;
    for (const auto& row : grid) {
        std::size_t end = row.size();
        while (end > 0 && row[end - 1].text == " ") --end;
        std::string current;
        for (std::size_t x = 0; x < end; ++x) {
            if (color && row[x].text != " ") {
                if (auto style = escape(row[x]); style != current) {
                    out += style;
                    current = std::move(style);
                }
            }
            out += row[x].text;
        }
        if (color) out += "\x1b[0m";
        out += '\n';
    }
    return out;
}

}

namespace LMBootScreen {

std::string render(const LMBootFrame& frame, bool color) {
    Grid grid(kHeight, std::vector<Cell>(kWidth));
    const double framework = share(frame.framework, kMaxFramework);
    const double core = share(frame.modules, kMaxModules);
    drawBox(grid, kFrameworkLeft, kFrameworkRight, 0.15 + 0.85 * framework);
    drawLetters(grid, kFrameworkLeft + 2, 4, kFrameworkLetters, framework, frame);
    drawBar(grid, kFrameworkLeft + 2, 13, 11, framework);
    drawBox(grid, kCoreLeft, kCoreRight, 0.3 * part01(frame.bus) + 0.7 * core);
    drawLetters(grid, kCoreLeft + 2, 7, kCoreLetters, core, frame);
    drawBar(grid, kCoreLeft + 2, 13, 21, core);
    const auto label = static_cast<int>(utf8Chars(frame.label).size());
    write(grid, kCoreLeft + 1 + std::max(0, (23 - label) / 2), 4, frame.label, 23, false, frame.bus > 0 ? kSoft : kDim, false);
    drawBus(grid, frame);
    for (std::size_t i = 0; i < std::min(frame.framework.size(), kMaxFramework); ++i) {
        drawModule(grid, frameworkSlots()[i], frame.framework[i], kPalette[(i + 3) % kPalette.size()], frame);
    }
    for (std::size_t i = 0; i < std::min(frame.modules.size(), kMaxModules); ++i) {
        drawModule(grid, coreSlots()[i], frame.modules[i], kPalette[i % kPalette.size()], frame);
    }
    const auto length = static_cast<int>(utf8Chars(frame.status).size());
    write(grid, std::max(0, (static_cast<int>(kWidth) - length) / 2), static_cast<int>(kHeight) - 1, frame.status,
          static_cast<int>(kWidth), false, frame.alert ? kFail : frame.still ? kBottom : kSoft, frame.still);
    return flatten(grid, color);
}

std::string renderLine(const LMBootModule& module, bool color) {
    const bool ready = module.state == LMBootState::Ready;
    const bool failed = module.state == LMBootState::Failed;
    const std::string mark = ready ? "●" : failed ? "×" : "○";
    const Rgb tone = ready ? kPalette[3] : failed ? kFail : kDim;
    std::string out = color ? escape({mark, tone, true}) + mark + "\x1b[0m " : mark + " ";
    out += module.title;
    if (!module.detail.empty()) out += ": " + module.detail;
    return out;
}

}
