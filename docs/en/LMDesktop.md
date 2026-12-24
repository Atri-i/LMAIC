# LMDesktop

[Contents](README.md) · [Русский](../ru/LMDesktop.md)

Controls the user's desktop: presses keys, scrolls, pastes text, finds a browser window, minimizes and closes windows. Everything goes to the window that is active at that moment, like real input.

**The error messages of this module are in Russian.** The table [below](#errors) translates them.

## Enable

Optional module `Desktop`. It turns on `Process` as well:

```cmake
set(LMAIC_MODULES Desktop)
add_subdirectory(third_party/LMAIC)
target_link_libraries(app PRIVATE LMAIC::LMAIC)
```

`LMAIC_HAS_DESKTOP` is defined for your code. Nothing extra is needed to build. See [Building](Building.md).

On Linux the work is done by external programs that must be installed:

| Program | Needed for |
|---|---|
| `xdotool` | Keys, scrolling, active window, switching windows |
| `xprop` | `browserName`, `browserWindow`, `browserKey` |
| `xclip` | `typeText` |
| `bspc` | All `window…` functions and `restoreWindow`. It belongs to the bspwm window manager, so these functions work **only in bspwm** |

## Example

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

All functions are static.

| Function | What it does |
|---|---|
| `activeWindow()` | Id of the active window |
| `browserName(window)` | `firefox`, `firefox-esr`, `chromium`, `google-chrome`, `brave-browser` or `microsoft-edge`. An empty string for any other window |
| `browserWindow(ignoredDesktop)` | The topmost browser window, first on the current desktop, then on others. Empty if there is none. On Linux a desktop with the name `ignoredDesktop` is skipped |
| `activateWindow(window)` | Switch to a window, waits up to 2 seconds |
| `key(shortcut)` | Press a combination, for example `"ctrl+shift+t"` |
| `key(shortcut, expectedWindow)` | The same, but only if that window is still active |
| `browserKey(shortcut, youtube)` | Press it only if the active window is a browser. With `youtube = true` the window title must also contain ` - YouTube` |
| `scroll(up, amount)` | Turn the wheel under the pointer, 1 to 30 steps, 3 by default |
| `typeText(text)` | Paste text into the active window, up to 16000 bytes of UTF-8 |
| `windowClose()`, `windowMinimize()`, `windowMaximize()`, `windowFullscreen()`, `windowFloat()` | Change the active window |
| `restoreWindow()` | Bring back a minimized window |

A shortcut consists of names joined with `+`, without spaces. The names are those of [LMHotkey](LMHotkey.md#how-to-write-a-combination), on Linux `xdotool` interprets them.

## Things that may surprise

- `typeText()` puts the text on the clipboard and presses Ctrl+V. The old clipboard content is lost, and programs that paste with another shortcut, such as many terminals, will not get the text.
- The active window is checked right before the input, but the user can still switch windows in the last moment.
- **On Linux `activeWindow()` and `browserWindow()` write ids differently**: the first in decimal, the second in hexadecimal. `key(shortcut, expectedWindow)` compares them as text, so with an id from `browserWindow()` it always fails. After `activateWindow(id)` take the id from `activeWindow()`, or use `browserKey()` as in the example.
- On Linux `browserWindow()` hides failures: if `xprop` is missing or there is no X11 display, you get an empty string, as if no browser were open.
- The functions block. On Linux each external program may take up to 5 seconds.

## Errors

Everything is reported with `LMDesktopError`, which derives from `std::runtime_error`. The texts are in Russian, so do not show them to users who do not read it, and do not compare them in code.

| Text | Meaning | Where |
|---|---|---|
| `Некорректный идентификатор окна.` | The window id is not valid | Both |
| `Некорректное сочетание клавиш.` | The shortcut is not valid | Both |
| `Активное окно сменилось.` | Another window is active now | Both |
| `Сначала открой браузер на переднем плане.` | The active window is not a browser | Both |
| `Сначала открой вкладку с видео YouTube на переднем плане.` | The active tab is not a YouTube video | Both |
| `Количество шагов должно быть от 1 до 30.` | The number of steps must be from 1 to 30 | Both |
| `Укажи непустой текст без NUL размером до 16000 байт.` | The text is empty, contains NUL or is longer than 16000 bytes | Both |
| `На рабочем столе нет свёрнутых окон.` | There are no minimized windows | Both |
| `<program>: истекло время ожидания` | An external program took too long | Linux |
| `<program>: код выхода <number>` | An external program failed | Linux |
| `Неизвестная клавиша: <name>` | Unknown key | Windows |
| `Нет активного окна.` | There is no active window | Windows |
| `Окно уже закрыто.` | The window is closed | Windows |
| `Windows не дала переключиться на окно.` | Windows did not allow switching to the window | Windows |
| `Windows не дала закрыть окно.` | Windows did not allow closing the window | Windows |
| `Windows не приняла ввод: у окна больше прав или экран заблокирован.` | The input was refused: the window has higher rights or the screen is locked | Windows |
| `Буфер обмена занят другой программой.` | The clipboard is in use by another program | Windows |
| `Не хватило памяти для буфера обмена.` | Not enough memory for the clipboard | Windows |

If a program such as `xdotool` is not installed, the text comes from [LMProcess](LMProcess.md) and is in English: `program not found: xdotool`.

## Threads

The module keeps no state and may be called from any thread. Still, there is only one keyboard and one active window: send input from one place at a time.

## Linux and Windows

| | Linux | Windows |
|---|---|---|
| How it works | External programs, X11 | Win32: `SendInput`, `EnumWindows`, clipboard |
| Limits | Wayland windows are not visible to these programs | Windows of programs started as administrator refuse the input |
| How a browser is recognized | Window class | Name of the program file |
| `windowMaximize()` | Tiled window and the monocle layout for the whole desktop | Normal maximizing |
| `windowFullscreen()` | Toggles full screen | Presses F11 |
| `windowFloat()` | Toggles floating and sets the tiled layout for the desktop | Restores the normal size |
| `restoreWindow()` | The last hidden window that `bspc` reports on the current desktop | The topmost minimized window |
| Window ids | Decimal or hexadecimal | Always hexadecimal |

The automatic tests check arguments and errors, on Linux with stand-ins for the external programs. The Windows part was not tried with real browsers and windows.
