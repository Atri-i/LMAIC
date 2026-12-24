# LMImage

[Contents](README.md) · [Русский](../ru/LMImage.md)

Opens a picture, gives access to its pixels, resizes and mirrors it, and saves it as PNG or JPEG.

**Enable:** base module, always there. Header: `<LMAIC/LMImage.h>`. WebP works only if libwebp was found when LMAIC was built.

## Example

```cpp
#include <LMAIC/LMImage.h>

#include <filesystem>
#include <iostream>

int main() {
    LMImage picture(64, 64);
    for (uint32_t y = 0; y < picture.height(); ++y) {
        for (uint32_t x = 0; x < picture.width(); ++x) picture.setPixel(x, y, 0xCBA6F7FF);
    }

    const auto path = std::filesystem::temp_directory_path() / "luna.png";
    if (!picture.resized(32, 32).savePng(path)) {
        std::cerr << "cannot save the picture\n";
        return 1;
    }
    if (const auto loaded = LMImage::load(path)) {
        std::cout << loaded->width() << 'x' << loaded->height() << ' ' << std::hex << loaded->pixel(0, 0) << '\n';
    }
    std::filesystem::remove(path);
}
```

It prints `32x32 cba6f7ff`.

## API

| Name | What it does |
|---|---|
| `LMImage(width, height)` | a transparent black picture |
| `LMImage(width, height, bytes)` | a picture from ready RGBA bytes |
| `LMImage::decode(bytes)`, `LMImage::load(path)` | open a picture from memory or from a file; `std::nullopt` if it does not work |
| `width()`, `height()`, `empty()` | the size |
| `rgba()` | all bytes: 4 per pixel (red, green, blue, alpha), row by row from the top, no gaps |
| `pixel(x, y)`, `setPixel(x, y, color)` | one pixel as `0xRRGGBBAA` |
| `resized(width, height)` | a copy of exactly this size |
| `mirroredHorizontally()` | a copy mirrored left to right |
| `encodePng()`, `encodeJpeg(quality = 90)` | the bytes of a file |
| `savePng(path)`, `saveJpeg(path, quality = 90)` | write a file; `true` on success |

It reads JPEG, PNG, GIF, BMP, TGA, PSD, PIC and PNM, and WebP if it is built in. It writes only PNG and JPEG.

## Behaviour to know

- Everything is converted to 8 bits per channel. Of a GIF you get the first frame; animated WebP is not supported.
- `resized` does not keep the proportions: work out the size yourself.
- `resized` is meant for small changes. If you shrink a picture many times, thin lines can disappear, because only the nearest pixels are used.
- JPEG has no transparency. The alpha is dropped, and transparent pixels show whatever colour they have.
- JPEG quality goes from 1 to 100; `0` means 90.
- The rotation mark from a camera (EXIF) is ignored, so some photos will lie on their side.
- `pixel` and `setPixel` check only the end of the whole picture. An `x` beyond the right edge silently touches the next row.
- The size of a picture is not limited for you. A small file can unpack into a lot of memory, so be careful with files from strangers.

## Errors

- `decode` and `load` do not say why they failed: a missing file, an unknown format and a broken picture all give `std::nullopt`.
- `encodePng` and `encodeJpeg` give an empty string for an empty picture; `savePng` and `saveJpeg` give `false`.
- `LMImage(width, height, bytes)` throws `std::invalid_argument` if the number of bytes is not `width * height * 4`.
- `pixel` and `setPixel` throw `std::out_of_range` past the end of the picture.
- Saving writes straight into the file and is not atomic. If that matters, use `LMFile::writeAtomic(path, picture.encodePng())`.

## Threads

Different pictures can be used in different threads. One picture can be read by several threads while nobody changes it.

## Linux and Windows

The behaviour is the same. When you build for Windows from Linux, libwebp is taken only from a CMake package for the target system; without it there is no WebP.
