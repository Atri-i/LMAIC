// LMAIC framework
#include "LMHotkeyWayland.h"

#include "LMAIC/LMException.h"
#include "LMAIC/LMJson.h"
#include "LMAIC/LMLogger.h"
#include "LMAIC/LMString.h"

#include <X11/Xlib.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <map>
#include <optional>

namespace lmaic::hotkey {

namespace {

constexpr std::string_view kMagic = "i3-ipc";
constexpr std::uint32_t kRunCommand = 0;
constexpr std::uint32_t kSubscribe = 2;
constexpr std::uint32_t kGetConfig = 9;
constexpr std::uint32_t kWorkspaceEvent = 0x80000000u;
constexpr std::uint32_t kBindingEvent = 0x80000005u;
constexpr std::uint32_t kLargestMessage = 64 * 1024 * 1024;

class Ipc final {
public:
    struct Message {
        std::uint32_t type = 0;
        std::string payload{};
    };

    explicit Ipc(const std::string& path) : mSocket(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0)) {
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        if (mSocket < 0 || path.size() >= sizeof(address.sun_path)) fail();
        std::memcpy(address.sun_path, path.data(), path.size());
        timeval limit{5, 0};
        ::setsockopt(mSocket, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
        ::setsockopt(mSocket, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof(limit));
        if (::connect(mSocket, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) fail();
    }
    ~Ipc() { ::close(mSocket); }
    Ipc(const Ipc&) = delete;
    Ipc& operator=(const Ipc&) = delete;

    [[nodiscard]] int fd() const noexcept { return mSocket; }

    [[nodiscard]] LMJson ask(std::uint32_t type, std::string_view payload) {
        std::string message(kMagic);
        const auto size = static_cast<std::uint32_t>(payload.size());
        message.append(reinterpret_cast<const char*>(&size), sizeof(size));
        message.append(reinterpret_cast<const char*>(&type), sizeof(type));
        message.append(payload);
        for (std::size_t sent = 0; sent < message.size();) {
            const auto part = ::send(mSocket, message.data() + sent, message.size() - sent, MSG_NOSIGNAL);
            if (part < 0 && errno == EINTR) continue;
            if (part <= 0) throw LMException("LMHotkey: sway does not answer");
            sent += static_cast<std::size_t>(part);
        }
        return LMJson::parse(read().payload);
    }

    [[nodiscard]] Message read() {
        std::array<char, 14> header{};
        fill(header.data(), header.size());
        if (std::string_view(header.data(), kMagic.size()) != kMagic) throw LMException("LMHotkey: strange answer from sway");
        std::uint32_t size = 0;
        Message message;
        std::memcpy(&size, header.data() + 6, sizeof(size));
        std::memcpy(&message.type, header.data() + 10, sizeof(message.type));
        if (size > kLargestMessage) throw LMException("LMHotkey: strange answer from sway");
        message.payload.resize(size);
        fill(message.payload.data(), size);
        return message;
    }

private:
    [[noreturn]] void fail() {
        if (mSocket >= 0) ::close(mSocket);
        throw LMException("LMHotkey: cannot connect to sway");
    }

    void fill(char* data, std::size_t size) {
        while (size > 0) {
            const auto got = ::recv(mSocket, data, size, 0);
            if (got < 0 && errno == EINTR) continue;
            if (got <= 0) throw LMException("LMHotkey: sway closed the connection");
            data += got;
            size -= static_cast<std::size_t>(got);
        }
    }

    int mSocket = -1;
};

std::string swayCombo(const LMHotkeyCombo& combo) {
    static constexpr std::array<std::pair<unsigned, std::string_view>, 6> names{{
        {Mod4Mask, "Mod4"}, {ControlMask, "Control"}, {Mod1Mask, "Mod1"}, {ShiftMask, "Shift"}, {Mod3Mask, "Mod3"}, {Mod5Mask, "Mod5"},
    }};
    std::string text;
    for (const auto& [mask, name] : names) {
        if (combo.modifiers & mask) text += std::string(name) + "+";
    }
    return text + keyName(combo);
}

std::vector<std::string> words(std::string_view line) {
    std::vector<std::string> result;
    for (const auto& word : LMString::split(LMString::replaceAll(line, "\t", " "), ' ')) {
        if (!word.empty()) result.push_back(word);
    }
    return result;
}

// Looks only at the main part of the config: sway tells nothing about included files.
bool usedInConfig(std::string_view config, const LMHotkeyCombo& combo) {
    std::map<std::string, std::string, std::greater<>> variables;
    int depth = 0;
    int skipped = 0;
    for (const auto& line : LMString::split(config, '\n')) {
        auto parts = words(line);
        if (parts.empty() || parts.front().starts_with('#')) continue;
        if (parts.back() == "}") {
            if (skipped == depth) skipped = 0;
            depth = std::max(0, depth - 1);
            continue;
        }
        if (parts.back() == "{") {
            ++depth;
            if (skipped == 0 && parts.front() != "bindsym") skipped = depth;
            continue;
        }
        if (skipped != 0) continue;
        if (parts.front() == "set" && parts.size() > 2) {
            variables[parts[1]] = parts[2];
            continue;
        }
        auto word = parts.begin();
        if (*word == "bindsym") ++word;
        else if (depth == 0) continue;
        while (word != parts.end() && word->starts_with("--")) ++word;
        if (word == parts.end()) continue;
        std::string text = *word;
        for (const auto& [name, value] : variables) LMString::replaceAllIn(text, name, value);
        if (LMHotkeyCombo::parse(text) == combo) return true;
    }
    return false;
}

class SwayHotkeys final : public WaylandHotkeys {
public:
    explicit SwayHotkeys(const std::string& path) : mCommands(path), mEvents(path) {
        if (!mEvents.ask(kSubscribe, R"(["binding","workspace"])")["success"].asBool()) {
            throw LMException("LMHotkey: sway refused the subscription");
        }
        static std::atomic_uint counter{0};
        mPrefix = "lmaic-" + std::to_string(::getpid()) + "-" + std::to_string(counter.fetch_add(1)) + "-";
        launch();
    }

    ~SwayHotkeys() override {
        finish();
        try {
            for (const auto& binding : mBindings) release(binding);
        } catch (...) {
        }
    }

    [[nodiscard]] std::string name() const override { return "sway"; }

protected:
    bool grab(Binding& binding) override {
        try {
            if (usedInConfig(mCommands.ask(kGetConfig, "")["config"].asString(), binding.combo)) return false;
            if (bind(binding)) return true;
            release(binding);
        } catch (const LMException& error) {
            LMLogger::err("LMHotkey") << error;
        }
        return false;
    }

    void release(const Binding& binding) override {
        const auto combo = swayCombo(binding.combo);
        try {
            static_cast<void>(command("unbindsym --to-code " + combo));
            static_cast<void>(command("unbindsym --to-code --release " + combo));
        } catch (const LMException& error) {
            if (!mFinished.load()) LMLogger::err("LMHotkey") << error;
        }
    }

    bool wait() override {
        std::array<pollfd, 2> fds{{{mEvents.fd(), POLLIN, 0}, {mWake, POLLIN, 0}}};
        if (::poll(fds.data(), fds.size(), -1) < 0) return errno == EINTR;
        if (fds[1].revents) drainWake();
        if (!fds[0].revents) return true;
        const auto message = mEvents.read();
        const auto json = LMJson::parse(message.payload);
        Calls calls;
        {
            const std::lock_guard lock(mMutex);
            if (message.type == kWorkspaceEvent && json["change"].asString() == "reload") {
                for (auto& binding : mBindings) {
                    event(calls, binding, false);
                    if (!bind(binding)) LMLogger::warn("LMHotkey") << "cannot take " << binding.combo.toString() << " back after a reload of sway";
                }
            } else if (message.type == kBindingEvent) {
                const auto text = json["binding"]["command"].asString();
                for (auto& binding : mBindings) {
                    if (text == nop(binding, true)) {
                        // sway forgets the release if another key was pressed in between.
                        if (binding.noRepeat) event(calls, binding, false);
                        event(calls, binding, true);
                    }
                    else if (text == nop(binding, false)) event(calls, binding, false);
                }
            }
        }
        deliver(calls);
        return true;
    }

private:
    [[nodiscard]] std::string nop(const Binding& binding, bool pressed) const {
        return "nop " + mPrefix + std::to_string(binding.id) + (pressed ? "-down" : "-up");
    }

    // --to-code keeps the key working in every keyboard layout.
    [[nodiscard]] bool bind(Binding& binding) {
        const auto combo = swayCombo(binding.combo);
        // Old versions of sway do not know --no-repeat.
        binding.noRepeat = command("bindsym --to-code --no-repeat " + combo + " " + nop(binding, true));
        return (binding.noRepeat || command("bindsym --to-code " + combo + " " + nop(binding, true))) &&
               command("bindsym --to-code --release " + combo + " " + nop(binding, false));
    }

    [[nodiscard]] bool command(const std::string& text) {
        const auto answer = mCommands.ask(kRunCommand, text);
        return std::ranges::all_of(answer.array(), [](const LMJson& part) { return part["success"].asBool(); });
    }

    Ipc mCommands;
    Ipc mEvents;
    std::string mPrefix{};
};

}

std::unique_ptr<WaylandHotkeys> openSway() {
    const char* path = std::getenv("SWAYSOCK");
    if (!path || !*path) return nullptr;
    try {
        return std::make_unique<SwayHotkeys>(path);
    } catch (const LMException&) {
        return nullptr;
    }
}

}
// LMAIC framework
