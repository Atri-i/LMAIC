# LMDesktop

[Contents](README.md) · [Русский](../ru/LMDesktop.md)

Controls the user's desktop: presses keys, scrolls, pastes text, finds a browser window, minimizes and closes windows. Everything goes to the window that is active at that moment, like real input.

## Enable

Optional module `Desktop`. It turns on `Process` as well:

```cmake
set(LMAIC_MODULES Desktop)
add_subdirectory(third_party/LMAIC)
target_link_libraries(app PRIVATE LMAIC::LMAIC)
```

`LMAIC_HAS_DESKTOP` is defined for your code. Nothing extra is needed to build. See [Building](Building.md).

The work is done by external programs that must be installed. LMAIC looks at the session of the user and picks the right ones. If `WAYLAND_DISPLAY` is left over from an ended session and `DISPLAY` is set, that is X11:

| Session | Keys and text | Scrolling | Windows |
|---|---|---|---|
| X11, bspwm | `xdotool`, `xclip` | `xdotool` | `xdotool`, `xprop`, `bspc` |
| X11, other window managers | `xdotool`, `xclip` | `xdotool` | `xdotool`, `xprop`, `wmctrl` |
| Wayland, sway | `wtype`, `wl-clipboard` | `swaymsg` | `swaymsg` |
| Wayland, Hyprland | `wtype`, `wl-clipboard` | `ydotool` 1.x | `hyprctl` |
| Wayland, KDE Plasma | `ydotool` 1.x, `wl-clipboard` | `ydotool` 1.x | `kdotool`, `busctl`; no `windowFloat` and `restoreWindow` |
| Wayland, GNOME | `ydotool` 1.x, `wl-clipboard` | `ydotool` 1.x | **not possible**: GNOME does not let programs see or change windows |
| Wayland, others | `wtype`, otherwise `ydotool` 1.x, `wl-clipboard` | `ydotool` 1.x | not supported |

`ydotool` works through the kernel: its service `ydotoold` must run and have access to `/dev/uinput`. It names places on a US keyboard, so in another layout a letter may come out different.

Where windows are not available, `key(shortcut)` and `typeText()` send the input to whatever is active, `browserWindow()` gives an empty string, and the other window functions throw `LMDesktopError`.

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
| `browserWindow(ignoredDesktop)` | The topmost browser window, first on the current desktop, then on others. Empty if there is none. On Linux a desktop with the name `ignoredDesktop` is skipped; in KDE on Wayland a window shown on all desktops is never skipped |
| `activateWindow(window)` | Switch to a window, waits up to 2 seconds |
| `key(shortcut)` | Press a combination, for example `"ctrl+shift+t"` |
| `key(shortcut, expectedWindow)` | The same, but only if that window is still active |
| `browserKey(shortcut, youtube)` | Press it only if the active window is a browser. With `youtube = true` the window title must also contain ` - YouTube` |
| `scroll(up, amount)` | Turn the wheel under the pointer, 1 to 30 steps, 3 by default |
| `typeText(text)` | Paste text into the active window, up to 16000 bytes of UTF-8 |
| `windowClose()`, `windowMinimize()`, `windowMaximize()`, `windowFullscreen()`, `windowFloat()` | Change the active window |
| `restoreWindow()` | Bring back a minimized window |

A shortcut consists of names joined with `+`, without spaces. The names are those of [LMHotkey](LMHotkey.md#how-to-write-a-combination), on X11 `xdotool` interprets them.

## Things that may surprise

- `typeText()` puts the text on the clipboard and presses Ctrl+V. The old clipboard content is lost, and programs that paste with another shortcut, such as many terminals, will not get the text.
- The active window is checked right before the input, but the user can still switch windows in the last moment.
- Window ids are text, and their form depends on the system: `0x1e00003` on X11, Hyprland and Windows, a number in sway, a UUID in KDE. Keep them as they are. On X11 the decimal form that `xdotool` prints is accepted too, and `key(shortcut, expectedWindow)` compares the numbers, not the text.
- On Linux `browserWindow()` hides failures: if a program is missing or there is no desktop, you get an empty string, as if no browser were open.
- In sway a minimized window is one in the scratchpad, in Hyprland one on the special workspace `minimized`. sway gives a restored window back as a tiled one.
- The functions block. On Linux each external program may take up to 5 seconds.

## Errors

Everything is reported with `LMDesktopError`, which derives from `std::runtime_error`. The texts are in English. Show or log them, but do not compare them in code: they may change.

| Text | Meaning | Where |
|---|---|---|
| `invalid window id` | The text does not look like a window id | Both |
| `invalid key combination` | The shortcut could not be understood | Both |
| `the active window has changed` | Another window is active now | Both |
| `the active window is not a browser` | `browserKey()` works only in a browser | Both |
| `the active tab is not a YouTube video` | The window title has no ` - YouTube` | Both |
| `the number of steps must be from 1 to 30` | Wrong `amount` for `scroll()` | Both |
| `the text must have 1 to 16000 bytes and no NUL` | The text is empty, contains NUL or is longer than 16000 bytes | Both |
| `there are no minimized windows` | There is nothing to bring back | Both |
| `<program>: timed out` | An external program took too long | Linux |
| `<program>: exit code <number>` | An external program failed | Linux |
| `unknown key: <name>` | There is no such key name in the list | Windows, Linux with `ydotool` |
| `there is no active window` | No window is active | Windows, Wayland |
| `the window is closed` | There is no window with this id any more | Windows, Wayland |
| `<desktop> does not let programs do this with windows` | The Wayland desktop has no such function | Linux |
| `<program>: strange answer` | The answer of a program could not be read | Linux |
| `Windows did not allow switching to the window` | The window did not become active within 2 seconds | Windows |
| `Windows did not allow closing the window` | The request to close could not be sent to the window | Windows |
| `Windows refused the input: the window has higher rights or the screen is locked` | The system rejected the key presses | Windows |
| `the clipboard is in use by another program` | The text could not be put on the clipboard | Windows |
| `not enough memory for the clipboard` | The system gave no memory | Windows |

If a program such as `xdotool` is not installed, the text comes from [LMProcess](LMProcess.md): `program not found: xdotool`.

## Threads

The module keeps no state and may be called from any thread. Still, there is only one keyboard and one active window: send input from one place at a time.

## Linux and Windows

| | Linux | Windows |
|---|---|---|
| How it works | External programs, X11 or Wayland | Win32: `SendInput`, `EnumWindows`, clipboard |
| Limits | On Wayland it depends on the desktop, see the table above | Windows of programs started as administrator refuse the input |
| How a browser is recognized | Window class | Name of the program file |
| `windowMaximize()` | Normal maximizing; in KDE it toggles; in bspwm and sway a tiled window and the monocle or tabbed layout | Normal maximizing |
| `windowFullscreen()` | Toggles full screen | Presses F11 |
| `windowFloat()` | Restores the normal size; in bspwm, sway and Hyprland toggles floating | Restores the normal size |
| `restoreWindow()` | A minimized window, on X11 only of the current desktop | The topmost minimized window |
| Window ids | Depends on the desktop | Window handle (`HWND`) |

The automatic tests check arguments and errors, on Linux with stand-ins for the external programs. By hand it was checked with real windows in Openbox, bspwm and sway 1.9. Hyprland, KDE and GNOME were checked only with stand-ins. The Windows part was not tried with real browsers and windows.
