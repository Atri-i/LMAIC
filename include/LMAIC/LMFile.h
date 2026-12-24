// LMAIC framework
#pragma once

#include <LMAIC/LMException.h>

#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

class LMFileError : public LMException {
public:
    using LMException::LMException;
};

namespace LMFile {

std::string read(const std::filesystem::path& path);
std::optional<std::string> tryRead(const std::filesystem::path& path);
void write(const std::filesystem::path& path, std::string_view bytes);
void writeAtomic(const std::filesystem::path& path, std::string_view bytes);
void append(const std::filesystem::path& path, std::string_view bytes);

std::string toUtf8(const std::filesystem::path& path);
std::filesystem::path fromUtf8(std::string_view text);

std::string toBase64(std::string_view bytes);
std::optional<std::string> fromBase64(std::string_view text);

}
