// LMAIC framework
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

enum class LMHttpMethod {
    Get,
    Post,
};

struct LMHttpFormPart {
    std::string name{};
    std::string value{};
    std::string filename{};
    std::string mimeType{};
};

struct LMHttpRequest {
    std::string url{};
    LMHttpMethod method = LMHttpMethod::Get;
    std::vector<std::string> headers{};
    std::string body{};
    std::vector<LMHttpFormPart> form{};
    std::chrono::seconds timeout{0};
    std::function<void(std::string_view)> onData{};
    std::shared_ptr<std::atomic_bool> cancelled{};
    bool redirects = true;
    // The most bytes of the body to receive, 0 for no limit. A longer answer is an LMHttpError.
    std::uint64_t maxBodyBytes = 0;
};

struct LMHttpResponse {
    long status = 0;
    std::string body{};

    [[nodiscard]] bool ok() const noexcept { return status >= 200 && status < 300; }
};

class LMHttpError final : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class LMHttp final {
public:
    LMHttp() = delete;

    static LMHttpResponse perform(const LMHttpRequest& request);
};
// LMAIC framework
