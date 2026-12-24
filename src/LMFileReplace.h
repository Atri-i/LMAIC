// LMAIC framework
#pragma once

#include <filesystem>
#include <string_view>

namespace lmaic::file {

enum class Mode { Keep, Private };

void replaceAtomically(const std::filesystem::path& path, std::string_view bytes, Mode mode);

}
// LMAIC framework
