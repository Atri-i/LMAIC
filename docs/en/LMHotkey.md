# LMHotkey

[Contents](README.md) · [Русский](../ru/LMHotkey.md)

Global hotkeys: your program reacts to a key combination even when another window is active. You get both the press and the release, which is handy for push-to-talk.

## Enable

Optional module `Hotkey`:

```cmake
set(LMAIC_MODULES Hotkey)
add_subdirectory(third_party/LMAIC)
target_link_libraries(app PRIVATE LMAIC::LMAIC)
```

Linux needs libX11 (package `libx11-dev` on Debian and Ubuntu). If it is missing, CMake prints a message and builds LMAIC without this module. Windows needs nothing extra. When the module is built, `LMAIC_HAS_HOTKEY` is defined for your code. See [Building](Building.md).

## Example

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

| Method | What it does |
|---|---|
| `LMHotkey()` | Connects to the desktop, throws `std::runtime_error` if there is none |
| `add(combo, handler)` | Takes the combination. `false` if the text is not valid, the handler is empty, the keyboard has no such key, or another program holds the combination. For a combination you already have, it replaces the handler |
| `remove(combo)` | Gives the combination back |
| `start()`, `stop()` | Begin and end calling the handlers |
| `running()` | Whether handlers are being called |
| `detectableAutoRepeat()` | Whether the system itself separates auto-repeat from real presses. For diagnostics |
| `backend()` | How the hotkeys are taken, see [Wayland](#wayland) |
| `lmaic::hotkey::setAppId(id)` | Tells a Wayland desktop which program asks for hotkeys |
| `lmaic::hotkey::displayAvailable()` | Check for a desktop without an exception |

`LMHotkeyCombo::parse(text)` checks a combination without taking it, for example in a settings window. `toString()` gives the standard form:

```cpp
const auto combo = LMHotkeyCombo::parse("Shift+CTRL+z");
std::cout << (combo ? combo->toString() : "not valid") << '\n';   // ctrl + shift + z
```

The numbers in `LMHotkeyCombo` (`modifiers`, `keysym`) are X11 values on Linux and Win32 values on Windows. Save the text, not the numbers.

## How to write a combination

Any number of modifiers, then one key, joined with `+`. Spaces are allowed.

| Modifier | Names, in any letter case |
|---|---|
| Super (Windows key) | `super`, `win`, `mod4` |
| Ctrl | `ctrl`, `control` |
| Alt | `alt`, `mod1`, `meta` |
| Shift | `shift` |
| Others, Linux only | `mod3`, `mod5` |

Keys have X11 names on both systems: `a`, `7`, `F9`, `space`, `Return`, `Escape`, `Tab`, `Left`, `Prior`, `Next`, `grave`, `minus`, `comma`, `KP_5`, `XF86AudioPlay`. Common short names work too: `enter`, `esc`, `del`, `ins`, `pgup`, `pgdn`, `backspace`, `capslock`, `printscreen`.

- Letter case does not matter for simple names such as `F9` or `return`. On Linux write names with several capitals exactly: `KP_5`, `XF86AudioPlay`.
- Linux knows all X11 key names, Windows only a built-in list: letters, digits, `F1` to `F24`, the number pad, navigation, punctuation and media keys.
- The `+` character is the separator, `ctrl++` is not valid.
- A letter is always the unshifted key. Write Shift as a modifier.

## Behaviour

- The handler gets `true` once for a press and `false` once for the release. Auto-repeat of a held key gives no extra calls.
- The release is about the main key. Releasing a modifier first does not end the press.
- `add()` takes the combination at once and keeps it until `remove()` or the destructor. `stop()` does not give it back: other programs still do not see it.
- On X11 `add()` finds the place of the key in the keyboard layout of that moment. If the program `setxkbmap` changes the layout later, remove the combination and add it again.
- If you `remove()` a combination or call `stop()` while it is held, the release may not arrive.

## Threads

All handlers run on one thread that belongs to the `LMHotkey` object. Keep them short and pass the work on, for example to an event loop:

```cpp
hotkeys.add("ctrl + alt + m", [handle = loop.handle()](bool pressed) {
    if (pressed) handle->post([] { std::cout << "on the loop thread\n"; });
});
```

`add()` and `remove()` may be called from any thread and from a handler. Call `start()` and `stop()` from one thread or from a handler. Never destroy the `LMHotkey` object inside its own handler.

An exception that leaves a handler is written to the [log](LMLogger.md) as an error with the tag `LMHotkey`, and the hotkeys go on working. Your program does not learn about it in any other way, so catch what matters inside the handler.

## Wayland

On Wayland a program cannot take keys by itself, the desktop must help. `LMHotkey` chooses the way when it is created, `backend()` tells which one. If `WAYLAND_DISPLAY` is left over from an ended session and `DISPLAY` is set, X11 is used.

| `backend()` | Where | How it behaves |
|---|---|---|
| `x11` | X11 | As described on this page |
| `sway` | sway | Works in every window and keyboard layout, also after a reload of the config. `add()` gives `false` if the main config file or another `LMHotkey` of your program uses the combination; included files and other programs are not seen, their combination stops working. While a mode of sway such as `resize` is on, the hotkeys do not work, and one added at that moment works only in that mode. After a crash of your program the combination stays taken until sway reloads its config. Two limits of sway: releasing a modifier first ends the press, and if another key is pressed while you hold the combination, sway does not report the release, so the handler gets `false` only right before the next press |
| `portal` | KDE Plasma, GNOME 48 or newer and other desktops with the GlobalShortcuts portal | The desktop asks the user after `start()` and after every change, and the user may choose other keys. `add()` therefore gives `true` before the answer; a refusal goes to the log, and `stop()` and `start()` ask again. Add everything before `start()`. `mod3` and `mod5` are not possible |
| `xwayland` | Wayland desktops with neither | Only while a window of an X11 program is active. A warning goes to the log |
| `windows` | Windows | As described on this page |

The portal needs libsystemd when LMAIC is built (`libsystemd-dev`); without it `portal` is left out. Some desktops, GNOME among them, want to know the program: call `lmaic::hotkey::setAppId("org.example.App")` before creating the object. The id is the name of your installed `.desktop` file. On other systems the call does nothing.

Hyprland has the portal, but takes keys only from its own config: add a bind with the `global` dispatcher there. `hyprctl globalshortcuts` shows the names of the hotkeys while your program runs.

Checked: sway 1.9 with real key events, and xdg-desktop-portal 1.18 with a stand-in for the desktop behind it. KDE, GNOME and Hyprland themselves were not tried.

## Linux and Windows

| | Linux | Windows |
|---|---|---|
| System | X11: `XGrabKey`; Wayland: sway or the portal | `RegisterHotKey` |
| CapsLock, NumLock | Ignored | Ignored |
| Release | Reported by the desktop | Checked every 10 ms |
| Presses between `add()` and `start()` | May be delivered after `start()` | Ignored |
| Restrictions | On Wayland it depends on the desktop, see [Wayland](#wayland) | Windows keeps many combinations with the Windows key for itself. `F12` alone is reserved for debuggers |

`std::runtime_error` texts: `LMHotkey: cannot open X display and Wayland gives no hotkeys` on Linux, `LMHotkey: no interactive desktop` on Windows, for example in a service.

While an `LMHotkey` exists on Linux, it installs its own Xlib error handler. Errors of other X11 connections in your program are passed to the handler that was there before.
