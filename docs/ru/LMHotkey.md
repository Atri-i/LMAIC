# LMHotkey

[Оглавление](README.md) · [English](../en/LMHotkey.md)

Глобальные горячие клавиши: программа реагирует на сочетание, даже когда активно чужое окно. Приходит и нажатие, и отпускание, что удобно для записи голоса по удержанию клавиши.

## Как включить

Дополнительный модуль `Hotkey`:

```cmake
set(LMAIC_MODULES Hotkey)
add_subdirectory(third_party/LMAIC)
target_link_libraries(app PRIVATE LMAIC::LMAIC)
```

На Linux нужна libX11 (в Debian и Ubuntu — пакет `libx11-dev`). Если её нет, CMake напишет об этом и соберёт LMAIC без модуля. На Windows ничего дополнительно не нужно. Когда модуль собран, в вашем коде определён макрос `LMAIC_HAS_HOTKEY`. Подробнее — в разделе [Сборка](Building.md).

## Пример

```cpp
#include <LMAIC/LMHotkey.h>

#include <iostream>

int main() {
    if (!lmaic::hotkey::displayAvailable()) {
        std::cerr << "no desktop here\n";
        return 0;
    }
    LMHotkey hotkeys;
    const bool added = hotkeys.add("ctrl + alt + space", [](bool pressed) {
        std::cout << (pressed ? "recording\n" : "stopped\n") << std::flush;
    });
    if (!added) {
        std::cerr << "the combination is taken or not valid\n";
        return 1;
    }
    hotkeys.start();
    std::cout << "Hold Ctrl+Alt+Space, press Enter here to quit.\n";
    std::cin.get();
}
```

## API

| Метод | Что делает |
|---|---|
| `LMHotkey()` | Подключается к рабочему столу, если его нет — бросает `std::runtime_error` |
| `add(combo, handler)` | Занимает сочетание. `false`, если текст неверный, обработчик пустой, на клавиатуре нет такой клавиши или сочетание занято другой программой. Для уже добавленного сочетания заменяет обработчик |
| `remove(combo)` | Освобождает сочетание |
| `start()`, `stop()` | Начать и закончить вызывать обработчики |
| `running()` | Вызываются ли обработчики сейчас |
| `detectableAutoRepeat()` | Отличает ли сама система автоповтор от настоящих нажатий. Для диагностики |
| `lmaic::hotkey::displayAvailable()` | Проверить без исключения, есть ли рабочий стол |

`LMHotkeyCombo::parse(text)` проверяет сочетание, не занимая его, например для окна настроек. `toString()` возвращает единый вид записи:

```cpp
const auto combo = LMHotkeyCombo::parse("Shift+CTRL+z");
std::cout << (combo ? combo->toString() : "not valid") << '\n';   // ctrl + shift + z
```

Числа внутри `LMHotkeyCombo` (`modifiers`, `keysym`) на Linux — значения X11, на Windows — Win32. Сохраняйте текст, а не числа.

## Как записать сочетание

Сколько угодно модификаторов, потом одна клавиша, всё через `+`. Пробелы допускаются.

| Модификатор | Имена, регистр не важен |
|---|---|
| Super (клавиша Windows) | `super`, `win`, `mod4` |
| Ctrl | `ctrl`, `control` |
| Alt | `alt`, `mod1`, `meta` |
| Shift | `shift` |
| Прочие, только на Linux | `mod3`, `mod5` |

Имена клавиш на обеих системах — из X11: `a`, `7`, `F9`, `space`, `Return`, `Escape`, `Tab`, `Left`, `Prior`, `Next`, `grave`, `minus`, `comma`, `KP_5`, `XF86AudioPlay`. Работают и привычные короткие: `enter`, `esc`, `del`, `ins`, `pgup`, `pgdn`, `backspace`, `capslock`, `printscreen`.

- Для простых имён вроде `F9` и `return` регистр не важен. На Linux имена с несколькими заглавными буквами пишите точно: `KP_5`, `XF86AudioPlay`.
- Linux знает все имена клавиш X11, Windows — только встроенный список: буквы, цифры, `F1`–`F24`, цифровой блок, навигацию, знаки препинания и мультимедийные клавиши.
- Знак `+` служит разделителем, поэтому `ctrl++` не разбирается.
- Буква всегда означает клавишу без Shift. Shift указывайте модификатором.

## Поведение

- Обработчик получает `true` один раз при нажатии и `false` один раз при отпускании. Автоповтор удерживаемой клавиши лишних вызовов не даёт.
- Отпускание относится к основной клавише. Если раньше отпустить модификатор, нажатие не прервётся.
- `add()` занимает сочетание сразу и держит до `remove()` или деструктора. `stop()` его не освобождает: другие программы по-прежнему не получат эти нажатия.
- Если вызвать `remove()` или `stop()`, пока сочетание удерживается, отпускание может не прийти.

## Потоки

Все обработчики выполняются в одном потоке, который принадлежит объекту `LMHotkey`. Они должны быть короткими, а работу передавайте дальше, например в цикл событий:

```cpp
hotkeys.add("ctrl + alt + m", [handle = loop.handle()](bool pressed) {
    if (pressed) handle->post([] { std::cout << "on the loop thread\n"; });
});
```

`add()` и `remove()` можно вызывать из любого потока и из самого обработчика. `start()` и `stop()` вызывайте из одного потока или из обработчика. Никогда не уничтожайте объект `LMHotkey` внутри его же обработчика.

Исключение, вылетевшее из обработчика, попадает в [лог](LMLogger.md) как ошибка с меткой `LMHotkey`, а горячие клавиши продолжают работать. Другим способом программа о нём не узнает, поэтому всё важное ловите внутри обработчика.

## Linux и Windows

| | Linux | Windows |
|---|---|---|
| Система | X11, `XGrabKey` | `RegisterHotKey` |
| CapsLock, NumLock | Не мешают | Не мешают |
| Отпускание | Сообщает X11 | Проверяется каждые 10 мс |
| Нажатия между `add()` и `start()` | Могут прийти после `start()` | Пропадают |
| Ограничения | Только X11. В сеансе Wayland объект обычно создаётся через XWayland, но нажатия в родных окнах Wayland до него не доходят | Многие сочетания с клавишей Windows система оставляет себе. Одиночная `F12` зарезервирована для отладчиков |

Тексты `std::runtime_error`: `LMHotkey: cannot open X display` на Linux и `LMHotkey: no interactive desktop` на Windows, например в службе.

На Linux `LMHotkey`, пока он существует, ставит свой обработчик ошибок Xlib. Ошибки других подключений к X11 в вашей программе передаются прежнему обработчику.
