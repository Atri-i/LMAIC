# LMAudio

[Оглавление](README.md) · [English](../en/LMAudio.md)

Записывает звук с микрофона маленькими кусками и проигрывает короткие клипы с небольшой задержкой. Ещё читает, пишет и преобразует WAV.

## Как включить

Дополнительный модуль `Audio`:

```cmake
set(LMAIC_MODULES Audio)
add_subdirectory(third_party/LMAIC)
target_link_libraries(app PRIVATE LMAIC::LMAIC)
```

На Linux нужны `libpulse` и `libpulse-simple` (в Debian и Ubuntu — пакет `libpulse-dev`) и `pkg-config`. Если их нет, CMake напишет об этом и соберёт LMAIC без модуля. На Windows ничего дополнительно не нужно. Когда модуль собран, в вашем коде определён макрос `LMAIC_HAS_AUDIO`. Подробнее — в разделе [Сборка](Building.md).

## Пример: проиграть

```cpp
#include <LMAIC/LMAudio.h>

#include <chrono>
#include <iostream>

using namespace std::chrono_literals;

int main() {
    if (!lmaic::audio::serverAvailable()) {
        std::cerr << "no sound here\n";
        return 0;
    }
    LMAudioPlayer player;
    player.enqueue(LMAudioClip::tone(660, 120ms, 0.1));
    player.enqueue(LMAudioClip::tone(880, 120ms, 0.1));
    player.waitIdle();
}
```

## Пример: записать

```cpp
#include <LMAIC/LMAudio.h>
#include <LMAIC/LMFile.h>

#include <chrono>
#include <iostream>
#include <span>
#include <thread>

using namespace std::chrono_literals;

int main() {
    LMAudioClip clip{.sampleRate = 16000, .channels = 1};
    try {
        LMAudioCapture capture({.sampleRate = 16000, .channels = 1, .chunk = 50ms});
        capture.start([&](std::span<const int16_t> chunk) {
            // Это выполняется в потоке записи.
            clip.samples.insert(clip.samples.end(), chunk.begin(), chunk.end());
        });
        std::this_thread::sleep_for(2s);
        capture.stop();
    } catch (const LMAudioError& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    LMFile::write("voice.wav", clip.encodeWav());
    std::cout << clip.durationSeconds() << " s, loudness " << lmaic::audio::rms(clip.samples) << '\n';
}
```

После `stop()` поток записи завершён, поэтому `clip` можно читать без блокировки.

## LMAudioClip

Клип — это 16-битные отсчёты со знаком. Каналы чередуются: левый, правый, левый, правый.

| Член | Что делает |
|---|---|
| `sampleRate`, `channels`, `samples` | Сами данные. По умолчанию 22050 Гц, 1 канал |
| `empty()`, `durationSeconds()` | Состояние |
| `decodeWav(bytes)`, `loadWav(path)` | Прочитать WAV. `std::nullopt`, если файла нет, это не WAV или формат не поддерживается |
| `encodeWav()` | Байты WAV в формате PCM 16 бит |
| `tone(hz, length, volume, sampleRate)` | Синусоидальный тон в одном канале с плавными краями. Громкость от 0 до 1, по умолчанию 0.25 |
| `converted(sampleRate, channels)` | Копия в другом формате |

Читаются WAV с PCM 8, 16, 24 и 32 бита, с числами float 32 и 64 бита, в том числе в расширенном виде. Всё приводится к 16 битам. Сжатый WAV не поддерживается.

`converted()` всегда сначала сводит звук в моно: если преобразовать стереоклип в 2 канала, в обоих будет одно и то же. Частота меняется простой линейной интерполяцией. Для речи и сигналов этого хватает, для работы с музыкой — нет.

`lmaic::audio::rms(samples)` возвращает громкость от 0 до 1. `lmaic::audio::serverAvailable(timeout)` говорит, есть ли смысл пробовать проигрывание; по умолчанию `timeout` — 1 секунда.

## LMAudioCapture

| `Options` | По умолчанию | Смысл |
|---|---|---|
| `sampleRate`, `channels` | `16000`, `1` | В каком формате вы хотите получать звук |
| `chunk` | 50 мс | Длина одного куска |
| `device` | пусто | Пусто — микрофон по умолчанию, иначе см. [имена устройств](#linux-и-windows) |
| `appName` | `"LMAIC"` | Имя в микшере, только на Linux |

- `start(callback)` открывает устройство, при неудаче бросает `LMAudioError`. Если запись уже идёт, она сначала останавливается.
- В каждом куске ровно `sampleRate * chunk / 1000 * channels` отсчётов. `span` действителен только во время вызова.
- `stop()` ждёт поток записи, обычно не дольше одного куска. Деструктор вызывает его сам.
- Если устройство пропало уже во время записи, исключения не будет. Модуль пишет предупреждение в лог и пробует снова: через 0,5 с, потом с растущими паузами до 5 с. `running()` всё это время возвращает `true`.

## LMAudioPlayer

| `Options` | По умолчанию | Смысл |
|---|---|---|
| `device` | пусто | Пусто — вывод по умолчанию |
| `appName` | `"LMAIC"` | Имя в микшере, только на Linux |
| `bufferLength` | 40 мс | Сколько звука готовится заранее. Меньше — быстрее реакция, но выше риск заиканий |

| Метод | Что делает |
|---|---|
| `play(clip)` | Оборвать то, что играет, очистить очередь и проиграть этот клип. Пустой клип — то же, что `stop()` |
| `enqueue(clip)` | Проиграть после всего остального |
| `stop()` | Тишина сейчас же, очередь очищается |
| `playing()` | Играет ли что-нибудь или ждёт очереди |
| `waitIdle()` | Дождаться, пока всё доиграет |
| `latency()` | Текущая задержка до динамика, `std::nullopt`, если неизвестна |

`play()`, `enqueue()` и `stop()` не ждут звука. Деструктор обрывает звук, поэтому, если конец важен, сначала вызовите `waitIdle()`.

При неполадках со звуком проигрыватель не бросает исключений. Он пишет в лог одно предупреждение, выбрасывает текущий клип и очередь, а `playing()` становится `false`. Следующий `play()` или `enqueue()` попробует подключиться снова.

В одной очереди могут стоять клипы разных форматов. Между ними вывод открывается заново, так что возможна короткая пауза. Для стерео и большего числа каналов `samples.size()` должен делиться на `channels`. Неполный последний кадр на Windows отбрасывается, а на Linux из-за него проигрыватель может выбросить клип вместе с очередью.

## Ошибки

`LMAudioError` — наследник `std::runtime_error`. Его бросает `LMAudioCapture::start()` (`invalid capture options`, `capture callback is empty`, `cannot open capture: …`), а на Linux ещё и конструктор проигрывателя, если клиент PulseAudio не смог запустить свой поток. Дальнейшие неполадки пишутся в лог с меткой `LMAudio`.

## Потоки

- Обработчик записи выполняется в потоке записи. Он должен быть коротким, тяжёлую работу передавайте другому потоку. Исключение из него пишется в лог, и запись продолжается.
- `stop()` можно вызвать из обработчика, но тогда он не ждёт завершения потока. Пока этот обработчик не вернулся, не уничтожайте объект и не вызывайте `start()` снова. Проще останавливать запись из другого потока.
- Методы `LMAudioPlayer` можно вызывать из любого потока. `start()` и `stop()` одного `LMAudioCapture` нельзя вызывать одновременно из разных потоков.

## Linux и Windows

| | Linux | Windows |
|---|---|---|
| Система | PulseAudio или PipeWire с `pipewire-pulse` | WASAPI, общий режим |
| `device` | Имя источника или вывода PulseAudio, как в `pactl list short sources` и `pactl list short sinks` | Идентификатор устройства или точное имя, которое показывает Windows |
| `serverAvailable()` | Отвечает ли звуковой сервер за время `timeout` | Есть ли вывод по умолчанию. `timeout` не учитывается |
| Сменился вывод по умолчанию | Решает звуковой сервер | Проигрыватель перейдёт на новое устройство, когда после паузы начнётся следующий клип |
| Доступ к микрофону | — | Windows может запретить его в настройках конфиденциальности, текст ошибки об этом скажет |

Есть ли микрофон, `serverAvailable()` не проверяет ни там, ни там.
