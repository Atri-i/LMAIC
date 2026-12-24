# LMString

[Contents](README.md) · [Русский](../ru/LMString.md)

Everyday helpers for `std::string` and `std::string_view`: splitting, trimming, replacing, numbers, UTF-8 and named templates.
This page also covers two neighbours: `LMText`, which turns values into text for the logger, and `LMUtil`, a set of small language helpers.

**Enable:** base modules, always there. Headers: `<LMAIC/LMString.h>`, `<LMAIC/LMText.h>`, `<LMAIC/LMUtil.h>`.

## Example

```cpp
#include <LMAIC/LMString.h>

#include <iostream>

int main() {
    const auto parts = LMString::split("moon, star, sun", ", ");
    std::cout << parts.size() << ": " << LMString::join(parts, " | ") << '\n';

    std::cout << LMString::trim("  hello  ") << '\n';
    std::cout << LMString::replaceAll("a-b-c", "-", "+") << '\n';
    std::cout << LMString::toInt("42").value_or(0) + 1 << '\n';
    std::cout << LMString::number(2.50) << '\n';
    std::cout << LMString::utf8Length("Луна") << ' ' << LMString::utf8Substr("Луна", 0, 2) << '\n';
    std::cout << LMString::formatNamed("Hello, {NAME}!", {{"NAME", "Luna"}}) << '\n';
}
```

It prints:

```
3: moon | star | sun
hello
a+b+c
43
2.5
4 Лу
Hello, Luna!
```

## LMString

| Function | What it does |
|---|---|
| `split(text, separator)` | cuts into parts and keeps empty ones; an empty text gives no parts |
| `join(parts, separator)` | joins any range of strings |
| `trim`, `trimLeft`, `trimRight` `(text, symbol = ' ')` | cut one symbol from the ends; return a `string_view` |
| `lower(text)`, `upper(text)` | change the case of ASCII letters only |
| `contains(text, needle)` | looks for a string or a character |
| `replaceAll(text, from, to)` | a copy with replacements |
| `replaceAllIn(text, from, to)`, `removeAll(text, what)` | change the string itself |
| `toInt`, `toLong`, `toUInt`, `toULong`, `toFloat`, `toDouble` | text to a number, as `std::optional` |
| `number(value)` | a number to text without extra zeros; `bool` becomes `true` or `false` |
| `utf8Length`, `utf8Substr(text, position, count)` | length and part of a text in code points |
| `toUtf32`, `fromUtf32` | between UTF-8 and UTF-32; broken data becomes U+FFFD |
| `format(pattern, args...)` | `std::vformat` for a pattern known only at run time |
| `formatNamed(pattern, {{"NAME", value}})` | fills `{NAME}`; write `{{` and `}}` for real braces |

## LMText

`LMText.h` lives in the namespace `lmaic::text`. The logger uses it for `<<`, and you can use it to build a string yourself.

| Function | What it does |
|---|---|
| `append(out, value)` | adds text, any type with `toStdString()`, any type with `operator<<`, or an exception |
| `appendTimestamp(out, time)` | adds `YYYY-MM-DD HH:MM:SS` in UTC |
| `appendException(out, exception)` | adds `(Type) message` and up to 8 causes of an [`LMException`](LMException.md) |

## LMUtil

```cpp
#include <LMAIC/LMUtil.h>

#include <iostream>
#include <optional>
#include <string>
#include <variant>
#include <vector>

int main() {
    LM_DEFER { std::cout << "done\n"; };

    const std::optional<std::string> name = "Luna";
    std::cout << LMRequire(name, "no name") << '\n';

    const std::vector<int> numbers{1, 2, 3};
    std::cout << LMContains(numbers, 2) << '\n';

    LMLazy<int> answer([] { return 6 * 7; });
    std::cout << *answer << '\n';

    const std::variant<int, std::string> value = 5;
    std::visit(LMOverloaded{
        [](int number) { std::cout << "number " << number << '\n'; },
        [](const std::string& text) { std::cout << "text " << text << '\n'; },
    }, value);

    try {
        LM_ASSERTX(numbers.size() > 5, "need more numbers");
    } catch (const LMException& error) {
        std::cout << error.what() << '\n';
    }
}
```

| Name | What it does |
|---|---|
| `LMRequire(value, message)` | the value of an `optional` or a pointer; throws `LMException` if it is empty |
| `LMValueOrElse(optional, function)` | the value, or the result of the function, which is called only when needed |
| `LMContains(range, value)` | searches any range |
| `LM_DEFER { ... };` | runs the block when the scope ends; mind the `;` |
| `LM_ASSERT(condition)`, `LM_ASSERTX(condition, "text")` | throw `LMException` if the condition is false; they work in Release builds too |
| `LM_DO_ONCE` | runs the next statement once per program |
| `LMLazy<T>` | computes the value at first use; `get()`, `*`, `->`, `reset()`, `hasValue()` |
| `LMOverloaded{...}` | joins several lambdas for `std::visit` |
| `LMNonCopyable` | a base class that forbids copying |
| `LMZero(value)` | fills a trivially copyable object with zero bytes |

## Behaviour to know

- `trim` cuts only the given symbol, a space by default. Tabs and line breaks stay.
- `trim` returns a view of your text. If the source is temporary, copy the result: `std::string(LMString::trim(text))`.
- Number functions accept digits, a leading `-`, and `0x` for integers. They refuse spaces, `+`, and exponents such as `1e5`.
- **Number functions do not catch every overflow.** `toInt("2147483648")` and `toUInt("5000000000")` give a wrong number instead of `std::nullopt`,
  and `toUInt("-5")` gives a huge one. Very short input also slips through: `toInt("0x")` and `toDouble(".")` give 0. If the text comes from outside and the
  range matters, use `std::from_chars`.
- `number` keeps at most 6 digits after the point: `number(0.0000001)` is `0`. It uses the C locale. If the program called `setlocale`
  with a language that writes a decimal comma, you get `1,5`, and `2.0` becomes `2,`.
- UTF-8 functions count code points. An emoji or a letter with a separate accent can take several.
- `toUtf32` replaces broken bytes but does not refuse overlong forms, so do not use it to validate input.
- In `LMText` and in the logger, `std::chrono::seconds`, `minutes` and `hours` are printed as a date counted from 1970, not as a length of time.
  Print `value.count()` for a length. `std::filesystem::path` is printed in quotes.
- `LM_ASSERT` and `LM_ASSERTX` are plain `if` statements. Put braces around them when an `else` follows.

## Errors

- `formatNamed` throws `LMException` for an unknown name or an unpaired brace. `format` throws `std::format_error`.
- `LMRequire`, `LM_ASSERT` and `LM_ASSERTX` throw `LMException`. `LMLazy` throws it if the function asks for the same value again;
  if the function itself throws, the next use tries again.
- An exception from an `LM_DEFER` block leaves the scope as usual, but if another exception is already on its way, the program is terminated.

## Threads

The functions have no shared state. `LMLazy` and `LM_DO_ONCE` have no locks: use them from one thread, or take `std::call_once`.

## Linux and Windows

No differences in behaviour. Text is UTF-8 on both systems.
