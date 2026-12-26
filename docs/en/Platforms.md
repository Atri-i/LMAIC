# Platforms

[Contents](README.md) · [Русский](../ru/Platforms.md)

LMAIC runs on Linux and Windows. The headers are the same on both, and most programs need no `#ifdef`. This page collects what each part uses inside and where the behaviour differs. Other systems are not supported, CMake stops with an error there.

Text in the API is UTF-8 on both systems. To turn a path into text and back, use `LMFile::toUtf8` and `LMFile::fromUtf8`: `path.string()` on Windows gives another encoding.

## What is inside

| Part | Linux | Windows |
|---|---|---|
| Files | POSIX calls | Win32 calls |
| HTTP | libcurl | WinHTTP |
| Console output of the log | `stdout` | Console API, so UTF-8 is shown correctly |
| Pictures | stb and, if present, libwebp | stb and, if present, libwebp |
| Event loop | `poll`, `eventfd` | Events, high-resolution timer, `WSAPoll` for sockets |
| Processes | `posix_spawnp`, `pidfd` | `CreateProcessW`, job objects |
| Sound | PulseAudio or PipeWire (`pipewire-pulse`) | WASAPI |
| Hotkeys | X11, sway, GlobalShortcuts portal | `RegisterHotKey` |
| Speech | `libvosk.so` | `libvosk.dll` |
| Desktop control | External programs for X11 and Wayland | Win32 |

A Windows program built with the MinGW toolchain file needs only system DLLs. The code is written for Windows 10 version 1809 and newer.

## Differences

### Files and HTTP

| | Linux | Windows |
|---|---|---|
| `LMFile::writeAtomic`, permissions | The new file keeps the permissions of the old one | The new file gets the permissions of the folder |
| Login and password inside a URL | Sent as `Authorization` to that server | `LMHttpError`, use the `Authorization` header |
| Proxy | Environment variables of libcurl, such as `https_proxy` | Windows settings |
| Certificates | Those of the libcurl installation | Those of Windows |
| Error texts | From libcurl | From Windows, in the language of the system |

### Event loop

- `LMEventLoop::watch` takes any `poll` descriptor on Linux and only sockets on Windows. Reading stdin through `watch` therefore works only on Linux.
- While a `watch()` exists on Windows, timers are less exact, by up to about 15 ms.

### Processes

- A timeout asks the program to end on Linux (`SIGTERM`) and kills it after 200 ms. On Windows everything is killed at once.
- Windows runs `.bat` and `.cmd`, but refuses arguments that `cmd.exe` could misread.
- Output of Windows programs usually has `\r\n` line ends and often is not UTF-8.

### Sound

- Device names are PulseAudio names on Linux, device ids or display names on Windows.
- `serverAvailable()` asks the sound server on Linux and looks for a default output on Windows.

### Hotkeys

- On Wayland hotkeys depend on the desktop: they work in sway and through the portal of KDE and GNOME 48. Elsewhere only windows of X11 programs react. Details: [LMHotkey](LMHotkey.md#wayland).
- On Windows the release of a key is noticed within about 10 ms. `mod3` and `mod5` do not exist there, and the list of keys is shorter.

### Speech

- The library name differs, and Windows does not search it in `PATH`.

### Desktop

- On X11 and Windows the `window…` functions and `restoreWindow` work with any window. On Wayland it depends on the desktop, and GNOME does not allow it at all. Details: [LMDesktop](LMDesktop.md#enable).
- Windows does not let input into programs that run as administrator.

Details are on the pages [LMAsync](LMAsync.md), [LMProcess](LMProcess.md), [LMAudio](LMAudio.md), [LMHotkey](LMHotkey.md), [LMSpeech](LMSpeech.md) and [LMDesktop](LMDesktop.md).

## What was tested

| | Builds | Tests |
|---|---|---|
| Linux, GCC 14 | Yes | Passed |
| Linux, Clang 22 | Yes | Passed |
| Windows, MinGW-w64 with posix threads, built on Linux | Yes | Run in Wine, not on Windows |
| Windows, MSYS2 UCRT64 | Yes | Passed on Windows Server (GitHub) |
| Windows, Visual Studio | Not tried | Not tried |

On real Windows the tests run only on a GitHub server. An ordinary Windows 10 or 11 desktop has not been tried yet.

Also not covered by the tests:

- speech recognition with a real model, unless you provide Vosk and a model yourself;
- `LMDesktop` with real windows and browsers: on Linux the test uses stand-ins for the external programs, on Windows it checks mostly wrong arguments;
- hotkeys and windows in real KDE, GNOME and Hyprland sessions;
- playing and recording sound on real Windows: the GitHub server most likely has no sound card.

A CI workflow, `.github/workflows/ci.yml`, builds and tests LMAIC on Ubuntu with GCC and Clang and on Windows with MSYS2 UCRT64. It runs after every change; the badge on the [main page](../../README.md) shows the current state.

If you try LMAIC on a system from a "not tried" row, or on an ordinary Windows desktop, a report is welcome, also when everything works.
