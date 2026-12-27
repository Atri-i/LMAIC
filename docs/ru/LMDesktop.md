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

Работу выполняют внешние программы, их нужно установить. LMAIC смотрит, какой у пользователя сеанс, и выбирает подходящие. Если `WAYLAND_DISPLAY` остался от законченного сеанса, а `DISPLAY` задан, это X11:

| Сеанс | Клавиши и текст | Прокрутка | Окна |
|---|---|---|---|
| X11, bspwm | `xdotool`, `xclip` | `xdotool` | `xdotool`, `xprop`, `bspc` |
| X11, другие оконные менеджеры | `xdotool`, `xclip` | `xdotool` | `xdotool`, `xprop`, `wmctrl` |
| Wayland, sway | `wtype`, `wl-clipboard` | `swaymsg` | `swaymsg` |
| Wayland, Hyprland | `wtype`, `wl-clipboard` | `ydotool` 1.x | `hyprctl` |
| Wayland, KDE Plasma | `ydotool` 1.x, `wl-clipboard` | `ydotool` 1.x | `kdotool`, `busctl`; без `windowFloat` и `restoreWindow` |
| Wayland, GNOME | `ydotool` 1.x, `wl-clipboard` | `ydotool` 1.x | **невозможно**: GNOME не даёт программам видеть и менять окна |
| Wayland, остальные | `wtype`, иначе `ydotool` 1.x, `wl-clipboard` | `ydotool` 1.x | не поддерживаются |

`ydotool` работает через ядро: должна быть запущена его служба `ydotoold` с доступом к `/dev/uinput`. Он называет места на американской клавиатуре, поэтому в другой раскладке буква может получиться другой.

Там, где окна недоступны, `key(shortcut)` и `typeText()` отправляют ввод в то, что сейчас активно, `browserWindow()` возвращает пустую строку, а остальные функции для окон бросают `LMDesktopError`.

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
| `browserWindow(ignoredDesktop)` | Верхнее окно браузера, сначала на текущем рабочем столе, потом на остальных. Пусто, если такого нет. На Linux стол с именем `ignoredDesktop` пропускается; в KDE на Wayland окно, которое видно на всех столах, не пропускается |
| `activateWindow(window)` | Перейти к окну, ждёт до 2 секунд |
| `key(shortcut)` | Нажать сочетание, например `"ctrl+shift+t"` |
| `key(shortcut, expectedWindow)` | То же, но только если это окно всё ещё активно |
| `browserKey(shortcut, youtube)` | Нажать, только если активное окно — браузер. При `youtube = true` в заголовке окна должно быть ещё и ` - YouTube` |
| `scroll(up, amount)` | Прокрутить колесо под указателем, от 1 до 30 шагов, по умолчанию 3 |
| `typeText(text)` | Вставить текст в активное окно, до 16000 байт в UTF-8 |
| `windowClose()`, `windowMinimize()`, `windowMaximize()`, `windowFullscreen()`, `windowFloat()` | Изменить активное окно |
| `restoreWindow()` | Вернуть свёрнутое окно |

Сочетание — это имена через `+`, без пробелов. Имена такие же, как в [LMHotkey](LMHotkey.md#как-записать-сочетание), в X11 их разбирает `xdotool`.

## Что может удивить

- `typeText()` кладёт текст в буфер обмена и нажимает Ctrl+V. Прежнее содержимое буфера теряется, а программы, где вставка на другом сочетании (например, многие терминалы), текста не получат.
- Активное окно проверяется перед самым вводом, но в последний момент пользователь всё же может переключиться.
- Идентификатор окна — это текст, и вид его зависит от системы: `0x1e00003` в X11, Hyprland и Windows, число в sway, UUID в KDE. Храните его как есть. В X11 принимается и десятичный вид, как его печатает `xdotool`, а `key(shortcut, expectedWindow)` сравнивает числа, а не текст.
- На Linux `browserWindow()` не сообщает о неполадках: если нет нужной программы или рабочего стола, вернётся пустая строка, как будто браузер не открыт.
- Свёрнутое окно в sway — это окно в scratchpad, в Hyprland — на особом рабочем столе `minimized`. В sway возвращённое окно встаёт в плитку.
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
| `unknown key: <имя>` | Такого имени клавиши нет в списке | Windows, Linux с `ydotool` |
| `there is no active window` | Ни одно окно не активно | Windows, Wayland |
| `the window is closed` | Окна с таким идентификатором больше нет | Windows, Wayland |
| `<рабочий стол> does not let programs do this with windows` | В этом рабочем столе Wayland нет такой возможности | Linux |
| `<программа>: strange answer` | Ответ программы не удалось прочитать | Linux |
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
| Как устроено | Внешние программы, X11 или Wayland | Win32: `SendInput`, `EnumWindows`, буфер обмена |
| Ограничения | В Wayland зависит от рабочего стола, см. таблицу выше | Окна программ, запущенных от имени администратора, ввод не принимают |
| Как узнаётся браузер | По классу окна | По имени файла программы |
| `windowMaximize()` | Обычное разворачивание; в KDE — переключение; в bspwm и sway — окно в плитке и раскладка monocle или tabbed | Обычное разворачивание |
| `windowFullscreen()` | Переключает полный экран | Нажимает F11 |
| `windowFloat()` | Возвращает обычный размер; в bspwm, sway и Hyprland переключает плавающий режим | Возвращает обычный размер |
| `restoreWindow()` | Свёрнутое окно, в X11 — только с текущего рабочего стола | Самое верхнее свёрнутое окно |
| Идентификаторы окон | Зависят от рабочего стола | Дескриптор окна (`HWND`) |

Автоматические тесты проверяют аргументы и ошибки, на Linux — с заменителями внешних программ. Вручную всё проверено на настоящих окнах в Openbox, bspwm и sway 1.9. Hyprland, KDE и GNOME проверены только на заменителях. Часть для Windows с настоящими браузерами и окнами не пробовали.
