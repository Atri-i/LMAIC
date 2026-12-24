# LMBootScreen

[Оглавление](README.md) · [English](../en/LMBootScreen.md)

Рисует в терминале анимированный экран запуска или выключения: две микросхемы, соединённые линиями, а вокруг загораются модули по мере готовности.

**Как включить:** базовый модуль, есть всегда. Заголовок: `<LMAIC/LMBootScreen.h>`.

## Пример

```cpp
#include <LMAIC/LMBanner.h>
#include <LMAIC/LMBootScreen.h>
#include <LMAIC/LMLogger.h>

#include <algorithm>
#include <chrono>
#include <string>
#include <thread>

int main() {
    const bool color = LMBanner::colorWanted();
    const std::string back = "\x1b[" + std::to_string(LMBootScreen::kHeight) + "A\x1b[J";
    constexpr int kFrames = 40;

    LMBootFrame frame;
    frame.label = "Luna 1.0";
    frame.framework = {{"Logger", "", LMBootState::Ready}, {"Http", "", LMBootState::Ready}};
    frame.modules = {{"Settings", "loaded", LMBootState::Ready}, {"Network", "offline", LMBootState::Failed}};

    for (int i = 0; i <= kFrames; ++i) {
        const double done = static_cast<double>(i) / kFrames;
        for (auto& module : frame.framework) module.link = std::min(1.0, done * 3);
        frame.bus = std::clamp(done * 3 - 1, 0.0, 1.0);
        for (auto& module : frame.modules) module.link = std::clamp(done * 3 - 2, 0.0, 1.0);
        frame.time = i * 0.04;
        frame.still = i == kFrames;
        frame.status = frame.still ? "ready" : "starting...";
        LMLogger::global().raw((i > 0 ? back : "") + LMBootScreen::render(frame, color));
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
    }
}
```

Модуль только превращает кадр в текст. Скорость, вывод и возврат курсора остаются за вами, как в примере. Если открыт файл лога, `raw`
запишет в него каждый кадр, поэтому открывайте файл после анимации.

## API

| Имя | Что делает |
|---|---|
| `LMBootScreen::render(frame, color)` | весь кадр: 20 строк, не шире 79 столбцов |
| `LMBootScreen::renderLine(module, color)` | один модуль одной строкой без перевода строки в конце, для узкого окна или лога |
| `kWidth`, `kHeight` | 79 и 20 |
| `kMaxModules`, `kMaxFramework` | 12 и 6; лишние не рисуются |

| Поле `LMBootFrame` | Что значит |
|---|---|
| `framework` | модули слева от левой микросхемы, сверху вниз |
| `modules` | модули вокруг правой микросхемы |
| `bus` | линии между микросхемами: `0` — ещё не начаты, `1` — соединились |
| `label` | текст в правой микросхеме, до 23 символов |
| `status` | строка внизу |
| `time` | секунды с начала показа; от них движутся огоньки |
| `still` | огоньки не движутся |
| `alert` | нижняя строка показывается как ошибка |

| Поле `LMBootModule` | Что значит |
|---|---|
| `title` | название |
| `detail` | подробность; появляется, когда `link` дойдёт до 1 |
| `state` | `Waiting`, `Ready`, `Off` или `Failed` |
| `link` | насколько модуль подключён, от `0` до `1` |

Места в `modules`: 0 — сверху справа, 1 — снизу справа, 2 и 3 — сверху слева, 4 и 5 — снизу слева, с 6 по 11 — вдоль правой стороны.

## Что важно знать

- Крупные буквы в обеих микросхемах встроены, изменить их нельзя. Название своей программы пишите в `label`.
- Длинный текст обрезается знаком `…`. Для `framework` есть 7 символов, для мест 0 и 1 — 25, для 2–5 — 31 (название вместе с подробностью), для 6–11 — 17.
- Модуль с ошибкой выглядит ошибочным, только когда его `link` станет больше 0.
- `Waiting` и `Off` выглядят одинаково.
- Пробелы в конце строк убираются, поэтому перед следующим кадром сотрите прежний (в примере это `\x1b[J`).
- Ширина считается в кодовых точках. Эмодзи и другие широкие символы сдвинут картинку.
- Размер окна не проверяется. Если окно уже 79 столбцов, используйте `renderLine`.

## Ошибки

Собственных ошибок у модуля нет. Значения `link` и `bus` вне диапазона от 0 до 1 возвращаются в него.

## Потоки

`render` и `renderLine` можно вызывать из любого потока. Не меняйте кадр, пока его рисует другой поток.

## Linux и Windows

Текст одинаковый. На Windows печатайте его через `LMLogger::global().raw()`, а до этого вызовите `LMBanner::colorWanted()`: она включает в консоли коды цвета и курсора.
