// LMAIC framework
#pragma once

#include <filesystem>
#include <string_view>

namespace lmaic::file {

enum class Mode { Keep, Private };

std::filesystem::path linkTarget(std::filesystem::path path);
void replaceAtomically(const std::filesystem::path& path, std::string_view bytes, Mode mode);

}
// LMAIC framework
