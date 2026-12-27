// LMAIC framework
#include "LMHotkeyWayland.h"

#include "LMAIC/LMException.h"
#include "LMAIC/LMJson.h"
#include "LMAIC/LMLogger.h"
#include "LMAIC/LMString.h"
#include "LMWaylandSession.h"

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

    explicit Ipc(std::string path) : mPath(std::move(path)) { open(); }
    ~Ipc() { shut(); }
    Ipc(const Ipc&) = delete;
    Ipc& operator=(const Ipc&) = delete;

    [[nodiscard]] int fd() const noexcept { return mSocket; }

    [[nodiscard]] LMJson ask(std::uint32_t type, std::string_view payload) {
        if (mSocket < 0) open();
        try {
            send(type, payload);
            return lmaic::wayland::parseJson(read().payload);
        } catch (...) {
            shut();
            throw;
        }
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
    void open() {
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        mSocket = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (mSocket < 0 || mPath.size() >= sizeof(address.sun_path)) fail();
        std::memcpy(address.sun_path, mPath.data(), mPath.size());
        timeval limit{5, 0};
        ::setsockopt(mSocket, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
        ::setsockopt(mSocket, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof(limit));
        if (::connect(mSocket, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) fail();
    }

    void shut() noexcept {
        if (mSocket >= 0) ::close(mSocket);
        mSocket = -1;
    }

    void send(std::uint32_t type, std::string_view payload) {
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
    }

    [[noreturn]] void fail() {
        shut();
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

    std::string mPath{};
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

bool usedInConfig(std::string_view config, const LMHotkeyCombo& combo) {
    std::map<std::string, std::string, std::greater<>> variables;
    const auto expand = [&variables](std::string text) {
        for (const auto& [name, value] : variables) LMString::replaceAllIn(text, name, value);
        return text;
    };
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
            variables[parts[1]] = expand(parts[2]);
            continue;
        }
        auto word = parts.begin();
        if (*word == "bindsym") ++word;
        else if (depth == 0) continue;
        while (word != parts.end() && word->starts_with("--")) ++word;
        if (word == parts.end()) continue;
        if (LMHotkeyCombo::parse(expand(*word)) == combo) return true;
    }
    return false;
}

std::mutex gTakenMutex;
std::vector<std::pair<std::string, LMHotkeyCombo>> gTaken;

class SwayHotkeys final : public WaylandHotkeys {
public:
    explicit SwayHotkeys(const std::string& path) : mPath(path), mCommands(path), mEvents(path) {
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
            for (const auto& binding : mBindings) unbind(binding);
        } catch (...) {
        }
        for (const auto& binding : mBindings) giveBack(binding.combo);
    }

    [[nodiscard]] std::string name() const override { return "sway"; }

protected:
    bool grab(Binding& binding) override {
        {
            const std::lock_guard lock(gTakenMutex);
            const std::pair taken{mPath, binding.combo};
            if (std::ranges::find(gTaken, taken) != gTaken.end()) return false;
            gTaken.push_back(taken);
        }
        try {
            if (bind(binding, config())) return true;
        } catch (const LMException& error) {
            LMLogger::err("LMHotkey") << error;
        }
        giveBack(binding.combo);
        return false;
    }

    void release(const Binding& binding) override {
        try {
            unbind(binding);
        } catch (const LMException& error) {
            if (!mFinished.load()) LMLogger::err("LMHotkey") << error;
        }
        giveBack(binding.combo);
    }

    bool wait() override {
        std::array<pollfd, 2> fds{{{mEvents.fd(), POLLIN, 0}, {mWake, POLLIN, 0}}};
        if (::poll(fds.data(), fds.size(), -1) < 0) return errno == EINTR;
        if (fds[1].revents) drainWake();
        if (!fds[0].revents) return true;
        const auto message = mEvents.read();
        LMJson json;
        try {
            json = lmaic::wayland::parseJson(message.payload);
        } catch (const LMJsonError& error) {
            LMLogger::warn("LMHotkey") << "strange event from sway: " << error;
            return true;
        }
        Calls calls;
        {
            const std::lock_guard lock(mMutex);
            if (message.type == kWorkspaceEvent && json["change"].asString() == "reload") {
                const auto text = config();
                for (auto& binding : mBindings) {
                    event(calls, binding, false);
                    if (!bind(binding, text)) LMLogger::warn("LMHotkey") << "cannot take " << binding.combo.toString() << " back after a reload of sway";
                }
            } else if (message.type == kBindingEvent) {
                const auto text = json["binding"]["command"].asString();
                for (auto& binding : mBindings) {
                    if (text == nop(binding, true)) {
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

    void giveBack(const LMHotkeyCombo& combo) const {
        const std::lock_guard lock(gTakenMutex);
        std::erase(gTaken, std::pair{mPath, combo});
    }

    [[nodiscard]] std::string config() { return mCommands.ask(kGetConfig, "")["config"].asString(); }

    [[nodiscard]] bool bind(Binding& binding, std::string_view config) {
        binding.held = false;
        if (usedInConfig(config, binding.combo)) return false;
        binding.held = true;
        const auto combo = swayCombo(binding.combo);
        binding.noRepeat = command("bindsym --to-code --no-repeat " + combo + " " + nop(binding, true));
        if ((binding.noRepeat || command("bindsym --to-code " + combo + " " + nop(binding, true))) &&
            command("bindsym --to-code --release " + combo + " " + nop(binding, false))) {
            return true;
        }
        unbind(binding);
        binding.held = false;
        return false;
    }

    void unbind(const Binding& binding) {
        if (!binding.held) return;
        const auto combo = swayCombo(binding.combo);
        static_cast<void>(command("unbindsym --to-code " + combo));
        static_cast<void>(command("unbindsym --to-code --release " + combo));
    }

    [[nodiscard]] bool command(const std::string& text) {
        const auto answer = mCommands.ask(kRunCommand, text);
        return std::ranges::all_of(answer.array(), [](const LMJson& part) { return part["success"].asBool(); });
    }

    std::string mPath{};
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
