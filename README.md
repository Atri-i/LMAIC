# LMAIC

[![CI](../../actions/workflows/ci.yml/badge.svg)](../../actions/workflows/ci.yml)

**English** · [Русский](README.ru.md)

> **We don't need a whole browser to get things done.**

LMAIC is a light C++20 framework for Linux and Windows. It is one static library: a base that is always there
(logs, files, HTTP, images, strings, exceptions) and optional modules that you switch on by name
(JSON, async, processes, audio, hotkeys, speech, desktop control). The public headers are the same on both systems.

> **Early version (0.2.1).** The API may still change. What is new: [changes](CHANGELOG.md).

## First program

It loads settings from a JSON file, changes them, saves them and writes a log line.

```cpp
#include <LMAIC/LMFile.h>
#include <LMAIC/LMJsonConv.h>
#include <LMAIC/LMLogger.h>

#include <filesystem>
#include <string>

struct Settings {
    std::string name = "Luna";
    int volume = 70;
};
LMJSON_FIELDS(Settings, name, volume)

int main() {
    const std::filesystem::path file = "settings.json";
    try {
        Settings settings;
        if (std::filesystem::exists(file)) settings = fromLMJson<Settings>(LMJson::load(file));
        settings.volume += 5;
        LMFile::writeAtomic(file, toLMJson(settings).dump(2) + "\n");
        LMLogger::info("Settings") << settings.name << ", volume " << settings.volume;
    } catch (const LMException& error) {
        LMLogger::err("Settings") << error;
        return 1;
    }
}
```

The first run prints something like this, and `settings.json` appears next to it:

```
[12:00:00][app][Settings][INFO]: Luna, volume 75
```

## Add it to your project

You need CMake 3.16 or newer and a C++20 compiler with `std::format`; for GCC that means version 13 or newer. On Linux install
libcurl first, see [Build and test](#build-and-test).

Put a copy of LMAIC into your project, for example into `third_party/LMAIC`. Save the program above as `main.cpp` and this as
`CMakeLists.txt`:

```cmake
cmake_minimum_required(VERSION 3.16)
project(app LANGUAGES CXX)

set(LMAIC_MODULES "Json;Async")
add_subdirectory(third_party/LMAIC)

add_executable(app main.cpp)
target_link_libraries(app PRIVATE LMAIC::LMAIC)
```

Build and run it:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/app
```

`LMAIC_MODULES` must be set before `add_subdirectory`. Its values are `Json`, `Process`, `Async`, `Audio`, `Hotkey`,
`Speech` and `Desktop`; an unknown name stops CMake with an error. Inside another project the list is empty
by default and the LMAIC tests are not built. The program above needs only `Json`.

## Modules

| Module | What it does | Enable with | Extra dependency |
|---|---|---|---|
| [LMLogger](docs/en/LMLogger.md) | logs to the terminal and to a file | always there | none |
| [LMFile](docs/en/LMFile.md) | reads and writes files, atomic replace, Base64 | always there | none |
| [LMHttp](docs/en/LMHttp.md) | HTTP client: GET, POST, forms, streaming, cancelling | always there | Linux: libcurl |
| [LMImage](docs/en/LMImage.md) | decodes, resizes and saves pictures | always there | libwebp, only for WebP |
| [LMString](docs/en/LMString.md) | strings, numbers, UTF-8, small language helpers | always there | none |
| [LMException](docs/en/LMException.md) | an exception that remembers its cause | always there | none |
| [LMBanner](docs/en/LMBanner.md) | a start banner with system information | always there | none |
| [LMBootScreen](docs/en/LMBootScreen.md) | an animated start screen for the terminal | always there | none |
| [LMJson](docs/en/LMJson.md) | JSON and conversion to and from your structs | `Json` | none |
| [LMAsync](docs/en/LMAsync.md) | event loop, futures, coroutines, timers, thread pool, signals | `Async` | none |
| [LMProcess](docs/en/LMProcess.md) | runs programs without a shell | `Process` | none |
| [LMAudio](docs/en/LMAudio.md) | microphone, playback, WAV | `Audio` | Linux: libpulse |
| [LMHotkey](docs/en/LMHotkey.md) | global hotkeys with press and release | `Hotkey` | Linux: libX11; for KDE and GNOME on Wayland also libsystemd |
| [LMSpeech](docs/en/LMSpeech.md) | speech recognition through the Vosk library | `Speech` | Vosk library and a model, at run time |
| [LMDesktop](docs/en/LMDesktop.md) | windows, keys, scrolling, typing text | `Desktop` | Linux: tools for X11 or Wayland, at run time |

`Desktop` switches on `Process` by itself, and on Linux `Desktop` and `Hotkey` switch on `Json`. On Linux, `Audio` and `Hotkey` are skipped with a CMake message
if their library is not found; the rest still builds.

LMUI, a browser-free UI module, is in development and will come later.

All pages: [documentation contents](docs/en/README.md).

## Build and test

Packages for Debian and Ubuntu:

```sh
sudo apt install build-essential cmake ninja-build pkg-config \
    libcurl4-openssl-dev libwebp-dev libpulse-dev libx11-dev libxtst-dev libxi-dev libsystemd-dev
```

Only libcurl is required. libwebp adds WebP pictures, libpulse adds `Audio`, libx11 adds `Hotkey`;
libxtst and libxi are used only by the hotkey tests.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

Built on its own, LMAIC switches on every module and its tests. On a working desktop the hotkey tests send test key
presses, and the audio tests play quiet tones and record for a moment from the microphone. To keep the key presses away from your session, install `xvfb` and run
`xvfb-run -a ctest --test-dir build --output-on-failure`.

Windows builds and all options: [Building](docs/en/Building.md).

## Platforms

- **Linux:** built and tested with GCC 14 and Clang 22.
- **Windows:** built and tested on Windows Server by GitHub with GCC from MSYS2. Cross-building from Linux with MinGW-w64 works too.
- **X11 and Wayland:** hotkeys and window control work on both. What a Wayland desktop allows differs: [LMHotkey](docs/en/LMHotkey.md#wayland), [LMDesktop](docs/en/LMDesktop.md).
- **Visual Studio:** not tried yet.
- **CI:** the [workflow](.github/workflows/ci.yml) builds and tests on Ubuntu and on Windows (MSYS2 UCRT64)
  after every change; the badge above shows the current state.

What differs between the systems: [Platforms](docs/en/Platforms.md).

## License

LMAIC is under the [MIT license](LICENSE). The folder `third_party/stb` holds `stb_image` and `stb_image_write` by Sean Barrett
and contributors under their own license: MIT or public domain, your choice. Its text is at the end of each file.
`stb_image` here has a few small fixes of our own.
