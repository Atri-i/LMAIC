# LMDesktop

[Оглавление](README.md) · [English](../en/LMDesktop.md)

Управляет рабочим столом: нажимает клавиши, прокручивает, вставляет текст, находит окно браузера, сворачивает и закрывает окна. Всё это получает окно, активное в эту минуту, как при настоящем вводе.

## Как включить

Дополнительный модуль `Desktop`. Вместе с собой он включает `Process`:

```cmake
set(LMAIC_MODULES Desktop)
add_subdirectory(third_party/LMAIC)
target_link_libraries(app PRIVATE LMAIC::LMAIC)
```

В вашем коде определён макрос `LMAIC_HAS_DESKTOP`. Для сборки ничего дополнительно не нужно. Подробнее — в разделе [Сборка](Building.md).

На Linux работу делают внешние программы, их нужно установить:

| Программа | Для чего |
|---|---|
| `xdotool` | Клавиши, прокрутка, активное окно, переход между окнами |
| `xprop` | `browserName`, `browserWindow`, `browserKey` |
| `xclip` | `typeText` |
| `bspc` | Все функции `window…` и `restoreWindow`. Она входит в оконный менеджер bspwm, поэтому эти функции работают **только в bspwm** |

## Пример

```cpp
#include <LMAIC/LMDesktop.h>

#include <iostream>

int main() {
    try {
        const auto browser = LMDesktop::browserWindow();
        if (browser.empty()) {
            std::cerr << "no browser window\n";
            return 1;
        }
        LMDesktop::activateWindow(browser);
        LMDesktop::browserKey("ctrl+t");
    } catch (const LMDesktopError& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
```

## API

Все функции статические.

| Функция | Что делает |
|---|---|
| `activeWindow()` | Идентификатор активного окна |
| `browserName(window)` | `firefox`, `firefox-esr`, `chromium`, `google-chrome`, `brave-browser` или `microsoft-edge`. Для любого другого окна — пустая строка |
| `browserWindow(ignoredDesktop)` | Верхнее окно браузера, сначала на текущем рабочем столе, потом на остальных. Пусто, если такого нет. На Linux стол с именем `ignoredDesktop` пропускается |
| `activateWindow(window)` | Перейти к окну, ждёт до 2 секунд |
| `key(shortcut)` | Нажать сочетание, например `"ctrl+shift+t"` |
| `key(shortcut, expectedWindow)` | То же, но только если это окно всё ещё активно |
| `browserKey(shortcut, youtube)` | Нажать, только если активное окно — браузер. При `youtube = true` в заголовке окна должно быть ещё и ` - YouTube` |
| `scroll(up, amount)` | Прокрутить колесо под указателем, от 1 до 30 шагов, по умолчанию 3 |
| `typeText(text)` | Вставить текст в активное окно, до 16000 байт в UTF-8 |
| `windowClose()`, `windowMinimize()`, `windowMaximize()`, `windowFullscreen()`, `windowFloat()` | Изменить активное окно |
| `restoreWindow()` | Вернуть свёрнутое окно |

Сочетание — это имена через `+`, без пробелов. Имена такие же, как в [LMHotkey](LMHotkey.md#как-записать-сочетание), на Linux их разбирает `xdotool`.

## Что может удивить

- `typeText()` кладёт текст в буфер обмена и нажимает Ctrl+V. Прежнее содержимое буфера теряется, а программы, где вставка на другом сочетании (например, многие терминалы), текста не получат.
- Активное окно проверяется перед самым вводом, но в последний момент пользователь всё же может переключиться.
- Идентификатор окна — это текст в шестнадцатеричном виде, например `0x1e00003`. Функции, которым он нужен, принимают и десятичный вид, как его печатает `xdotool`, а `key(shortcut, expectedWindow)` сравнивает числа, а не текст.
- На Linux `browserWindow()` не сообщает о неполадках: если нет `xprop` или экрана X11, вернётся пустая строка, как будто браузер не открыт.
- Функции блокируют поток. На Linux каждая внешняя программа может занять до 5 секунд.

## Ошибки

Обо всём сообщает `LMDesktopError`, наследник `std::runtime_error`. Тексты на английском. Показывайте их или пишите в лог, но не сравнивайте в коде: они могут измениться.

| Текст | Что значит | Где |
|---|---|---|
| `invalid window id` | Строка не похожа на идентификатор окна | Везде |
| `invalid key combination` | Сочетание не разобралось | Везде |
| `the active window has changed` | Активно уже другое окно | Везде |
| `the active window is not a browser` | Активное окно — не браузер | Везде |
| `the active tab is not a YouTube video` | Активная вкладка — не видео YouTube | Везде |
| `the number of steps must be from 1 to 30` | Неверное число шагов прокрутки | Везде |
| `the text must have 1 to 16000 bytes and no NUL` | Текст пустой, содержит NUL или длиннее 16000 байт | Везде |
| `there are no minimized windows` | Возвращать нечего | Везде |
| `<программа>: timed out` | Внешняя программа работала слишком долго | Linux |
| `<программа>: exit code <число>` | Внешняя программа завершилась с ошибкой | Linux |
| `unknown key: <имя>` | Такого имени клавиши нет в списке | Windows |
| `there is no active window` | Ни одно окно не активно | Windows |
| `the window is closed` | Окна с таким идентификатором больше нет | Windows |
| `Windows did not allow switching to the window` | За 2 секунды окно не стало активным | Windows |
| `Windows did not allow closing the window` | Окну не удалось отправить просьбу закрыться | Windows |
| `Windows refused the input: the window has higher rights or the screen is locked` | Система отклонила нажатия | Windows |
| `the clipboard is in use by another program` | Записать текст в буфер не удалось | Windows |
| `not enough memory for the clipboard` | Система не выделила память | Windows |

Если программа вроде `xdotool` не установлена, текст приходит из [LMProcess](LMProcess.md): `program not found: xdotool`.

## Потоки

Модуль ничего не хранит между вызовами, вызывать его можно из любого потока. Но клавиатура и активное окно одни на всех, поэтому отправляйте ввод из одного места за раз.

## Linux и Windows

| | Linux | Windows |
|---|---|---|
| Как устроено | Внешние программы, X11 | Win32: `SendInput`, `EnumWindows`, буфер обмена |
| Ограничения | Окна Wayland этим программам не видны | Окна программ, запущенных от имени администратора, ввод не принимают |
| Как узнаётся браузер | По классу окна | По имени файла программы |
| `windowMaximize()` | Окно становится плиткой, а весь рабочий стол переходит в раскладку monocle | Обычное разворачивание |
| `windowFullscreen()` | Переключает полный экран | Нажимает F11 |
| `windowFloat()` | Переключает плавающий режим и возвращает столу раскладку tiled | Возвращает обычный размер |
| `restoreWindow()` | Последнее скрытое окно, которое назовёт `bspc` на текущем столе | Верхнее свёрнутое окно |
| Идентификаторы окон | Номер окна X11, до 32 бит | Дескриптор окна (`HWND`) |

Автоматические тесты проверяют аргументы и ошибки, на Linux — с подставными программами вместо внешних. С настоящими браузерами и окнами часть для Windows не пробовали.
