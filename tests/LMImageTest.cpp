// LMAIC framework
#include <LMAIC/LMImage.h>

#include <filesystem>
#include <iostream>
#include <string>

namespace {

int gFailures = 0;

void expect(bool condition, std::string_view what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++gFailures;
    }
}

LMImage gradient() {
    LMImage image(4, 2);
    for (uint32_t y = 0; y < 2; ++y) {
        for (uint32_t x = 0; x < 4; ++x) {
            image.setPixel(x, y, (x * 60u) << 24 | (y * 200u) << 16 | 0x10u << 8 | 0xFFu);
        }
    }
    return image;
}

void pixelsRoundTrip() {
    LMImage image(2, 2);
    image.setPixel(1, 0, 0x11223344u);
    expect(image.pixel(1, 0) == 0x11223344u, "setPixel/pixel");
    expect(image.pixel(0, 0) == 0u, "new image is transparent black");
    expect(image.rgba().size() == 16, "rgba size");
}

void mirrorSwapsColumns() {
    auto image = gradient();
    auto mirrored = image.mirroredHorizontally();
    expect(mirrored.pixel(0, 0) == image.pixel(3, 0), "mirror left <- right");
    expect(mirrored.pixel(3, 1) == image.pixel(0, 1), "mirror right <- left");
}

void resizeKeepsCornersAndSize() {
    auto image = gradient();
    auto big = image.resized(8, 8);
    expect(big.width() == 8 && big.height() == 8, "resized size");
    expect(big.pixel(0, 0) == image.pixel(0, 0), "resize top-left corner");
    expect(big.pixel(7, 7) == image.pixel(3, 1), "resize bottom-right corner");
    auto same = image.resized(4, 2);
    expect(same.pixel(2, 1) == image.pixel(2, 1), "same size is a copy");
}

void pngIsLossless() {
    auto image = gradient();
    auto png = image.encodePng();
    expect(png.starts_with("\x89PNG"), "png signature");
    auto back = LMImage::decode(png);
    expect(back.has_value(), "png decodes");
    expect(back && back->width() == 4 && back->height() == 2, "png size");
    expect(back && back->pixel(3, 1) == image.pixel(3, 1), "png exact pixels");
}

void jpegRoundTrip() {
    LMImage image(16, 16);
    for (uint32_t y = 0; y < 16; ++y) {
        for (uint32_t x = 0; x < 16; ++x) {
            image.setPixel(x, y, 0x804020FFu);
        }
    }
    auto jpg = image.encodeJpeg(95);
    expect(jpg.starts_with("\xFF\xD8"), "jpeg signature");
    auto back = LMImage::decode(jpg);
    expect(back && back->width() == 16, "jpeg decodes");
    if (back) {
        const auto red = back->pixel(8, 8) >> 24;
        expect(red > 0x78 && red < 0x88, "jpeg colour close");
    }
}

void filesAndGarbage() {
    const auto path = std::filesystem::temp_directory_path() / "lmaic-image-test.png";
    expect(gradient().savePng(path), "savePng");
    auto loaded = LMImage::load(path);
    expect(loaded && loaded->pixel(1, 1) == gradient().pixel(1, 1), "load from file");
    std::filesystem::remove(path);
    expect(!LMImage::load(path).has_value(), "missing file -> nullopt");
    expect(!LMImage::decode("not an image").has_value(), "garbage -> nullopt");
    expect(!LMImage::decode("").has_value(), "empty -> nullopt");
    expect(LMImage().encodePng().empty(), "empty image encodes to nothing");
}

}

int main() {
    pixelsRoundTrip();
    mirrorSwapsColumns();
    resizeKeepsCornersAndSize();
    pngIsLossless();
    jpegRoundTrip();
    filesAndGarbage();

    if (gFailures == 0) {
        std::cout << "LMImage tests passed\n";
        return 0;
    }
    std::cerr << gFailures << " LMImage test(s) failed\n";
    return 1;
}
// LMAIC framework
