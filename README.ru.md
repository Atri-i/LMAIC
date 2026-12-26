# LMAIC

[![CI](../../actions/workflows/ci.yml/badge.svg)](../../actions/workflows/ci.yml)

[English](README.md) · **Русский**

> **Нам не нужен целый браузер, чтобы работать.**

LMAIC — лёгкий фреймворк на C++20 для Linux и Windows. Это одна статическая библиотека: в ней есть база, которая
подключена всегда (логи, файлы, HTTP, картинки, строки, исключения), и дополнительные модули, которые включаются по имени
(JSON, асинхронность, процессы, звук, горячие клавиши, речь, управление рабочим столом). Публичные заголовки
одинаковы для обеих систем.

> **Ранняя версия (0.2.1).** API ещё может меняться. Что нового: [изменения](CHANGELOG.ru.md).

## Первая программа

Она читает настройки из JSON-файла, меняет их, сохраняет и пишет строку в лог.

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

При первом запуске появится примерно такая строка, а рядом — файл `settings.json`:

```
[12:00:00][app][Settings][INFO]: Luna, volume 75
```

## Как подключить к своему проекту

Нужны CMake 3.16 или новее и компилятор C++20, в котором есть `std::format`; для GCC это версия 13 или новее. На Linux сначала
установите libcurl, см. [Сборка и тесты](#сборка-и-тесты).

Положите копию LMAIC в свой проект, например в `third_party/LMAIC`. Программу выше сохраните как `main.cpp`, а это — как
`CMakeLists.txt`:

```cmake
cmake_minimum_required(VERSION 3.16)
project(app LANGUAGES CXX)

set(LMAIC_MODULES "Json;Async")
add_subdirectory(third_party/LMAIC)

add_executable(app main.cpp)
target_link_libraries(app PRIVATE LMAIC::LMAIC)
```

Соберите и запустите:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/app
```

Переменную `LMAIC_MODULES` нужно задать до `add_subdirectory`. Возможные значения: `Json`, `Process`, `Async`, `Audio`,
`Hotkey`, `Speech` и `Desktop`; на незнакомом имени CMake остановится с ошибкой. Внутри чужого проекта список
по умолчанию пуст, а тесты LMAIC не собираются. Программе выше хватит одного `Json`.

## Модули

| Модуль | Что делает | Как включить | Что ещё нужно |
|---|---|---|---|
| [LMLogger](docs/ru/LMLogger.md) | логи в терминал и в файл | есть всегда | ничего |
| [LMFile](docs/ru/LMFile.md) | чтение и запись файлов, атомарная замена, Base64 | есть всегда | ничего |
| [LMHttp](docs/ru/LMHttp.md) | HTTP-клиент: GET, POST, формы, приём по частям, отмена | есть всегда | Linux: libcurl |
| [LMImage](docs/ru/LMImage.md) | открывает, масштабирует и сохраняет картинки | есть всегда | libwebp, только для WebP |
| [LMString](docs/ru/LMString.md) | строки, числа, UTF-8, мелкие помощники для кода | есть всегда | ничего |
| [LMException](docs/ru/LMException.md) | исключение, которое помнит свою причину | есть всегда | ничего |
| [LMBanner](docs/ru/LMBanner.md) | стартовый баннер со сведениями о системе | есть всегда | ничего |
| [LMBootScreen](docs/ru/LMBootScreen.md) | анимированный экран запуска для терминала | есть всегда | ничего |
| [LMJson](docs/ru/LMJson.md) | JSON и перевод в него ваших структур и обратно | `Json` | ничего |
| [LMAsync](docs/ru/LMAsync.md) | цикл событий, future, корутины, таймеры, пул потоков, сигналы | `Async` | ничего |
| [LMProcess](docs/ru/LMProcess.md) | запуск программ без оболочки | `Process` | ничего |
| [LMAudio](docs/ru/LMAudio.md) | микрофон, воспроизведение, WAV | `Audio` | Linux: libpulse |
| [LMHotkey](docs/ru/LMHotkey.md) | глобальные горячие клавиши: нажатие и отпускание | `Hotkey` | Linux: libX11; для KDE и GNOME в Wayland ещё libsystemd |
| [LMSpeech](docs/ru/LMSpeech.md) | распознавание речи через библиотеку Vosk | `Speech` | библиотека Vosk и модель при запуске |
| [LMDesktop](docs/ru/LMDesktop.md) | окна, клавиши, прокрутка, ввод текста | `Desktop` | Linux: утилиты для X11 или Wayland при запуске |

`Desktop` сам включает `Process`, а на Linux `Desktop` и `Hotkey` включают ещё и `Json`. Если на Linux не нашлась библиотека для `Audio` или `Hotkey`, CMake сообщит об этом
и пропустит модуль, а всё остальное соберётся.

LMUI, модуль интерфейса без браузера, ещё в разработке и появится позже.

Все страницы: [оглавление документации](docs/ru/README.md).

## Сборка и тесты

Пакеты для Debian и Ubuntu:

```sh
sudo apt install build-essential cmake ninja-build pkg-config \
    libcurl4-openssl-dev libwebp-dev libpulse-dev libx11-dev libxtst-dev libxi-dev libsystemd-dev
```

Обязательна только libcurl. libwebp добавляет картинки WebP, libpulse — модуль `Audio`, libx11 — модуль `Hotkey`;
libxtst и libxi нужны только тестам горячих клавиш.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

Если собирать LMAIC отдельно, включаются все модули и тесты. На обычном рабочем столе тесты горячих клавиш посылают
пробные нажатия, а тесты звука проигрывают тихие тоны и недолго пишут с микрофона. Чтобы нажатия не попали в ваш сеанс, установите `xvfb`
и запускайте так: `xvfb-run -a ctest --test-dir build --output-on-failure`.

Сборка для Windows и все параметры: [Сборка](docs/ru/Building.md).

## Платформы

- **Linux:** собирается и проходит тесты с GCC 14 и Clang 22.
- **Windows:** собирается и проходит тесты на Windows Server в GitHub, компилятор GCC из MSYS2. Собрать с Linux через MinGW-w64 тоже можно.
- **X11 и Wayland:** горячие клавиши и управление окнами работают и там и там. Возможности зависят от рабочего стола Wayland: [LMHotkey](docs/ru/LMHotkey.md#wayland), [LMDesktop](docs/ru/LMDesktop.md).
- **Visual Studio:** ещё не пробовали.
- **CI:** [автопроверка](.github/workflows/ci.yml) собирает проект и запускает тесты на Ubuntu и на Windows (MSYS2 UCRT64)
  после каждого изменения; текущее состояние показывает значок вверху страницы.

Чем отличаются системы: [Платформы](docs/ru/Platforms.md).

## Лицензия

LMAIC распространяется по [лицензии MIT](LICENSE). В папке `third_party/stb` лежат `stb_image` и `stb_image_write` Шона
Барретта (Sean Barrett) и соавторов под собственной лицензией: MIT или общественное достояние, на ваш выбор. Её текст есть
в конце каждого файла.
В `stb_image` здесь есть несколько наших небольших исправлений.
