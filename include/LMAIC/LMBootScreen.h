// LMAIC framework
#pragma once

#include <cstddef>
#include <string>
#include <vector>

enum class LMBootState { Waiting, Ready, Off, Failed };

struct LMBootModule {
    std::string title;
    std::string detail;
    LMBootState state = LMBootState::Waiting;
    double link = 0;
};

struct LMBootFrame {
    std::vector<LMBootModule> framework;
    std::vector<LMBootModule> modules;
    double bus = 0;
    std::string label;
    std::string status;
    double time = 0;
    bool still = false;
    bool alert = false;
};

namespace LMBootScreen {

inline constexpr std::size_t kWidth = 79;
inline constexpr std::size_t kHeight = 20;
inline constexpr std::size_t kMaxModules = 12;
inline constexpr std::size_t kMaxFramework = 6;

std::string render(const LMBootFrame& frame, bool color);
std::string renderLine(const LMBootModule& module, bool color);

}
