# LMJson

[Contents](README.md) · [Русский](../ru/LMJson.md)

Reads, builds and writes JSON without other libraries. `LMJsonConv` turns your structs into JSON and back.

**Enable:** optional module, add `Json` to `LMAIC_MODULES`. Headers: `<LMAIC/LMJson.h>` and `<LMAIC/LMJsonConv.h>`
(the second includes the first).

## Example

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

It prints:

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

## Structs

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

It prints:

```
{"name":"Night","tracks":[{"title":"Moon","seconds":215}],"cover":null}
tracks: missing required key: title
```

Rules for the macros:

- Write them in the global namespace, after the type. For a type in a namespace give the full name: `LMJSON_FIELDS(app::Track, title)`.
- `LMJSON_REQUIRED_KEYS` is optional and must come **before** `LMJSON_FIELDS` of the same type.
- One macro takes up to 86 fields.

## API

| `LMJson` | What it does |
|---|---|
| `parse(text)` | parses text; throws `LMJsonError` with the line and column |
| `tryParse(text)` | the same, but gives `std::nullopt` instead |
| `load(path)` | reads and parses a file; throws `LMJsonError` |
| `save(path, indent = 2)` | writes the file through a temporary one; returns `false` on failure or if the value has more than 512 levels |
| `dump(indent = -1)` | the text: `-1` in one line, `0` and more with line breaks and that many spaces |
| `type()`, `isNull()`, `isBool()`, `isNumber()`, `isInteger()`, `isString()`, `isArray()`, `isObject()` | what is inside |
| `asBool`, `asNumber`, `asInt`, `asString` | the value, or the fallback you pass if the type is different |
| `[key]`, `[index]` | a field or an element |
| `push(value)` | adds to the end of an array; null becomes an array first |
| `erase(key)` | removes a field; `true` if it was there |
| `contains(key)`, `size()` | checks a field; the size of an array or object, otherwise 0 |
| `array()`, `object()` | the contents for a loop; empty if the type is different |
| `==` | compares values; the order of fields does not matter |

| `LMJsonConv` | What it does |
|---|---|
| `toLMJson(value)` | a value to `LMJson` |
| `fromLMJson<T>(json)` | a new `T` from JSON |
| `fromLMJson(json, out)` | fills an existing object |
| `LMJsonConv<T>` | specialise it with `toJson` and `fromJson` for your own type |

Ready conversions: `bool`, integers, `float`, `double`, `std::string`, `std::optional`, `std::vector`, `std::valarray`,
`std::map` and `std::unordered_map` with `std::string` keys, and `LMJson` itself. Enums need your own `LMJsonConv<T>`.

## Behaviour to know

- **Reading through `[]` can change a value.** On a variable that is not `const`, `json["x"]` adds the field `x` with null, and `json[5]`
  extends the array. To read, use a `const LMJson`, `std::as_const(json)` or `contains`.
- On a `const` value a missing field, a wrong index or a wrong type gives null, so long chains are safe.
- References from `[]` are valid only until that array or object changes. Do not keep a reference into a temporary, such as
  `const auto& x = LMJson::parse(text)["x"];`.
- `as...` functions do not convert text: `LMJson("5").asInt()` gives the fallback. `asInt` cuts off the fraction.
- Objects keep the order of fields. Search is linear, so this is not the type for an object with many thousands of keys.
- If a key repeats, the last value wins.
- Integers are kept as `int64_t`. Larger ones become `double` and lose precision. `1.0` is written as `1`; NaN and infinity are written as `null`.
- The parser is strict: no comments, no trailing commas, valid UTF-8 only, at most 512 levels. A number too close to zero for `double` becomes 0, a too large one is an error. A byte order mark at the start is skipped.
- `dump` and `save` always write valid JSON: bytes that are not valid UTF-8 become U+FFFD (`�`), one for each bad byte.
- You may assign a value from inside itself: `json = json["result"]`, `json["copy"] = json["name"]` and `json.push(json)` are safe.
- For structs, a missing field or `null` leaves the value that is already there, even for `std::optional`. A required key must be present but may be `null`.
- A number that does not fit the field throws `LMJsonError`: `300` for a `uint8_t`, `-1` for an unsigned type, `1e39` for a `float`.
  A fraction is simply cut off: `2.9` in an `int` becomes `2`.

## Errors

`LMJsonError` is based on [`LMException`](LMException.md). It is thrown by `parse`, `load`, struct conversion, and by `[]` and `push` on a
value of another type. Conversion errors start with the field name: `volume: expected number`. The element number in an array is not shown.
`save` does not throw and does not tell the reason; if you need it, use `LMFile::writeAtomic(path, json.dump(2))`.

## Threads

Different values can be used in different threads. One value may be read by several threads only while nobody changes it,
and reading must go through `const`, because a non-const `[]` is a change.

## Linux and Windows

On Linux `save` always makes a file with mode `0600`, readable only by its owner, even when it replaces a file with other
permissions. A symbolic link is followed as in [`LMFile::writeAtomic`](LMFile.md). On Windows the file gets its permissions from the folder.
Everything else is the same.
