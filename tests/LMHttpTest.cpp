// LMAIC framework
#include <LMAIC/LMHttp.h>

#include "LMTestPlatform.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

int gFailures = 0;

void expect(bool condition, std::string_view what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++gFailures;
    }
}

class OneShotServer {
public:
    explicit OneShotServer(std::function<void(lmtest::Socket client, const std::string& request)> handler) {
        lmtest::initSockets();
        mSocket = socket(AF_INET, SOCK_STREAM, 0);
        int yes = 1;
        setsockopt(mSocket, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof(yes));
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address.sin_port = 0;
        bind(mSocket, reinterpret_cast<sockaddr*>(&address), sizeof(address));
        socklen_t length = sizeof(address);
        getsockname(mSocket, reinterpret_cast<sockaddr*>(&address), &length);
        mPort = ntohs(address.sin_port);
        listen(mSocket, 1);
        mThread = std::thread([this, handler = std::move(handler)] {
            const lmtest::Socket client = accept(mSocket, nullptr, nullptr);
            if (client == lmtest::kNoSocket) {
                return;
            }
            std::string request;
            char buffer[4096];
            while (true) {
                const auto headerEnd = request.find("\r\n\r\n");
                if (headerEnd != std::string::npos) {
                    const auto lengthAt = request.find("Content-Length: ");
                    size_t bodyLength = 0;
                    if (lengthAt != std::string::npos && lengthAt < headerEnd) {
                        bodyLength = std::stoul(request.substr(lengthAt + 16));
                    }
                    if (request.size() >= headerEnd + 4 + bodyLength) {
                        break;
                    }
                }
                const auto received = recv(client, buffer, sizeof(buffer), 0);
                if (received <= 0) {
                    break;
                }
                request.append(buffer, static_cast<size_t>(received));
            }
            handler(client, request);
            lmtest::stopSocket(client);
        });
    }

    ~OneShotServer() {
        lmtest::wakeSocket(mSocket);
        if (mThread.joinable()) {
            mThread.join();
        }
        lmtest::releaseSocket(mSocket);
    }

    [[nodiscard]] std::string url(std::string_view path = "/") const {
        return "http://127.0.0.1:" + std::to_string(mPort) + std::string(path);
    }

private:
    lmtest::Socket mSocket = lmtest::kNoSocket;
    int mPort = 0;
    std::thread mThread;
};

void sendAll(lmtest::Socket client, const std::string& data) {
    ::send(client, data.data(), static_cast<int>(data.size()), lmtest::kSendFlags);
}

std::string httpResponse(int status, const std::string& body) {
    return "HTTP/1.1 " + std::to_string(status) + " X\r\nContent-Length: " + std::to_string(body.size()) +
           "\r\nConnection: close\r\n\r\n" + body;
}

class PathServer {
public:
    using Handler = std::function<void(lmtest::Socket client, const std::string& request)>;

    explicit PathServer(Handler handler) : mHandler(std::move(handler)) {
        lmtest::initSockets();
        mSocket = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t length = sizeof(address);
        bind(mSocket, reinterpret_cast<sockaddr*>(&address), sizeof(address));
        getsockname(mSocket, reinterpret_cast<sockaddr*>(&address), &length);
        mPort = ntohs(address.sin_port);
        listen(mSocket, 16);
        mThread = std::thread([this] {
            while (true) {
                const lmtest::Socket client = accept(mSocket, nullptr, nullptr);
                if (client == lmtest::kNoSocket) return;
                std::lock_guard lock(mMutex);
                mClients.push_back(client);
                mWorkers.emplace_back([this, client] { serve(client); });
            }
        });
    }

    PathServer(const PathServer&) = delete;
    PathServer& operator=(const PathServer&) = delete;

    ~PathServer() {
        lmtest::wakeSocket(mSocket);
        mThread.join();
        lmtest::releaseSocket(mSocket);
        for (const auto client : mClients) lmtest::wakeSocket(client);
        for (auto& worker : mWorkers) worker.join();
        for (const auto client : mClients) lmtest::releaseSocket(client);
    }

    [[nodiscard]] std::string address() const { return "127.0.0.1:" + std::to_string(mPort); }
    [[nodiscard]] std::string url(std::string_view path = "/") const { return "http://" + address() + std::string(path); }

    [[nodiscard]] std::vector<std::string> requests() const {
        std::lock_guard lock(mMutex);
        return mRequests;
    }

    [[nodiscard]] std::string request(std::string_view path) const {
        for (const auto& request : requests()) {
            if (request.find(" " + std::string(path) + " ") < request.find("\r\n")) return request;
        }
        return {};
    }

private:
    void serve(lmtest::Socket client) {
        std::string data;
        char buffer[4096];
        while (true) {
            const auto headerEnd = data.find("\r\n\r\n");
            if (headerEnd != std::string::npos) {
                const auto lengthAt = data.find("Content-Length: ");
                const std::size_t body = lengthAt < headerEnd ? std::stoul(data.substr(lengthAt + 16)) : 0;
                const std::size_t whole = headerEnd + 4 + body;
                if (data.size() >= whole) {
                    const std::string request = data.substr(0, whole);
                    data.erase(0, whole);
                    {
                        std::lock_guard lock(mMutex);
                        mRequests.push_back(request);
                    }
                    mHandler(client, request);
                    continue;
                }
            }
            const auto received = recv(client, buffer, sizeof(buffer), 0);
            if (received <= 0) return;
            data.append(buffer, static_cast<std::size_t>(received));
        }
    }

    Handler mHandler;
    lmtest::Socket mSocket = lmtest::kNoSocket;
    int mPort = 0;
    mutable std::mutex mMutex;
    std::vector<std::string> mRequests{};
    std::vector<lmtest::Socket> mClients{};
    std::vector<std::thread> mWorkers{};
    std::thread mThread;
};

std::string moved(int status, const std::string& location, const std::string& body = {}) {
    return "HTTP/1.1 " + std::to_string(status) + " X\r\nLocation: " + location + "\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
}

std::string page(const std::string& body) {
    return "HTTP/1.1 200 X\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
}

bool has(const std::string& text, std::string_view part) { return text.find(part) != std::string::npos; }

std::string errorOf(const LMHttpRequest& request) {
    try {
        static_cast<void>(LMHttp::perform(request));
    } catch (const LMHttpError& error) {
        return error.what();
    }
    return {};
}

void getReturnsBodyAndStatus() {
    std::string seen;
    {
        OneShotServer server([&](lmtest::Socket client, const std::string& request) {
            seen = request;
            sendAll(client, httpResponse(200, "hello"));
        });
        auto response = LMHttp::perform({.url = server.url("/ping"), .headers = {"X-Test: 1"}});
        expect(response.status == 200, "GET status 200");
        expect(response.ok(), "GET ok()");
        expect(response.body == "hello", "GET body");
    }
    expect(seen.starts_with("GET /ping "), "GET request line");
    expect(seen.find("X-Test: 1") != std::string::npos, "GET custom header sent");
}

void postSendsBody() {
    std::string seen;
    {
        OneShotServer server([&](lmtest::Socket client, const std::string& request) {
            seen = request;
            sendAll(client, httpResponse(400, R"({"error":"bad"})"));
        });
        auto response = LMHttp::perform({
            .url = server.url("/chat"),
            .method = LMHttpMethod::Post,
            .headers = {"Content-Type: application/json"},
            .body = R"({"q":"мур"})",
        });
        expect(response.status == 400, "POST keeps non-2xx status");
        expect(!response.ok(), "POST 400 is not ok()");
        expect(response.body == R"({"error":"bad"})", "POST error body kept");
    }
    expect(seen.starts_with("POST /chat "), "POST request line");
    expect(seen.ends_with(R"({"q":"мур"})"), "POST body sent as is");
}

void streamingGoesToCallback() {
    std::string streamed;
    OneShotServer server([](lmtest::Socket client, const std::string&) {
        sendAll(client, "HTTP/1.1 200 X\r\nConnection: close\r\n\r\n");
        sendAll(client, "data: 1\n\n");
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        sendAll(client, "data: 2\n\n");
    });
    auto response = LMHttp::perform({
        .url = server.url(),
        .onData = [&](std::string_view chunk) { streamed += chunk; },
    });
    expect(response.status == 200, "stream status");
    expect(streamed == "data: 1\n\ndata: 2\n\n", "stream chunks reach callback");
    expect(response.body.empty(), "stream body not duplicated into response");
}

void multipartSendsParts() {
    std::string seen;
    {
        OneShotServer server([&](lmtest::Socket client, const std::string& request) {
            seen = request;
            sendAll(client, httpResponse(200, "{}"));
        });
        LMHttp::perform({
            .url = server.url("/audio"),
            .method = LMHttpMethod::Post,
            .form = {{.name = "model", .value = "whisper"},
                     {.name = "file", .value = "OggS", .filename = "audio.ogg", .mimeType = "audio/ogg"}},
        });
    }
    expect(seen.find("multipart/form-data") != std::string::npos, "multipart content type");
    expect(seen.find(R"(name="model")") != std::string::npos, "multipart text part");
    expect(seen.find(R"(filename="audio.ogg")") != std::string::npos, "multipart file name");
    expect(seen.find("Content-Type: audio/ogg") != std::string::npos, "multipart file type");
}

void connectionRefusedThrows() {
    int port = 0;
    {
        OneShotServer server([](lmtest::Socket, const std::string&) {});
        port = std::stoi(server.url().substr(17));
    }
    bool threw = false;
    try {
        LMHttp::perform({.url = "http://127.0.0.1:" + std::to_string(port) + "/"});
    } catch (const LMHttpError&) {
        threw = true;
    }
    expect(threw, "transport error throws LMHttpError");
}

void timeoutThrows() {
    OneShotServer server([](lmtest::Socket, const std::string&) { std::this_thread::sleep_for(std::chrono::milliseconds(2500)); });
    bool threw = false;
    const auto start = std::chrono::steady_clock::now();
    try {
        LMHttp::perform({.url = server.url(), .timeout = std::chrono::seconds(1)});
    } catch (const LMHttpError&) {
        threw = true;
    }
    expect(threw, "timeout throws");
    expect(std::chrono::steady_clock::now() - start < std::chrono::seconds(2), "timeout respected");
}

void cancelStopsTransfer() {
    auto cancelled = std::make_shared<std::atomic_bool>(false);
    OneShotServer server([](lmtest::Socket client, const std::string&) {
        sendAll(client, "HTTP/1.1 200 X\r\nConnection: close\r\n\r\n");
        for (int i = 0; i < 30; ++i) {
            sendAll(client, "tick\n");
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    });
    std::string message;
    try {
        LMHttp::perform({
            .url = server.url(),
            .onData = [&](std::string_view) { cancelled->store(true); },
            .cancelled = cancelled,
        });
    } catch (const LMHttpError& e) {
        message = e.what();
    }
    expect(message == "request cancelled", "cancel aborts with 'request cancelled'");
}

void callbackExceptionPropagates() {
    OneShotServer server([](lmtest::Socket client, const std::string&) {
        sendAll(client, "HTTP/1.1 200 OK\r\nContent-Length: 4\r\nConnection: close\r\n\r\ntest");
    });
    bool caught = false;
    try {
        LMHttp::perform({
            .url = server.url(),
            .onData = [](std::string_view) { throw std::logic_error("callback failure"); },
        });
    } catch (const std::logic_error& error) {
        caught = std::string_view(error.what()) == "callback failure";
    }
    expect(caught, "callback exception propagates after curl returns");
}

void redirectsFollowed() {
    std::string seen;
    OneShotServer target([&](lmtest::Socket client, const std::string& request) {
        seen = request;
        sendAll(client, httpResponse(200, "arrived"));
    });
    OneShotServer first([&](lmtest::Socket client, const std::string&) {
        sendAll(client, "HTTP/1.1 302 X\r\nLocation: " + target.url("/next?a=1") + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
    });
    const auto response = LMHttp::perform({
        .url = first.url("/start"),
        .method = LMHttpMethod::Post,
        .headers = {"Authorization: Bearer secret"},
        .body = "data",
    });
    expect(response.status == 200 && response.body == "arrived", "redirect followed");
    expect(seen.starts_with("GET /next?a=1 "), "302 turns POST into GET");
    expect(seen.find("secret") == std::string::npos, "Authorization is not sent to another origin");
}

void redirectsRefused() {
    OneShotServer server([](lmtest::Socket client, const std::string&) {
        sendAll(client, "HTTP/1.1 307 X\r\nLocation: http://127.0.0.1:9/next\r\nContent-Length: 4\r\nConnection: close\r\n\r\nmove");
    });
    const auto response = LMHttp::perform({.url = server.url(), .headers = {"x-api-key: secret"}, .redirects = false});
    expect(response.status == 307 && response.body == "move", "redirect is returned, not followed");
}

void relativeRedirects() {
    const std::pair<const char*, const char*> cases[] = {
        {"next", "/a/b/next"}, {"../up?x=1", "/a/up?x=1"}, {"/root", "/root"}, {"./same/./x", "/a/b/same/x"}, {"../../../top", "/top"}, {"?only=q", "/a/b/start?only=q"},
    };
    for (const auto& [location, expected] : cases) {
        std::string seen;
        lmtest::initSockets();
        const lmtest::Socket listener = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t length = sizeof(address);
        ::bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address));
        ::getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length);
        ::listen(listener, 2);
        std::thread server([&] {
            for (int step = 0; step < 2; ++step) {
                const lmtest::Socket client = ::accept(listener, nullptr, nullptr);
                char buffer[4096];
                const auto got = ::recv(client, buffer, sizeof(buffer), 0);
                if (step == 1 && got > 0) seen.assign(buffer, static_cast<std::size_t>(got));
                sendAll(client, step == 0 ? "HTTP/1.1 307 X\r\nLocation: " + std::string(location) + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"
                                          : httpResponse(200, "ok"));
                lmtest::stopSocket(client);
            }
        });
        const auto response = LMHttp::perform({.url = "http://127.0.0.1:" + std::to_string(ntohs(address.sin_port)) + "/a/b/start?old=1"});
        server.join();
        lmtest::closeSocket(listener);
        expect(response.body == "ok" && seen.starts_with("GET " + std::string(expected) + " "), std::string("relative redirect ") + location + ": " + seen.substr(0, 40));
    }
}

void truncatedBodyThrows() {
    OneShotServer server([](lmtest::Socket client, const std::string&) {
        sendAll(client, "HTTP/1.1 200 X\r\nContent-Length: 100\r\nConnection: close\r\n\r\nshort");
    });
    bool threw = false;
    try {
        LMHttp::perform({.url = server.url()});
    } catch (const LMHttpError&) {
        threw = true;
    }
    expect(threw, "truncated body throws");
}

void binaryBodies() {
    std::string seen;
    std::string payload(300000, '\0');
    for (std::size_t i = 0; i < payload.size(); ++i) payload[i] = static_cast<char>(i * 31);
    OneShotServer server([&](lmtest::Socket client, const std::string& request) {
        seen = request;
        sendAll(client, httpResponse(200, payload));
    });
    const auto response = LMHttp::perform({.url = server.url(), .method = LMHttpMethod::Post, .headers = {"Expect:"}, .body = payload});
    expect(seen.ends_with(payload), "large binary body sent");
    expect(response.body == payload, "large binary body received");
}

void cancelInterruptsSilentServer() {
    auto cancelled = std::make_shared<std::atomic_bool>(false);
    OneShotServer server([](lmtest::Socket, const std::string&) { std::this_thread::sleep_for(std::chrono::milliseconds(2500)); });
    std::thread canceller([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        cancelled->store(true);
    });
    const auto start = std::chrono::steady_clock::now();
    std::string message;
    try {
        LMHttp::perform({.url = server.url(), .cancelled = cancelled});
    } catch (const LMHttpError& e) {
        message = e.what();
    }
    const auto took = std::chrono::steady_clock::now() - start;
    canceller.join();
    expect(message == "request cancelled", "cancel while the server is silent");
    expect(took < std::chrono::milliseconds(1700), "cancel does not wait for the server");
}

void privateHeadersStayAtHome() {
    std::string home;
    PathServer other([&](lmtest::Socket client, const std::string&) { sendAll(client, moved(302, home + "/back")); });
    PathServer first([&](lmtest::Socket client, const std::string& request) {
        if (request.starts_with("GET /start ")) sendAll(client, moved(302, "/same"));
        else if (request.starts_with("GET /same ")) sendAll(client, moved(302, other.url("/other")));
        else sendAll(client, page("home"));
    });
    home = first.url("");
    const auto response = LMHttp::perform({
        .url = first.url("/start"),
        .headers = {"X-Api-Key: secret1", "authorization: secret2", "Cookie: secret3", "Accept: text/x-moon", "User-Agent: Luna/1.0", "Range: bytes=0-99",
                    "Accept-Language: ru\r\nX-Hidden: secret4"},
    });
    expect(response.body == "home", "redirect to another origin and back");
    const auto same = first.request("/same");
    expect(has(same, "secret1") && has(same, "secret2") && has(same, "secret3"), "headers kept inside one origin");
    for (const auto& request : {other.request("/other"), first.request("/back")}) {
        expect(!request.empty() && !has(request, "secret"), "private headers dropped after another origin: " + request);
        expect(has(request, "Accept: text/x-moon\r\n") && has(request, "User-Agent: Luna/1.0\r\n") && has(request, "Range: bytes=0-99\r\n"),
               "harmless headers kept: " + request);
    }
}

void redirectsKeepBody() {
    PathServer other([](lmtest::Socket client, const std::string&) { sendAll(client, page("stored")); });
    PathServer first([&](lmtest::Socket client, const std::string& request) {
        sendAll(client, moved(request.starts_with("POST /form ") ? 307 : 308, other.url(request.starts_with("POST /form ") ? "/form2" : "/json2")));
    });
    const auto json = LMHttp::perform({
        .url = first.url("/json"),
        .method = LMHttpMethod::Post,
        .headers = {"Content-Type: application/json", "X-Api-Key: secret"},
        .body = "{\"a\":1}",
    });
    const auto sent = other.request("/json2");
    expect(json.body == "stored" && sent.starts_with("POST ") && sent.ends_with("{\"a\":1}"), "308 keeps method and body");
    expect(has(sent, "Content-Type: application/json\r\n") && !has(sent, "secret"), "308 keeps only the type of the body");
    const auto form = LMHttp::perform({.url = first.url("/form"), .headers = {"X-Api-Key: secret"}, .form = {{.name = "part", .value = "moonlight"}}});
    const auto resent = other.request("/form2");
    expect(form.body == "stored" && resent.starts_with("POST ") && has(resent, "multipart/form-data; boundary=") && has(resent, "moonlight"), "307 sends the form again");
    expect(!has(resent, "secret"), "307 drops private headers");
}

void redirectBecomesGet() {
    PathServer server([](lmtest::Socket client, const std::string& request) {
        sendAll(client, request.starts_with("POST /form ") || request.starts_with("POST /json ") ? moved(303, "/done") : page("done"));
    });
    static_cast<void>(LMHttp::perform({.url = server.url("/json"), .method = LMHttpMethod::Post, .headers = {"Content-Type: application/json", "X-Api-Key: kept"}, .body = "{}"}));
    static_cast<void>(LMHttp::perform({.url = server.url("/form"), .form = {{.name = "part", .value = "moonlight"}}}));
    const auto requests = server.requests();
    expect(requests.size() == 4, "two redirects, four requests");
    for (const auto& request : requests) {
        if (request.starts_with("GET /done ")) expect(!has(request, "Content-") && request.ends_with("\r\n\r\n"), "GET after a redirect has no body: " + request);
    }
    expect(requests.size() > 1 && has(requests[1], "X-Api-Key: kept"), "GET after a redirect keeps other headers");
}

void redirectBodyIsHidden() {
    PathServer server([](lmtest::Socket client, const std::string& request) {
        if (request.starts_with("GET /sized ")) sendAll(client, moved(302, "/page", "old page"));
        else if (request.starts_with("GET /chunked ")) sendAll(client, "HTTP/1.1 302 X\r\nLocation: /page\r\nTransfer-Encoding: chunked\r\n\r\n3\r\nold\r\n0\r\n\r\n");
        else if (request.starts_with("GET /endless ")) sendAll(client, "HTTP/1.1 302 X\r\nLocation: /page\r\nConnection: close\r\n\r\nold page");
        else if (request.starts_with("GET /cut ")) sendAll(client, "HTTP/1.1 302 X\r\nLocation: /page\r\nConnection: close\r\nContent-Length: 99\r\n\r\nold");
        else sendAll(client, page("new"));
    });
    for (const char* path : {"/sized", "/chunked", "/endless", "/cut"}) {
        std::string streamed;
        const auto plain = LMHttp::perform({.url = server.url(path), .timeout = std::chrono::seconds(5)});
        const auto stream = LMHttp::perform({.url = server.url(path), .timeout = std::chrono::seconds(5), .onData = [&](std::string_view piece) { streamed += piece; }});
        expect(plain.status == 200 && plain.body == "new", std::string("redirect body not in the response: ") + path);
        expect(stream.status == 200 && stream.body.empty() && streamed == "new", std::string("redirect body not in onData: ") + path);
    }
}

void notModifiedIsNotFollowed() {
    PathServer server([](lmtest::Socket client, const std::string&) { sendAll(client, "HTTP/1.1 304 X\r\nLocation: /page\r\nETag: \"a\"\r\n\r\n"); });
    const auto response = LMHttp::perform({.url = server.url("/page"), .headers = {"If-None-Match: \"a\""}, .timeout = std::chrono::seconds(5)});
    expect(response.status == 304 && server.requests().size() == 1, "304 with Location is an answer, not a redirect");
    PathServer choice([](lmtest::Socket client, const std::string& request) {
        if (request.starts_with("GET /start ")) sendAll(client, moved(300, "/page"));
        else sendAll(client, page("whole"));
    });
    expect(LMHttp::perform({.url = choice.url("/start")}).body == "whole", "300 with Location is a redirect on every system");
}

void bodyLimit() {
    const std::string big(300'000, 'x');
    PathServer server([&](lmtest::Socket client, const std::string& request) {
        if (request.starts_with("GET /start ")) sendAll(client, "HTTP/1.1 302 X\r\nLocation: /ten\r\nContent-Length: 50\r\n\r\n" + std::string(50, 'r'));
        else if (request.starts_with("GET /ten ")) sendAll(client, page("0123456789"));
        else if (request.starts_with("GET /chunked ")) sendAll(client, "HTTP/1.1 200 X\r\nTransfer-Encoding: chunked\r\n\r\n6\r\n012345\r\n5\r\n67890\r\n0\r\n\r\n");
        else sendAll(client, page(big));
    });
    const auto limited = [&](const char* path, std::uint64_t limit) {
        return LMHttpRequest{.url = server.url(path), .timeout = std::chrono::seconds(5), .maxBodyBytes = limit};
    };
    expect(LMHttp::perform(limited("/big", 0)).body == big, "no limit by default");
    expect(LMHttp::perform(limited("/ten", 10)).body == "0123456789", "a body as long as the limit");
    expect(has(errorOf(limited("/ten", 9)), "longer than 9 bytes"), "a body longer than the limit");
    expect(has(errorOf(limited("/chunked", 10)), "longer than 10 bytes"), "limit without Content-Length");
    expect(LMHttp::perform(limited("/chunked", 11)).body.size() == 11, "several pieces within the limit");
    expect(LMHttp::perform(limited("/start", 10)).body == "0123456789", "the body of a redirect does not count");
    std::uint64_t streamed = 0;
    auto request = limited("/big", 100'000);
    request.onData = [&](std::string_view piece) { streamed += piece.size(); };
    expect(has(errorOf(request), "longer than 100000 bytes") && streamed <= 100'000, "onData never gets more than the limit");
}

void errorsHideCredentials() {
    for (const char* url : {"http://bob:secret@", "http://bob:secret@127.0.0.1:99999/", "bob:secret@x://127.0.0.1/", "ftp://bob:secret@127.0.0.1/", "http://bob:secret@[::1/"}) {
        const auto message = errorOf({.url = url});
        expect(!message.empty() && !has(message, "secret") && !has(message, "bob"), "error without credentials: " + message);
    }
}

#ifndef _WIN32
void redirectReusesConnection() {
    std::mutex mutex;
    std::set<lmtest::Socket> clients;
    PathServer server([&](lmtest::Socket client, const std::string& request) {
        {
            std::lock_guard lock(mutex);
            clients.insert(client);
        }
        if (request.starts_with("GET /chunked ")) sendAll(client, "HTTP/1.1 302 X\r\nLocation: /page\r\nTransfer-Encoding: chunked\r\n\r\n3\r\nold\r\n0\r\n\r\n");
        else if (request.starts_with("GET /sized ")) sendAll(client, moved(302, "/page", std::string(5000, 'x')));
        else sendAll(client, page("new"));
    });
    for (const char* path : {"/chunked", "/sized"}) {
        clients.clear();
        expect(LMHttp::perform({.url = server.url(path)}).body == "new", std::string("redirect followed: ") + path);
        expect(clients.size() == 1, std::string("connection used again after ") + path);
    }
}

void hugeRedirectBodyIsLeft() {
    std::atomic_bool stop{false};
    PathServer server([&](lmtest::Socket client, const std::string& request) {
        if (request.starts_with("GET /page ")) return sendAll(client, page("new"));
        const bool chunked = request.starts_with("GET /chunked ");
        sendAll(client, std::string("HTTP/1.1 302 X\r\nLocation: /page\r\n") + (chunked ? "Transfer-Encoding: chunked" : "Content-Length: 9000000000") + "\r\n\r\n");
        const std::string piece = chunked ? "1000\r\n" + std::string(4096, 'x') + "\r\n" : std::string(4096, 'x');
        while (!stop && ::send(client, piece.data(), piece.size(), lmtest::kSendFlags) > 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    });
    for (const char* path : {"/chunked", "/sized"}) {
        const auto error = errorOf({.url = server.url(path), .timeout = std::chrono::seconds(10)});
        expect(error.empty(), std::string("endless redirect body is left: ") + path + " " + error);
    }
    stop = true;
}
#endif

void redirectLimit() {
    PathServer server([](lmtest::Socket client, const std::string& request) {
        const int left = std::stoi(request.substr(5));
        sendAll(client, left > 0 ? moved(302, "/" + std::to_string(left - 1)) : page("end"));
    });
    expect(LMHttp::perform({.url = server.url("/30")}).body == "end", "30 redirects followed");
    const auto before = server.requests().size();
    expect(errorOf({.url = server.url("/90")}) == "Maximum (30) redirects followed", "31st redirect refused");
    expect(server.requests().size() - before == 31, "nothing sent after the limit");
}

void limitsCoverAllRedirects() {
    auto cancelled = std::make_shared<std::atomic_bool>(false);
    std::atomic_int hops{0};
    PathServer server([&](lmtest::Socket client, const std::string& request) {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        if (++hops == 3 && request.starts_with("GET /cancel")) cancelled->store(true);
        sendAll(client, moved(302, request.starts_with("GET /cancel") ? "/cancel" : "/slow"));
    });
    const auto start = std::chrono::steady_clock::now();
    expect(!errorOf({.url = server.url("/slow"), .timeout = std::chrono::seconds(1)}).empty(), "timeout during redirects throws");
    const auto took = std::chrono::steady_clock::now() - start;
    expect(took > std::chrono::milliseconds(800) && took < std::chrono::seconds(2), "timeout covers the whole chain");
    hops = 0;
    expect(errorOf({.url = server.url("/cancel"), .cancelled = cancelled}) == "request cancelled", "cancel during redirects");
    expect(hops <= 4, "no more redirects after cancelling");
}

void onlyHttpAddresses() {
    const auto file = std::filesystem::temp_directory_path() / ("lmhttp-" + std::to_string(lmtest::processId()) + ".txt");
    std::ofstream(file) << "private";
    const std::string fileUrl = "file://" + std::string(file.generic_string().starts_with('/') ? "" : "/") + file.generic_string();
    PathServer server([&](lmtest::Socket client, const std::string& request) {
        sendAll(client, request.starts_with("GET /file ") ? moved(302, fileUrl) : request.starts_with("GET /ftp ") ? moved(302, "ftp://127.0.0.1:9/x") : page("ok"));
    });
    expect(has(errorOf({.url = fileUrl}), "only http and https URLs are supported, not file"), "file address refused");
    expect(has(errorOf({.url = "FTP://127.0.0.1:9/x"}), "only http and https URLs are supported, not ftp"), "ftp address refused");
    expect(has(errorOf({.url = "gopher://127.0.0.1:9/x"}), "only http and https URLs are supported, not gopher"), "gopher address refused");
    expect(has(errorOf({.url = server.url("/file")}), "only http and https URLs are supported, not file"), "redirect to a file refused");
    expect(has(errorOf({.url = server.url("/ftp")}), "only http and https URLs are supported, not ftp"), "redirect to ftp refused");
    expect(!errorOf({.url = ""}).empty() && !errorOf({.url = "http://"}).empty(), "empty address refused");
    expect(LMHttp::perform({.url = server.address() + "/?next=file://x"}).body == "ok", "address without http://");
    expect(LMHttp::perform({.url = "HTTP://" + server.address() + "/"}).body == "ok", "scheme in capitals");
    std::filesystem::remove(file);
}

#ifndef _WIN32
void urlPasswordStaysAtHome() {
    std::string home, back;
    PathServer other([&](lmtest::Socket client, const std::string&) { sendAll(client, moved(302, back)); });
    PathServer first([&](lmtest::Socket client, const std::string& request) {
        if (request.starts_with("GET /start ")) sendAll(client, moved(302, "relative"));
        else if (request.starts_with("GET /relative ")) sendAll(client, moved(302, home + "/absolute"));
        else if (request.starts_with("GET /absolute ")) sendAll(client, moved(302, "//" + other.address() + "/other"));
        else sendAll(client, page("home"));
    });
    home = first.url("");
    back = "http://moon:secret@" + first.address() + "/back";
    const auto response = LMHttp::perform({.url = "http://luna:p%40ss@" + first.address() + "/start"});
    expect(response.body == "home", "redirects with a password in the address");
    for (const char* path : {"/start", "/relative"}) {
        expect(has(first.request(path), "Authorization: Basic bHVuYTpwQHNz\r\n"), std::string("password sent to its own origin: ") + path);
    }
    for (const auto& request : {other.request("/other"), first.request("/back")}) {
        expect(!request.empty() && !has(request, "Authorization") && !has(request, "luna"), "password not sent after another origin: " + request);
    }
}
#endif

}

int main() {
    privateHeadersStayAtHome();
    redirectsKeepBody();
    redirectBecomesGet();
    redirectBodyIsHidden();
    notModifiedIsNotFollowed();
    bodyLimit();
    errorsHideCredentials();
#ifndef _WIN32
    redirectReusesConnection();
    hugeRedirectBodyIsLeft();
#endif
    redirectLimit();
    limitsCoverAllRedirects();
    onlyHttpAddresses();
#ifndef _WIN32
    urlPasswordStaysAtHome();
#endif
    redirectsFollowed();
    redirectsRefused();
    relativeRedirects();
    truncatedBodyThrows();
    binaryBodies();
    cancelInterruptsSilentServer();
    callbackExceptionPropagates();
    getReturnsBodyAndStatus();
    postSendsBody();
    streamingGoesToCallback();
    multipartSendsParts();
    connectionRefusedThrows();
    timeoutThrows();
    cancelStopsTransfer();

    if (gFailures == 0) {
        std::cout << "LMHttp tests passed\n";
        return 0;
    }
    std::cerr << gFailures << " LMHttp test(s) failed\n";
    return 1;
}
// LMAIC framework
