// LMAIC framework
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class LMImage final {
public:
    static constexpr uint64_t kMaxPixels = 64 * 1024 * 1024;

    LMImage() = default;
    LMImage(uint32_t width, uint32_t height);
    LMImage(uint32_t width, uint32_t height, std::vector<uint8_t> rgba);

    static std::optional<LMImage> decode(std::string_view bytes, uint64_t maxPixels = kMaxPixels);
    static std::optional<LMImage> load(const std::filesystem::path& path, uint64_t maxPixels = kMaxPixels);

    [[nodiscard]] uint32_t width() const noexcept { return mWidth; }
    [[nodiscard]] uint32_t height() const noexcept { return mHeight; }
    [[nodiscard]] bool empty() const noexcept { return mWidth == 0 || mHeight == 0; }
    [[nodiscard]] std::span<const uint8_t> rgba() const noexcept { return mRgba; }

    [[nodiscard]] uint32_t pixel(uint32_t x, uint32_t y) const;
    void setPixel(uint32_t x, uint32_t y, uint32_t rgba);

    [[nodiscard]] LMImage mirroredHorizontally() const;
    [[nodiscard]] LMImage resized(uint32_t width, uint32_t height) const;

    [[nodiscard]] std::string encodeJpeg(int quality = 90) const;
    [[nodiscard]] std::string encodePng() const;
    bool saveJpeg(const std::filesystem::path& path, int quality = 90) const;
    bool savePng(const std::filesystem::path& path) const;

private:
    [[nodiscard]] size_t offset(uint32_t x, uint32_t y) const;

    uint32_t mWidth = 0;
    uint32_t mHeight = 0;
    std::vector<uint8_t> mRgba;
};
// LMAIC framework
