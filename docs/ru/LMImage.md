# LMImage

[Оглавление](README.md) · [English](../en/LMImage.md)

Открывает картинку, даёт доступ к пикселям, меняет размер, отражает и сохраняет в PNG или JPEG.

**Как включить:** базовый модуль, есть всегда. Заголовок: `<LMAIC/LMImage.h>`. WebP работает, только если при сборке LMAIC нашлась libwebp.

## Пример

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

Программа напечатает `32x32 cba6f7ff`.

## API

| Имя | Что делает |
|---|---|
| `LMImage(width, height)` | прозрачная чёрная картинка |
| `LMImage(width, height, bytes)` | картинка из готовых байтов RGBA |
| `LMImage::decode(bytes)`, `LMImage::load(path)` | открывают картинку из памяти или из файла; если не вышло — `std::nullopt` |
| `width()`, `height()`, `empty()` | размер |
| `rgba()` | все байты: по 4 на пиксель (красный, зелёный, синий, альфа), строка за строкой сверху, без промежутков |
| `pixel(x, y)`, `setPixel(x, y, color)` | один пиксель в виде `0xRRGGBBAA` |
| `resized(width, height)` | копия ровно такого размера |
| `mirroredHorizontally()` | копия, отражённая слева направо |
| `encodePng()`, `encodeJpeg(quality = 90)` | байты готового файла |
| `savePng(path)`, `saveJpeg(path, quality = 90)` | записывают файл; `true`, если получилось |

Читает JPEG, PNG, GIF, BMP, TGA, PSD, PIC и PNM, а также WebP, если он включён в сборку. Пишет только PNG и JPEG.

## Что важно знать

- Всё приводится к 8 битам на канал. Из GIF берётся первый кадр, анимированный WebP не поддерживается.
- `resized` не сохраняет пропорции: нужный размер посчитайте сами.
- `resized` рассчитан на небольшие изменения. При уменьшении во много раз тонкие линии могут пропасть, потому что учитываются только ближайшие пиксели.
- В JPEG нет прозрачности. Альфа отбрасывается, и у прозрачных пикселей проявится тот цвет, который в них записан.
- Качество JPEG — от 1 до 100; `0` значит 90.
- Отметка о повороте от камеры (EXIF) не учитывается, поэтому некоторые фотографии окажутся на боку.
- `pixel` и `setPixel` проверяют только конец всей картинки. Если `x` выходит за правый край, вы незаметно попадёте в следующую строку.
- Размер картинки никак не ограничен. Маленький файл может распаковаться в большой объём памяти, так что с чужими файлами будьте осторожны.

## Ошибки

- `decode` и `load` не говорят, что случилось: нет файла, незнакомый формат и испорченная картинка одинаково дают `std::nullopt`.
- Для пустой картинки `encodePng` и `encodeJpeg` возвращают пустую строку, а `savePng` и `saveJpeg` — `false`.
- `LMImage(width, height, bytes)` бросает `std::invalid_argument`, если байтов не `width * height * 4`.
- `pixel` и `setPixel` бросают `std::out_of_range` за концом картинки.
- Сохранение пишет прямо в файл и не атомарно. Если это важно, используйте `LMFile::writeAtomic(path, picture.encodePng())`.

## Потоки

Разные картинки можно использовать в разных потоках. Одну картинку могут читать несколько потоков, пока её никто не меняет.

## Linux и Windows

Поведение одинаковое. При сборке для Windows из Linux libwebp берётся только из пакета CMake для целевой системы; без него WebP не будет.
