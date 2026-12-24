// LMAIC framework
#include "LMAIC/LMImage.h"

#include "LMAIC/LMFile.h"

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#include "stb/stb_image.h"

#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb/stb_image_write.h"

#ifdef LMAIC_HAS_WEBP
#include <webp/decode.h>
#endif

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace {

void appendBytes(void* context, void* data, int size) {
    static_cast<std::string*>(context)->append(static_cast<const char*>(data), static_cast<size_t>(size));
}

bool writeFile(const std::filesystem::path& path, const std::string& bytes) {
    if (bytes.empty()) {
        return false;
    }
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(file);
}

#ifdef LMAIC_HAS_WEBP
std::optional<LMImage> decodeWebp(std::string_view bytes) {
    int width = 0;
    int height = 0;
    auto* data = reinterpret_cast<const uint8_t*>(bytes.data());
    uint8_t* pixels = WebPDecodeRGBA(data, bytes.size(), &width, &height);
    if (!pixels) {
        return std::nullopt;
    }
    std::vector<uint8_t> rgba(pixels, pixels + static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
    WebPFree(pixels);
    return LMImage(static_cast<uint32_t>(width), static_cast<uint32_t>(height), std::move(rgba));
}
#endif

}

LMImage::LMImage(uint32_t width, uint32_t height)
    : mWidth(width), mHeight(height), mRgba(static_cast<size_t>(width) * height * 4, 0) {}

LMImage::LMImage(uint32_t width, uint32_t height, std::vector<uint8_t> rgba)
    : mWidth(width), mHeight(height), mRgba(std::move(rgba)) {
    if (mRgba.size() != static_cast<size_t>(width) * height * 4) {
        throw std::invalid_argument("LMImage: rgba size does not match width * height * 4");
    }
}

std::optional<LMImage> LMImage::decode(std::string_view bytes) {
    if (bytes.empty()) {
        return std::nullopt;
    }
#ifdef LMAIC_HAS_WEBP
    if (bytes.size() >= 12 && bytes.substr(0, 4) == "RIFF" && bytes.substr(8, 4) == "WEBP") {
        return decodeWebp(bytes);
    }
#endif
    int width = 0;
    int height = 0;
    int channels = 0;
    auto* pixels = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(bytes.data()), static_cast<int>(bytes.size()),
                                         &width, &height, &channels, 4);
    if (!pixels) {
        return std::nullopt;
    }
    std::vector<uint8_t> rgba(pixels, pixels + static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
    stbi_image_free(pixels);
    return LMImage(static_cast<uint32_t>(width), static_cast<uint32_t>(height), std::move(rgba));
}

std::optional<LMImage> LMImage::load(const std::filesystem::path& path) {
    const auto bytes = LMFile::tryRead(path);
    return bytes ? decode(*bytes) : std::nullopt;
}

uint32_t LMImage::pixel(uint32_t x, uint32_t y) const {
    const auto* p = &mRgba.at((static_cast<size_t>(y) * mWidth + x) * 4);
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

void LMImage::setPixel(uint32_t x, uint32_t y, uint32_t rgba) {
    auto* p = &mRgba.at((static_cast<size_t>(y) * mWidth + x) * 4);
    p[0] = static_cast<uint8_t>(rgba >> 24);
    p[1] = static_cast<uint8_t>(rgba >> 16);
    p[2] = static_cast<uint8_t>(rgba >> 8);
    p[3] = static_cast<uint8_t>(rgba);
}

LMImage LMImage::mirroredHorizontally() const {
    LMImage out(mWidth, mHeight);
    for (uint32_t y = 0; y < mHeight; ++y) {
        for (uint32_t x = 0; x < mWidth; ++x) {
            std::copy_n(&mRgba[(static_cast<size_t>(y) * mWidth + x) * 4], 4,
                        &out.mRgba[(static_cast<size_t>(y) * mWidth + (mWidth - 1 - x)) * 4]);
        }
    }
    return out;
}

LMImage LMImage::resized(uint32_t width, uint32_t height) const {
    if (width == mWidth && height == mHeight) {
        return *this;
    }
    LMImage out(width, height);
    if (empty() || width == 0 || height == 0) {
        return out;
    }
    const float ratioX = width > 1 ? float(mWidth - 1) / float(width - 1) : 0.f;
    const float ratioY = height > 1 ? float(mHeight - 1) / float(height - 1) : 0.f;
    for (uint32_t j = 0; j < height; ++j) {
        const float fy = ratioY * float(j);
        const auto y0 = static_cast<uint32_t>(fy);
        const auto y1 = std::min(y0 + 1, mHeight - 1);
        const float wy = fy - float(y0);
        for (uint32_t i = 0; i < width; ++i) {
            const float fx = ratioX * float(i);
            const auto x0 = static_cast<uint32_t>(fx);
            const auto x1 = std::min(x0 + 1, mWidth - 1);
            const float wx = fx - float(x0);
            for (int c = 0; c < 4; ++c) {
                auto at = [&](uint32_t x, uint32_t y) { return float(mRgba[(static_cast<size_t>(y) * mWidth + x) * 4 + c]); };
                const float top = at(x0, y0) * (1 - wx) + at(x1, y0) * wx;
                const float bottom = at(x0, y1) * (1 - wx) + at(x1, y1) * wx;
                out.mRgba[(static_cast<size_t>(j) * width + i) * 4 + c] =
                    static_cast<uint8_t>(std::lround(std::clamp(top * (1 - wy) + bottom * wy, 0.f, 255.f)));
            }
        }
    }
    return out;
}

std::string LMImage::encodeJpeg(int quality) const {
    std::string out;
    if (!empty()) {
        stbi_write_jpg_to_func(appendBytes, &out, int(mWidth), int(mHeight), 4, mRgba.data(), quality);
    }
    return out;
}

std::string LMImage::encodePng() const {
    std::string out;
    if (!empty()) {
        stbi_write_png_to_func(appendBytes, &out, int(mWidth), int(mHeight), 4, mRgba.data(), int(mWidth) * 4);
    }
    return out;
}

bool LMImage::saveJpeg(const std::filesystem::path& path, int quality) const {
    return writeFile(path, encodeJpeg(quality));
}

bool LMImage::savePng(const std::filesystem::path& path) const {
    return writeFile(path, encodePng());
}
// LMAIC framework
