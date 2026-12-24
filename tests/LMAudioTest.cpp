// LMAIC framework
#include <LMAIC/LMAudio.h>

#include "LMTestPlatform.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

int gFailures = 0;

void expect(bool condition, std::string_view what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++gFailures;
    }
}

double msSince(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

void putLe(std::string& out, uint32_t value, size_t width) {
    for (size_t i = 0; i < width; ++i) {
        out.push_back(static_cast<char>((value >> (8 * i)) & 0xFF));
    }
}

std::string makeWav(uint16_t tag, uint16_t channels, uint32_t rate, uint16_t bits, const std::string& data,
                    bool extensible = false) {
    std::string fmt;
    putLe(fmt, extensible ? 0xFFFE : tag, 2);
    putLe(fmt, channels, 2);
    putLe(fmt, rate, 4);
    putLe(fmt, rate * channels * bits / 8, 4);
    putLe(fmt, channels * bits / 8, 2);
    putLe(fmt, bits, 2);
    if (extensible) {
        putLe(fmt, 22, 2);
        putLe(fmt, bits, 2);
        putLe(fmt, 0, 4);
        putLe(fmt, tag, 2);
        fmt.append(14, '\0');
    }
    std::string out = "RIFF";
    putLe(out, static_cast<uint32_t>(4 + 8 + fmt.size() + 8 + 8 + data.size()), 4);
    out += "WAVE";
    out += "LIST";
    putLe(out, 0, 4);
    out += "fmt ";
    putLe(out, static_cast<uint32_t>(fmt.size()), 4);
    out += fmt;
    out += "data";
    putLe(out, static_cast<uint32_t>(data.size()), 4);
    out += data;
    return out;
}

void wavRoundTrip() {
    LMAudioClip clip{.sampleRate = 16000, .channels = 1, .samples = {0, 1, -1, 32767, -32768, 1234, -4321}};
    const auto bytes = clip.encodeWav();
    expect(bytes.size() == 44 + clip.samples.size() * 2, "encodeWav size");
    const auto back = LMAudioClip::decodeWav(bytes);
    expect(back.has_value(), "decode own wav");
    if (back) {
        expect(back->sampleRate == 16000 && back->channels == 1, "round trip format");
        expect(back->samples == clip.samples, "round trip samples");
    }

    LMAudioClip stereo{.sampleRate = 44100, .channels = 2, .samples = {100, -100, 200, -200, 300, -300}};
    const auto stereoBack = LMAudioClip::decodeWav(stereo.encodeWav());
    expect(stereoBack && stereoBack->channels == 2 && stereoBack->samples == stereo.samples, "stereo round trip");
    expect(std::abs(stereo.durationSeconds() - 3.0 / 44100.0) < 1e-9, "stereo duration counts frames");

    const auto path = std::filesystem::temp_directory_path() / ("lmaudio-test-" + std::to_string(lmtest::processId()) + ".wav");
    {
        std::ofstream file(path, std::ios::binary);
        file << stereo.encodeWav();
    }
    const auto loaded = LMAudioClip::loadWav(path);
    expect(loaded && loaded->samples == stereo.samples, "loadWav reads file");
    std::filesystem::remove(path);
    expect(!LMAudioClip::loadWav(path).has_value(), "loadWav missing file -> nullopt");
}

void wavOtherFormats() {
    const auto u8 = LMAudioClip::decodeWav(makeWav(1, 1, 8000, 8, std::string("\x00\x80\xff", 3)));
    expect(u8 && u8->samples == std::vector<int16_t>{-32768, 0, 32512}, "8-bit unsigned -> s16");
    expect(u8 && u8->sampleRate == 8000, "8-bit rate");

    std::string floats;
    for (const float value : {0.0f, 0.5f, -1.0f, 2.0f}) {
        uint32_t raw = 0;
        static_assert(sizeof(raw) == sizeof(value));
        std::memcpy(&raw, &value, sizeof(raw));
        putLe(floats, raw, 4);
    }
    const auto f32 = LMAudioClip::decodeWav(makeWav(3, 1, 24000, 32, floats));
    expect(f32 && f32->samples == std::vector<int16_t>{0, 16384, -32767, 32767}, "float32 -> s16 with clamp");
    const auto f32ext = LMAudioClip::decodeWav(makeWav(3, 1, 24000, 32, floats, true));
    expect(f32ext && f32ext->samples == f32->samples, "WAVE_FORMAT_EXTENSIBLE float");

    const auto s24 = LMAudioClip::decodeWav(makeWav(1, 1, 48000, 24, std::string("\xff\xff\x7f\x00\x00\x80\x00\x01\x00", 9)));
    expect(s24 && s24->samples == std::vector<int16_t>{32767, -32768, 1}, "24-bit -> s16");

    const auto s32 = LMAudioClip::decodeWav(makeWav(1, 2, 48000, 32, std::string("\x00\x00\x00\x40\x00\x00\x00\xc0", 8)));
    expect(s32 && s32->channels == 2 && s32->samples == std::vector<int16_t>{16384, -16384}, "32-bit stereo -> s16");

    const auto partial = LMAudioClip::decodeWav(makeWav(1, 2, 8000, 16, std::string("\x01\x00\x02\x00\x03", 5)));
    expect(partial && partial->samples == std::vector<int16_t>{1, 2}, "incomplete last frame dropped");
}

void wavGarbage() {
    expect(!LMAudioClip::decodeWav("").has_value(), "empty -> nullopt");
    expect(!LMAudioClip::decodeWav("hello, this is not a wav file").has_value(), "text -> nullopt");
    expect(!LMAudioClip::decodeWav(std::string("RIFF\x04\x00\x00\x00WAVE", 12)).has_value(), "no chunks -> nullopt");
    expect(!LMAudioClip::decodeWav(makeWav(1, 1, 8000, 12, "ab")).has_value(), "12-bit -> nullopt");
    expect(!LMAudioClip::decodeWav(makeWav(2, 1, 8000, 4, "ab")).has_value(), "ADPCM -> nullopt");
    expect(!LMAudioClip::decodeWav(makeWav(1, 0, 8000, 16, "ab")).has_value(), "0 channels -> nullopt");
    auto truncated = LMAudioClip{.samples = {1, 2, 3}}.encodeWav().substr(0, 30);
    expect(!LMAudioClip::decodeWav(truncated).has_value(), "truncated header -> nullopt");
    std::string noise(1000, '\0');
    for (size_t i = 0; i < noise.size(); ++i) {
        noise[i] = static_cast<char>((i * 7919u) & 0xFF);
    }
    noise.replace(0, 12, "RIFF\x00\x00\x00\x00WAVE");
    expect(!LMAudioClip::decodeWav(noise).has_value(), "RIFF with junk chunks -> nullopt");
}

void toneShape() {
    const auto clip = LMAudioClip::tone(440.0, milliseconds(100), 0.25, 22050);
    expect(clip.samples.size() == 2205, "tone length in samples");
    expect(std::abs(clip.durationSeconds() - 0.1) < 1e-6, "tone duration");
    expect(clip.channels == 1 && clip.sampleRate == 22050, "tone format");
    int peak = 0;
    for (const int16_t sample : clip.samples) {
        peak = std::max(peak, std::abs(static_cast<int>(sample)));
    }
    expect(peak <= static_cast<int>(0.25 * 32767) + 1, "tone does not exceed volume");
    expect(peak > static_cast<int>(0.24 * 32767), "tone reaches volume");
    expect(std::abs(clip.samples.front()) < 50 && std::abs(clip.samples.back()) < 50, "tone fades in and out");
    const auto loud = LMAudioClip::tone(1000.0, milliseconds(20), 5.0, 16000);
    expect(loud.samples.size() == 320, "tone at 16 kHz length");
    expect(std::ranges::all_of(loud.samples, [](int16_t s) { return s >= -32767; }), "tone volume clamped");
    expect(LMAudioClip::tone(440.0, milliseconds(0)).empty(), "zero-length tone is empty");
}

void rmsValues() {
    expect(lmaic::audio::rms({}) == 0.0f, "rms empty");
    const std::vector<int16_t> half(100, 16384);
    expect(std::abs(lmaic::audio::rms(half) - 0.5f) < 1e-4f, "rms of constant 0.5");
    const auto sine = LMAudioClip::tone(500.0, milliseconds(200), 0.5, 22050);
    expect(std::abs(lmaic::audio::rms(sine.samples) - 0.5f / std::sqrt(2.0f)) < 0.01f, "rms of sine");
    const std::vector<int16_t> full(10, -32768);
    expect(std::abs(lmaic::audio::rms(full) - 1.0f) < 1e-6f, "rms full scale = 1");
}

void captureLive() {
    LMAudioCapture capture;
    std::mutex mutex;
    std::vector<size_t> sizes;
    std::vector<double> times;
    const auto start = Clock::now();
    try {
        capture.start([&](std::span<const int16_t> chunk) {
            std::lock_guard lock(mutex);
            sizes.push_back(chunk.size());
            times.push_back(msSince(start));
        });
    } catch (const LMAudioError& e) {
        std::cout << "capture: skipped, cannot open source (" << e.what() << ")\n";
        return;
    }
    expect(capture.running(), "capture running after start");
    std::this_thread::sleep_for(milliseconds(320));
    const auto stopStart = Clock::now();
    capture.stop();
    const double stopMs = msSince(stopStart);
    capture.stop();
    expect(!capture.running(), "capture stopped");

    std::lock_guard lock(mutex);
    expect(sizes.size() >= 4, "capture delivered >= 4 chunks in 320 ms");
    expect(std::ranges::all_of(sizes, [](size_t s) { return s == 800; }), "capture chunks are 800 samples (50 ms)");
    double maxGap = 0;
    for (size_t i = 1; i < times.size(); ++i) {
        maxGap = std::max(maxGap, times[i] - times[i - 1]);
    }
    if (!times.empty()) {
        const double average = times.size() > 1 ? (times.back() - times.front()) / static_cast<double>(times.size() - 1) : 0;
        std::cout << "capture: " << sizes.size() << " chunks, first after " << times.front() << " ms, avg interval "
                  << average << " ms, max gap " << maxGap << " ms, stop took " << stopMs << " ms\n";
        expect(times.front() < 200, "first chunk within 200 ms");
        expect(sizes.size() < 2 || (average > 35 && average < 70), "chunk interval about 50 ms");
    }
    expect(stopMs < 150, "capture stop is quick");
}

void playerLive() {
    LMAudioPlayer player;
    const double volume = 0.03;

    auto start = Clock::now();
    player.play(LMAudioClip::tone(880.0, milliseconds(30), volume));
    player.waitIdle();
    std::cout << "player: cold start + 30 ms clip finished after " << msSince(start) << " ms\n";

    start = Clock::now();
    player.play(LMAudioClip::tone(440.0, milliseconds(150), volume));
    const double warmPlayMs = msSince(start);
    expect(player.playing(), "playing after play()");
    std::this_thread::sleep_for(milliseconds(50));
    if (const auto latency = player.latency()) {
        std::cout << "player: stream latency reported by server " << static_cast<double>(latency->count()) / 1000.0
                  << " ms\n";
    }
    const auto secondStart = Clock::now();
    player.play(LMAudioClip::tone(660.0, milliseconds(150), volume));
    const double interruptPlayMs = msSince(secondStart);
    player.waitIdle();
    const double interruptedTotal = msSince(start);
    std::cout << "player: play() to first write done (warm) " << warmPlayMs << " ms, interrupting play() "
              << interruptPlayMs << " ms; 50 ms + interrupting 150 ms clip finished after " << interruptedTotal
              << " ms (uninterrupted would be >= 300)\n";
    expect(warmPlayMs < 30, "warm play() returns within 30 ms");
    expect(interruptedTotal >= 190 && interruptedTotal < 290, "play() interrupts the current clip");
    expect(!player.playing(), "idle after waitIdle");

    start = Clock::now();
    player.enqueue(LMAudioClip::tone(523.0, milliseconds(60), volume));
    player.enqueue(LMAudioClip::tone(659.0, milliseconds(60), volume));
    player.waitIdle();
    const double queuedTotal = msSince(start);
    std::cout << "player: two queued 60 ms clips finished after " << queuedTotal << " ms\n";
    expect(queuedTotal >= 115 && queuedTotal < 260, "enqueue plays clips one after another");

    start = Clock::now();
    player.enqueue(LMAudioClip::tone(523.0, milliseconds(60), volume, 22050));
    player.enqueue(LMAudioClip::tone(784.0, milliseconds(60), volume, 16000));
    player.waitIdle();
    const double switchTotal = msSince(start);
    std::cout << "player: 22050 Hz + 16000 Hz queued clips finished after " << switchTotal << " ms\n";
    expect(switchTotal >= 115 && switchTotal < 400, "queue across sample rates reopens stream");

    start = Clock::now();
    player.play(LMAudioClip::tone(440.0, milliseconds(60), volume, 22050));
    const double reopenPlayMs = msSince(start);
    player.waitIdle();
    std::cout << "player: play() with format change " << reopenPlayMs << " ms, finished after " << msSince(start)
              << " ms\n";

    player.play(LMAudioClip::tone(330.0, milliseconds(150), volume));
    std::this_thread::sleep_for(milliseconds(20));
    start = Clock::now();
    player.stop();
    expect(!player.playing(), "stop() makes playing() false at once");
    player.waitIdle();
    expect(msSince(start) < 10, "waitIdle after stop() returns at once");
    player.stop();

    player.enqueue(LMAudioClip{});
    expect(!player.playing(), "empty clip is ignored");
}

}

void testConverted() {
    using namespace std::chrono_literals;
    const auto tone = LMAudioClip::tone(440, 1000ms, 0.5, 22050);
    const auto mono16 = tone.converted(16000);
    expect(mono16.sampleRate == 16000 && mono16.channels == 1, "converted format");
    expect(mono16.samples.size() == 16000, "converted length");
    expect(std::abs(lmaic::audio::rms(mono16.samples) - lmaic::audio::rms(tone.samples)) < 0.02f, "converted keeps level");
    LMAudioClip stereo{.sampleRate = 8000, .channels = 2, .samples = {1000, 3000, -2000, -4000}};
    const auto down = stereo.converted(8000);
    expect(down.samples.size() == 2 && down.samples[0] == 2000 && down.samples[1] == -3000, "stereo to mono averages");
    const auto up = down.converted(8000, 2);
    expect(up.samples.size() == 4 && up.samples[2] == -3000 && up.samples[3] == -3000, "mono to stereo");
    expect(LMAudioClip{}.converted(16000).empty(), "empty stays empty");
}

int main() {
    testConverted();
    wavRoundTrip();
    wavOtherFormats();
    wavGarbage();
    toneShape();
    rmsValues();

    if (lmaic::audio::serverAvailable()) {
        captureLive();
        playerLive();
    } else {
        std::cout << "LMAudio: no PulseAudio/PipeWire server, live capture/playback checks skipped\n";
    }

    if (gFailures == 0) {
        std::cout << "LMAudio tests passed\n";
        return 0;
    }
    std::cerr << gFailures << " LMAudio test(s) failed\n";
    return 1;
}
// LMAIC framework
