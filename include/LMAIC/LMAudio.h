// LMAIC framework
#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

class LMAudioError final : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct LMAudioClip {
    uint32_t sampleRate = 22050;
    uint8_t channels = 1;
    std::vector<int16_t> samples{};

    [[nodiscard]] double durationSeconds() const noexcept;
    [[nodiscard]] bool empty() const noexcept;

    static std::optional<LMAudioClip> decodeWav(std::string_view bytes);
    static std::optional<LMAudioClip> loadWav(const std::filesystem::path& path);
    static LMAudioClip tone(double frequencyHz, std::chrono::milliseconds length, double volume = 0.25,
                            uint32_t sampleRate = 22050);
    [[nodiscard]] std::string encodeWav() const;
    [[nodiscard]] LMAudioClip converted(uint32_t sampleRate, uint8_t channels = 1) const;
};

namespace lmaic::audio {

[[nodiscard]] float rms(std::span<const int16_t> samples) noexcept;
[[nodiscard]] bool serverAvailable(std::chrono::milliseconds timeout = std::chrono::milliseconds(1000));

}

class LMAudioCapture final {
public:
    struct Options {
        uint32_t sampleRate = 16000;
        uint8_t channels = 1;
        std::chrono::milliseconds chunk{50};
        std::string device{};
        std::string appName{"LMAIC"};
    };

    LMAudioCapture();
    explicit LMAudioCapture(Options options);
    ~LMAudioCapture();

    LMAudioCapture(const LMAudioCapture&) = delete;
    LMAudioCapture& operator=(const LMAudioCapture&) = delete;

    void start(std::function<void(std::span<const int16_t>)> onChunk);
    void stop();
    [[nodiscard]] bool running() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> mImpl;
};

class LMAudioPlayer final {
public:
    struct Options {
        std::string device{};
        std::string appName{"LMAIC"};
        std::chrono::milliseconds bufferLength{40};
    };

    LMAudioPlayer();
    explicit LMAudioPlayer(Options options);
    ~LMAudioPlayer();

    LMAudioPlayer(const LMAudioPlayer&) = delete;
    LMAudioPlayer& operator=(const LMAudioPlayer&) = delete;

    void play(LMAudioClip clip);
    void enqueue(LMAudioClip clip);
    void stop();
    [[nodiscard]] bool playing() const noexcept;
    void waitIdle();
    [[nodiscard]] std::optional<std::chrono::microseconds> latency() const;

private:
    struct Impl;
    std::unique_ptr<Impl> mImpl;
};
// LMAIC framework
