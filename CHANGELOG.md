# Changes

[Main page](README.md) · [Русский](CHANGELOG.ru.md)

## Unreleased

- `LMJson` reads objects with very many keys quickly: the time no longer grows with the square of their number.
- `LMJson` reads numbers too close to zero, such as `1e-400`, as 0 instead of refusing them.
- `LMJson::save` returns `false` for values deeper than 512 levels and keeps the old file; before, it wrote a file that `load` refused.
- `LMHotkey` on Linux: `stop()` and then `start()` inside a handler no longer switch the hotkeys off.
- `LMImage::resized` no longer reads outside the picture when a side is longer than 16 million pixels.
- `LMImage` throws `std::length_error` for a size that does not fit into memory addresses; before, `setPixel` could write to a wrong address.

**X11, Wayland and Windows**
- `LMHotkey` works on Wayland: in sway directly, in KDE and GNOME 48 through the GlobalShortcuts portal. New: `backend()` and `lmaic::hotkey::setAppId()`.
- `LMDesktop` works on Wayland: fully in sway, also in Hyprland and partly in KDE (these two were not tried on a real desktop yet). In GNOME and other desktops only keys, scrolling and text.
- The window functions of `LMDesktop` work on X11 with any window manager, not only bspwm.
- In bspwm `windowMaximize`, `windowFloat` and `restoreWindow` no longer fail when there is nothing to change.
- LMAIC builds with the MinGW-w64 of Ubuntu 24.04 again.

## 0.2.1 (2026-12-26)

This version fixes the bugs that were found in 0.2.0. Please update: some of them could crash a program.

**Crashes**
- Damaged and 16-bit pictures no longer crash `LMImage`. `stb_image` is now 2.34 with a few small fixes of our own.
- `json = json["result"]` and `json["copy"] = json["first"]` are safe.
- An exception in a hotkey handler on Linux is logged and no longer ends the program.
- `LMAudioCapture`: `stop()`, `start()` and destroying the object from its own callback are safe.
- `LMThreadPool` throws if a thread cannot start; before, it ended the program.

**Security**
- After a redirect to another site `LMHttp` no longer sends your own headers such as `X-Api-Key` there.
- `LMHttp` accepts only `http` and `https`. Error texts do not contain the name and password from an address.
- A tiny file that claims a huge picture is refused. The limit is 64 megapixels; pass another one to `decode` or `load`.

**Lost or wrong data**
- `LMJson::save` always writes a file that `load` can read, and it keeps symbolic links.
- Numbers that do not fit give `std::nullopt` in `LMString` and `LMJsonError` in struct conversion.
- `LMString::number` always writes a point, whatever `setlocale` says.
- Photos from phones come out upright: the EXIF orientation is applied.
- `LMImage::pixel` and `setPixel` check both coordinates.

**Hangs, memory and processes**
- Waiting inside a task of `LMEventLoop` no longer hangs on tasks queued after it.
- `LMAsyncScope` frees finished tasks along the way.
- `LMProcess` on Linux ends the whole group of processes after a timeout.
- `LMSignal` no longer hangs if a slot uses the same signal in its destructor.
- A negative `setMaxWait` means "no limit" and does not burn a CPU core.

**What to check in your program**
- `LMDesktop` error texts are English. On Linux `activeWindow()` now gives hexadecimal ids, as `browserWindow()` always did.
- A repeating timer does not tick again while its own callback is still running.
- `toInt("0x")`, `toDouble(".")` and `toDouble("-")` give `std::nullopt` instead of 0.
- Softimage PIC pictures are no longer supported, because `stb_image` dropped them.

## 0.2.0 (2026-12-25)

First public version.
