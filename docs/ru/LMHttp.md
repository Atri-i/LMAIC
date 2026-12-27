# LMHttp

[Оглавление](README.md) · [English](../en/LMHttp.md)

Небольшой блокирующий клиент HTTP и HTTPS: GET, POST, формы с файлами, приём по частям, отмена.
На Linux работает через libcurl, на Windows — через WinHTTP.

**Как включить:** базовый модуль, есть всегда. Заголовок: `<LMAIC/LMHttp.h>`.

## Пример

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

## Формы, приём по частям и отмена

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

Чтобы остановить запрос, вызовите `cancelled->store(true)` из другого потока или из `onData`.

## API

`LMHttp::perform(request)` отправляет запрос, ждёт и возвращает ответ.

| Поле `LMHttpRequest` | Что значит | По умолчанию |
|---|---|---|
| `url` | адрес | пусто |
| `method` | `LMHttpMethod::Get` или `LMHttpMethod::Post` | `Get` |
| `headers` | строки вида `"Name: value"` | нет |
| `body` | тело POST-запроса | пусто |
| `form` | части формы `multipart/form-data` | нет |
| `timeout` | предел на весь запрос вместе с перенаправлениями, в целых секундах; `0` — без предела | `0` |
| `onData` | вызывается для каждого полученного куска | нет |
| `cancelled` | флаг, который останавливает запрос | нет |
| `redirects` | идти по перенаправлениям | `true` |
| `maxBodyBytes` | самое длинное тело ответа, которое можно принять, в байтах; `0` — без предела | `0` |

| Другой тип | Поля |
|---|---|
| `LMHttpFormPart` | `name`, `value`, `filename`, `mimeType`; значение всегда целиком в памяти |
| `LMHttpResponse` | `status`, `body` и `ok()` — истина для кодов от 200 до 299 |

## Что важно знать

- Ответ вроде 404 или 500 — не исключение. Проверяйте `ok()` или `status`.
- Если задан `onData`, поле `body` в ответе останется пустым, и страницы с ошибками тоже придут в `onData`. Код ответа
  станет известен только после возврата из `perform`.
- Если `form` не пуст, запрос всегда будет POST, а `body` не учитывается. У GET-запроса `body` тоже не учитывается.
- POST без заголовка `Content-Type` уходит как `application/x-www-form-urlencoded`. Для JSON задайте заголовок сами.
- `User-Agent` не отправляется, пока вы его не добавите, а некоторые сайты такие запросы отклоняют.
- По умолчанию общего предела времени нет. Ограничено только подключение: 300 секунд. Если зависать нельзя,
  задайте `timeout`.
- По умолчанию размер ответа не ограничен, и огромный ответ может занять всю память. Для серверов, которым вы не доверяете, задайте
  `maxBodyBytes`. Если тело длиннее, запрос остановится с `LMHttpError`. В предел входит и то, что получает `onData`; начало тела он к этому времени мог уже получить.
- После перенаправления с кодом 301, 302 или 303 POST превращается в GET, а заголовки, которые описывают тело, убираются. После 307
  и 308 метод и тело остаются прежними. Перенаправлений может быть не больше 30. Код 304 — это ответ, а не перенаправление.
- Если перенаправление ведёт в другое место, то есть меняется схема, хост или порт, **туда уходят только безобидные заголовки**:
  `Accept…`, `User-Agent`, `Range`, `If-…`, `Cache-Control`, `Pragma`, `Expect`, `Content-Type`, `Content-Encoding` и `Content-Language`.
  Всё остальное, например `Authorization`, `Cookie` или `X-Api-Key`, убирается и больше не возвращается, даже если следующее
  перенаправление приведёт обратно на первый адрес. Пароль из адреса тоже не передаётся.
- При 307 и 308 на новый адрес уходит и **тело**. Если в нём есть секреты, ставьте `redirects = false`.
- Принимаются только адреса `http` и `https`, в перенаправлениях тоже. Адрес без `http://` считается адресом `http`.
- Сертификаты проверяются всегда: отключить проверку или задать свой список сертификатов нельзя.
- Чего нет: других методов (PUT, DELETE и так далее), заголовков ответа, хранения cookie, автоматической распаковки,
  отправки файла прямо с диска.

## Ошибки

`LMHttpError` значит, что полного ответа не получено: нет связи, неверный адрес, проблема с сертификатом, вышло время, тело
оборвалось или длиннее `maxBodyBytes`, слишком много перенаправлений или запрос отменён. При отмене текст всегда `request cancelled`. Остальные тексты
приходят от libcurl или Windows и различаются, поэтому сравнивать их не стоит.

`LMHttpError` наследует `std::runtime_error`, а **не** `LMException`. Исключение, брошенное внутри `onData`, остановит запрос
и выйдет из `perform` без изменений.

## Потоки

`perform` блокирует вызвавший поток, и `onData` выполняется в нём же. Разные потоки могут вызывать `perform` одновременно.
В программе с циклом событий уносите вызов в пул потоков через `LMRunInPool` из [LMAsync](LMAsync.md).

## Linux и Windows

| | Linux | Windows |
|---|---|---|
| Основа | libcurl, подключается при сборке | WinHTTP, часть системы |
| `user:password@` в адресе | работает | `LMHttpError`; используйте заголовок `Authorization` |
| Реакция на `cancelled` | до секунды или около того, если сервер молчит | проверка каждые 50 мс |
| Прокси | переменные вроде `https_proxy` | настройки системы |
| Сертификаты | список, с которым настроена libcurl | хранилище Windows |
