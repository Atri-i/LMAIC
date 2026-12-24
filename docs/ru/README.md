# Документация LMAIC

[Главная страница](../../README.ru.md) · [English](../en/README.md)

> **Нам не нужен целый браузер, чтобы работать.**

## С чего начать

- [Сборка](Building.md): пакеты, параметры CMake, сборка для Linux и Windows, тесты
- [Платформы](Platforms.md): что на Linux и на Windows работает по-разному

## Базовые модули

Они всегда входят в библиотеку.

- [LMLogger](LMLogger.md): логи в терминал и в файл; здесь же `LMLogWriter` и `LMLogLevel`
- [LMFile](LMFile.md): файлы, атомарная замена, пути в UTF-8, Base64
- [LMHttp](LMHttp.md): HTTP-клиент
- [LMImage](LMImage.md): картинки
- [LMString](LMString.md): строки, числа и UTF-8; здесь же `LMText` и `LMUtil`
- [LMException](LMException.md): исключение с цепочкой причин
- [LMBanner](LMBanner.md): стартовый баннер со сведениями о системе
- [LMBootScreen](LMBootScreen.md): анимированный экран запуска для терминала

## Дополнительные модули

Их имена нужно добавить в `LMAIC_MODULES`.

- [LMJson](LMJson.md) (`Json`): JSON; здесь же `LMJsonConv` для ваших структур
- [LMAsync](LMAsync.md) (`Async`): цикл событий, future, корутины, таймеры, пул потоков, сигналы
- [LMProcess](LMProcess.md) (`Process`): запуск программ без оболочки
- [LMAudio](LMAudio.md) (`Audio`): микрофон, воспроизведение, WAV
- [LMHotkey](LMHotkey.md) (`Hotkey`): глобальные горячие клавиши
- [LMSpeech](LMSpeech.md) (`Speech`): распознавание речи через Vosk
- [LMDesktop](LMDesktop.md) (`Desktop`): окна, клавиши, прокрутка, ввод текста

## Какое исключение ловить

`LMFileError`, `LMJsonError` и `LMCancelled` — наследники [`LMException`](LMException.md). `LMHttpError`, `LMProcessError`,
`LMAudioError`, `LMSpeechError` и `LMDesktopError` наследуют `std::runtime_error` напрямую.
Чтобы поймать любое из них, пишите `catch (const std::exception&)`.
