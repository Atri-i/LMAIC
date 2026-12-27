# Changes

[Main page](README.md) · [Русский](CHANGELOG.ru.md)

## 0.3.0 (2026-12-27)

The big news: `LMHotkey` and `LMDesktop` work on Wayland, and LMAIC can be installed and found with `find_package`.

**Fixes**
- `LMJson` reads objects with very many keys quickly: the time no longer grows with the square of their number.
- `LMJson` reads numbers too close to zero, such as `1e-400`, as 0 instead of refusing them.
- `LMJson::save` returns `false` for values deeper than 512 levels and keeps the old file; before, it wrote a file that `load` refused.
- `LMHotkey` on Linux: `stop()` and then `start()` inside a handler no longer switch the hotkeys off.
- `LMImage::resized` no longer reads outside the picture when a side is longer than 16 million pixels.
- `LMImage::decode` and `load` refuse a PNG that unpacks into far more data than its size says; before, a file of half a megabyte could take half a gigabyte of memory.
- `LMImage` throws `std::length_error` for a size that does not fit into memory addresses; before, `setPixel` could write to a wrong address.

**New**
- `LMHttp`: `maxBodyBytes` limits the size of the answer. By default there is no limit, as before.
- `LMImage::savePng` and `saveJpeg` keep the old picture if saving fails: they write a temporary file and then put it in place.
  A file without write permission is not replaced, the result is `false`. If the file cannot be replaced (a read-only folder, a file mounted into a container) but may be written to, the picture is written straight into it, as before. On a full disk the old picture stays.
  `/dev/stdout` redirected to a regular file is replaced, not written to directly.
- `cmake --install` and `find_package(LMAIC)`, with the modules as components. The new option `LMAIC_INSTALL` is off in a subproject.
- CI also runs the tests with ASan, UBSan and TSan.

**X11, Wayland and Windows**
- `LMHotkey` works on Wayland: in sway directly, in KDE and GNOME 48 through the GlobalShortcuts portal. New: `backend()` and `lmaic::hotkey::setAppId()`.
- `LMDesktop` works on Wayland: fully in sway, also in Hyprland and partly in KDE (these two were not tried on a real desktop yet). In GNOME and other desktops only keys, scrolling and text.
- The window functions of `LMDesktop` work on X11 with any window manager, not only bspwm.
- In bspwm `windowMaximize`, `windowFloat` and `restoreWindow` no longer fail when there is nothing to change.
- LMAIC builds with the MinGW-w64 of Ubuntu 24.04 again.

**Fixed after a full check of all modules**
- `LMAudioPlayer` with PulseAudio: `waitIdle()` could wait 30 seconds after the end of the sound.
- `LMImage::savePng` and `saveJpeg` return `false` when the disk is full; before, a small picture was reported as saved.
- `LMEventLoop::current()` no longer returns a destroyed loop when loops on one thread end in another order than they began.
- `LMHotkey` on X11: removing one of two names of the same key, such as `1` and `exclam`, no longer switches the other one off.
- `LMProcess` on Linux: if `env` has the same name twice, the last value wins, as on Windows.
- `LMHttp` on Windows follows every redirect that has an address, for example 300, as on Linux.
- `LMString::toUtf32` no longer drops the text after a broken character near the end.
- `LMHotkey` in sway: a held key no longer calls the handler again after `stop()` and `start()` in it, and a release that sway did not report comes before the next press.
- `LMHotkey` in sway bears a config and window titles that are not UTF-8 and a sway that answers late, and leaves alone combinations of your own that appear with a reload; the portal may restart.
- `LMDesktop` with `ydotool` releases the keys if pressing them failed.
- `LMHotkey` and `LMDesktop` use X11 if `WAYLAND_DISPLAY` is left over from an ended session.
- `LMDesktop` in KDE on Wayland: `browserWindow` skips `ignoredDesktop`; bspwm is found even if `wmname` gave it another name.
- `LMJson` keeps the sign of `-0.0` when it is written and read again.
- `LMBootScreen` accepts any `time`, for example seconds since 1970, and NaN.
- `LMSpeech` gives valid UTF-8 even for a broken `\u` pair, and `LMAudioClip::tone` gives silence for a frequency that is not a number.
- The log file is no longer passed on to programs that your program starts.
- `LMLogger::global()` works until the very end of the program. Before, lines from pool threads and static objects at exit could get lost or crash.
- A null `const char*` in a log line is written as `(null)`; before, it ended the program.
- `LMEventLoop` frees cancelled timers along the way; before, each of them kept its memory until its time came.
- `LMAudioPlayer` with PulseAudio: `waitIdle()` could return too early if a short clip was started just when another one ended.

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
