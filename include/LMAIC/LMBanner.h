// LMAIC framework
#pragma once

#include <string>
#include <string_view>
#include <vector>

struct LMBannerField {
    std::string key;
    std::string value;
};

namespace LMBanner {

std::string_view version();
std::string_view modules();
std::vector<LMBannerField> systemFields();
std::string render(std::string_view title, const std::vector<LMBannerField>& fields, bool color);
bool colorWanted();

}
