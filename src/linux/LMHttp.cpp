// LMAIC framework
#include "LMAIC/LMHttp.h"

#include <curl/curl.h>

#include <exception>
#include <mutex>

namespace {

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
};

size_t onWrite(char* data, size_t size, size_t count, void* userdata) {
    auto& transfer = *static_cast<Transfer*>(userdata);
    const size_t bytes = size * count;
    try {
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

int onProgress(void* userdata, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    const auto& transfer = *static_cast<Transfer*>(userdata);
    return transfer.request.cancelled && transfer.request.cancelled->load() ? 1 : 0;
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

}

LMHttpResponse LMHttp::perform(const LMHttpRequest& request) {
    initCurlOnce();
    std::unique_ptr<CURL, EasyDeleter> curl(curl_easy_init());
    if (!curl) {
        throw LMHttpError("curl_easy_init failed");
    }

    LMHttpResponse response;
    Transfer transfer{request, response};
    char errorBuffer[CURL_ERROR_SIZE] = {};

    curl_easy_setopt(curl.get(), CURLOPT_URL, request.url.c_str());
    curl_easy_setopt(curl.get(), CURLOPT_ERRORBUFFER, errorBuffer);
    curl_easy_setopt(curl.get(), CURLOPT_FOLLOWLOCATION, request.redirects ? 1L : 0L);
    curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, onWrite);
    curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &transfer);
    curl_easy_setopt(curl.get(), CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl.get(), CURLOPT_XFERINFOFUNCTION, onProgress);
    curl_easy_setopt(curl.get(), CURLOPT_XFERINFODATA, &transfer);
    if (request.timeout.count() > 0) {
        curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, static_cast<long>(request.timeout.count()));
    }

    std::unique_ptr<curl_slist, ListDeleter> headers;
    for (const auto& header : request.headers) {
        auto* appended = curl_slist_append(headers.get(), header.c_str());
        if (!appended) throw LMHttpError("curl_slist_append failed");
        static_cast<void>(headers.release());
        headers.reset(appended);
    }
    if (headers) {
        curl_easy_setopt(curl.get(), CURLOPT_HTTPHEADER, headers.get());
    }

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
    } else if (request.method == LMHttpMethod::Post) {
        curl_easy_setopt(curl.get(), CURLOPT_POST, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDS, request.body.data());
        curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(request.body.size()));
    }

    const CURLcode code = curl_easy_perform(curl.get());
    if (transfer.error) std::rethrow_exception(transfer.error);
    if (code == CURLE_ABORTED_BY_CALLBACK && request.cancelled && request.cancelled->load()) {
        throw LMHttpError("request cancelled");
    }
    if (code != CURLE_OK) {
        throw LMHttpError(errorBuffer[0] != '\0' ? errorBuffer : curl_easy_strerror(code));
    }
    curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &response.status);
    return response;
}
// LMAIC framework
