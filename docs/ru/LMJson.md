# LMJson

[Оглавление](README.md) · [English](../en/LMJson.md)

Читает, собирает и записывает JSON без сторонних библиотек. `LMJsonConv` переводит ваши структуры в JSON и обратно.

**Как включить:** дополнительный модуль, добавьте `Json` в `LMAIC_MODULES`. Заголовки: `<LMAIC/LMJson.h>` и `<LMAIC/LMJsonConv.h>`
(второй уже включает первый).

## Пример

```cpp
#include <LMAIC/LMJson.h>

#include <iostream>

int main() {
    LMJson config;
    config["name"] = "Luna";
    config["volume"] = 70;
    config["tags"].push("light");
    config["tags"].push("fast");
    std::cout << config.dump(2) << '\n';

    try {
        const LMJson reply = LMJson::parse(R"({"items":[{"title":"Moon"}],"total":1})");
        std::cout << reply["items"][0]["title"].asString() << '\n';
        std::cout << reply["missing"]["deep"].asInt(-1) << '\n';
        LMJson::parse("{\n  \"port\": 80\n  \"x\": 1}");
    } catch (const LMJsonError& error) {
        std::cout << error.what() << '\n';
    }
}
```

Программа напечатает:

```
{
  "name": "Luna",
  "volume": 70,
  "tags": [
    "light",
    "fast"
  ]
}
Moon
-1
LMJson: expected ',' or '}' at line 3, column 3 (offset 17)
```

## Структуры

```cpp
#include <LMAIC/LMJsonConv.h>

#include <iostream>
#include <optional>
#include <string>
#include <vector>

struct Track {
    std::string title;
    int seconds = 0;
};
LMJSON_REQUIRED_KEYS(Track, title)
LMJSON_FIELDS(Track, title, seconds)

struct Playlist {
    std::string name = "untitled";
    std::vector<Track> tracks;
    std::optional<std::string> cover;
};
LMJSON_FIELDS(Playlist, name, tracks, cover)

int main() {
    const Playlist list{"Night", {{"Moon", 215}}, std::nullopt};
    std::cout << toLMJson(list).dump() << '\n';

    try {
        fromLMJson<Playlist>(LMJson::parse(R"({"tracks":[{"seconds":10}]})"));
    } catch (const LMJsonError& error) {
        std::cout << error.what() << '\n';
    }
}
```

Программа напечатает:

```
{"name":"Night","tracks":[{"title":"Moon","seconds":215}],"cover":null}
tracks: missing required key: title
```

Правила для макросов:

- Пишите их в глобальном пространстве имён, после самого типа. Для типа из пространства имён указывайте полное имя: `LMJSON_FIELDS(app::Track, title)`.
- `LMJSON_REQUIRED_KEYS` не обязателен, но должен стоять **перед** `LMJSON_FIELDS` того же типа.
- Один макрос принимает до 86 полей.

## API

| `LMJson` | Что делает |
|---|---|
| `parse(text)` | разбирает текст; при ошибке бросает `LMJsonError` со строкой и столбцом |
| `tryParse(text)` | то же, но вместо исключения `std::nullopt` |
| `load(path)` | читает и разбирает файл; бросает `LMJsonError` |
| `save(path, indent = 2)` | записывает файл через временный; при неудаче или если в значении больше 512 уровней, возвращает `false` |
| `dump(indent = -1)` | текст: `-1` — в одну строку, `0` и больше — с переносами и отступом в столько пробелов |
| `type()`, `isNull()`, `isBool()`, `isNumber()`, `isInteger()`, `isString()`, `isArray()`, `isObject()` | что лежит внутри |
| `asBool`, `asNumber`, `asInt`, `asString` | значение или переданное вами запасное, если тип другой |
| `[key]`, `[index]` | поле или элемент |
| `push(value)` | добавляет в конец массива; null сначала становится массивом |
| `erase(key)` | удаляет поле; `true`, если оно было |
| `contains(key)`, `size()` | есть ли поле; размер массива или объекта, у остального 0 |
| `array()`, `object()` | содержимое для цикла; у другого типа пустое |
| `==` | сравнивает значения; порядок полей не важен |

| `LMJsonConv` | Что делает |
|---|---|
| `toLMJson(value)` | значение в `LMJson` |
| `fromLMJson<T>(json)` | новый `T` из JSON |
| `fromLMJson(json, out)` | заполняет готовый объект |
| `LMJsonConv<T>` | специализируйте его с `toJson` и `fromJson` для своего типа |

Готовые преобразования: `bool`, целые, `float`, `double`, `std::string`, `std::optional`, `std::vector`, `std::valarray`,
`std::map` и `std::unordered_map` с ключами `std::string`, а также сам `LMJson`. Для перечислений нужен свой `LMJsonConv<T>`.

## Что важно знать

- **Чтение через `[]` может изменить значение.** У переменной без `const` выражение `json["x"]` добавит поле `x` со значением null, а `json[5]`
  удлинит массив. Для чтения берите `const LMJson`, `std::as_const(json)` или `contains`.
- У `const`-значения отсутствующее поле, неверный индекс или другой тип дают null, поэтому длинные цепочки безопасны.
- Ссылки из `[]` действуют, только пока этот массив или объект не меняется. Не храните ссылку внутрь временного значения, например
  `const auto& x = LMJson::parse(text)["x"];`.
- Функции `as...` не переводят текст в число: `LMJson("5").asInt()` вернёт запасное значение. `asInt` отбрасывает дробную часть.
- Объекты помнят порядок полей. Поиск линейный, так что для объекта с многими тысячами ключей этот тип не подходит.
- Если ключ повторяется, остаётся последнее значение.
- Целые хранятся в `int64_t`. Числа больше становятся `double` и теряют точность. `1.0` записывается как `1`, NaN и бесконечность — как `null`.
- Разбор строгий: без комментариев и лишних запятых, только правильный UTF-8, не больше 512 уровней вложенности. Число, слишком близкое к нулю для `double`, становится нулём, а слишком большое — ошибка. Метка BOM в начале пропускается.
- `dump` и `save` всегда пишут правильный JSON: байты, которые не складываются в UTF-8, заменяются на U+FFFD (`�`), по одному знаку на каждый плохой байт.
- Значению можно присвоить его же часть: `json = json["result"]`, `json["copy"] = json["name"]` и `json.push(json)` безопасны.
- В структурах отсутствующее поле или `null` оставляют то значение, которое уже было, даже у `std::optional`. Обязательный ключ должен быть, но может быть равен `null`.
- Число, которое не помещается в поле, даёт `LMJsonError`: `300` для `uint8_t`, `-1` для беззнакового типа, `1e39` для `float`.
  Дробная часть просто отбрасывается: `2.9` в `int` станет `2`.

## Ошибки

`LMJsonError` — наследник [`LMException`](LMException.md). Его бросают `parse`, `load`, перевод в структуры, а также `[]` и `push` у значения
другого типа. Ошибки перевода начинаются с имени поля: `volume: expected number`. Номер элемента массива не указывается.
`save` ничего не бросает и причину не сообщает; если она нужна, используйте `LMFile::writeAtomic(path, json.dump(2))`.

## Потоки

Разные значения можно использовать в разных потоках. Одно значение могут читать несколько потоков, только пока его никто не меняет,
и читать надо через `const`: `[]` без `const` считается изменением.

## Linux и Windows

На Linux `save` всегда создаёт файл с правами `0600`, то есть доступный только владельцу, даже если заменяет файл с другими
правами. Символьные ссылки учитываются так же, как в [`LMFile::writeAtomic`](LMFile.md). На Windows файл получает права от папки.
В остальном разницы нет.
