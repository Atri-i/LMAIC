# Building

[Contents](README.md) · [Русский](../ru/Building.md)

LMAIC is one static library, `libLMAIC.a`, built with CMake 3.16 or newer and a C++20 compiler that has `std::format`. The base modules are always inside, optional modules are added by name.

## Use it in your project

Put LMAIC into your source tree, for example into `third_party/LMAIC`, and add it to your `CMakeLists.txt`:

```cmake
cmake_minimum_required(VERSION 3.16)
project(hello LANGUAGES CXX)

set(LMAIC_MODULES Json Async)
add_subdirectory(third_party/LMAIC)

add_executable(hello main.cpp)
target_link_libraries(hello PRIVATE LMAIC::LMAIC)
```

```cpp
#include <LMAIC/LMAsync.h>

#include <chrono>
#include <iostream>

LMFuture<int> answer() {
    co_await LMSleep(std::chrono::milliseconds(10));
    co_return 42;
}

int main() {
    LMEventLoop loop;
    std::cout << LMRunUntilReady(loop, answer()) << '\n';
}
```

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

The target `LMAIC::LMAIC` brings the include path, C++20 and the libraries it needs. `set(LMAIC_MODULES …)` must stand before `add_subdirectory`. Without it only the base modules are built in a subproject.

`FetchContent` works as well. Replace the address with the one of the repository:

```cmake
include(FetchContent)
set(LMAIC_MODULES Json Async)
FetchContent_Declare(LMAIC GIT_REPOSITORY https://github.com/Atri-i/LMAIC.git GIT_TAG main)
FetchContent_MakeAvailable(LMAIC)
```

## Install it

You can also install LMAIC once and use it in many projects:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DLMAIC_BUILD_TESTS=OFF -DLMAIC_MODULES="Json;Async"
cmake --build build
cmake --install build --prefix "$HOME/.local"
```

```cmake
find_package(LMAIC REQUIRED COMPONENTS Json Async)
target_link_libraries(hello PRIVATE LMAIC::LMAIC)
```

The components are the modules. CMake stops if one of them was not built into the installed library; without `COMPONENTS` you get what is there. If the folder is not a standard one, configure your project with `-DCMAKE_PREFIX_PATH="$HOME/.local"`. The installed folder may be moved. When you build Windows programs from Linux, give the folder with the CMake files instead: `-DLMAIC_DIR=…/lib/cmake/LMAIC`.

To link LMAIC into a shared library of your own, build it with `-DCMAKE_POSITION_INDEPENDENT_CODE=ON`.

The library is static, so the [libraries it uses](#dependencies) with their headers must also be present where you build your program. A version matches if the first two numbers are the same and the installed one is not older: `find_package(LMAIC 0.3)`.

## Options

| Option | Default | Meaning |
|---|---|---|
| `LMAIC_MODULES` | All modules if LMAIC is built on its own, none in a subproject | List of optional modules: `Json`, `Process`, `Async`, `Audio`, `Hotkey`, `Speech`, `Desktop` |
| `LMAIC_BUILD_TESTS` | `ON` on its own, `OFF` in a subproject | Build the test programs |
| `LMAIC_INSTALL` | `ON` on its own, `OFF` in a subproject | Add the install rules |
| `CMAKE_BUILD_TYPE` | CMake's own, empty | Use `Release` for normal work |

On the command line the list needs quotes: `-DLMAIC_MODULES="Json;Async"`. An unknown name stops the configuration with `Unknown LMAIC module`. `Desktop` adds `Process` by itself, and on Linux `Desktop` and `Hotkey` add `Json`.

All headers are always in the include path, also those of modules you did not enable. If you use such a module, the program does not link: `undefined reference to …`. Then add the module to `LMAIC_MODULES`.

## Dependencies

| Part | Linux | Windows |
|---|---|---|
| Base | libcurl, threads | System libraries |
| WebP pictures in `LMImage` | libwebp, optional | libwebp as a CMake package, optional |
| `Json`, `Async` | — | — |
| `Process` | glibc 2.34 or newer | — |
| `Audio` | `pkg-config`, libpulse, libpulse-simple | — |
| `Hotkey` | libX11; libsystemd, optional, for KDE and GNOME on Wayland | — |
| `Speech` | Nothing to build, Vosk to run | Nothing to build, Vosk to run |
| `Desktop` | Nothing to build, other programs to run, see [LMDesktop](LMDesktop.md) | — |

If the libraries for `Audio` or `Hotkey` are missing on Linux, CMake prints a message, skips the module and goes on. In your code check for the module with a macro:

| Macro | Module |
|---|---|
| `LMAIC_HAS_AUDIO` | `Audio` |
| `LMAIC_HAS_HOTKEY` | `Hotkey` |
| `LMAIC_HAS_DESKTOP` | `Desktop` |

The other modules have no macro, they are always built when you ask for them. Without libwebp everything builds, but WebP files cannot be opened. The stb image headers are part of the source tree.

## Linux

Packages on Debian and Ubuntu:

```sh
sudo apt install build-essential cmake ninja-build pkg-config \
    libcurl4-openssl-dev libwebp-dev libpulse-dev libx11-dev libxtst-dev libxi-dev libsystemd-dev
```

`libxtst-dev` and `libxi-dev` are used only by the hotkey tests.

Build LMAIC on its own, with all modules and tests:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

GCC 14 and Clang 22 were tested. GCC 12 and older cannot build LMAIC, because `std::format` appeared in GCC 13. Other versions were not tried.

## Windows with MSYS2

In the UCRT64 shell:

```sh
pacman -S mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

This is what the CI workflow in `.github/workflows/ci.yml` does. The badge on the [main page](../../README.md) shows the current state. Programs built like this need the MinGW runtime DLLs next to them, or link with `-DCMAKE_EXE_LINKER_FLAGS=-static`.

Visual Studio has not been tried. The CMake file sets `/utf-8` for it, but nobody has built LMAIC with it.

## Windows programs from Linux

You need MinGW-w64 with **posix** threads, on Debian and Ubuntu the package `g++-mingw-w64-x86-64-posix`. LMAIC brings the toolchain file:

```sh
cmake -S . -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE="$PWD/cmake/toolchains/mingw-w64.cmake"
cmake --build build-win
```

From your own project give the path inside it, for example `third_party/LMAIC/cmake/toolchains/mingw-w64.cmake`.

The toolchain links programs with `-static`, so the `.exe` needs only DLLs that are part of Windows. WebP is used only if a MinGW build of libwebp with its CMake files is in `/usr/x86_64-w64-mingw32`.

The compiler with win32 threads does not provide `std::thread` in every version, and LMAIC was not built with it. The toolchain file takes `x86_64-w64-mingw32-g++-posix` first and `x86_64-w64-mingw32-g++` if there is no such program. The compiler must be in `PATH`: passing its full path to CMake with `-D` does not work.

## Tests

```sh
ctest --test-dir build --output-on-failure
```

`--test-dir` needs CMake 3.20, with older versions run `ctest` inside the build folder. Each part has its own program, `LMAIC.JsonTests` for example, with every module enabled 21 on Linux and 20 on Windows.

Some tests touch the real computer when they can:

- `LMAudio` records a moment from the microphone and plays quiet tones. `PULSE_SERVER=/nonexistent` in front of the command on Linux turns this off.
- `LMHotkey` presses simulated keys if libXtst is installed. Do not type while it runs, or use a virtual screen: `xvfb-run -a ctest --test-dir build`. libXi lets the test notice real typing.
- `LMHttp` and the event loop tests use only the local machine, no internet.

A part that finds no sound, no desktop or no Vosk says so and is skipped.

| Variable | Use |
|---|---|
| `LMAIC_VOSK_LIB`, `LMAIC_VOSK_MODEL` | Path to Vosk and to a model, enables the live check in `LMSpeech` |
| `LMAIC_STRESS_SCALE` | Load of `LMAsyncStress`, 10 by default. 1 is the lightest |

`LMInstall` installs LMAIC into the build folder and builds a small program with `find_package(LMAIC)`.

With sanitizers, as the CI workflow does for all modules:

```sh
cmake -S . -B build-tsan -G Ninja -DLMAIC_MODULES="Async" \
      -DCMAKE_CXX_FLAGS="-fsanitize=thread" -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=thread"
cmake --build build-tsan
ctest --test-dir build-tsan
```

What was tested and where is on the page [Platforms](Platforms.md).
