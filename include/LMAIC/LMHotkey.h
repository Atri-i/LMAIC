// LMAIC framework
#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

struct LMHotkeyCombo {
    unsigned modifiers = 0;
    unsigned long keysym = 0;

    [[nodiscard]] std::string toString() const;
    static std::optional<LMHotkeyCombo> parse(std::string_view text);

    [[nodiscard]] bool operator==(const LMHotkeyCombo&) const = default;
};

class LMHotkey final {
public:
    LMHotkey();
    ~LMHotkey();

    LMHotkey(const LMHotkey&) = delete;
    LMHotkey& operator=(const LMHotkey&) = delete;

    bool add(std::string_view combo, std::function<void(bool pressed)> handler);
    void remove(std::string_view combo);
    void start();
    void stop();

    [[nodiscard]] bool running() const;
    [[nodiscard]] bool detectableAutoRepeat() const;
    [[nodiscard]] std::string backend() const;

private:
    struct State;
    std::unique_ptr<State> mState;
};

namespace lmaic::hotkey {

[[nodiscard]] bool displayAvailable();
void setAppId(std::string id);

}
// LMAIC framework
