# LMException

[Оглавление](README.md) · [English](../en/LMException.md)

Исключение, которое помнит, из-за какой ошибки оно возникло. Логгер печатает всю цепочку.

**Как включить:** базовый модуль, есть всегда. Только заголовок: `<LMAIC/LMException.h>`.

## Пример

```cpp
#include <LMAIC/LMException.h>
#include <LMAIC/LMFile.h>
#include <LMAIC/LMLogger.h>

#include <string>

std::string loadSettings() {
    try {
        return LMFile::read("/no/such/settings.json");
    } catch (const LMFileError&) {
        throw LMException("settings were not loaded");
    }
}

int main() {
    try {
        loadSettings();
    } catch (const std::exception& error) {
        LMLogger::err("App") << error;
    }
}
```

На Linux программа напечатает:

```
[12:00:00][app][App][ERR]: (LMException) settings were not loaded
Caused by: (LMFileError) LMFile: cannot open /no/such/settings.json: No such file or directory
```

## API

| Имя | Что делает |
|---|---|
| `LMException(message)` | берёт причиной ошибку, которая обрабатывается прямо сейчас |
| `LMException(message, cause)` | берёт переданный `std::exception_ptr`; `nullptr` — без причины |
| `what()` | сообщение, без причин |
| `cause()` | причина как `std::exception_ptr`; пусто, если её нет |

Собственный тип получает то же поведение:

```cpp
#include <LMAIC/LMException.h>

#include <iostream>

class DoorError : public LMException {
public:
    using LMException::LMException;
};

int main() {
    try {
        throw DoorError("the door is locked");
    } catch (const LMException& error) {
        std::cout << error.what() << ", cause: " << (error.cause() ? "yes" : "no") << '\n';
    }
}
```

## Что важно знать

- Причина подхватывается сама только внутри блока `catch` (или в функции, вызванной оттуда). В другом месте причины не будет.
- `what()` не включает причины. Чтобы получить полный текст, выведите исключение в лог или вызовите `lmaic::text::appendException` из
  [LMText](LMString.md#lmtext).
- Печатается не больше 8 причин. Цепочка продолжается только через `LMException` и его наследников; любое другое исключение её завершает.
  Причина, которая не является `std::exception`, выглядит как `unknown exception`.
- Стек вызовов не сохраняется.

## Ошибки

`LMException` наследует `std::runtime_error`, поэтому его ловит `catch (const std::exception&)`. `LMFileError`, `LMJsonError` и `LMCancelled` —
наследники `LMException`. А `LMHttpError`, `LMProcessError`, `LMAudioError`, `LMSpeechError` и `LMDesktopError` — **нет**: они
происходят прямо от `std::runtime_error`.

## Потоки

Исключение можно передать в другой поток через `std::exception_ptr`; причина уйдёт вместе с ним.

## Linux и Windows

Поведение одинаковое. С GCC, Clang и MinGW имя типа печатается в читаемом виде; ветка кода для Visual Studio печатает имя так, как его даёт компилятор.
