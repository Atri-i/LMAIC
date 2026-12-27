// LMAIC framework
#include "LMHotkeyWayland.h"

#ifdef LMAIC_HAS_PORTAL

#include "LMAIC/LMException.h"
#include "LMAIC/LMLogger.h"

#include <X11/Xlib.h>
#include <poll.h>
#include <systemd/sd-bus.h>
#include <time.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>

namespace lmaic::hotkey {

namespace {

constexpr const char* kService = "org.freedesktop.portal.Desktop";
constexpr const char* kPath = "/org/freedesktop/portal/desktop";
constexpr const char* kShortcuts = "org.freedesktop.portal.GlobalShortcuts";
constexpr const char* kRegistry = "org.freedesktop.host.portal.Registry";
constexpr const char* kRestart = "type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',member='NameOwnerChanged',"
                                 "arg0='org.freedesktop.portal.Desktop'";

void check(int result, const char* what) {
    if (result < 0) throw LMException(std::string("LMHotkey: ") + what + ": " + std::strerror(-result));
}

struct MessageDeleter {
    void operator()(sd_bus_message* message) const noexcept { sd_bus_message_unref(message); }
};
using Message = std::unique_ptr<sd_bus_message, MessageDeleter>;

struct BusDeleter {
    void operator()(sd_bus* bus) const noexcept { sd_bus_flush_close_unref(bus); }
};

struct Error {
    sd_bus_error value = SD_BUS_ERROR_NULL;
    Error() = default;
    Error(const Error&) = delete;
    Error& operator=(const Error&) = delete;
    ~Error() { sd_bus_error_free(&value); }
};

std::string trigger(const LMHotkeyCombo& combo) {
    if (combo.modifiers & (Mod3Mask | Mod5Mask)) return {};
    std::string text;
    if (combo.modifiers & Mod4Mask) text += "LOGO+";
    if (combo.modifiers & ControlMask) text += "CTRL+";
    if (combo.modifiers & Mod1Mask) text += "ALT+";
    if (combo.modifiers & ShiftMask) text += "SHIFT+";
    return text + keyName(combo);
}

class PortalHotkeys final : public WaylandHotkeys {
public:
    PortalHotkeys() {
        sd_bus* bus = nullptr;
        check(sd_bus_open_user(&bus), "cannot connect to the session bus");
        mBus.reset(bus);
        if (!mAppId.empty()) {
            Error error;
            if (sd_bus_call_method(bus, kService, kPath, kRegistry, "Register", &error.value, nullptr, "sa{sv}", mAppId.c_str(), 0) < 0) {
                LMLogger::warn("LMHotkey") << "the desktop did not accept the application id " << mAppId << ": "
                                           << (error.value.message ? error.value.message : "unknown reason");
            }
        }
        std::uint32_t version = 0;
        check(sd_bus_get_property_trivial(bus, kService, kPath, kShortcuts, "version", nullptr, 'u', &version), "no portal for hotkeys");
        match("org.freedesktop.portal.Request", "Response", &onResponse);
        match(kShortcuts, "Activated", &onActivated);
        match(kShortcuts, "Deactivated", &onDeactivated);
        match("org.freedesktop.portal.Session", "Closed", &onClosed);
        check(sd_bus_add_match(bus, nullptr, kRestart, &onRestart, this), "cannot listen to the session bus");
        launch();
    }

    ~PortalHotkeys() override { finish(); }

    [[nodiscard]] std::string name() const override { return "portal"; }

protected:
    bool grab(Binding& binding) override {
        if (trigger(binding.combo).empty()) return false;
        mChanged = true;
        wake();
        return true;
    }
    void release(const Binding&) override {
        mChanged = true;
        wake();
    }
    void started() override {
        if (mSession.empty() && mRequest.empty()) mChanged = true;
        wake();
    }

    bool wait() override {
        while (true) {
            const int done = sd_bus_process(mBus.get(), nullptr);
            if (done < 0) return false;
            if (done == 0) break;
            deliver(takeCalls());
            if (mFinished.load()) return true;
        }
        update();
        deliver(takeCalls());
        std::array<pollfd, 2> fds{{{sd_bus_get_fd(mBus.get()), 0, 0}, {mWake, POLLIN, 0}}};
        const int events = sd_bus_get_events(mBus.get());
        if (fds[0].fd < 0 || events < 0) return false;
        fds[0].events = static_cast<short>(events);
        if (::poll(fds.data(), fds.size(), timeout()) < 0 && errno != EINTR) return false;
        if (fds[1].revents) drainWake();
        return true;
    }

private:
    [[nodiscard]] Calls takeCalls() {
        const std::lock_guard lock(mMutex);
        return std::exchange(mCalls, {});
    }

    [[nodiscard]] int timeout() const {
        std::uint64_t until = 0;
        if (sd_bus_get_timeout(mBus.get(), &until) < 0 || until == UINT64_MAX) return -1;
        timespec now{};
        ::clock_gettime(CLOCK_MONOTONIC, &now);
        const auto current = static_cast<std::uint64_t>(now.tv_sec) * 1000000u + static_cast<std::uint64_t>(now.tv_nsec) / 1000u;
        return until <= current ? 0 : static_cast<int>(std::min<std::uint64_t>((until - current) / 1000u + 1, 60000));
    }

    void match(const char* interface, const char* member, sd_bus_message_handler_t handler) {
        check(sd_bus_match_signal(mBus.get(), nullptr, kService, nullptr, interface, member, handler, this), "cannot listen to the portal");
    }

    [[nodiscard]] std::string nextToken() { return "lmaic" + std::to_string(reinterpret_cast<std::uintptr_t>(this)) + "x" + std::to_string(++mTokens); }

    [[nodiscard]] Message call(const char* member) const {
        sd_bus_message* message = nullptr;
        check(sd_bus_message_new_method_call(mBus.get(), &message, kService, kPath, kShortcuts, member), "cannot ask the portal");
        return Message(message);
    }

    void send(const Message& message, const std::string& token) {
        const char* unique = nullptr;
        check(sd_bus_get_unique_name(mBus.get(), &unique), "cannot ask the portal");
        std::string sender(unique + 1);
        std::replace(sender.begin(), sender.end(), '.', '_');
        mRequest = std::string(kPath) + "/request/" + sender + "/" + token;
        check(sd_bus_call_async(mBus.get(), nullptr, message.get(), &onReply, this, 0), "cannot ask the portal");
        check(sd_bus_message_get_cookie(message.get(), &mCall), "cannot ask the portal");
    }

    void update() {
        const std::lock_guard lock(mMutex);
        if (!mChanged || !mRunning.load() || !mRequest.empty()) return;
        mChanged = false;
        close();
        if (mBindings.empty()) return;
        const auto token = nextToken();
        const auto message = call("CreateSession");
        check(sd_bus_message_append(message.get(), "a{sv}", 2, "handle_token", "s", token.c_str(), "session_handle_token", "s", token.c_str()),
              "cannot ask the portal");
        mBinding = false;
        send(message, token);
    }

    void close() {
        if (mSession.empty()) return;
        sd_bus_call_method_async(mBus.get(), nullptr, kService, mSession.c_str(), "org.freedesktop.portal.Session", "Close", nullptr, nullptr, "");
        forget();
    }

    void forget() {
        mSession.clear();
        mRequest.clear();
        for (auto& binding : mBindings) event(mCalls, binding, false);
    }

    void bind() {
        const auto token = nextToken();
        const auto message = call("BindShortcuts");
        auto* raw = message.get();
        check(sd_bus_message_append(raw, "o", mSession.c_str()), "cannot ask the portal");
        check(sd_bus_message_open_container(raw, 'a', "(sa{sv})"), "cannot ask the portal");
        for (const auto& binding : mBindings) {
            const auto id = binding.combo.toString();
            check(sd_bus_message_append(raw, "(sa{sv})", id.c_str(), 2, "description", "s", id.c_str(), "preferred_trigger", "s",
                                        trigger(binding.combo).c_str()),
                  "cannot ask the portal");
        }
        check(sd_bus_message_close_container(raw), "cannot ask the portal");
        check(sd_bus_message_append(raw, "sa{sv}", "", 1, "handle_token", "s", token.c_str()), "cannot ask the portal");
        mBinding = true;
        send(message, token);
    }

    void response(sd_bus_message* message) {
        const char* path = sd_bus_message_get_path(message);
        if (!path || mRequest != path) return;
        mRequest.clear();
        std::uint32_t code = 2;
        check(sd_bus_message_read(message, "u", &code), "strange answer from the portal");
        if (code != 0) {
            LMLogger::warn("LMHotkey") << (code == 1 ? "the user did not allow the hotkeys" : "the desktop refused the hotkeys");
            close();
            return;
        }
        if (mBinding) return;
        check(sd_bus_message_enter_container(message, 'a', "{sv}"), "strange answer from the portal");
        while (sd_bus_message_enter_container(message, 'e', "sv") > 0) {
            const char* key = nullptr;
            check(sd_bus_message_read(message, "s", &key), "strange answer from the portal");
            if (std::string_view(key) == "session_handle") {
                const char* type = nullptr;
                const char* value = nullptr;
                check(sd_bus_message_peek_type(message, nullptr, &type), "strange answer from the portal");
                check(sd_bus_message_read(message, "v", type, &value), "strange answer from the portal");
                if (std::string_view(type) == "s" || std::string_view(type) == "o") mSession = value;
            } else {
                check(sd_bus_message_skip(message, "v"), "strange answer from the portal");
            }
            check(sd_bus_message_exit_container(message), "strange answer from the portal");
        }
        if (mSession.empty()) throw LMException("LMHotkey: strange answer from the portal");
        if (mChanged) return;
        bind();
    }

    void activation(sd_bus_message* message, bool pressed) {
        const char* session = nullptr;
        const char* id = nullptr;
        check(sd_bus_message_read(message, "os", &session, &id), "strange signal from the portal");
        if (mSession != session) return;
        for (auto& binding : mBindings) {
            if (binding.combo.toString() == id) event(mCalls, binding, pressed);
        }
    }

    template <typename Action>
    static int guarded(void* userdata, Action&& action) noexcept {
        auto& self = *static_cast<PortalHotkeys*>(userdata);
        try {
            const std::lock_guard lock(self.mMutex);
            action(self);
        } catch (const std::exception& error) {
            LMLogger::err("LMHotkey") << error;
        }
        return 0;
    }

    static int onReply(sd_bus_message* message, void* userdata, sd_bus_error*) {
        return guarded(userdata, [&](PortalHotkeys& self) {
            std::uint64_t answered = 0;
            if (sd_bus_message_get_reply_cookie(message, &answered) < 0 || answered != self.mCall) return;
            if (const auto* error = sd_bus_message_get_error(message)) {
                self.mRequest.clear();
                LMLogger::err("LMHotkey") << "the desktop refused the hotkeys: " << (error->message ? error->message : error->name);
                self.close();
                return;
            }
            const char* path = nullptr;
            if (!self.mRequest.empty() && sd_bus_message_read(message, "o", &path) > 0) self.mRequest = path;
        });
    }

    static int onResponse(sd_bus_message* message, void* userdata, sd_bus_error*) {
        return guarded(userdata, [&](PortalHotkeys& self) { self.response(message); });
    }
    static int onActivated(sd_bus_message* message, void* userdata, sd_bus_error*) {
        return guarded(userdata, [&](PortalHotkeys& self) { self.activation(message, true); });
    }
    static int onDeactivated(sd_bus_message* message, void* userdata, sd_bus_error*) {
        return guarded(userdata, [&](PortalHotkeys& self) { self.activation(message, false); });
    }
    static int onClosed(sd_bus_message* message, void* userdata, sd_bus_error*) {
        return guarded(userdata, [&](PortalHotkeys& self) {
            const char* path = sd_bus_message_get_path(message);
            if (!path || self.mSession.empty() || self.mSession != path) return;
            self.forget();
            LMLogger::warn("LMHotkey") << "the desktop took the hotkeys back";
        });
    }
    static int onRestart(sd_bus_message* message, void* userdata, sd_bus_error*) {
        return guarded(userdata, [&](PortalHotkeys& self) {
            const char* name = nullptr;
            const char* before = nullptr;
            const char* now = nullptr;
            check(sd_bus_message_read(message, "sss", &name, &before, &now), "strange signal from the session bus");
            if (*before) self.forget();
            if (!*now) return;
            if (!self.mAppId.empty()) {
                sd_bus_call_method_async(self.mBus.get(), nullptr, kService, kPath, kRegistry, "Register", nullptr, nullptr, "sa{sv}", self.mAppId.c_str(), 0);
            }
            self.mChanged = true;
        });
    }

    std::unique_ptr<sd_bus, BusDeleter> mBus{};
    const std::string mAppId = appId();
    std::string mSession{};
    std::string mRequest{};
    std::uint64_t mCall = 0;
    Calls mCalls{};
    unsigned mTokens = 0;
    bool mChanged = false;
    bool mBinding = false;
};

}

std::unique_ptr<WaylandHotkeys> openPortal() {
    try {
        return std::make_unique<PortalHotkeys>();
    } catch (const LMException&) {
        return nullptr;
    }
}

}

#else

namespace lmaic::hotkey {

std::unique_ptr<WaylandHotkeys> openPortal() { return nullptr; }

}

#endif
// LMAIC framework
