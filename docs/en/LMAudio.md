# LMAudio

[Contents](README.md) · [Русский](../ru/LMAudio.md)

Records from a microphone in small chunks and plays short clips with little delay. It also reads, writes and converts WAV data.

## Enable

Optional module `Audio`:

```cmake
set(LMAIC_MODULES Audio)
add_subdirectory(third_party/LMAIC)
target_link_libraries(app PRIVATE LMAIC::LMAIC)
```

Linux needs `libpulse` and `libpulse-simple` (package `libpulse-dev` on Debian and Ubuntu) and `pkg-config`. If they are missing, CMake prints a message and builds LMAIC without this module. Windows needs nothing extra. When the module is built, `LMAIC_HAS_AUDIO` is defined for your code. See [Building](Building.md).

## Example: play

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

## Example: record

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
            // This runs on the capture thread.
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

After `stop()` the capture thread is finished, so `clip` can be read without a lock.

## LMAudioClip

A clip is 16-bit signed samples. Channels are interleaved: left, right, left, right.

| Member | What it does |
|---|---|
| `sampleRate`, `channels`, `samples` | The data. Defaults: 22050 Hz, 1 channel |
| `empty()`, `durationSeconds()` | State |
| `decodeWav(bytes)`, `loadWav(path)` | Read a WAV. `std::nullopt` if there is no such file, it is not a WAV, or the format is not supported |
| `encodeWav()` | The bytes of a 16-bit PCM WAV |
| `tone(hz, length, volume, sampleRate)` | A mono sine tone with soft edges. Volume is from 0 to 1, by default 0.25 |
| `converted(sampleRate, channels)` | A copy in another format |

Supported WAV formats: PCM 8, 16, 24 and 32 bits, float 32 and 64 bits, also in the extensible form. Everything becomes 16-bit. Compressed WAV is not supported.

`converted()` always mixes to mono first: a stereo clip converted to 2 channels has the same sound in both. The resampling is a simple linear interpolation. It is fine for speech and signals, not for music production.

`lmaic::audio::rms(samples)` gives the loudness from 0 to 1. `lmaic::audio::serverAvailable(timeout)` tells whether playback is likely to work; the default `timeout` is 1 second.

## LMAudioCapture

| `Options` | Default | Meaning |
|---|---|---|
| `sampleRate`, `channels` | `16000`, `1` | Format you want to receive |
| `chunk` | 50 ms | Length of one chunk |
| `device` | empty | Empty means the default microphone, otherwise see [device names](#linux-and-windows) |
| `appName` | `"LMAIC"` | Name in the sound mixer, Linux only |

- `start(callback)` opens the device and throws `LMAudioError` if that fails. If a capture is already running, it is stopped first.
- Each chunk has exactly `sampleRate * chunk / 1000 * channels` samples. The `span` is valid only during the call.
- `stop()` waits for the capture thread, normally no longer than one chunk. The destructor calls it.
- If the device disappears later, there is no exception. The module logs a warning and tries again, first after 0.5 s, then with growing pauses up to 5 s. `running()` stays `true`.

## LMAudioPlayer

| `Options` | Default | Meaning |
|---|---|---|
| `device` | empty | Empty means the default output |
| `appName` | `"LMAIC"` | Name in the sound mixer, Linux only |
| `bufferLength` | 40 ms | Sound kept ready ahead. Less means a faster reaction and a higher risk of gaps |

| Method | What it does |
|---|---|
| `play(clip)` | Stop what is playing, clear the queue and play this clip. An empty clip is the same as `stop()` |
| `enqueue(clip)` | Play after everything else |
| `stop()` | Silence now, the queue is cleared |
| `playing()` | Whether something is playing or waiting |
| `waitIdle()` | Wait until everything has been played |
| `latency()` | Current delay to the speaker, `std::nullopt` if unknown |

`play()`, `enqueue()` and `stop()` return without waiting for the sound. The destructor cuts the sound off, so call `waitIdle()` first if you want to hear the end.

The player does not throw when sound fails. It logs one warning, drops the current clip and the queue, and `playing()` becomes `false`. The next `play()` or `enqueue()` tries to connect again.

Clips with different formats may stand in one queue. Between them the output is opened again, so there can be a short gap. For stereo and more, `samples.size()` must be a multiple of `channels`. An incomplete last frame is ignored.

## Errors

`LMAudioError` derives from `std::runtime_error`. It is thrown by `LMAudioCapture::start()` (`invalid capture options`, `capture callback is empty`, `cannot open capture: …`) and, on Linux, by the player constructor if the PulseAudio client cannot start its thread. Later problems go to the log with the tag `LMAudio`.

## Threads

- The capture callback runs on the capture thread. Keep it short, or hand the data to another thread. An exception from it is logged and the capture goes on.
- You may call `stop()` from the callback. It does not wait there: the callback runs to its end and is not called again.
- You may also call `start()` from the callback. The new callback takes over as soon as the running one returns, on the same thread, so there is always one capture. If the device cannot be opened, `start()` throws there and the capture ends.
- You may even destroy the object from its own callback. The callback runs to its end and is freed afterwards.
- `start()`, `stop()` and the destructor called from another thread wait until the running callback has returned. Do not hold a lock there which the callback needs. If the callback calls `start()` while another thread is stopping the capture, stopping wins.
- `LMAudioPlayer` methods may be called from any thread. `start()` and `stop()` of one `LMAudioCapture` must not run at the same time in different threads.

## Linux and Windows

| | Linux | Windows |
|---|---|---|
| System | PulseAudio, or PipeWire with `pipewire-pulse` | WASAPI, shared mode |
| `device` | PulseAudio source or sink name, as in `pactl list short sources` and `pactl list short sinks` | Device id, or the exact name shown by Windows |
| `serverAvailable()` | Whether the sound server answers within `timeout` | Whether there is a default output device. `timeout` is ignored |
| Default output changes | The sound server decides | The player moves to the new device when the next clip starts after a pause |
| Microphone access | — | Windows may forbid it in the privacy settings, the error text says so |

Neither `serverAvailable()` tells you whether there is a microphone.
