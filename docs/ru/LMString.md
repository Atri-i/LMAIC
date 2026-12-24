# LMString

[Оглавление](README.md) · [English](../en/LMString.md)

Повседневные помощники для `std::string` и `std::string_view`: разрезать, обрезать, заменить, перевести в число, посчитать символы UTF-8,
заполнить шаблон по именам. Здесь же описаны два соседа: `LMText`, который превращает значения в текст для лога, и `LMUtil` — набор мелких помощников для кода.

**Как включить:** базовые модули, есть всегда. Заголовки: `<LMAIC/LMString.h>`, `<LMAIC/LMText.h>`, `<LMAIC/LMUtil.h>`.

## Пример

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

Программа напечатает:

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

| Функция | Что делает |
|---|---|
| `split(text, separator)` | режет на части, пустые сохраняет; из пустого текста частей не получится |
| `join(parts, separator)` | склеивает любой набор строк |
| `trim`, `trimLeft`, `trimRight` `(text, symbol = ' ')` | срезают один символ с краёв; возвращают `string_view` |
| `lower(text)`, `upper(text)` | меняют регистр только у букв ASCII |
| `contains(text, needle)` | ищет строку или символ |
| `replaceAll(text, from, to)` | копия с заменами |
| `replaceAllIn(text, from, to)`, `removeAll(text, what)` | меняют саму строку |
| `toInt`, `toLong`, `toUInt`, `toULong`, `toFloat`, `toDouble` | текст в число, результат — `std::optional` |
| `number(value)` | число в текст без лишних нулей; `bool` станет `true` или `false` |
| `utf8Length`, `utf8Substr(text, position, count)` | длина и часть текста в кодовых точках |
| `toUtf32`, `fromUtf32` | между UTF-8 и UTF-32; испорченные данные становятся U+FFFD |
| `format(pattern, args...)` | `std::vformat` для шаблона, известного только во время работы |
| `formatNamed(pattern, {{"NAME", value}})` | подставляет `{NAME}`; сами скобки пишутся как `{{` и `}}` |

## LMText

`LMText.h` лежит в пространстве имён `lmaic::text`. Его использует логгер для `<<`, но можно и самому собирать им строку.

| Функция | Что делает |
|---|---|
| `append(out, value)` | дописывает текст, любой тип с `toStdString()`, любой тип с `operator<<` или исключение |
| `appendTimestamp(out, time)` | дописывает `ГГГГ-ММ-ДД ЧЧ:ММ:СС` по UTC |
| `appendException(out, exception)` | дописывает `(Тип) сообщение` и до 8 причин из [`LMException`](LMException.md) |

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

| Имя | Что делает |
|---|---|
| `LMRequire(value, message)` | значение из `optional` или указателя; если пусто, бросает `LMException` |
| `LMValueOrElse(optional, function)` | значение или результат функции; функция вызывается, только когда нужна |
| `LMContains(range, value)` | ищет в любом контейнере |
| `LM_DEFER { ... };` | выполняет блок при выходе из области видимости; не забудьте `;` |
| `LM_ASSERT(condition)`, `LM_ASSERTX(condition, "text")` | бросают `LMException`, если условие ложно; работают и в сборке Release |
| `LM_DO_ONCE` | выполняет следующую инструкцию один раз за всю программу |
| `LMLazy<T>` | вычисляет значение при первом обращении; `get()`, `*`, `->`, `reset()`, `hasValue()` |
| `LMOverloaded{...}` | объединяет несколько лямбд для `std::visit` |
| `LMNonCopyable` | базовый класс, который запрещает копирование |
| `LMZero(value)` | заполняет тривиально копируемый объект нулевыми байтами |

## Что важно знать

- `trim` срезает только указанный символ, по умолчанию пробел. Табуляции и переводы строк останутся.
- `trim` возвращает вид на ваш текст. Если источник временный, скопируйте результат: `std::string(LMString::trim(text))`.
- Функции чисел понимают цифры, `-` в начале, а для целых ещё и `0x`. Пробелы, `+` и экспоненту вроде `1e5` они отвергают.
- **Функции чисел замечают не каждое переполнение.** `toInt("2147483648")` и `toUInt("5000000000")` вернут неверное число вместо `std::nullopt`,
  а `toUInt("-5")` — огромное. Проскакивает и слишком короткий ввод: `toInt("0x")` и `toDouble(".")` дают 0. Если текст пришёл извне и диапазон
  важен, берите `std::from_chars`.
- `number` оставляет не больше 6 знаков после точки: `number(0.0000001)` — это `0`. Функция зависит от локали C. Если программа вызвала `setlocale`
  с языком, где дробь пишут через запятую, получится `1,5`, а из `2.0` выйдет `2,`.
- Функции UTF-8 считают кодовые точки. Эмодзи или буква с отдельным знаком ударения могут занимать несколько.
- `toUtf32` заменяет испорченные байты, но пропускает слишком длинные формы записи, так что для проверки ввода она не годится.
- В `LMText` и в логах `std::chrono::seconds`, `minutes` и `hours` печатаются как дата, отсчитанная от 1970 года, а не как длительность.
  Для длительности печатайте `value.count()`. `std::filesystem::path` печатается в кавычках.
- `LM_ASSERT` и `LM_ASSERTX` — это обычные `if`. Если дальше идёт `else`, поставьте вокруг них фигурные скобки.

## Ошибки

- `formatNamed` бросает `LMException`, если имя неизвестно или скобка без пары. `format` бросает `std::format_error`.
- `LMRequire`, `LM_ASSERT` и `LM_ASSERTX` бросают `LMException`. `LMLazy` бросает его, если функция снова запросила то же самое значение;
  если исключение бросила сама функция, следующее обращение попробует ещё раз.
- Исключение из блока `LM_DEFER` выйдет наружу как обычно, но если в этот момент уже летит другое, программа завершится аварийно.

## Потоки

Общего состояния у функций нет. В `LMLazy` и `LM_DO_ONCE` нет блокировок: используйте их из одного потока или возьмите `std::call_once`.

## Linux и Windows

Поведение одинаковое. Текст на обеих системах в UTF-8.
