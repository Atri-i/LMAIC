# LMSpeech

[Contents](README.md) · [Русский](../ru/LMSpeech.md)

Speech to text on the computer itself, without the internet. The work is done by the [Vosk](https://alphacephei.com/vosk/) library, LMSpeech loads it while the program runs and gives it a small C++ interface.

## Enable

Optional module `Speech`:

```cmake
set(LMAIC_MODULES Speech Audio)
add_subdirectory(third_party/LMAIC)
target_link_libraries(app PRIVATE LMAIC::LMAIC)
```

`Audio` is not required, the example below uses it to read a WAV file. Vosk is not needed to build: without it your program still starts, and `LMSpeechModel::available()` returns `false`. See [Building](Building.md).

LMAIC does not contain Vosk or models and does not download them. You need:

1. **The library**: `libvosk.so` on Linux, `libvosk.dll` on Windows, from the [Vosk releases](https://github.com/alphacep/vosk-api/releases). If the Windows archive has other DLLs next to it, keep them together.
2. **A model** for your language from the [model list](https://alphacephei.com/vosk/models), unpacked into a folder.

Check their licenses if you ship them with your program.

## Example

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

For live speech, feed the chunks from `LMAudioCapture`, see [LMAudio](LMAudio.md).

## Where the library is searched

1. The environment variable `LMAIC_VOSK_LIB`: a file or a folder.
2. Paths given to `LMSpeechModel::setLibraryPath()`, in the order of the calls: a file or a folder.
3. The folder `lib` next to the program, then `../lib`.
4. The usual system search. On Windows this means the folder of the program and the system folder, but not `PATH`.

The library is loaded once per process. A failure is remembered, and a new `setLibraryPath()` allows another try. After a success the path has no effect any more.

## LMSpeechModel

| Function | What it does |
|---|---|
| `available()` | Whether the library could be loaded. Does not throw |
| `libraryError()` | Why not, with a list of the places that were tried. Empty after a success |
| `setLibraryPath(path)` | Add a place to search |
| `load(folder)` | Load a model, returns `std::shared_ptr<LMSpeechModel>` |

Loading a model takes time and memory. Load it once and share it between recognizers. It stays alive while a recognizer uses it.

## LMSpeechRecognizer

`LMSpeechRecognizer(model, sampleRate, grammar)` recognizes one stream of sound: mono, 16-bit samples, at the rate you name. It does not convert the sound.

| Method | What it does |
|---|---|
| `feed(samples)` | Give the next chunk. While a phrase goes on: `final` is `false` and `text` is what is heard so far. At the end of a phrase: `final` is `true` and `text` is the phrase |
| `finish()` | The rest of the current phrase, always `final`. Then the recognizer is ready for new sound |
| `reset()` | Forget the current phrase |
| `setGrammar(phrases)` | Change the list of phrases, the current phrase is lost |
| `sampleRate()`, `grammar()` | Settings |

`text` may be empty, also in a final result: silence and unknown words give no text. The Vosk marker `[unk]` is removed.

### Grammar

With an empty grammar any speech is recognized. With a list of phrases only these are, which suits voice commands:

```cpp
LMSpeechRecognizer commands(model, 16000.0f, {"light on", "light off"});
```

`[unk]` is added to the list by itself, so foreign speech is not forced into one of your phrases. Vosk supports this only with some models, usually the small ones. Words that are not in the model's dictionary cannot be recognized.

## Errors

`LMSpeechError` derives from `std::runtime_error`.

| Text | Reason |
|---|---|
| `libvosk.so not found …` or `libvosk.dll not found …` | No library. The text lists every place that was tried |
| `vosk model directory not found: …` | No such folder |
| `vosk failed to load model from …` | The folder is not a valid model |
| `LMSpeechRecognizer needs a model`, `… needs a positive sample rate` | Bad arguments |
| `vosk failed to create a recognizer`, `vosk failed to process audio` | Vosk reported a failure |

If `setGrammar()` throws, the old recognizer and grammar stay in place.

## Threads

- Loading the library and `available()` are safe from any thread.
- One recognizer must be used by one thread at a time.
- Different recognizers may use one model from different threads.
- `feed()` does the recognition in the calling thread, so do not call it on the thread of your event loop if that must stay responsive.

## Helpers

`lmaic::speech` contains the functions the module itself uses: `buildGrammarJson`, `extractJsonString`, `cleanText`, `parseResult`. They are made for the flat answers of Vosk. For JSON in general use [LMJson](LMJson.md).

## Linux and Windows

The interface is the same, only the library file and the search differ, see above. The model path is handed to Vosk as UTF-8. Paths with non-Latin letters were not tested on Windows. Live recognition was not tested on Windows at all.
