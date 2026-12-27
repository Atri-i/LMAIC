// LMAIC framework
#include <LMAIC/LMHotkey.h>
#include <LMAIC/LMJson.h>
#include <LMAIC/LMString.h>

#include <poll.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <iostream>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifdef LMAIC_PORTAL_TEST
#include <systemd/sd-bus.h>
#endif

namespace {

using namespace std::chrono_literals;

int gFailures = 0;

void expect(bool condition, const std::string& what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++gFailures;
    }
}

bool wait(const std::function<bool()>& ready) {
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (!ready() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(2ms);
    return ready();
}

class Record {
public:
    std::function<void(bool)> handler(std::string name) {
        return [this, name = std::move(name)](bool pressed) { add(name + (pressed ? "+" : "-")); };
    }
    void add(const std::string& text) {
        const std::lock_guard lock(mMutex);
        mText += text + " ";
    }
    bool is(const std::string& wanted) {
        const bool same = wait([&] { return text() == wanted; });
        if (!same) std::cerr << "got: " << text() << ", wanted: " << wanted << '\n';
        const std::lock_guard lock(mMutex);
        mText.clear();
        return same;
    }

private:
    std::string text() {
        const std::lock_guard lock(mMutex);
        return mText;
    }
    std::mutex mMutex{};
    std::string mText{};
};

class FakeSway {
public:
    FakeSway() {
        std::string pattern = (std::filesystem::temp_directory_path() / "lmaic-sway-XXXXXX").string();
        if (!::mkdtemp(pattern.data())) throw std::runtime_error("mkdtemp failed");
        mDirectory = pattern;
        const auto path = (mDirectory / "socket").string();
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        std::strncpy(address.sun_path, path.c_str(), sizeof(address.sun_path) - 1);
        mListener = ::socket(AF_UNIX, SOCK_STREAM, 0);
        if (::bind(mListener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 || ::listen(mListener, 8) != 0) {
            throw std::runtime_error("cannot listen");
        }
        ::setenv("SWAYSOCK", path.c_str(), 1);
        mThread = std::thread([this] { serve(); });
    }
    ~FakeSway() {
        mEnd = true;
        mThread.join();
        disconnect();
        ::close(mListener);
        ::unsetenv("SWAYSOCK");
        std::error_code ignored;
        std::filesystem::remove_all(mDirectory, ignored);
    }

    void press(const std::string& combo, bool pressed) {
        const std::lock_guard lock(mMutex);
        const auto key = (pressed ? "--to-code " : "--to-code --release ") + combo + " ";
        for (const auto& binding : mBindings) {
            if (!binding.starts_with(key)) continue;
            LMJson event;
            event["change"] = "run";
            event["binding"]["command"] = binding.substr(key.size());
            for (const int client : mSubscribed) send(client, 0x80000005u, event.dump());
        }
    }
    std::atomic_bool old{false};
    std::atomic_bool late{false};
    void reload(const std::string& added = {}) {
        const std::lock_guard lock(mMutex);
        mBindings.clear();
        if (!added.empty()) mBindings.insert("--to-code " + added);
        mAdded = added.empty() ? "" : "bindsym --to-code " + added + "\n";
        for (const int client : mSubscribed) send(client, 0x80000000u, R"({"change":"reload"})");
    }
    void workspaceEvent(const std::string& payload) {
        const std::lock_guard lock(mMutex);
        for (const int client : mSubscribed) send(client, 0x80000000u, payload);
    }
    bool has(const std::string& binding) {
        const std::lock_guard lock(mMutex);
        return mBindings.contains(binding);
    }
    std::size_t bindings() {
        const std::lock_guard lock(mMutex);
        return mBindings.size();
    }
    void disconnect() {
        const std::lock_guard lock(mMutex);
        for (const int client : mClients) ::close(client);
        mClients.clear();
        mSubscribed.clear();
    }

private:
    static void send(int client, std::uint32_t type, const std::string& payload) {
        std::string message = "i3-ipc";
        const auto size = static_cast<std::uint32_t>(payload.size());
        message.append(reinterpret_cast<const char*>(&size), 4).append(reinterpret_cast<const char*>(&type), 4).append(payload);
        static_cast<void>(::send(client, message.data(), message.size(), MSG_NOSIGNAL));
    }

    void answer(int client, std::uint32_t type, const std::string& text) {
        if (type == 2) {
            mSubscribed.insert(client);
            send(client, type, R"({"success":true})");
        } else if (type == 9) {
            LMJson config;
            config["config"] = "set $mod Mod4\n# bindsym $mod+c exit\nbindsym --locked $mod+Shift+q kill\n"
                               "mode \"resize\" {\n bindsym $mod+r mode default\n}\nbindsym {\n $mod+e exec e\n}\n"
                               "# Latin-1\nset $hyper $mod+Control\nbindsym $hyper+h exec h\n" + mAdded;
            if (late.exchange(false)) std::this_thread::sleep_for(5500ms);
            send(client, type, LMString::replaceAll(config.dump(), "Latin-1", "\xE9t\xE9"));
        } else {
            const auto noRepeat = text.find("--no-repeat ");
            if (noRepeat != std::string::npos && old) return send(client, type, R"([{"success":false}])");
            if (text.starts_with("bindsym ")) mBindings.insert(LMString::replaceAll(text.substr(8), "--no-repeat ", ""));
            if (text.starts_with("unbindsym ")) std::erase_if(mBindings, [&](const auto& binding) { return binding.starts_with(text.substr(10) + " "); });
            send(client, type, text.find("F23") == std::string::npos ? R"([{"success":true}])" : R"([{"success":false}])");
        }
    }

    void serve() {
        while (!mEnd) {
            std::vector<pollfd> fds{{mListener, POLLIN, 0}};
            {
                const std::lock_guard lock(mMutex);
                for (const int client : mClients) fds.push_back({client, POLLIN, 0});
            }
            if (::poll(fds.data(), fds.size(), 5) <= 0) continue;
            const std::lock_guard lock(mMutex);
            if (fds[0].revents) mClients.insert(::accept(mListener, nullptr, nullptr));
            for (std::size_t i = 1; i < fds.size(); ++i) {
                if (!fds[i].revents || !mClients.contains(fds[i].fd)) continue;
                char header[14];
                if (::recv(fds[i].fd, header, sizeof(header), MSG_WAITALL) != sizeof(header)) {
                    ::close(fds[i].fd);
                    mClients.erase(fds[i].fd);
                    mSubscribed.erase(fds[i].fd);
                    continue;
                }
                std::uint32_t size = 0;
                std::uint32_t type = 0;
                std::memcpy(&size, header + 6, 4);
                std::memcpy(&type, header + 10, 4);
                std::string text(size, '\0');
                if (size > 0 && ::recv(fds[i].fd, text.data(), size, MSG_WAITALL) != static_cast<ssize_t>(size)) continue;
                answer(fds[i].fd, type, text);
            }
        }
    }

    std::filesystem::path mDirectory{};
    int mListener = -1;
    std::mutex mMutex{};
    std::set<int> mClients{};
    std::set<int> mSubscribed{};
    std::set<std::string> mBindings{};
    std::string mAdded{};
    std::atomic_bool mEnd{false};
    std::thread mThread{};
};

void swayHotkeys() {
    FakeSway sway;
    expect(lmaic::hotkey::displayAvailable(), "sway is enough for hotkeys");
    Record record;
    {
        LMHotkey hotkey;
        expect(hotkey.backend() == "sway" && hotkey.detectableAutoRepeat(), "sway is chosen");
        expect(hotkey.add("super+z", record.handler("z")), "free combination");
        expect(!hotkey.add("super+shift+q", record.handler("q")) && !hotkey.add("super+e", record.handler("e")), "combination from the config of sway is taken");
        expect(hotkey.add("super+c", record.handler("c")) && hotkey.add("super+r", record.handler("r")), "comments and modes do not count");
        expect(!hotkey.add("F23", record.handler("F23")), "refusal of sway");
        expect(!hotkey.add("super+ctrl+h", record.handler("h")), "variable made of another variable");
        {
            LMHotkey other;
            expect(!other.add("super+c", record.handler("other")) && other.add("super+o", record.handler("o")), "two objects do not share a combination");
            hotkey.remove("super+c");
            expect(other.add("super+c", record.handler("other")), "free after the first object gave it back");
        }
        hotkey.remove("super+r");
        expect(sway.bindings() == 2, "one press and one release binding are left");
        sway.press("Mod4+z", true);
        std::this_thread::sleep_for(300ms);
        hotkey.start();
        expect(hotkey.running() && record.is(""), "no calls before start");
        sway.press("Mod4+z", false);
        expect(record.is(""), "no release without its press");
        for (int round = 0; round < 2; ++round) sway.press("Mod4+z", true);
        sway.press("Mod4+z", false);
        expect(record.is("z+ z- z+ z- "), "a release that sway forgot comes before the next press");
        sway.old = true;
        hotkey.remove("super+z");
        expect(hotkey.add("super+z", record.handler("z")), "sway without --no-repeat");
        for (int repeat = 0; repeat < 5; ++repeat) sway.press("Mod4+z", true);
        sway.press("Mod4+z", false);
        expect(record.is("z+ z- "), "a held key is one press");
        sway.press("Mod4+z", true);
        expect(record.is("z+ "), "held before a reload");
        sway.reload();
        expect(wait([&] { return sway.bindings() == 2; }), "combinations come back after a reload");
        expect(record.is("z- "), "a reload ends the press");
        expect(hotkey.add("super+z", [&](bool pressed) {
            if (!pressed) return;
            hotkey.stop();
            hotkey.start();
            record.add("restart");
            throw std::runtime_error("handler failed");
        }), "replace the handler");
        for (int round = 0; round < 3; ++round) {
            for (int repeat = 0; repeat < 5; ++repeat) sway.press("Mod4+z", true);
            sway.press("Mod4+z", false);
            std::this_thread::sleep_for(20ms);
            expect(record.is("restart "), "restart in a handler, once for a held key");
        }
        expect(hotkey.add("super+z", record.handler("z")), "plain handler again");
        sway.workspaceEvent("{\"change\":\"title\",\"current\":{\"name\":\"\xE9t\xE9\"}}");
        sway.workspaceEvent("{oops");
        sway.press("Mod4+z", true);
        sway.press("Mod4+z", false);
        expect(record.is("z+ z- "), "a window title that is not UTF-8 does no harm");
        sway.late = true;
        expect(!hotkey.add("super+n", record.handler("n")), "sway answers too late");
        expect(!hotkey.add("F23", record.handler("F23")), "refusal after a late answer");
        expect(!hotkey.add("super+shift+q", record.handler("q")), "a late answer is not taken for the next one");
        expect(hotkey.add("super+n", record.handler("n")), "sway answers in time again");
        sway.reload("Mod4+n exec n");
        expect(wait([&] { return sway.bindings() == 3; }), "a reload with a new combination of the user");
        hotkey.stop();
        expect(!hotkey.running(), "stopped");
        sway.press("Mod4+z", true);
        std::this_thread::sleep_for(50ms);
        expect(record.is(""), "no calls after stop");
    }
    expect(sway.bindings() == 1 && sway.has("--to-code Mod4+n exec n"), "the destructor gives combinations back, but not those of the user");
    LMHotkey lost;
    lost.start();
    sway.disconnect();
    expect(wait([&] { return !lost.running(); }), "a lost connection ends the calls");
    expect(!lost.add("super+z", record.handler("z")), "nothing to add to after a lost connection");
}

#ifdef LMAIC_PORTAL_TEST

class FakePortal {
public:
    FakePortal() {
        static const sd_bus_vtable shortcuts[] = {
            SD_BUS_VTABLE_START(0),
            SD_BUS_METHOD("CreateSession", "a{sv}", "o", &FakePortal::create, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_METHOD("BindShortcuts", "oa(sa{sv})sa{sv}", "o", &FakePortal::bind, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_PROPERTY("version", "u", &FakePortal::version, 0, SD_BUS_VTABLE_PROPERTY_CONST),
            SD_BUS_VTABLE_END,
        };
        static const sd_bus_vtable registry[] = {
            SD_BUS_VTABLE_START(0),
            SD_BUS_METHOD("Register", "sa{sv}", "", &FakePortal::enroll, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_VTABLE_END,
        };
        const char* path = "/org/freedesktop/portal/desktop";
        if (sd_bus_open_user(&mBus) < 0 ||
            sd_bus_add_object_vtable(mBus, nullptr, path, "org.freedesktop.portal.GlobalShortcuts", shortcuts, this) < 0 ||
            sd_bus_add_object_vtable(mBus, nullptr, path, "org.freedesktop.host.portal.Registry", registry, this) < 0 ||
            sd_bus_request_name(mBus, "org.freedesktop.portal.Desktop", 0) < 0) {
            throw std::runtime_error("no private bus");
        }
        mThread = std::thread([this] {
            while (!mEnd) {
                {
                    const std::lock_guard lock(mMutex);
                    while (sd_bus_process(mBus, nullptr) > 0) {
                    }
                }
                sd_bus_wait(mBus, 5000);
            }
        });
    }
    ~FakePortal() {
        mEnd = true;
        mThread.join();
        sd_bus_flush_close_unref(mBus);
    }

    void press(const std::string& id, bool pressed) {
        const std::lock_guard lock(mMutex);
        sd_bus_emit_signal(mBus, "/org/freedesktop/portal/desktop", "org.freedesktop.portal.GlobalShortcuts", pressed ? "Activated" : "Deactivated",
                           "osta{sv}", mSession.c_str(), id.c_str(), std::uint64_t{1}, 0);
        sd_bus_flush(mBus);
    }
    void takeBack() {
        const std::lock_guard lock(mMutex);
        sd_bus_emit_signal(mBus, mSession.c_str(), "org.freedesktop.portal.Session", "Closed", "a{sv}", 0);
        sd_bus_flush(mBus);
    }
    std::string bound() {
        const std::lock_guard lock(mMutex);
        return mBound;
    }
    std::string id() {
        const std::lock_guard lock(mMutex);
        return mId;
    }
    void restart() {
        const std::lock_guard lock(mMutex);
        mBound.clear();
        mId.clear();
        mSession.clear();
        sd_bus_release_name(mBus, "org.freedesktop.portal.Desktop");
        sd_bus_request_name(mBus, "org.freedesktop.portal.Desktop", 0);
    }
    std::atomic_uint answer{0};
    std::atomic_bool replyLast{false};
    std::atomic_bool closeInstead{false};

private:
    static std::string request(sd_bus_message* message, const std::string& token) {
        std::string sender = sd_bus_message_get_sender(message) + 1;
        for (auto& c : sender) c = c == '.' ? '_' : c;
        return "/org/freedesktop/portal/desktop/request/" + sender + "/" + token;
    }

    static std::string option(sd_bus_message* message, std::string_view wanted) {
        std::string found;
        sd_bus_message_enter_container(message, 'a', "{sv}");
        while (sd_bus_message_enter_container(message, 'e', "sv") > 0) {
            const char* key = nullptr;
            const char* value = nullptr;
            sd_bus_message_read(message, "s", &key);
            if (key == wanted && sd_bus_message_read(message, "v", "s", &value) > 0) found = value;
            else if (key != wanted) sd_bus_message_skip(message, "v");
            sd_bus_message_exit_container(message);
        }
        sd_bus_message_exit_container(message);
        return found;
    }

    static int create(sd_bus_message* message, void* userdata, sd_bus_error*) {
        auto& self = *static_cast<FakePortal*>(userdata);
        const auto path = request(message, option(message, "handle_token"));
        self.mSession = "/org/freedesktop/portal/desktop/session/test/" + std::to_string(++self.mSessions);
        const auto respond = [&] {
            return sd_bus_emit_signal(self.mBus, path.c_str(), "org.freedesktop.portal.Request", "Response", "ua{sv}", self.answer.load(), 2, "other", "u",
                                      7, "session_handle", "s", self.mSession.c_str());
        };
        if (!self.replyLast) {
            sd_bus_reply_method_return(message, "o", path.c_str());
            return respond();
        }
        respond();
        sd_bus_flush(self.mBus);
        std::this_thread::sleep_for(50ms);
        return sd_bus_reply_method_return(message, "o", path.c_str());
    }

    static int bind(sd_bus_message* message, void* userdata, sd_bus_error*) {
        auto& self = *static_cast<FakePortal*>(userdata);
        const char* session = nullptr;
        const char* parent = nullptr;
        std::string bound;
        sd_bus_message_read(message, "o", &session);
        sd_bus_message_enter_container(message, 'a', "(sa{sv})");
        while (sd_bus_message_enter_container(message, 'r', "sa{sv}") > 0) {
            const char* id = nullptr;
            sd_bus_message_read(message, "s", &id);
            bound += std::string(id) + "=" + option(message, "preferred_trigger") + ";";
            sd_bus_message_exit_container(message);
        }
        sd_bus_message_exit_container(message);
        sd_bus_message_read(message, "s", &parent);
        const auto path = request(message, option(message, "handle_token"));
        if (!self.replyLast) sd_bus_reply_method_return(message, "o", path.c_str());
        if (self.closeInstead.exchange(false)) {
            self.mBound = "closed";
            return sd_bus_emit_signal(self.mBus, session, "org.freedesktop.portal.Session", "Closed", "a{sv}", 0);
        }
        sd_bus_emit_signal(self.mBus, path.c_str(), "org.freedesktop.portal.Request", "Response", "ua{sv}", 0, 0);
        if (self.replyLast) sd_bus_reply_method_return(message, "o", path.c_str());
        self.mBound = self.mSession == session ? bound : "wrong session";
        return 1;
    }

    static int enroll(sd_bus_message* message, void* userdata, sd_bus_error*) {
        const char* id = nullptr;
        sd_bus_message_read(message, "s", &id);
        static_cast<FakePortal*>(userdata)->mId = id;
        return sd_bus_reply_method_return(message, "");
    }

    static int version(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply, void*, sd_bus_error*) {
        return sd_bus_message_append(reply, "u", 1);
    }

    sd_bus* mBus = nullptr;
    std::mutex mMutex{};
    std::string mSession{};
    std::string mBound{};
    std::string mId{};
    int mSessions = 0;
    std::atomic_bool mEnd{false};
    std::thread mThread{};
};

void portalHotkeys() {
    FakePortal portal;
    Record record;
    lmaic::hotkey::setAppId("org.example.Test");
    LMHotkey hotkey;
    expect(hotkey.backend() == "portal" && portal.id() == "org.example.Test", "portal is chosen and gets the application id");
    expect(hotkey.add("super+z", record.handler("z")), "combination for the portal");
    expect(!hotkey.add("mod3+z", record.handler("m")), "mod3 cannot be written for the portal");
    std::this_thread::sleep_for(50ms);
    expect(portal.bound().empty(), "the user is asked only after start");
    hotkey.start();
    expect(wait([&] { return portal.bound() == "super + z=LOGO+z;"; }), "combination is bound: " + portal.bound());
    portal.press("super + z", true);
    portal.press("super + z", true);
    portal.press("super + z", false);
    expect(record.is("z+ z- "), "press and release");
    expect(hotkey.add("ctrl+alt+space", record.handler("s")), "one more combination");
    expect(wait([&] { return portal.bound() == "super + z=LOGO+z;ctrl + alt + space=CTRL+ALT+space;"; }), "both are bound: " + portal.bound());
    portal.press("ctrl + alt + space", true);
    portal.press("ctrl + alt + space", false);
    expect(record.is("s+ s- "), "added combination");
    hotkey.remove("super+z");
    expect(wait([&] { return portal.bound() == "ctrl + alt + space=CTRL+ALT+space;"; }), "removed combination: " + portal.bound());
    expect(hotkey.add("ctrl+alt+space", [&](bool pressed) {
        if (!pressed) return record.add("up");
        hotkey.stop();
        hotkey.start();
        record.add("restart");
    }), "replace the handler");
    for (int round = 0; round < 3; ++round) {
        portal.press("ctrl + alt + space", true);
        portal.press("ctrl + alt + space", false);
        expect(record.is("restart up "), "restart in a handler");
    }
    expect(hotkey.add("ctrl+alt+space", record.handler("s")), "plain handler again");
    portal.press("ctrl + alt + space", true);
    expect(record.is("s+ "), "held");
    hotkey.stop();
    portal.press("ctrl + alt + space", false);
    portal.press("ctrl + alt + space", true);
    std::this_thread::sleep_for(50ms);
    expect(record.is(""), "no calls after stop");
    portal.takeBack();
    hotkey.start();
    portal.answer = 1;
    expect(hotkey.add("F9", record.handler("9")), "refusal comes later");
    std::this_thread::sleep_for(100ms);
    portal.answer = 0;
    expect(hotkey.add("F10", record.handler("10")), "ask again after a refusal");
    expect(wait([&] { return portal.bound().ends_with("F9=F9;F10=F10;"); }), "a refusal is not final: " + portal.bound());
    portal.replyLast = true;
    hotkey.remove("F9");
    expect(wait([&] { return portal.bound().ends_with("space;F10=F10;"); }), "answer before the reply: " + portal.bound());
    hotkey.remove("F10");
    expect(wait([&] { return portal.bound().ends_with("space;"); }), "change after an answer before the reply: " + portal.bound());
    portal.replyLast = false;
    portal.closeInstead = true;
    expect(hotkey.add("F9", record.handler("9")), "session closed during the question");
    expect(wait([&] { return portal.bound() == "closed"; }), "session is closed");
    expect(wait([&] {
        hotkey.stop();
        hotkey.start();
        return portal.bound().ends_with("space;F9=F9;");
    }), "start asks again: " + portal.bound());
    portal.restart();
    expect(wait([&] { return portal.bound().ends_with("space;F9=F9;") && portal.id() == "org.example.Test"; }), "ask again after a restart of the portal");
    portal.press("F9", true);
    expect(record.is("9+ "), "works after a restart of the portal");
    portal.restart();
    expect(record.is("9- "), "a restart of the portal ends the press");
}

#endif

}

int main() {
    ::setenv("WAYLAND_DISPLAY", "lmaic-test", 1);
    ::unsetenv("DISPLAY");
    ::unsetenv("SWAYSOCK");
    try {
        swayHotkeys();
#ifdef LMAIC_PORTAL_TEST
        if (std::getenv("LMAIC_PRIVATE_BUS")) portalHotkeys();
        else std::cout << "no private bus, portal tests skipped\n";
#endif
    } catch (const std::exception& error) {
        std::cerr << "Unexpected error: " << error.what() << '\n';
        return 1;
    }
    if (gFailures) return 1;
    std::cout << "LMHotkey Wayland tests passed\n";
    return 0;
}
// LMAIC framework
