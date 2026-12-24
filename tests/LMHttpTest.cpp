// LMAIC framework
#include <LMAIC/LMHttp.h>

#include "LMTestPlatform.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <utility>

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
        lmtest::stopSocket(mSocket);
        if (mThread.joinable()) {
            mThread.join();
        }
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

}

int main() {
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
