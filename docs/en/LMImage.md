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
| `LMImage(width, height)` | a transparent black picture; `std::length_error` if the size is impossibly large |
| `LMImage(width, height, bytes)` | a picture from ready RGBA bytes |
| `LMImage::decode(bytes, maxPixels)`, `LMImage::load(path, maxPixels)` | open a picture from memory or from a file; `std::nullopt` if it does not work. `maxPixels` may be left out |
| `LMImage::kMaxPixels` | the default limit: 64 × 1024 × 1024 pixels, for example 8192 × 8192 |
| `width()`, `height()`, `empty()` | the size |
| `rgba()` | all bytes: 4 per pixel (red, green, blue, alpha), row by row from the top, no gaps |
| `pixel(x, y)`, `setPixel(x, y, color)` | one pixel as `0xRRGGBBAA` |
| `resized(width, height)` | a copy of exactly this size |
| `mirroredHorizontally()` | a copy mirrored left to right |
| `encodePng()`, `encodeJpeg(quality = 90)` | the bytes of a file |
| `savePng(path)`, `saveJpeg(path, quality = 90)` | write a file; `true` on success |

It reads JPEG, PNG, GIF, BMP, TGA, PSD and PNM, and WebP if it is built in. It writes only PNG and JPEG.

## Behaviour to know

- Everything is converted to 8 bits per channel. Of a GIF you get the first frame; animated WebP is not supported.
- `resized` does not keep the proportions: work out the size yourself.
- `resized` is meant for small changes. If you shrink a picture many times, thin lines can disappear, because only the nearest pixels are used.
- JPEG has no transparency. The alpha is dropped, and transparent pixels show whatever colour they have.
- JPEG quality goes from 1 to 100; `0` means 90.
- The rotation mark from a camera (EXIF) in a JPEG is applied, so photos stand upright. `width()` and `height()` are those of the turned picture.
  In other formats the mark is ignored.
- A small file can unpack into a lot of memory, so the size is checked before unpacking. A picture with more than `maxPixels` pixels is not opened.
  One pixel takes 4 bytes in the result, and unpacking needs several times more for a moment. For files from strangers you can set a lower limit:
  `LMImage::decode(bytes, 4'000'000)`; for very large photos a higher one.
- A JPEG can be at most 65535 pixels wide and high.

## Errors

- `decode` and `load` do not say why they failed: a missing file, an unknown format, a broken picture, one that is too large and a lack of memory for the pixels all give `std::nullopt`.
- `encodePng` and `encodeJpeg` give an empty string for an empty picture and for one too large for the format; `savePng` and `saveJpeg` give `false`.
- `LMImage(width, height, bytes)` throws `std::invalid_argument` if the number of bytes is not `width * height * 4`.
- `LMImage(width, height)`, `LMImage(width, height, bytes)` and `resized` throw `std::length_error` if the size does not fit into memory addresses, and `std::bad_alloc` if there is not enough memory.
- `pixel` and `setPixel` throw `std::out_of_range` if `x` or `y` is outside the picture.
- `savePng` and `saveJpeg` write a temporary file next to the target and then put it in place, like [`LMFile::writeAtomic`](LMFile.md). If saving fails, the old picture stays.
- A file that you may not write to is not replaced: `savePng` and `saveJpeg` return `false`, even if you may create files in that folder.
- If the file cannot be replaced, for example because the folder is read-only or the file is mounted on its own into a container, but the file itself may be written to, the picture is written straight into it. Only then can a failure in the middle damage the old picture. A full disk is not such a case: the old picture stays.
- Devices and pipes are written to directly. This is also true for `/dev/stdout` when it is a terminal or a pipe. If it is redirected to a regular file (`program > a.png`), that file is replaced like any other: what was in it is gone, and what the program prints later goes to the old file, not to the new one. An open file that was already deleted and has no name is written to directly.

## Threads

Different pictures can be used in different threads. One picture can be read by several threads while nobody changes it.

## Linux and Windows

The behaviour is the same. When you build for Windows from Linux, libwebp is taken only from a CMake package for the target system; without it there is no WebP.
