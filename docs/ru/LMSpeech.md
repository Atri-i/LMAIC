# LMSpeech

[Оглавление](README.md) · [English](../en/LMSpeech.md)

Превращает речь в текст прямо на компьютере, без интернета. Распознаёт библиотека [Vosk](https://alphacephei.com/vosk/), а LMSpeech загружает её во время работы и даёт к ней небольшой интерфейс на C++.

## Как включить

Дополнительный модуль `Speech`:

```cmake
set(LMAIC_MODULES Speech Audio)
add_subdirectory(third_party/LMAIC)
target_link_libraries(app PRIVATE LMAIC::LMAIC)
```

`Audio` не обязателен, в примере ниже он читает WAV-файл. Для сборки Vosk не нужен: без него программа всё равно запустится, а `LMSpeechModel::available()` вернёт `false`. Подробнее — в разделе [Сборка](Building.md).

Ни Vosk, ни моделей в LMAIC нет, и сам он их не скачивает. Понадобятся:

1. **Библиотека**: `libvosk.so` на Linux, `libvosk.dll` на Windows, из [выпусков Vosk](https://github.com/alphacep/vosk-api/releases). Если в архиве для Windows рядом с ней лежат другие DLL, держите их вместе.
2. **Модель** для вашего языка из [списка моделей](https://alphacephei.com/vosk/models), распакованная в папку.

Если будете распространять их вместе со своей программой, проверьте их лицензии.

## Пример

```cpp
#include <LMAIC/LMAudio.h>
#include <LMAIC/LMSpeech.h>

#include <algorithm>
#include <iostream>
#include <span>

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "usage: listen <model folder> <file.wav>\n";
        return 1;
    }
    if (!LMSpeechModel::available()) {
        std::cerr << LMSpeechModel::libraryError() << '\n';
        return 1;
    }
    const auto source = LMAudioClip::loadWav(argv[2]);
    if (!source) {
        std::cerr << "cannot read the WAV file\n";
        return 1;
    }
    const auto clip = source->converted(16000, 1);
    try {
        auto model = LMSpeechModel::load(argv[1]);
        LMSpeechRecognizer recognizer(model, 16000.0f);

        std::span<const int16_t> rest(clip.samples);
        while (!rest.empty()) {
            const auto chunk = rest.first(std::min<std::size_t>(rest.size(), 800));
            const auto result = recognizer.feed(chunk);
            if (result.final && !result.text.empty()) std::cout << result.text << '\n';
            rest = rest.subspan(chunk.size());
        }
        std::cout << recognizer.finish().text << '\n';
    } catch (const LMSpeechError& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
```

Живую речь подавайте кусками из `LMAudioCapture`, см. [LMAudio](LMAudio.md).

## Где ищется библиотека

1. Переменная окружения `LMAIC_VOSK_LIB`: файл или папка.
2. Пути из `LMSpeechModel::setLibraryPath()`, в порядке вызовов: файл или папка.
3. Папка `lib` рядом с программой, затем `../lib`.
4. Обычный поиск системы. На Windows это папка программы и системная папка, но не `PATH`.

Библиотека загружается один раз на процесс. Неудача запоминается, новый вызов `setLibraryPath()` разрешает ещё одну попытку. После успешной загрузки путь уже ни на что не влияет.

## LMSpeechModel

| Функция | Что делает |
|---|---|
| `available()` | Удалось ли загрузить библиотеку. Исключений не бросает |
| `libraryError()` | Почему не удалось, со списком проверенных мест. После успеха пусто |
| `setLibraryPath(path)` | Добавить место для поиска |
| `load(folder)` | Загрузить модель, возвращает `std::shared_ptr<LMSpeechModel>` |

Загрузка модели требует времени и памяти. Загрузите её один раз и отдайте всем распознавателям. Модель живёт, пока ею пользуется хотя бы один из них.

## LMSpeechRecognizer

`LMSpeechRecognizer(model, sampleRate, grammar)` распознаёт один поток звука: моно, 16-битные отсчёты, с той частотой, которую вы указали. Сам он звук не преобразует.

| Метод | Что делает |
|---|---|
| `feed(samples)` | Подать следующий кусок. Пока фраза не кончилась, `final` равен `false`, а в `text` то, что уже расслышано. В конце фразы `final` равен `true`, а в `text` вся фраза |
| `finish()` | Остаток текущей фразы, всегда `final`. После этого можно подавать новый звук |
| `reset()` | Забыть текущую фразу |
| `setGrammar(phrases)` | Сменить список фраз, текущая фраза теряется |
| `sampleRate()`, `grammar()` | Настройки |

`text` бывает пустым, в том числе в итоговом результате: тишина и незнакомые слова текста не дают. Метка Vosk `[unk]` удаляется.

### Грамматика

С пустой грамматикой распознаётся любая речь. Со списком фраз — только они, и это удобно для голосовых команд:

```cpp
LMSpeechRecognizer commands(model, 16000.0f, {"light on", "light off"});
```

`[unk]` добавляется в список само, чтобы посторонняя речь не подгонялась под одну из ваших фраз. Vosk умеет это не со всеми моделями, обычно с маленькими. Слова, которых нет в словаре модели, распознать нельзя.

## Ошибки

`LMSpeechError` — наследник `std::runtime_error`.

| Текст | Причина |
|---|---|
| `libvosk.so not found …` или `libvosk.dll not found …` | Нет библиотеки. В тексте перечислены все проверенные места |
| `vosk model directory not found: …` | Нет такой папки |
| `vosk failed to load model from …` | В папке нет исправной модели |
| `LMSpeechRecognizer needs a model`, `… needs a positive sample rate` | Неверные аргументы |
| `vosk failed to create a recognizer`, `vosk failed to process audio` | Об ошибке сообщил Vosk |

Если `setGrammar()` бросил исключение, остаются прежние распознаватель и грамматика.

## Потоки

- Загружать библиотеку и вызывать `available()` можно из любого потока.
- Одним распознавателем в каждый момент пользуется только один поток.
- Разные распознаватели могут работать с одной моделью из разных потоков.
- `feed()` распознаёт прямо в вызвавшем потоке. Не вызывайте его в потоке цикла событий, если тот должен быстро откликаться.

## Вспомогательные функции

В `lmaic::speech` лежат функции, которыми пользуется сам модуль: `buildGrammarJson`, `extractJsonString`, `cleanText`, `parseResult`. Они рассчитаны на простые ответы Vosk. Для любого другого JSON берите [LMJson](LMJson.md).

## Linux и Windows

Интерфейс одинаковый, отличаются только файл библиотеки и её поиск, см. выше. Путь к модели передаётся в Vosk в UTF-8. Пути с нелатинскими буквами на Windows не проверялись. Живое распознавание на Windows не проверялось совсем.
