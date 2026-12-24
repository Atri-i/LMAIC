// LMAIC framework
#include "LMAIC/LMHttp.h"

#include "LMWindows.h"

#include <winhttp.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <optional>
#include <utility>

#ifndef WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL
#define WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL 133
#endif
#ifndef WINHTTP_PROTOCOL_FLAG_HTTP2
#define WINHTTP_PROTOCOL_FLAG_HTTP2 0x1
#endif

namespace {

using lmaic::windows::Handle;
using lmaic::windows::narrow;
using lmaic::windows::widen;
using Clock = std::chrono::steady_clock;

constexpr int kMaxRedirects = 30;
constexpr DWORD kConnectTimeoutMs = 300000;
constexpr DWORD kCancelCheckMs = 50;

[[noreturn]] void fail(DWORD code) { throw LMHttpError(lmaic::windows::errorText(code, L"winhttp.dll")); }

struct InternetCloser {
    void operator()(void* handle) const noexcept { ::WinHttpCloseHandle(handle); }
};
using Internet = std::unique_ptr<void, InternetCloser>;

Internet openSession(DWORD access) {
    return Internet(::WinHttpOpen(nullptr, access, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC));
}

HINTERNET session() {
    static const HINTERNET shared = [] {
        Internet handle = openSession(WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY);
        if (!handle) handle = openSession(WINHTTP_ACCESS_TYPE_DEFAULT_PROXY);
        if (!handle) fail(::GetLastError());
        ::WinHttpSetTimeouts(handle.get(), 0, static_cast<int>(kConnectTimeoutMs), 0, 0);
        DWORD unlimited = 0xFFFFFFFF;
        ::WinHttpSetOption(handle.get(), WINHTTP_OPTION_RECEIVE_RESPONSE_TIMEOUT, &unlimited, sizeof(unlimited));
        DWORD protocols = WINHTTP_PROTOCOL_FLAG_HTTP2;
        ::WinHttpSetOption(handle.get(), WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL, &protocols, sizeof(protocols));
        return static_cast<HINTERNET>(handle.release());
    }();
    return shared;
}

struct Address {
    std::wstring host{};
    INTERNET_PORT port = 0;
    bool secure = false;
    std::wstring target{};

    [[nodiscard]] bool sameOrigin(const Address& other) const noexcept {
        return secure == other.secure && port == other.port && ::lstrcmpiW(host.c_str(), other.host.c_str()) == 0;
    }
};

std::wstring percentEncoded(std::wstring_view text) {
    static constexpr char digits[] = "0123456789ABCDEF";
    std::wstring result;
    for (const char character : narrow(text)) {
        const auto byte = static_cast<unsigned char>(character);
        if (byte > 0x20 && byte < 0x7F) {
            result += static_cast<wchar_t>(byte);
        } else {
            result += L'%';
            result += static_cast<wchar_t>(digits[byte >> 4]);
            result += static_cast<wchar_t>(digits[byte & 15]);
        }
    }
    return result;
}

Address parseUrl(std::wstring url) {
    if (url.find(L"://") == std::wstring::npos) url.insert(0, L"http://");
    url.resize(std::min(url.find(L'#'), url.size()));
    URL_COMPONENTSW parts{};
    parts.dwStructSize = sizeof(parts);
    parts.dwSchemeLength = parts.dwHostNameLength = parts.dwUserNameLength = parts.dwUrlPathLength = parts.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!::WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0, &parts) || parts.dwHostNameLength == 0) {
        throw LMHttpError("bad URL: " + narrow(url));
    }
    if (parts.dwUserNameLength > 0) throw LMHttpError("credentials in URL are not supported, use the Authorization header");
    Address address;
    address.host.assign(parts.lpszHostName, parts.dwHostNameLength);
    address.port = parts.nPort;
    address.secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
    address.target = percentEncoded({parts.lpszUrlPath, parts.dwUrlPathLength}) + percentEncoded({parts.lpszExtraInfo, parts.dwExtraInfoLength});
    if (address.target.empty() || address.target.front() != L'/') address.target.insert(0, L"/");
    return address;
}

std::wstring combined(const Address& base, std::wstring_view location) {
    const auto colon = location.find(L"://");
    if (colon != std::wstring_view::npos && location.substr(0, colon).find_first_of(L"/?#") == std::wstring_view::npos) return std::wstring(location);
    const std::wstring scheme = base.secure ? L"https:" : L"http:";
    if (location.starts_with(L"//")) return scheme + std::wstring(location);
    const std::wstring origin = scheme + L"//" + base.host + L":" + std::to_wstring(base.port);
    const std::wstring_view path = std::wstring_view(base.target).substr(0, base.target.find(L'?'));
    std::wstring joined;
    if (location.starts_with(L"/")) joined = location;
    else if (location.starts_with(L"?")) joined = std::wstring(path) + std::wstring(location);
    else joined = std::wstring(path.substr(0, path.rfind(L'/') + 1)) + std::wstring(location);

    const auto query = std::min(joined.find_first_of(L"?#"), joined.size());
    std::wstring_view rest = std::wstring_view(joined).substr(0, query);
    std::wstring clean;
    while (!rest.empty()) {
        const auto end = rest.find(L'/', 1);
        const auto segment = rest.substr(0, end);
        const bool last = end == std::wstring_view::npos;
        if (segment == L"/..") clean.resize(std::min(clean.rfind(L'/'), clean.size()));
        else if (segment != L"/.") clean += segment;
        if (last && (segment == L"/.." || segment == L"/.")) clean += L'/';
        rest = last ? std::wstring_view{} : rest.substr(end);
    }
    return origin + clean + joined.substr(query);
}

bool isHeader(std::string_view header, std::string_view name) noexcept {
    return header.size() > name.size() && header[name.size()] == ':' &&
           std::equal(name.begin(), name.end(), header.begin(), [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); });
}

void eraseHeader(std::vector<std::string>& headers, std::string_view name) {
    std::erase_if(headers, [&](const auto& header) { return isHeader(header, name); });
}

void defaultHeader(std::vector<std::string>& headers, std::string_view name, std::string_view value) {
    if (std::ranges::any_of(headers, [&](const auto& header) { return isHeader(header, name); })) return;
    headers.push_back(std::string(name) + ": " + std::string(value));
}

std::string escapedQuotes(std::string_view text) {
    std::string result;
    for (const char character : text) {
        if (character == '"') result += "%22";
        else if (character == '\r') result += "%0D";
        else if (character == '\n') result += "%0A";
        else result += character;
    }
    return result;
}

std::string multipartBody(const std::vector<LMHttpFormPart>& form, const std::string& boundary) {
    std::string body;
    for (const auto& part : form) {
        body += "--" + boundary + "\r\nContent-Disposition: form-data; name=\"" + escapedQuotes(part.name) + "\"";
        if (!part.filename.empty()) body += "; filename=\"" + escapedQuotes(part.filename) + "\"";
        const std::string type = !part.mimeType.empty() ? part.mimeType : part.filename.empty() ? "" : "application/octet-stream";
        if (!type.empty()) body += "\r\nContent-Type: " + type;
        body += "\r\n\r\n" + part.value + "\r\n";
    }
    return body + "--" + boundary + "--\r\n";
}

std::string makeBoundary() {
    static std::atomic<unsigned> counter{0};
    LARGE_INTEGER ticks;
    ::QueryPerformanceCounter(&ticks);
    return "------------------------lmaic" + std::to_string(::GetCurrentProcessId()) + "x" + std::to_string(ticks.QuadPart) + "x" +
           std::to_string(counter.fetch_add(1));
}

class Control final {
public:
    explicit Control(const LMHttpRequest& request) : mCancelled(request.cancelled) {
        if (request.timeout.count() > 0) mDeadline = Clock::now() + request.timeout;
    }

    void wait(HANDLE event) const {
        while (true) {
            if (mCancelled && mCancelled->load()) throw LMHttpError("request cancelled");
            DWORD limit = mCancelled ? kCancelCheckMs : INFINITE;
            if (mDeadline) {
                const auto left = std::chrono::ceil<std::chrono::milliseconds>(*mDeadline - Clock::now()).count();
                if (left <= 0) throw LMHttpError("Timeout was reached");
                limit = static_cast<DWORD>(std::min<long long>(limit, left));
            }
            const DWORD result = ::WaitForSingleObject(event, limit);
            if (result == WAIT_OBJECT_0) return;
            if (result == WAIT_FAILED) fail(::GetLastError());
        }
    }

private:
    std::shared_ptr<std::atomic_bool> mCancelled{};
    std::optional<Clock::time_point> mDeadline{};
};

struct Operation {
    Handle done{::CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    Handle closed{::CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    std::shared_ptr<Operation> self{};
    DWORD count = 0;
    DWORD error = ERROR_SUCCESS;
    std::array<char, 16384> buffer{};

    static void CALLBACK onStatus(HINTERNET, DWORD_PTR context, DWORD status, LPVOID information, DWORD length) {
        auto* operation = reinterpret_cast<Operation*>(context);
        if (!operation) return;
        switch (status) {
            case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
            case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE: operation->count = 0; break;
            case WINHTTP_CALLBACK_STATUS_DATA_AVAILABLE: operation->count = *static_cast<DWORD*>(information); break;
            case WINHTTP_CALLBACK_STATUS_READ_COMPLETE: operation->count = length; break;
            case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR: operation->error = static_cast<WINHTTP_ASYNC_RESULT*>(information)->dwError; break;
            case WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING: {
                const auto last = std::move(operation->self);
                ::SetEvent(operation->closed.get());
                return;
            }
            default: return;
        }
        ::SetEvent(operation->done.get());
    }
};

class Exchange final {
public:
    Exchange(const Control& control, const Address& address, bool post, const std::vector<std::string>& headers, const std::string& body)
        : mControl(control) {
        if (!mOperation->done || !mOperation->closed) fail(::GetLastError());
        mConnection.reset(::WinHttpConnect(session(), address.host.c_str(), address.port, 0));
        if (!mConnection) fail(::GetLastError());
        mRequest = ::WinHttpOpenRequest(mConnection.get(), post ? L"POST" : L"GET", address.target.c_str(), nullptr, WINHTTP_NO_REFERER,
                                        WINHTTP_DEFAULT_ACCEPT_TYPES, (address.secure ? WINHTTP_FLAG_SECURE : 0) | WINHTTP_FLAG_ESCAPE_DISABLE | WINHTTP_FLAG_ESCAPE_DISABLE_QUERY);
        if (!mRequest) fail(::GetLastError());
        try {
            start(post, headers, body);
        } catch (...) {
            close();
            throw;
        }
    }
    Exchange(const Exchange&) = delete;
    Exchange& operator=(const Exchange&) = delete;
    ~Exchange() { close(); }

    [[nodiscard]] DWORD number(DWORD query) const {
        DWORD value = 0;
        DWORD size = sizeof(value);
        return ::WinHttpQueryHeaders(mRequest, query | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &value, &size, WINHTTP_NO_HEADER_INDEX) ? value : 0;
    }

    [[nodiscard]] std::wstring text(DWORD query) const {
        DWORD size = 0;
        ::WinHttpQueryHeaders(mRequest, query, WINHTTP_HEADER_NAME_BY_INDEX, WINHTTP_NO_OUTPUT_BUFFER, &size, WINHTTP_NO_HEADER_INDEX);
        if (::GetLastError() != ERROR_INSUFFICIENT_BUFFER || size == 0) return {};
        std::wstring value(size / sizeof(wchar_t), L'\0');
        if (!::WinHttpQueryHeaders(mRequest, query, WINHTTP_HEADER_NAME_BY_INDEX, value.data(), &size, WINHTTP_NO_HEADER_INDEX)) return {};
        value.resize(size / sizeof(wchar_t));
        return value;
    }

    [[nodiscard]] std::string_view read() {
        run(::WinHttpQueryDataAvailable(mRequest, nullptr));
        if (mOperation->count == 0) return {};
        auto& buffer = mOperation->buffer;
        const DWORD wanted = std::min<DWORD>(mOperation->count, static_cast<DWORD>(buffer.size()));
        run(::WinHttpReadData(mRequest, buffer.data(), wanted, nullptr));
        return {buffer.data(), mOperation->count};
    }

private:
    void start(bool post, const std::vector<std::string>& headers, const std::string& body) {
        DWORD disabled = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
        if (!::WinHttpSetOption(mRequest, WINHTTP_OPTION_DISABLE_FEATURE, &disabled, sizeof(disabled))) fail(::GetLastError());
        auto context = reinterpret_cast<DWORD_PTR>(mOperation.get());
        if (!::WinHttpSetOption(mRequest, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context))) fail(::GetLastError());
        if (::WinHttpSetStatusCallback(mRequest, &Operation::onStatus, WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_FLAG_HANDLES, 0) ==
            WINHTTP_INVALID_STATUS_CALLBACK) {
            fail(::GetLastError());
        }
        mOperation->self = mOperation;
        for (const auto& header : headers) {
            const std::wstring wide = widen(header);
            if (!::WinHttpAddRequestHeaders(mRequest, wide.c_str(), static_cast<DWORD>(wide.size()), WINHTTP_ADDREQ_FLAG_ADD)) {
                throw LMHttpError("bad header: " + header.substr(0, header.find(':')));
            }
        }
        const DWORD length = post ? static_cast<DWORD>(body.size()) : 0;
        mSending = length > 0;
        run(::WinHttpSendRequest(mRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, length ? const_cast<char*>(body.data()) : WINHTTP_NO_REQUEST_DATA,
                                 length, length, context));
        mSending = false;
        run(::WinHttpReceiveResponse(mRequest, nullptr));
    }

    void run(BOOL started) {
        if (!started) fail(::GetLastError());
        mControl.wait(mOperation->done.get());
        if (mOperation->error != ERROR_SUCCESS) fail(mOperation->error);
    }

    void close() noexcept {
        if (!mRequest) return;
        ::WinHttpCloseHandle(std::exchange(mRequest, nullptr));
        if (mSending) ::WaitForSingleObject(mOperation->closed.get(), INFINITE);
    }

    const Control& mControl;
    std::shared_ptr<Operation> mOperation = std::make_shared<Operation>();
    Internet mConnection{};
    HINTERNET mRequest = nullptr;
    bool mSending = false;
};

}

LMHttpResponse LMHttp::perform(const LMHttpRequest& request) {
    const Control control(request);
    auto headers = request.headers;
    bool post = request.method == LMHttpMethod::Post || !request.form.empty();
    std::string multipart;
    if (!request.form.empty()) {
        const std::string boundary = makeBoundary();
        multipart = multipartBody(request.form, boundary);
        eraseHeader(headers, "Content-Type");
        headers.push_back("Content-Type: multipart/form-data; boundary=" + boundary);
    } else if (post) {
        defaultHeader(headers, "Content-Type", "application/x-www-form-urlencoded");
    }
    defaultHeader(headers, "Accept", "*/*");
    const std::string& body = request.form.empty() ? request.body : multipart;
    if (body.size() >= 0xFFFFFFFFu) throw LMHttpError("request body is too large");

    Address address = parseUrl(widen(request.url));
    for (int hop = 0; hop <= kMaxRedirects; ++hop) {
        Exchange exchange(control, address, post, headers, body);
        const DWORD status = exchange.number(WINHTTP_QUERY_STATUS_CODE);
        if (request.redirects && (status == 301 || status == 302 || status == 303 || status == 307 || status == 308)) {
            if (const auto location = exchange.text(WINHTTP_QUERY_LOCATION); !location.empty()) {
                Address next = parseUrl(combined(address, location));
                if (!next.sameOrigin(address)) {
                    eraseHeader(headers, "Authorization");
                    eraseHeader(headers, "Cookie");
                    eraseHeader(headers, "Host");
                }
                if (status <= 303 && post) {
                    post = false;
                    eraseHeader(headers, "Content-Type");
                }
                address = std::move(next);
                continue;
            }
        }

        LMHttpResponse response;
        response.status = static_cast<long>(status);
        const std::wstring declared = exchange.text(WINHTTP_QUERY_CONTENT_LENGTH);
        unsigned long long received = 0;
        while (true) {
            const auto piece = exchange.read();
            if (piece.empty()) break;
            received += piece.size();
            if (request.onData) {
                request.onData(piece);
            } else {
                response.body.append(piece);
            }
        }
        if (!declared.empty() && status != 204 && status != 304) {
            const auto expected = std::wcstoull(declared.c_str(), nullptr, 10);
            if (received < expected) {
                throw LMHttpError("transfer closed with " + std::to_string(expected - received) + " bytes remaining to read");
            }
        }
        return response;
    }
    throw LMHttpError("Maximum (" + std::to_string(kMaxRedirects) + ") redirects followed");
}
// LMAIC framework
