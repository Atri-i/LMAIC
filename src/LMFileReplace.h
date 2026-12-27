// LMAIC framework
#pragma once

#include <LMAIC/LMFile.h>

#include <filesystem>
#include <string_view>

namespace lmaic::file {

enum class Mode { Keep, Private };

class NoTemporaryFile final : public LMFileError {
public:
    using LMFileError::LMFileError;
};

std::filesystem::path linkTarget(std::filesystem::path path);
bool mayWrite(const std::filesystem::path& path);
void replaceAtomically(const std::filesystem::path& path, std::string_view bytes, Mode mode);

}
// LMAIC framework
