# LMHttp

[Contents](README.md) · [Русский](../ru/LMHttp.md)

A small blocking HTTP and HTTPS client: GET, POST, forms with files, receiving in pieces, cancelling.
It uses libcurl on Linux and WinHTTP on Windows.

**Enable:** base module, always there. Header: `<LMAIC/LMHttp.h>`.

## Example

```cpp
#include <LMAIC/LMHttp.h>

#include <chrono>
#include <iostream>

int main() {
    try {
        const auto page = LMHttp::perform({
            .url = "https://example.com",
            .headers = {"User-Agent: Luna/1.0"},
            .timeout = std::chrono::seconds(20),
        });
        if (!page.ok()) {
            std::cerr << "server answered " << page.status << '\n';
            return 1;
        }
        std::cout << page.body.size() << " bytes\n";
    } catch (const LMHttpError& error) {
        std::cerr << "no answer: " << error.what() << '\n';
        return 1;
    }
}
```

## Forms, streaming and cancelling

```cpp
#include <LMAIC/LMHttp.h>

#include <atomic>
#include <iostream>
#include <memory>
#include <string_view>

LMHttpResponse sendJson(const std::string& url, const std::string& json) {
    return LMHttp::perform({
        .url = url,
        .method = LMHttpMethod::Post,
        .headers = {"Content-Type: application/json"},
        .body = json,
    });
}

LMHttpResponse sendFile(const std::string& url, const std::string& bytes) {
    return LMHttp::perform({
        .url = url,
        .form = {{.name = "title", .value = "Luna"},
                 {.name = "file", .value = bytes, .filename = "luna.png", .mimeType = "image/png"}},
    });
}

LMHttpResponse stream(const std::string& url, std::shared_ptr<std::atomic_bool> cancelled) {
    return LMHttp::perform({
        .url = url,
        .onData = [](std::string_view piece) { std::cout << piece << std::flush; },
        .cancelled = cancelled,
    });
}

int main() {
    auto cancelled = std::make_shared<std::atomic_bool>(false);
    try {
        sendJson("https://example.com/api", R"({"name":"Luna"})");
        sendFile("https://example.com/upload", "...");
        stream("https://example.com/events", cancelled);
    } catch (const LMHttpError& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
```

To stop a request, call `cancelled->store(true)` from another thread or from `onData`.

## API

`LMHttp::perform(request)` sends the request, waits, and returns the response.

| `LMHttpRequest` field | Meaning | Default |
|---|---|---|
| `url` | the address | empty |
| `method` | `LMHttpMethod::Get` or `LMHttpMethod::Post` | `Get` |
| `headers` | lines like `"Name: value"` | none |
| `body` | the body of a POST request | empty |
| `form` | parts of a `multipart/form-data` form | none |
| `timeout` | limit for the whole request with all redirects, in whole seconds; `0` means no limit | `0` |
| `onData` | called for each received piece | none |
| `cancelled` | a flag that stops the request | none |
| `redirects` | follow redirects | `true` |
| `maxBodyBytes` | the longest body to receive, in bytes; `0` means no limit | `0` |

| Other type | Fields |
|---|---|
| `LMHttpFormPart` | `name`, `value`, `filename`, `mimeType`; the value is always in memory |
| `LMHttpResponse` | `status`, `body`, and `ok()`, which is true for 200 to 299 |

## Behaviour to know

- An answer such as 404 or 500 is not an exception. Check `ok()` or `status`.
- With `onData` the response `body` stays empty, and error pages go to `onData` too. The final status is known only
  after `perform` returns.
- If `form` is not empty, the request is always POST, and `body` is ignored. The body of a GET request is ignored too.
- A POST without a `Content-Type` header is sent as `application/x-www-form-urlencoded`. Set the header for JSON.
- No `User-Agent` is sent unless you add it, and some sites refuse such requests.
- There is no total time limit by default. Only connecting is limited, to 300 seconds. Set `timeout` for anything that
  must not hang.
- There is no size limit by default, so a huge answer can take all the memory. For servers you do not trust set `maxBodyBytes`. A longer
  body stops the request with an `LMHttpError`. The limit also counts what goes to `onData`, which may already have received the beginning.
- After a redirect with status 301, 302 or 303 a POST becomes a GET, and the headers that describe the body are removed. After 307
  and 308 the method and the body stay the same. At most 30 redirects are followed. Status 304 is an answer, not a redirect.
- When a redirect leads to another origin, that is, to another scheme, host or port, **only harmless headers go there**: `Accept…`,
  `User-Agent`, `Range`, `If-…`, `Cache-Control`, `Pragma`, `Expect`, `Content-Type`, `Content-Encoding` and `Content-Language`.
  Everything else, such as `Authorization`, `Cookie` or `X-Api-Key`, is removed and does not come back, even if a later redirect returns
  to the first address. A password in the address is not passed on either.
- With 307 and 308 the **body** goes to the new address too. If it holds secrets, set `redirects = false`.
- Only `http` and `https` addresses are accepted, also in redirects. An address without `http://` is taken as `http`.
- Certificates are always checked; there is no switch to turn that off and no option for your own certificate list.
- Not available: other methods (PUT, DELETE and so on), response headers, cookie storage, automatic decompression, upload from a file on disk.

## Errors

`LMHttpError` means that no complete answer came: no connection, bad address, certificate problem, timeout, a body cut
short or longer than `maxBodyBytes`, too many redirects, or cancelling. After cancelling the text is always `request cancelled`. Other texts come from libcurl or
Windows and differ between systems, so do not compare them.

`LMHttpError` is based on `std::runtime_error`, **not** on `LMException`. An exception thrown inside `onData` stops the request
and comes out of `perform` unchanged.

## Threads

`perform` blocks the calling thread, and `onData` runs on that same thread. Different threads may call `perform` at the same
time. In a program with an event loop, move the call to a thread pool with `LMRunInPool` from [LMAsync](LMAsync.md).

## Linux and Windows

| | Linux | Windows |
|---|---|---|
| Engine | libcurl, linked at build time | WinHTTP, part of the system |
| `user:password@` in the address | works | `LMHttpError`; use an `Authorization` header |
| Reaction to `cancelled` | up to about a second if the server is silent | checked every 50 ms |
| Proxy | variables such as `https_proxy` | system settings |
| Certificates | the list libcurl was set up with | the Windows store |
