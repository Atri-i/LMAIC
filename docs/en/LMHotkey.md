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

## Linux and Windows

| | Linux | Windows |
|---|---|---|
| System | X11, `XGrabKey` | `RegisterHotKey` |
| CapsLock, NumLock | Ignored | Ignored |
| Release | Reported by X11 | Checked every 10 ms |
| Presses between `add()` and `start()` | May be delivered after `start()` | Ignored |
| Restrictions | X11 only. In a Wayland session the object can usually be created through XWayland, but keys pressed in native Wayland windows do not reach it | Windows keeps many combinations with the Windows key for itself. `F12` alone is reserved for debuggers |

`std::runtime_error` texts: `LMHotkey: cannot open X display` on Linux, `LMHotkey: no interactive desktop` on Windows, for example in a service.

While an `LMHotkey` exists on Linux, it installs its own Xlib error handler. Errors of other X11 connections in your program are passed to the handler that was there before.
