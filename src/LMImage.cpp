// LMAIC framework
#include "LMAIC/LMImage.h"

#include "LMAIC/LMFile.h"
#include "LMFileReplace.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>

namespace {

thread_local uint64_t gUnpackLimit = UINT64_MAX;

void* unpackMemory(void* old, size_t size) {
    return size > gUnpackLimit ? nullptr : std::realloc(old, size);
}

}

#define STBI_MALLOC(size) unpackMemory(nullptr, size)
#define STBI_REALLOC(old, size) unpackMemory(old, size)
#define STBI_FREE(old) std::free(old)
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
#include <limits>
#include <memory>
#include <new>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace {

void appendBytes(void* context, void* data, int size) {
    static_cast<std::string*>(context)->append(static_cast<const char*>(data), static_cast<size_t>(size));
}

bool writeFile(const std::filesystem::path& path, const std::string& bytes) {
    if (bytes.empty()) {
        return false;
    }
    try {
        std::error_code error;
        const auto status = std::filesystem::status(path, error);
        const bool regular = std::filesystem::is_regular_file(status);
        if (std::filesystem::exists(status) && (!regular || !std::filesystem::exists(lmaic::file::linkTarget(path), error))) {
            LMFile::write(path, bytes);
            return true;
        }
        if (!lmaic::file::mayWrite(path)) {
            return false;
        }
        try {
            LMFile::writeAtomic(path, bytes);
        } catch (const lmaic::file::NotReplaceable&) {
            LMFile::write(path, bytes);
        }
        return true;
    } catch (const LMFileError&) {
        return false;
    }
}

size_t bytesOf(uint32_t width, uint32_t height) {
    const uint64_t pixels = static_cast<uint64_t>(width) * height;
    if (pixels > std::numeric_limits<size_t>::max() / 4) {
        throw std::length_error("LMImage: the picture is too large");
    }
    return static_cast<size_t>(pixels) * 4;
}

struct Pixels {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> rgba;
};

bool fits(int64_t width, int64_t height, uint64_t maxPixels) {
    return width > 0 && height > 0 && static_cast<uint64_t>(width) <= maxPixels / static_cast<uint64_t>(height);
}

#ifdef LMAIC_HAS_WEBP
std::optional<Pixels> decodeWebp(std::string_view bytes, uint64_t maxPixels) {
    int width = 0;
    int height = 0;
    auto* data = reinterpret_cast<const uint8_t*>(bytes.data());
    if (!WebPGetInfo(data, bytes.size(), &width, &height) || !fits(width, height, maxPixels)) {
        return std::nullopt;
    }
    Pixels out{static_cast<uint32_t>(width), static_cast<uint32_t>(height), {}};
    out.rgba.resize(bytesOf(out.width, out.height));
    if (!WebPDecodeRGBAInto(data, bytes.size(), out.rgba.data(), out.rgba.size(), width * 4)) {
        return std::nullopt;
    }
    return out;
}
#endif

int exifOrientation(std::string_view tiff) {
    const bool little = tiff.starts_with(std::string_view("II*\0", 4));
    if (!little && !tiff.starts_with(std::string_view("MM\0*", 4))) {
        return 1;
    }
    auto number = [&](size_t at, size_t size) {
        size_t value = 0;
        for (size_t i = 0; i < size; ++i) {
            value = value << 8 | static_cast<uint8_t>(tiff[at + (little ? size - 1 - i : i)]);
        }
        return value;
    };
    if (tiff.size() < 8) {
        return 1;
    }
    const size_t directory = number(4, 4);
    if (directory > tiff.size() || tiff.size() - directory < 2) {
        return 1;
    }
    const size_t count = std::min(number(directory, 2), (tiff.size() - directory - 2) / 12);
    for (size_t i = 0; i < count; ++i) {
        const size_t entry = directory + 2 + i * 12;
        if (number(entry, 2) == 0x0112) {
            const size_t value = number(entry + 8, 2);
            const bool valid = number(entry + 2, 2) == 3 && number(entry + 4, 4) == 1 && value >= 1 && value <= 8;
            return valid ? static_cast<int>(value) : 1;
        }
    }
    return 1;
}

int jpegOrientation(std::string_view bytes) {
    using namespace std::string_view_literals;
    if (!bytes.starts_with("\xFF\xD8"sv)) {
        return 1;
    }
    bytes.remove_prefix(2);
    while (true) {
        const size_t marker = bytes.find_first_not_of('\xFF', std::min(bytes.find('\xFF'), bytes.size()));
        if (marker == std::string_view::npos || bytes.size() - marker < 3) {
            return 1;
        }
        const auto kind = static_cast<uint8_t>(bytes[marker]);
        const size_t length = static_cast<size_t>(static_cast<uint8_t>(bytes[marker + 1])) << 8 | static_cast<uint8_t>(bytes[marker + 2]);
        bytes.remove_prefix(marker + 1);
        if (kind == 0xDA || kind == 0xD9 || length < 2 || length > bytes.size()) {
            return 1;
        }
        const auto segment = bytes.substr(2, length - 2);
        if (kind == 0xE1 && segment.starts_with("Exif\0\0"sv)) {
            return exifOrientation(segment.substr(6));
        }
        bytes.remove_prefix(length);
    }
}

Pixels oriented(const uint8_t* pixels, uint32_t width, uint32_t height, int orientation) {
    const bool swapped = orientation >= 5;
    const bool flipX = orientation == 2 || orientation == 3 || orientation == 7 || orientation == 8;
    const bool flipY = orientation == 3 || orientation == 4 || orientation == 6 || orientation == 7;
    Pixels out{swapped ? height : width, swapped ? width : height, {}};
    const size_t size = bytesOf(width, height);
    if (orientation == 1) {
        out.rgba.assign(pixels, pixels + size);
        return out;
    }
    out.rgba.resize(size);
    auto* to = out.rgba.data();
    for (uint32_t y = 0; y < out.height; ++y) {
        for (uint32_t x = 0; x < out.width; ++x, to += 4) {
            const uint32_t column = swapped ? y : x;
            const uint32_t row = swapped ? x : y;
            const size_t from = static_cast<size_t>(flipY ? height - 1 - row : row) * width + (flipX ? width - 1 - column : column);
            std::copy_n(pixels + from * 4, 4, to);
        }
    }
    return out;
}

std::optional<Pixels> decodeStb(std::string_view bytes, uint64_t maxPixels) {
    const auto* data = reinterpret_cast<const stbi_uc*>(bytes.data());
    const auto size = static_cast<int>(bytes.size());
    int width = 0;
    int height = 0;
    int channels = 0;
    if (!stbi_info_from_memory(data, size, &width, &height, &channels) ||
        !fits(width, std::abs(static_cast<int64_t>(height)), maxPixels)) {
        return std::nullopt;
    }
    const auto columns = static_cast<uint64_t>(width);
    const auto rows = static_cast<uint64_t>(std::abs(static_cast<int64_t>(height)));
    const uint64_t picture = bytes.starts_with("\xFF\xD8") ? (columns + 32) * (rows + 32) * 4 : columns * rows * 16 + (columns + rows) * 8;
    gUnpackLimit = picture + static_cast<uint64_t>(bytes.size()) * 2 + 65536;
    const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels(
        stbi_load_from_memory(data, size, &width, &height, &channels, 4), &stbi_image_free);
    gUnpackLimit = UINT64_MAX;
    if (!pixels) {
        return std::nullopt;
    }
    return oriented(pixels.get(), static_cast<uint32_t>(width), static_cast<uint32_t>(height), jpegOrientation(bytes));
}

std::optional<Pixels> decodePixels(std::string_view bytes, uint64_t maxPixels) {
#ifdef LMAIC_HAS_WEBP
    if (bytes.size() >= 12 && bytes.substr(0, 4) == "RIFF" && bytes.substr(8, 4) == "WEBP") {
        return decodeWebp(bytes, maxPixels);
    }
#endif
    return decodeStb(bytes, maxPixels);
}

}

LMImage::LMImage(uint32_t width, uint32_t height)
    : mWidth(width), mHeight(height), mRgba(bytesOf(width, height), 0) {}

LMImage::LMImage(uint32_t width, uint32_t height, std::vector<uint8_t> rgba)
    : mWidth(width), mHeight(height), mRgba(std::move(rgba)) {
    if (mRgba.size() != bytesOf(width, height)) {
        throw std::invalid_argument("LMImage: rgba size does not match width * height * 4");
    }
}

std::optional<LMImage> LMImage::decode(std::string_view bytes, uint64_t maxPixels) {
    if (bytes.empty() || bytes.size() > static_cast<size_t>(std::numeric_limits<int>::max())) {
        return std::nullopt;
    }
    try {
        if (auto pixels = decodePixels(bytes, maxPixels)) {
            return LMImage(pixels->width, pixels->height, std::move(pixels->rgba));
        }
    } catch (const std::bad_alloc&) {
    } catch (const std::length_error&) {
    }
    return std::nullopt;
}

std::optional<LMImage> LMImage::load(const std::filesystem::path& path, uint64_t maxPixels) {
    const auto bytes = LMFile::tryRead(path);
    return bytes ? decode(*bytes, maxPixels) : std::nullopt;
}

uint32_t LMImage::pixel(uint32_t x, uint32_t y) const {
    const auto* p = &mRgba[offset(x, y)];
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

void LMImage::setPixel(uint32_t x, uint32_t y, uint32_t rgba) {
    auto* p = &mRgba[offset(x, y)];
    p[0] = static_cast<uint8_t>(rgba >> 24);
    p[1] = static_cast<uint8_t>(rgba >> 16);
    p[2] = static_cast<uint8_t>(rgba >> 8);
    p[3] = static_cast<uint8_t>(rgba);
}

size_t LMImage::offset(uint32_t x, uint32_t y) const {
    if (x >= mWidth || y >= mHeight) {
        throw std::out_of_range("LMImage: pixel outside the picture");
    }
    return (static_cast<size_t>(y) * mWidth + x) * 4;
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
    const double ratioX = width > 1 ? double(mWidth - 1) / double(width - 1) : 0.0;
    const double ratioY = height > 1 ? double(mHeight - 1) / double(height - 1) : 0.0;
    for (uint32_t j = 0; j < height; ++j) {
        const double fy = ratioY * double(j);
        const auto y0 = std::min(static_cast<uint32_t>(fy), mHeight - 1);
        const auto y1 = std::min(y0 + 1, mHeight - 1);
        const auto wy = static_cast<float>(fy - double(y0));
        for (uint32_t i = 0; i < width; ++i) {
            const double fx = ratioX * double(i);
            const auto x0 = std::min(static_cast<uint32_t>(fx), mWidth - 1);
            const auto x1 = std::min(x0 + 1, mWidth - 1);
            const auto wx = static_cast<float>(fx - double(x0));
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
    if (!empty() && mWidth <= 65535 && mHeight <= 65535) {
        stbi_write_jpg_to_func(appendBytes, &out, int(mWidth), int(mHeight), 4, mRgba.data(), quality);
    }
    return out;
}

std::string LMImage::encodePng() const {
    std::string out;
    if (!empty() && (static_cast<uint64_t>(mWidth) * 4 + 1) <= static_cast<uint64_t>(std::numeric_limits<int>::max()) / mHeight) {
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
