// LMAIC framework
#include "LMAIC/LMHttp.h"

#include "../LMHttpRedirect.h"

#include <curl/curl.h>

#include <climits>
#include <exception>
#include <mutex>
#include <optional>

namespace {

using Clock = std::chrono::steady_clock;

constexpr size_t kMaxSkippedBody = 64 * 1024;

void initCurlOnce() {
    static std::once_flag flag;
    std::call_once(flag, [] {
        if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
            throw LMHttpError("curl_global_init failed");
        }
    });
}

struct Transfer {
    const LMHttpRequest& request;
    LMHttpResponse& response;
    std::exception_ptr error{};
    std::string location{};
    std::uint64_t received = 0;
    size_t skipped = 0;
    bool redirect = false;
    bool sized = false;
    bool closing = false;
    bool left = false;

    [[nodiscard]] bool redirected() const noexcept { return redirect && !location.empty(); }
};

void readHeader(Transfer& transfer, std::string_view line) {
    line = line.substr(0, line.find_last_not_of("\r\n") + 1);
    if (line.starts_with("HTTP/")) {
        const auto space = line.find(' ');
        const auto status = space == std::string_view::npos ? std::string_view{} : line.substr(space + 1);
        transfer.redirect = transfer.request.redirects && status.starts_with('3') && !status.starts_with("304");
        transfer.closing = line.starts_with("HTTP/1.0");
        transfer.sized = !line.starts_with("HTTP/1");
        transfer.location.clear();
    } else if (line.empty()) {
        transfer.left = transfer.redirected() && (transfer.closing || !transfer.sized);
    } else if (transfer.redirect && line.find(':') != std::string_view::npos) {
        const auto name = lmaic::http::headerName(line);
        auto value = line.substr(name.size() + 1);
        value.remove_prefix(std::min(value.find_first_not_of(" \t"), value.size()));
        value = value.substr(0, value.find_last_not_of(" \t") + 1);
        if (name == "location" && transfer.location.empty()) transfer.location = value;
        else if (name == "content-length" || name == "transfer-encoding") transfer.sized = true;
        else if (name == "connection" && LMString::lower(value).find("close") != std::string::npos) transfer.closing = true;
    }
}

size_t onHeader(char* data, size_t size, size_t count, void* userdata) {
    auto& transfer = *static_cast<Transfer*>(userdata);
    const size_t bytes = size * count;
    try {
        readHeader(transfer, std::string_view(data, bytes));
        return transfer.left ? 0 : bytes;
    } catch (...) {
        transfer.error = std::current_exception();
        return 0;
    }
}

size_t onWrite(char* data, size_t size, size_t count, void* userdata) {
    auto& transfer = *static_cast<Transfer*>(userdata);
    const size_t bytes = size * count;
    if (transfer.redirected()) {
        transfer.skipped += bytes;
        transfer.left = transfer.skipped > kMaxSkippedBody;
        return transfer.left ? 0 : bytes;
    }
    try {
        lmaic::http::countBody(transfer.received, bytes, transfer.request.maxBodyBytes);
        if (transfer.request.onData) {
            transfer.request.onData(std::string_view(data, bytes));
        } else {
            transfer.response.body.append(data, bytes);
        }
        return bytes;
    } catch (...) {
        transfer.error = std::current_exception();
        return 0;
    }
}

bool cancelled(const LMHttpRequest& request) { return request.cancelled && request.cancelled->load(); }

int onProgress(void* userdata, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    return cancelled(*static_cast<const LMHttpRequest*>(userdata)) ? 1 : 0;
}

struct EasyDeleter {
    void operator()(CURL* curl) const noexcept { curl_easy_cleanup(curl); }
};

struct ListDeleter {
    void operator()(curl_slist* list) const noexcept { curl_slist_free_all(list); }
};

struct MimeDeleter {
    void operator()(curl_mime* mime) const noexcept { curl_mime_free(mime); }
};

struct TextDeleter {
    void operator()(char* text) const noexcept { curl_free(text); }
};

struct UrlDeleter {
    void operator()(CURLU* url) const noexcept { curl_url_cleanup(url); }
};

class Address final {
public:
    explicit Address(std::string url) : mText(std::move(url)) {
        if (!mUrl) throw LMHttpError("curl_url failed");
        auto code = curl_url_set(mUrl.get(), CURLUPART_URL, mText.c_str(), CURLU_NON_SUPPORT_SCHEME);
        if (code != CURLUE_OK && lmaic::http::schemeOf(mText).empty()) {
            mText.insert(0, "http://");
            code = curl_url_set(mUrl.get(), CURLUPART_URL, mText.c_str(), 0);
        }
        if (code != CURLUE_OK) throw LMHttpError(std::string("bad URL: ") + curl_url_strerror(code));
        checkScheme();
    }

    [[nodiscard]] const std::string& text() const noexcept { return mText; }

    [[nodiscard]] bool follow(const std::string& location) {
        const auto before = origin();
        const auto code = curl_url_set(mUrl.get(), CURLUPART_URL, location.c_str(), CURLU_NON_SUPPORT_SCHEME | CURLU_URLENCODE | CURLU_ALLOW_SPACE);
        if (code != CURLUE_OK) throw LMHttpError(std::string("bad redirect URL: ") + curl_url_strerror(code));
        checkScheme();
        const bool same = origin() == before;
        if (!same) {
            curl_url_set(mUrl.get(), CURLUPART_USER, nullptr, 0);
            curl_url_set(mUrl.get(), CURLUPART_PASSWORD, nullptr, 0);
        }
        const auto whole = part(CURLUPART_URL);
        if (!whole) throw LMHttpError("bad redirect URL");
        mText = whole.get();
        return same;
    }

private:
    using Text = std::unique_ptr<char, TextDeleter>;

    [[nodiscard]] Text part(CURLUPart what, unsigned flags = 0) const {
        char* value = nullptr;
        return Text(curl_url_get(mUrl.get(), what, &value, flags) == CURLUE_OK ? value : nullptr);
    }

    [[nodiscard]] std::string origin() const {
        std::string result;
        for (const auto what : {CURLUPART_SCHEME, CURLUPART_HOST, CURLUPART_ZONEID, CURLUPART_PORT}) {
            if (const auto value = part(what, CURLU_DEFAULT_PORT)) result += LMString::lower(value.get());
            result += ' ';
        }
        return result;
    }

    void checkScheme() const {
        const auto scheme = part(CURLUPART_SCHEME);
        lmaic::http::checkScheme(scheme ? scheme.get() : "");
    }

    std::unique_ptr<CURLU, UrlDeleter> mUrl{curl_url()};
    std::string mText{};
};

std::unique_ptr<curl_slist, ListDeleter> headerList(const std::vector<std::string>& headers) {
    std::unique_ptr<curl_slist, ListDeleter> list;
    for (const auto& header : headers) {
        auto* appended = curl_slist_append(list.get(), header.c_str());
        if (!appended) throw LMHttpError("curl_slist_append failed");
        static_cast<void>(list.release());
        list.reset(appended);
    }
    return list;
}

}

LMHttpResponse LMHttp::perform(const LMHttpRequest& request) {
    initCurlOnce();
    std::unique_ptr<CURL, EasyDeleter> curl(curl_easy_init());
    if (!curl) {
        throw LMHttpError("curl_easy_init failed");
    }

    std::optional<Clock::time_point> deadline;
    if (request.timeout.count() > 0 && request.timeout.count() <= INT_MAX / 1000) deadline = Clock::now() + request.timeout;
    Address address(request.url);
    auto headers = request.headers;
    bool post = request.method == LMHttpMethod::Post || !request.form.empty();
    char errorBuffer[CURL_ERROR_SIZE] = {};

    curl_easy_setopt(curl.get(), CURLOPT_ERRORBUFFER, errorBuffer);
#if LIBCURL_VERSION_NUM >= 0x075500
    curl_easy_setopt(curl.get(), CURLOPT_PROTOCOLS_STR, "http,https");
#else
    curl_easy_setopt(curl.get(), CURLOPT_PROTOCOLS, static_cast<long>(CURLPROTO_HTTP | CURLPROTO_HTTPS));
#endif
    curl_easy_setopt(curl.get(), CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl.get(), CURLOPT_SUPPRESS_CONNECT_HEADERS, 1L);
    curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl.get(), CURLOPT_HEADERFUNCTION, onHeader);
    curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, onWrite);
    curl_easy_setopt(curl.get(), CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl.get(), CURLOPT_XFERINFOFUNCTION, onProgress);
    curl_easy_setopt(curl.get(), CURLOPT_XFERINFODATA, &request);

    std::unique_ptr<curl_mime, MimeDeleter> mime;
    if (!request.form.empty()) {
        mime.reset(curl_mime_init(curl.get()));
        if (!mime) throw LMHttpError("curl_mime_init failed");
        for (const auto& part : request.form) {
            auto* field = curl_mime_addpart(mime.get());
            if (!field) throw LMHttpError("curl_mime_addpart failed");
            if (curl_mime_name(field, part.name.c_str()) != CURLE_OK ||
                curl_mime_data(field, part.value.data(), part.value.size()) != CURLE_OK) {
                throw LMHttpError("curl MIME field initialization failed");
            }
            if (!part.filename.empty()) {
                if (curl_mime_filename(field, part.filename.c_str()) != CURLE_OK) {
                    throw LMHttpError("curl MIME filename initialization failed");
                }
            }
            if (!part.mimeType.empty()) {
                if (curl_mime_type(field, part.mimeType.c_str()) != CURLE_OK) {
                    throw LMHttpError("curl MIME type initialization failed");
                }
            }
        }
        curl_easy_setopt(curl.get(), CURLOPT_MIMEPOST, mime.get());
    } else if (post) {
        curl_easy_setopt(curl.get(), CURLOPT_POST, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDS, request.body.data());
        curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(request.body.size()));
    }

    for (int hop = 0; hop <= lmaic::http::kMaxRedirects; ++hop) {
        if (cancelled(request)) throw LMHttpError("request cancelled");
        if (deadline) {
            const auto left = std::chrono::ceil<std::chrono::milliseconds>(*deadline - Clock::now()).count();
            if (left <= 0) throw LMHttpError(curl_easy_strerror(CURLE_OPERATION_TIMEDOUT));
            curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT_MS, static_cast<long>(left));
        }
        LMHttpResponse response;
        Transfer transfer{request, response};
        const auto list = headerList(headers);
        curl_easy_setopt(curl.get(), CURLOPT_URL, address.text().c_str());
        curl_easy_setopt(curl.get(), CURLOPT_HTTPHEADER, list.get());
        curl_easy_setopt(curl.get(), CURLOPT_HEADERDATA, &transfer);
        curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &transfer);

        const CURLcode code = curl_easy_perform(curl.get());
        if (transfer.error) std::rethrow_exception(transfer.error);
        if (code == CURLE_ABORTED_BY_CALLBACK && cancelled(request)) {
            throw LMHttpError("request cancelled");
        }
        if (code != CURLE_OK && !transfer.left) {
            throw LMHttpError(errorBuffer[0] != '\0' ? errorBuffer : curl_easy_strerror(code));
        }
        curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &response.status);
        if (!transfer.redirected()) return response;

        if (hop == lmaic::http::kMaxRedirects) break;
        if (!address.follow(transfer.location)) lmaic::http::dropPrivateHeaders(headers);
        if (post && response.status >= 301 && response.status <= 303) {
            post = false;
            lmaic::http::dropBodyHeaders(headers);
            curl_easy_setopt(curl.get(), CURLOPT_HTTPGET, 1L);
        }
    }
    lmaic::http::failRedirects();
}
// LMAIC framework
