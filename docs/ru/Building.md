# Сборка

[Оглавление](README.md) · [English](../en/Building.md)

LMAIC — это одна статическая библиотека, `libLMAIC.a`. Для сборки нужны CMake 3.16 или новее и компилятор C++20, в котором есть `std::format`. Базовые модули есть всегда, дополнительные включаются по имени.

## Подключить к своему проекту

Положите LMAIC к своим исходникам, например в `third_party/LMAIC`, и добавьте в `CMakeLists.txt`:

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

Цель `LMAIC::LMAIC` сама приносит путь к заголовкам, C++20 и нужные библиотеки. `set(LMAIC_MODULES …)` должен стоять до `add_subdirectory`. Без него внутри чужого проекта собираются только базовые модули.

`FetchContent` тоже работает. Подставьте адрес репозитория:

```cmake
include(FetchContent)
set(LMAIC_MODULES Json Async)
FetchContent_Declare(LMAIC GIT_REPOSITORY https://github.com/Atri-i/LMAIC.git GIT_TAG main)
FetchContent_MakeAvailable(LMAIC)
```

## Установка

LMAIC можно установить один раз и подключать во многих проектах:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DLMAIC_BUILD_TESTS=OFF -DLMAIC_MODULES="Json;Async"
cmake --build build
cmake --install build --prefix "$HOME/.local"
```

```cmake
find_package(LMAIC REQUIRED COMPONENTS Json Async)
target_link_libraries(hello PRIVATE LMAIC::LMAIC)
```

Компоненты — это модули. Если какого-то из них нет в установленной библиотеке, CMake остановится; без `COMPONENTS` вы получите то, что есть. Если папка нестандартная, настраивайте свой проект с `-DCMAKE_PREFIX_PATH="$HOME/.local"`. Установленную папку можно переносить. Если вы собираете программы для Windows из Linux, укажите вместо этого папку с файлами CMake: `-DLMAIC_DIR=…/lib/cmake/LMAIC`.

Чтобы LMAIC можно было включить в вашу собственную динамическую библиотеку, соберите её с `-DCMAKE_POSITION_INDEPENDENT_CODE=ON`.

Библиотека статическая, поэтому [библиотеки, которые она использует](#зависимости), вместе с заголовками нужны и там, где вы собираете свою программу. Версия подходит, если первые два числа совпадают, а установленная не старше нужной: `find_package(LMAIC 0.3)`.

## Параметры

| Параметр | По умолчанию | Смысл |
|---|---|---|
| `LMAIC_MODULES` | Все модули, если LMAIC собирается сам по себе, и ни одного внутри чужого проекта | Список дополнительных модулей: `Json`, `Process`, `Async`, `Audio`, `Hotkey`, `Speech`, `Desktop` |
| `LMAIC_BUILD_TESTS` | `ON` сам по себе, `OFF` внутри чужого проекта | Собирать тесты |
| `LMAIC_INSTALL` | `ON` при отдельной сборке, `OFF` внутри чужого проекта | Добавить правила установки |
| `CMAKE_BUILD_TYPE` | Как в CMake, пусто | Для обычной работы берите `Release` |

В командной строке список нужно взять в кавычки: `-DLMAIC_MODULES="Json;Async"`. Неизвестное имя останавливает настройку с ошибкой `Unknown LMAIC module`. `Desktop` сам добавляет `Process`. На Linux `Desktop` и `Hotkey` включают ещё и `Json`.

Заголовки доступны всегда, даже от модулей, которые вы не включили. Если использовать такой модуль, программа не скомпонуется: `undefined reference to …`. Тогда добавьте модуль в `LMAIC_MODULES`.

## Зависимости

| Часть | Linux | Windows |
|---|---|---|
| База | libcurl, потоки | Системные библиотеки |
| Картинки WebP в `LMImage` | libwebp, по желанию | libwebp в виде пакета CMake, по желанию |
| `Json`, `Async` | — | — |
| `Process` | glibc 2.34 или новее | — |
| `Audio` | `pkg-config`, libpulse, libpulse-simple | — |
| `Hotkey` | libX11; libsystemd, по желанию, для KDE и GNOME в Wayland | — |
| `Speech` | Для сборки ничего, для работы Vosk | Для сборки ничего, для работы Vosk |
| `Desktop` | Для сборки ничего, для работы внешние программы, см. [LMDesktop](LMDesktop.md) | — |

Если на Linux нет библиотек для `Audio` или `Hotkey`, CMake напишет об этом, пропустит модуль и продолжит. В коде наличие модуля проверяется макросом:

| Макрос | Модуль |
|---|---|
| `LMAIC_HAS_AUDIO` | `Audio` |
| `LMAIC_HAS_HOTKEY` | `Hotkey` |
| `LMAIC_HAS_DESKTOP` | `Desktop` |

У остальных модулей макроса нет: если их попросить, они собираются всегда. Без libwebp всё соберётся, но файлы WebP открываться не будут. Заголовки stb для картинок уже лежат в исходниках.

## Linux

Пакеты для Debian и Ubuntu:

```sh
sudo apt install build-essential cmake ninja-build pkg-config \
    libcurl4-openssl-dev libwebp-dev libpulse-dev libx11-dev libxtst-dev libxi-dev libsystemd-dev
```

`libxtst-dev` и `libxi-dev` нужны только тестам горячих клавиш.

Собрать сам LMAIC со всеми модулями и тестами:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Проверены GCC 14 и Clang 22. GCC 12 и старше собрать LMAIC не смогут: `std::format` появился в GCC 13. Другие версии не пробовали.

## Windows через MSYS2

В оболочке UCRT64:

```sh
pacman -S mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

То же делает автопроверка в `.github/workflows/ci.yml`. Текущее состояние показывает значок на [главной странице](../../README.ru.md). Собранным так программам нужны рядом DLL из MinGW, либо компонуйте с `-DCMAKE_EXE_LINKER_FLAGS=-static`.

Visual Studio не пробовали. В файле CMake для неё задан ключ `/utf-8`, но собрать LMAIC этим компилятором ещё никто не пытался.

## Программы для Windows на Linux

Нужен MinGW-w64 с потоками **posix**, в Debian и Ubuntu это пакет `g++-mingw-w64-x86-64-posix`. Файл настроек для CMake уже есть в LMAIC:

```sh
cmake -S . -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE="$PWD/cmake/toolchains/mingw-w64.cmake"
cmake --build build-win
```

Из своего проекта укажите путь внутри него, например `third_party/LMAIC/cmake/toolchains/mingw-w64.cmake`.

Программы компонуются с `-static`, поэтому `.exe` нужны только те DLL, что есть в самой Windows. WebP подключится, только если в `/usr/x86_64-w64-mingw32` лежит libwebp, собранная для MinGW, вместе с её файлами CMake.

В варианте компилятора с потоками win32 `std::thread` есть не во всех версиях, и LMAIC им не собирали. Файл настроек сначала ищет `x86_64-w64-mingw32-g++-posix`, а если его нет — `x86_64-w64-mingw32-g++`. Компилятор должен быть в `PATH`: передать CMake полный путь через `-D` не получится.

## Тесты

```sh
ctest --test-dir build --output-on-failure
```

Для `--test-dir` нужен CMake 3.20, в версиях старше запускайте `ctest` из папки сборки. У каждой части своя программа, например `LMAIC.JsonTests`; со всеми модулями их 21 на Linux и 20 на Windows.

Некоторые тесты, если могут, трогают сам компьютер:

- `LMAudio` недолго пишет с микрофона и проигрывает тихие тоны. На Linux это отключает `PULSE_SERVER=/nonexistent` перед командой.
- `LMHotkey` имитирует нажатия клавиш, если установлена libXtst. Не печатайте, пока он работает, или запускайте на виртуальном экране: `xvfb-run -a ctest --test-dir build`. С libXi тест замечает настоящие нажатия.
- `LMHttp` и тесты цикла событий работают только внутри компьютера, без интернета.

Если звука, рабочего стола или Vosk нет, соответствующая часть пропускается, и тест об этом пишет.

| Переменная | Для чего |
|---|---|
| `LMAIC_VOSK_LIB`, `LMAIC_VOSK_MODEL` | Пути к Vosk и к модели, включают живую проверку в `LMSpeech` |
| `LMAIC_STRESS_SCALE` | Нагрузка в `LMAsyncStress`, по умолчанию 10. Самая лёгкая — 1 |

`LMInstall` устанавливает LMAIC в папку сборки и собирает маленькую программу через `find_package(LMAIC)`.

С санитайзерами, как это делает CI для всех модулей:

```sh
cmake -S . -B build-tsan -G Ninja -DLMAIC_MODULES="Async" \
      -DCMAKE_CXX_FLAGS="-fsanitize=thread" -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=thread"
cmake --build build-tsan
ctest --test-dir build-tsan
```

Что и где проверено, написано на странице [Платформы](Platforms.md).
