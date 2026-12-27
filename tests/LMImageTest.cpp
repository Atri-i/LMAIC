// LMAIC framework
#include <LMAIC/LMFile.h>
#include <LMAIC/LMImage.h>

#ifdef __linux__
#include <fcntl.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#endif

#include <algorithm>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <limits>
#include <new>
#include <stdexcept>
#include <string>
#include <thread>

#ifdef __linux__
namespace {

int refuseTemporary = 0;
int refuseRename = 0;

}

extern "C" int mkostemp(char* name, int flags) {
    if (refuseTemporary != 0) {
        errno = refuseTemporary;
        return -1;
    }
    const int fd = ::mkstemp(name);
    if (fd >= 0 && (flags & O_CLOEXEC) != 0) ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    return fd;
}

extern "C" int rename(const char* from, const char* to) noexcept {
    if (refuseRename != 0) {
        errno = refuseRename;
        return -1;
    }
    return ::renameat(AT_FDCWD, from, AT_FDCWD, to);
}
#endif

namespace {

std::size_t gLargestAllocation = std::numeric_limits<std::size_t>::max();

}

void* operator new(std::size_t size) {
    if (size <= gLargestAllocation) {
        if (void* memory = std::malloc(size ? size : 1)) return memory;
    }
    throw std::bad_alloc();
}

void operator delete(void* memory) noexcept { std::free(memory); }

void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }

namespace {

using namespace std::string_literals;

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

template <typename Action>
bool outOfRange(Action action) {
    try {
        action();
    } catch (const std::out_of_range&) {
        return true;
    }
    return false;
}

void pixelChecksBothSides() {
    auto image = gradient();
    expect(outOfRange([&] { (void)image.pixel(4, 0); }), "pixel right of the picture throws");
    expect(outOfRange([&] { (void)image.pixel(0, 2); }), "pixel below the picture throws");
    expect(outOfRange([&] { image.setPixel(4, 0, 1); }), "setPixel right of the picture throws");
    expect(outOfRange([&] { image.setPixel(0, 2, 1); }), "setPixel below the picture throws");
    expect(outOfRange([] { (void)LMImage().pixel(0, 0); }), "pixel of an empty picture throws");
    expect(image.pixel(0, 1) == gradient().pixel(0, 1), "a refused setPixel changes nothing");
}

std::string number(uint32_t value, int size, bool little) {
    std::string out;
    for (int i = 0; i < size; ++i) out += static_cast<char>(value >> 8 * (little ? i : size - 1 - i));
    return out;
}

std::string tgaHeader(uint32_t width, uint32_t height, char type) {
    return "\0\0"s + type + std::string(9, '\0') + number(width, 2, true) + number(height, 2, true) + "\x08\x20"s;
}

std::string greyTga(uint32_t width, uint32_t height) {
    std::string out = tgaHeader(width, height, 11);
    for (uint64_t left = uint64_t{width} * height; left > 0;) {
        const auto run = std::min<uint64_t>(left, 128);
        out += static_cast<char>(0x7F + run);
        out += '\x55';
        left -= run;
    }
    return out;
}

void sizeIsLimited() {
    expect(!LMImage::decode(greyTga(9000, 9000)), "81 megapixels are refused by default");
    expect(!LMImage::decode(tgaHeader(60000, 60000, 2)), "huge declared size is refused");
    const auto png = gradient().encodePng();
    expect(!LMImage::decode(png, 7), "own limit refuses");
    expect(LMImage::decode(png, 8).has_value(), "own limit is inclusive");
    expect(!LMImage::decode(png, 0), "limit 0 refuses everything");
    const auto grey = LMImage::decode(greyTga(300, 200));
    expect(grey && grey->width() == 300 && grey->pixel(299, 199) == 0x555555FFu, "compressed tga decodes");
    if constexpr (sizeof(std::size_t) > 4) {
        const auto wrapped = static_cast<std::size_t>((uint64_t{1} << 32) + png.size());
        expect(!LMImage::decode(std::string_view(png.data(), wrapped)), "more than 2 GB of input is refused");
    }
}

void hiddenPixelsAreRefused() {
    using namespace std::string_literals;
    for (const auto& size : {"\0\0\0\1\0\0\0\1"s, "\0\0\0\1\0\0\x27\x10"s, "\0\0\x27\x10\0\0\0\1"s}) {
        auto png = LMImage(2048, 2048).encodePng();
        png.replace(16, 8, size);
        expect(!LMImage::decode(png), "png that unpacks into more than its size says is refused");
    }
    expect(LMImage::decode(LMImage(1, 5000).encodePng()).has_value(), "tall thin png decodes");
    expect(LMImage::decode(LMImage(5000, 1).encodeJpeg()).has_value(), "wide thin jpeg decodes");
}

void lackOfMemoryIsNullopt() {
    const auto png = LMImage(200, 200).encodePng();
    const auto jpg = LMImage(200, 200).encodeJpeg();
    for (const auto& file : {png, jpg}) {
        bool threw = false;
        bool decoded = false;
        gLargestAllocation = 100000;
        try {
            decoded = LMImage::decode(file).has_value();
        } catch (const std::bad_alloc&) {
            threw = true;
        }
        gLargestAllocation = std::numeric_limits<std::size_t>::max();
        expect(!threw && !decoded, "lack of memory gives nullopt");
    }
}

std::string bmpHeader(uint32_t width, uint32_t height) {
    return "BM"s + number(54 + 16, 4, true) + number(0, 4, true) + number(54, 4, true) + number(40, 4, true) + number(width, 4, true) +
           number(height, 4, true) + number(1, 2, true) + number(24, 2, true) + std::string(24, '\0');
}

void topDownBmp() {
    const auto rows = "\x01\x02\x03\x04\x05\x06\0\0\x07\x08\x09\x0A\x0B\x0C\0\0"s;
    const auto down = LMImage::decode(bmpHeader(2, static_cast<uint32_t>(-2)) + rows);
    expect(down && down->height() == 2 && down->pixel(0, 0) == 0x030201FFu, "bmp stored from the top");
    const auto up = LMImage::decode(bmpHeader(2, 2) + rows);
    expect(up && up->pixel(0, 1) == 0x030201FFu, "bmp stored from the bottom");
}

void damagedFilesAreSafe() {
    const auto deep = LMImage::decode("P5 2 2 65535\n\x10\x20\x30\x40\x50\x60\x70\x80"s);
    expect(deep && deep->pixel(0, 0) == 0x101010FFu && deep->pixel(1, 1) == 0x707070FFu, "16-bit pgm keeps the high byte");
    expect(!LMImage::decode("P6 64 64 65535\n\x10\x20"s), "cut 16-bit ppm is refused");
    const auto table = '\0' + std::string(16, '\xFF') + std::string(255 * 16, '\1');
    expect(!LMImage::decode("\xFF\xD8\xFF\xC4"s + number(static_cast<uint32_t>(table.size() + 2), 2, false) + table), "oversized huffman table is refused");
}

std::string fromHex(std::string_view text) {
    std::string out;
    for (std::size_t i = 0; i + 1 < text.size(); i += 2) out += static_cast<char>(std::stoi(std::string(text.substr(i, 2)), nullptr, 16));
    return out;
}

void progressiveJpegIsWhole() {
    const auto image = LMImage::decode(fromHex(
        "ffd8ffdb0043000302020302020303030304030304050805050404050a070706080c0a0c0c0b0a0b0b0d0e12100d0e110e0b0b101610111314151515"
        "0c0f171816141812141514ffc2000b080008001001011100ffc4001500010100000000000000000000000000000001ffda00080101000000018fffc4"
        "001510010100000000000000000000000000000007ffda000801010001050286218fffc400171000030100000000000000000000000000000583c2ff"
        "da0008010100063f02771d8ee3b3ffc40014100100000000000000000000000000000010ffda0008010100013f212eff00ffda0008010100000010ff"
        "00ffc40014100100000000000000000000000000000010ffda0008010100013f100cff00ffd9"));
    expect(image && image->width() == 16 && image->height() == 8, "progressive jpeg decodes");
    if (!image) return;
    for (uint32_t x = 0; x < 16; ++x) {
        const auto grey = image->pixel(x, 7) >> 24;
        expect(x % 8 < 4 ? grey < 20 : grey > 235, "progressive jpeg keeps its last blocks: " + std::to_string(x) + " " + std::to_string(grey));
    }
}

void pnmUsesItsMaximum() {
    const auto greys = [](const std::string& file) {
        const auto image = LMImage::decode(file);
        std::string out;
        for (uint32_t x = 0; image && x < image->width(); ++x) out += std::to_string(image->pixel(x, 0) >> 24) + " ";
        return out;
    };
    expect(greys("P5 2 1 1\n\0\1"s) == "0 255 ", "pgm of zeros and ones");
    expect(greys("P2 3 1 15\n0 3 15\n") == "0 51 255 ", "text pgm up to 15");
    expect(greys("P2 2 1 15\n15 99\n") == "255 255 ", "too large values are white");
    expect(greys("P5 3 1 1023\n\0\0\1\xFF\3\xFF"s) == "0 127 255 ", "pgm up to 1023");
    expect(greys("P5 2 1 255\n\x7F\xFF"s) == "127 255 ", "usual pgm");
}

std::string exif(uint32_t orientation, bool little, uint32_t type = 3, uint32_t entries = 2, uint32_t offset = 8) {
    const auto entry = [&](uint32_t tag, uint32_t value) {
        return number(tag, 2, little) + number(type, 2, little) + number(1, 4, little) + number(value, 2, little) + number(0, 2, little);
    };
    return (little ? "II*\0"s : "MM\0*"s) + number(offset, 4, little) + number(entries, 2, little) + entry(0x0100, 77) +
           entry(0x0112, orientation) + number(0, 4, little);
}

std::string withExif(const std::string& jpg, const std::string& tiff) {
    return jpg.substr(0, 2) + "\xFF\xE1"s + number(static_cast<uint32_t>(tiff.size() + 8), 2, false) + "Exif\0\0"s + tiff + jpg.substr(2);
}

std::string corners(const std::optional<LMImage>& image) {
    if (!image || image->empty()) return "none";
    std::string out = std::to_string(image->width()) + "x" + std::to_string(image->height()) + " ";
    const auto right = image->width() - 1;
    const auto bottom = image->height() - 1;
    for (const auto pixel : {image->pixel(0, 0), image->pixel(right, 0), image->pixel(0, bottom), image->pixel(right, bottom)}) {
        const bool red = (pixel >> 24) > 128;
        const bool green = ((pixel >> 16) & 0xFF) > 128;
        out += red ? (green ? 'Y' : 'R') : (green ? 'G' : 'B');
    }
    return out;
}

void cameraRotation() {
    LMImage image(32, 16);
    for (uint32_t y = 0; y < 16; ++y) {
        for (uint32_t x = 0; x < 32; ++x) {
            const bool right = x >= 16;
            const bool bottom = y >= 8;
            image.setPixel(x, y, bottom ? (right ? 0xFFFF00FFu : 0x0000FFFFu) : (right ? 0x00FF00FFu : 0xFF0000FFu));
        }
    }
    const auto jpg = image.encodeJpeg(95);
    const std::string expected[] = {"32x16 RGBY", "32x16 GRYB", "32x16 YBGR", "32x16 BYRG",
                                    "16x32 RBGY", "16x32 BRYG", "16x32 YGBR", "16x32 GYRB"};
    expect(corners(LMImage::decode(jpg)) == expected[0], "jpeg without exif");
    for (uint32_t orientation = 1; orientation <= 8; ++orientation) {
        for (const bool little : {true, false}) {
            const auto got = corners(LMImage::decode(withExif(jpg, exif(orientation, little))));
            expect(got == expected[orientation - 1], "exif orientation " + std::to_string(orientation) + ": " + got);
        }
    }
    const auto plain = [&](const std::string& tiff) { return corners(LMImage::decode(withExif(jpg, tiff))) == expected[0]; };
    expect(plain(exif(0, true)) && plain(exif(9, false)), "unknown orientation is ignored");
    expect(plain(exif(6, true, 2)), "orientation of a wrong type is ignored");
    expect(plain(exif(6, true, 3, 2, 0xFFFFFFFFu)) && plain(exif(6, false, 3, 2, 34)), "wrong directory offset is ignored");
    expect(plain(exif(6, true, 3, 1)), "orientation outside the directory is ignored");
    expect(corners(LMImage::decode(withExif(jpg, exif(6, true, 3, 65535)))) == expected[5], "too large entry count is survived");
    const auto whole = exif(6, true);
    for (std::size_t size = 0; size < 34; ++size) expect(plain(whole.substr(0, size)), "cut exif is ignored");
}

void hugeSides() {
    LMImage wide(16777220, 1);
    wide.setPixel(16777219, 0, 0x11223344u);
    expect(wide.resized(2, 1).pixel(1, 0) == 0x11223344u, "very wide picture keeps its last pixel");
    LMImage tall(1, 16777220);
    tall.setPixel(0, 16777219, 0x11223344u);
    expect(tall.resized(1, 2).pixel(0, 1) == 0x11223344u, "very tall picture keeps its last pixel");
    const auto refused = [](auto&& create) {
        try {
            create();
        } catch (const std::length_error&) {
            return true;
        }
        return false;
    };
    constexpr uint32_t half = 0x80000000u;
    expect(refused([] { LMImage image(half, half); }), "size that overflows is refused");
    expect(refused([] { LMImage image(half, half, {}); }), "overflowing size does not match empty bytes");
    expect(refused([] { static_cast<void>(LMImage(1, 1).resized(half, half)); }), "resize to an overflowing size is refused");
}

int filesIn(const std::filesystem::path& directory) {
    return static_cast<int>(std::distance(std::filesystem::directory_iterator(directory), std::filesystem::directory_iterator()));
}

void savingKeepsTheOldPicture() {
    const auto directory = std::filesystem::temp_directory_path() / "lmaic-image-save";
    std::filesystem::remove_all(directory);
    std::filesystem::create_directory(directory);
    const auto path = directory / "a.png";
    expect(gradient().savePng(path) && LMImage(3, 3).savePng(path) && LMImage::load(path)->width() == 3, "a saved picture replaces the old one");
    expect(gradient().saveJpeg(path) && LMImage::load(path)->width() == 4 && filesIn(directory) == 1, "no temporary files are left");
    expect(!LMImage().savePng(path) && LMImage::load(path)->width() == 4, "an empty picture does not touch the file");
    expect(!gradient().savePng(directory) && filesIn(directory) == 1, "a folder is not a file");
    expect(!gradient().savePng(directory / "missing" / "a.png"), "a missing folder");
#ifdef __linux__
    std::filesystem::permissions(path, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write);
    std::filesystem::create_symlink("a.png", directory / "link.png");
    expect(LMImage(5, 5).savePng(directory / "link.png") && std::filesystem::is_symlink(directory / "link.png") && LMImage::load(path)->width() == 5, "a link stays a link");
    expect(std::filesystem::status(path).permissions() == (std::filesystem::perms::owner_read | std::filesystem::perms::owner_write), "the permissions stay");
    rlimit old{};
    getrlimit(RLIMIT_FSIZE, &old);
    const auto handler = std::signal(SIGXFSZ, SIG_IGN);
    const rlimit tiny{20, old.rlim_max};
    setrlimit(RLIMIT_FSIZE, &tiny);
    const bool saved = gradient().savePng(path) || gradient().saveJpeg(path);
    setrlimit(RLIMIT_FSIZE, &old);
    std::signal(SIGXFSZ, handler);
    expect(!saved && LMImage::load(path) && LMImage::load(path)->width() == 5 && filesIn(directory) == 2, "a failure in the middle keeps the old picture");
    const auto pipe = directory / "pipe";
    expect(mkfifo(pipe.c_str(), 0600) == 0, "mkfifo");
    std::string received;
    std::thread reader([&] { received = LMFile::read(pipe); });
    expect(LMImage(2, 2).savePng(pipe), "saving into a pipe");
    reader.join();
    expect(received == LMImage(2, 2).encodePng() && std::filesystem::is_fifo(pipe), "a pipe is written to, not replaced");
#endif
    std::filesystem::remove_all(directory);
}

void savingRespectsPermissions() {
    using std::filesystem::perms;
#ifdef __linux__
    if (::geteuid() == 0) {
        std::cout << "LMImage: the permission tests are skipped, root may write everywhere\n";
        return;
    }
#endif
    const auto directory = std::filesystem::temp_directory_path() / "lmaic-image-permissions";
    std::filesystem::remove_all(directory);
    std::filesystem::create_directory(directory);
    const auto path = directory / "a.png";
    expect(LMImage(3, 3).savePng(path), "a picture to protect");
    const auto old = LMFile::read(path);
    const auto kept = [&] { return LMFile::read(path) == old && filesIn(directory) == 1; };

    std::filesystem::permissions(path, perms::owner_read);
    expect(!gradient().savePng(path) && !gradient().saveJpeg(path) && kept(), "a read-only file is not replaced");
#ifdef __linux__
    std::filesystem::permissions(directory, perms::owner_read | perms::owner_exec);
    expect(!gradient().savePng(path) && kept(), "a read-only file in a read-only folder");
    std::filesystem::permissions(directory, perms::owner_all);
    std::filesystem::permissions(path, perms::owner_read | perms::owner_write);

    struct stat before {};
    struct stat after {};
    ::stat(path.c_str(), &before);
    std::filesystem::permissions(directory, perms::owner_read | perms::owner_exec);
    expect(gradient().savePng(path) && LMFile::read(path) == gradient().encodePng(), "no temporary file: the picture is written directly");
    expect(LMImage(2, 2).savePng(path) && LMFile::read(path) == LMImage(2, 2).encodePng(), "a shorter picture leaves no old bytes behind");
    ::stat(path.c_str(), &after);
    expect(before.st_ino == after.st_ino && filesIn(directory) == 1, "the file itself was written");
    expect(!gradient().savePng(directory / "new.png") && filesIn(directory) == 1, "a new file in a read-only folder");
    std::filesystem::permissions(directory, perms::owner_all);
#endif
    std::filesystem::permissions(path, perms::owner_all);
    std::filesystem::remove_all(directory);
}

#ifdef __linux__
void longNamesAreSaved() {
    const auto path = std::filesystem::temp_directory_path() / (std::string(250, 'a') + ".png");
    expect(gradient().savePng(path) && LMFile::read(path) == gradient().encodePng(), "no room in the name for a temporary file");
    std::filesystem::remove(path);
}

void redirectedOutputIsReplaced() {
    const auto directory = std::filesystem::temp_directory_path() / "lmaic-image-output";
    std::filesystem::remove_all(directory);
    std::filesystem::create_directory(directory);
    const auto path = directory / "out.png";
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
    expect(fd >= 0 && gradient().savePng("/dev/fd/" + std::to_string(fd)), "saving into redirected output");
    struct stat opened {};
    struct stat named {};
    ::fstat(fd, &opened);
    ::stat(path.c_str(), &named);
    expect(opened.st_ino != named.st_ino && opened.st_size == 0, "the open file is replaced, not written to");
    expect(LMFile::read(path) == gradient().encodePng() && filesIn(directory) == 1, "the new file has the picture");
    ::close(fd);
    std::filesystem::remove_all(directory);
}

void deletedFileIsWrittenDirectly() {
    const auto directory = std::filesystem::temp_directory_path() / "lmaic-image-deleted";
    std::filesystem::remove_all(directory);
    std::filesystem::create_directory(directory);
    const auto path = directory / "out.png";
    const int fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    std::filesystem::remove(path);
    const auto open = "/dev/fd/" + std::to_string(fd);
    expect(fd >= 0 && gradient().savePng(open) && LMFile::read(open) == gradient().encodePng(), "an open file without a name gets the picture");
    expect(filesIn(directory) == 0, "a file without a name does not come back under another one");
    ::close(fd);
    std::filesystem::remove_all(directory);
}

void refusedReplacement() {
    const auto directory = std::filesystem::temp_directory_path() / "lmaic-image-refused";
    std::filesystem::remove_all(directory);
    std::filesystem::create_directory(directory);
    const auto path = directory / "a.png";
    expect(LMImage(3, 3).savePng(path), "a picture to keep");
    const auto old = LMFile::read(path);
    for (const int code : {ENOSPC, EDQUOT}) {
        refuseTemporary = code;
        expect(!gradient().savePng(path) && !gradient().saveJpeg(path) && LMFile::read(path) == old, "no room for a temporary file keeps the old picture");
    }
    refuseTemporary = 0;
    refuseRename = ENOSPC;
    expect(!gradient().savePng(path) && LMFile::read(path) == old && filesIn(directory) == 1, "no room for the new name keeps the old picture");
    for (const int code : {EBUSY, EPERM, EACCES}) {
        refuseRename = code;
        expect(LMImage(3, 3).savePng(path) && gradient().savePng(path) && LMFile::read(path) == gradient().encodePng(), "a file that cannot be replaced is written directly");
        bool thrown = false;
        try {
            LMFile::writeAtomic(path, old);
        } catch (const LMFileError&) {
            thrown = true;
        }
        expect(thrown && LMFile::read(path) == gradient().encodePng() && filesIn(directory) == 1, "writeAtomic itself never writes directly");
    }
    refuseRename = 0;
    std::filesystem::remove_all(directory);
}

void fullDiskIsNoticed() {
    expect(!LMImage(2, 2).savePng("/dev/full") && !LMImage(2, 2).saveJpeg("/dev/full"), "full disk is not a success");
    expect(std::filesystem::is_character_file("/dev/full"), "a device is never replaced");
}
#endif

void jpegSizeLimit() {
    expect(LMImage(65536, 1).encodeJpeg().empty(), "too wide for jpeg");
    expect(!LMImage(65535, 1).encodeJpeg().empty(), "widest jpeg");
}

}

int main() {
    pixelsRoundTrip();
    pixelChecksBothSides();
    sizeIsLimited();
    hiddenPixelsAreRefused();
    lackOfMemoryIsNullopt();
    topDownBmp();
    damagedFilesAreSafe();
    progressiveJpegIsWhole();
    pnmUsesItsMaximum();
    cameraRotation();
    savingKeepsTheOldPicture();
    savingRespectsPermissions();
#ifdef __linux__
    longNamesAreSaved();
    redirectedOutputIsReplaced();
    deletedFileIsWrittenDirectly();
    refusedReplacement();
    fullDiskIsNoticed();
#endif
    jpegSizeLimit();
    hugeSides();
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
