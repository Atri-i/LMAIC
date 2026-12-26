// LMAIC framework
#include "LMAIC/LMAudio.h"

#include "LMAIC/LMFile.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>

namespace {

uint32_t readLe(std::string_view bytes, size_t offset, size_t width) noexcept {
    uint32_t value = 0;
    for (size_t i = 0; i < width; ++i) {
        value |= static_cast<uint32_t>(static_cast<unsigned char>(bytes[offset + i])) << (8 * i);
    }
    return value;
}

void writeLe(std::string& out, uint32_t value, size_t width) {
    for (size_t i = 0; i < width; ++i) {
        out.push_back(static_cast<char>((value >> (8 * i)) & 0xFF));
    }
}

int16_t clampToS16(double value) noexcept {
    if (std::isnan(value)) {
        return 0;
    }
    const double scaled = std::round(std::clamp(value, -1.0, 1.0) * 32767.0);
    return static_cast<int16_t>(scaled);
}

enum class LMWavEncoding {
    Pcm,
    Float,
};

std::optional<int16_t> decodeSample(std::string_view bytes, size_t offset, LMWavEncoding encoding, uint16_t bits) {
    if (encoding == LMWavEncoding::Float) {
        if (bits == 32) {
            const uint32_t raw = readLe(bytes, offset, 4);
            float value = 0;
            std::memcpy(&value, &raw, sizeof(value));
            return clampToS16(std::isfinite(value) ? value : 0.0);
        }
        uint64_t raw = readLe(bytes, offset, 4) | (static_cast<uint64_t>(readLe(bytes, offset + 4, 4)) << 32);
        double value = 0;
        std::memcpy(&value, &raw, sizeof(value));
        return clampToS16(std::isfinite(value) ? value : 0.0);
    }
    switch (bits) {
    case 8:
        return static_cast<int16_t>((static_cast<int>(static_cast<unsigned char>(bytes[offset])) - 128) * 256);
    case 16:
        return static_cast<int16_t>(readLe(bytes, offset, 2));
    case 24:
        return static_cast<int16_t>(static_cast<int32_t>(readLe(bytes, offset, 3) << 8) >> 16);
    case 32:
        return static_cast<int16_t>(static_cast<int32_t>(readLe(bytes, offset, 4)) >> 16);
    default:
        return std::nullopt;
    }
}

}

double LMAudioClip::durationSeconds() const noexcept {
    if (sampleRate == 0 || channels == 0) {
        return 0.0;
    }
    return static_cast<double>(samples.size() / channels) / static_cast<double>(sampleRate);
}

bool LMAudioClip::empty() const noexcept {
    return samples.empty() || sampleRate == 0 || channels == 0;
}

std::optional<LMAudioClip> LMAudioClip::decodeWav(std::string_view bytes) {
    if (bytes.size() < 12 || bytes.substr(0, 4) != "RIFF" || bytes.substr(8, 4) != "WAVE") {
        return std::nullopt;
    }
    std::optional<std::string_view> format;
    std::optional<std::string_view> data;
    size_t offset = 12;
    while (offset + 8 <= bytes.size()) {
        const auto id = bytes.substr(offset, 4);
        const size_t size = readLe(bytes, offset + 4, 4);
        const size_t body = offset + 8;
        const size_t available = std::min(size, bytes.size() - body);
        if (id == "fmt " && !format) {
            format = bytes.substr(body, available);
        } else if (id == "data" && !data) {
            data = bytes.substr(body, available);
        }
        if (format && data) {
            break;
        }
        if (size > bytes.size() - body) {
            break;
        }
        offset = body + size + (size & 1);
    }
    if (!format || !data || format->size() < 16) {
        return std::nullopt;
    }
    uint16_t tag = static_cast<uint16_t>(readLe(*format, 0, 2));
    const uint16_t channels = static_cast<uint16_t>(readLe(*format, 2, 2));
    const uint32_t sampleRate = readLe(*format, 4, 4);
    const uint16_t bits = static_cast<uint16_t>(readLe(*format, 14, 2));
    if (tag == 0xFFFE) {
        if (format->size() < 26) {
            return std::nullopt;
        }
        tag = static_cast<uint16_t>(readLe(*format, 24, 2));
    }
    LMWavEncoding encoding{};
    if (tag == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32)) {
        encoding = LMWavEncoding::Pcm;
    } else if (tag == 3 && (bits == 32 || bits == 64)) {
        encoding = LMWavEncoding::Float;
    } else {
        return std::nullopt;
    }
    if (channels == 0 || channels > 255 || sampleRate == 0) {
        return std::nullopt;
    }
    const size_t sampleBytes = bits / 8;
    const size_t frameBytes = sampleBytes * channels;
    const size_t frames = data->size() / frameBytes;

    LMAudioClip clip;
    clip.sampleRate = sampleRate;
    clip.channels = static_cast<uint8_t>(channels);
    clip.samples.reserve(frames * channels);
    for (size_t i = 0; i < frames * channels; ++i) {
        const auto sample = decodeSample(*data, i * sampleBytes, encoding, bits);
        if (!sample) {
            return std::nullopt;
        }
        clip.samples.push_back(*sample);
    }
    return clip;
}

std::optional<LMAudioClip> LMAudioClip::loadWav(const std::filesystem::path& path) {
    const auto bytes = LMFile::tryRead(path);
    return bytes ? decodeWav(*bytes) : std::nullopt;
}

LMAudioClip LMAudioClip::tone(double frequencyHz, std::chrono::milliseconds length, double volume, uint32_t sampleRate) {
    LMAudioClip clip;
    clip.sampleRate = sampleRate == 0 ? 22050 : sampleRate;
    clip.channels = 1;
    const auto count = static_cast<size_t>(std::max<int64_t>(0, length.count()) * clip.sampleRate / 1000);
    const double amplitude = std::clamp(volume, 0.0, 1.0);
    const size_t fade = std::min<size_t>(clip.sampleRate * 5 / 1000, count / 2);
    clip.samples.resize(count);
    for (size_t i = 0; i < count; ++i) {
        double envelope = 1.0;
        if (fade > 0 && i < fade) {
            envelope = static_cast<double>(i) / static_cast<double>(fade);
        } else if (fade > 0 && i >= count - fade) {
            envelope = static_cast<double>(count - 1 - i) / static_cast<double>(fade);
        }
        const double phase = 2.0 * std::numbers::pi * frequencyHz * static_cast<double>(i) / clip.sampleRate;
        clip.samples[i] = clampToS16(amplitude * envelope * std::sin(phase));
    }
    return clip;
}

LMAudioClip LMAudioClip::converted(uint32_t targetRate, uint8_t targetChannels) const {
    LMAudioClip result;
    result.sampleRate = targetRate;
    result.channels = targetChannels;
    if (empty() || targetRate == 0 || targetChannels == 0) {
        return result;
    }
    const size_t frames = samples.size() / channels;
    std::vector<float> mono(frames);
    for (size_t frame = 0; frame < frames; ++frame) {
        float sum = 0;
        for (uint8_t channel = 0; channel < channels; ++channel) {
            sum += samples[frame * channels + channel];
        }
        mono[frame] = sum / static_cast<float>(channels);
    }
    const size_t outFrames = targetRate == sampleRate ? frames
                                                      : static_cast<size_t>(static_cast<uint64_t>(frames) * targetRate / sampleRate);
    result.samples.resize(outFrames * targetChannels);
    const double step = static_cast<double>(sampleRate) / targetRate;
    for (size_t frame = 0; frame < outFrames; ++frame) {
        const double position = frame * step;
        const auto index = static_cast<size_t>(position);
        const double fraction = position - static_cast<double>(index);
        const float a = mono[std::min(index, frames - 1)];
        const float b = mono[std::min(index + 1, frames - 1)];
        const auto value = static_cast<int16_t>(std::clamp(std::lround(a + (b - a) * fraction), -32768L, 32767L));
        for (uint8_t channel = 0; channel < targetChannels; ++channel) {
            result.samples[frame * targetChannels + channel] = value;
        }
    }
    return result;
}

std::string LMAudioClip::encodeWav() const {
    const uint32_t dataBytes = static_cast<uint32_t>(samples.size() * sizeof(int16_t));
    const uint32_t blockAlign = static_cast<uint32_t>(channels) * sizeof(int16_t);
    std::string out;
    out.reserve(44 + dataBytes);
    out.append("RIFF");
    writeLe(out, 36 + dataBytes, 4);
    out.append("WAVEfmt ");
    writeLe(out, 16, 4);
    writeLe(out, 1, 2);
    writeLe(out, channels, 2);
    writeLe(out, sampleRate, 4);
    writeLe(out, sampleRate * blockAlign, 4);
    writeLe(out, blockAlign, 2);
    writeLe(out, 16, 2);
    out.append("data");
    writeLe(out, dataBytes, 4);
    for (const int16_t sample : samples) {
        writeLe(out, static_cast<uint16_t>(sample), 2);
    }
    return out;
}

namespace lmaic::audio {

float rms(std::span<const int16_t> samples) noexcept {
    if (samples.empty()) {
        return 0.0f;
    }
    double sum = 0.0;
    for (const int16_t sample : samples) {
        const double value = static_cast<double>(sample) / 32768.0;
        sum += value * value;
    }
    return static_cast<float>(std::sqrt(sum / static_cast<double>(samples.size())));
}

}
// LMAIC framework
