# LMAIC documentation

[Main page](../../README.md) · [Русский](../ru/README.md)

> **We don't need a whole browser to get things done.**

## Start here

- [Building](Building.md): packages, CMake options, Linux and Windows builds, tests
- [Platforms](Platforms.md): what works differently on Linux and on Windows

## Base modules

They are always part of the library.

- [LMLogger](LMLogger.md): logs to the terminal and to a file; also `LMLogWriter` and `LMLogLevel`
- [LMFile](LMFile.md): files, atomic replace, UTF-8 paths, Base64
- [LMHttp](LMHttp.md): HTTP client
- [LMImage](LMImage.md): pictures
- [LMString](LMString.md): strings, numbers and UTF-8; also `LMText` and `LMUtil`
- [LMException](LMException.md): an exception with a chain of causes
- [LMBanner](LMBanner.md): a start banner with system information
- [LMBootScreen](LMBootScreen.md): an animated start screen for the terminal

## Optional modules

Add their names to `LMAIC_MODULES`.

- [LMJson](LMJson.md) (`Json`): JSON; also `LMJsonConv` for your own structs
- [LMAsync](LMAsync.md) (`Async`): event loop, futures, coroutines, timers, thread pool, signals
- [LMProcess](LMProcess.md) (`Process`): running programs without a shell
- [LMAudio](LMAudio.md) (`Audio`): microphone, playback, WAV
- [LMHotkey](LMHotkey.md) (`Hotkey`): global hotkeys
- [LMSpeech](LMSpeech.md) (`Speech`): speech recognition with Vosk
- [LMDesktop](LMDesktop.md) (`Desktop`): windows, keys, scrolling, typing text

## Which exception to catch

`LMFileError`, `LMJsonError` and `LMCancelled` are based on [`LMException`](LMException.md). `LMHttpError`, `LMProcessError`,
`LMAudioError`, `LMSpeechError` and `LMDesktopError` are based directly on `std::runtime_error`.
To catch all of them, use `catch (const std::exception&)`.
