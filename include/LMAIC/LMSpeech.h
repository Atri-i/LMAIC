// LMAIC framework
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

class LMSpeechError final : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct LMSpeechResult {
    std::string text{};
    bool final = false;
};

class LMSpeechRecognizer;

class LMSpeechModel final {
public:
    static void setLibraryPath(std::filesystem::path path);
    [[nodiscard]] static bool available();
    [[nodiscard]] static std::string libraryError();
    static std::shared_ptr<LMSpeechModel> load(const std::filesystem::path& modelDir);

    ~LMSpeechModel();
    LMSpeechModel(const LMSpeechModel&) = delete;
    LMSpeechModel& operator=(const LMSpeechModel&) = delete;

private:
    explicit LMSpeechModel(void* handle) noexcept;

    void* mHandle{};

    friend class LMSpeechRecognizer;
};

class LMSpeechRecognizer final {
public:
    LMSpeechRecognizer(std::shared_ptr<LMSpeechModel> model, float sampleRate, std::vector<std::string> grammar = {});
    ~LMSpeechRecognizer();
    LMSpeechRecognizer(const LMSpeechRecognizer&) = delete;
    LMSpeechRecognizer& operator=(const LMSpeechRecognizer&) = delete;

    LMSpeechResult feed(std::span<const int16_t> samples);
    LMSpeechResult finish();
    void reset();
    void setGrammar(std::vector<std::string> grammar);

    [[nodiscard]] float sampleRate() const noexcept { return mSampleRate; }
    [[nodiscard]] const std::vector<std::string>& grammar() const noexcept { return mGrammar; }

private:
    void create();
    void destroy() noexcept;

    std::shared_ptr<LMSpeechModel> mModel{};
    float mSampleRate{};
    std::vector<std::string> mGrammar{};
    void* mRecognizer{};
};

namespace lmaic::speech {

[[nodiscard]] std::string buildGrammarJson(const std::vector<std::string>& phrases);
[[nodiscard]] std::optional<std::string> extractJsonString(std::string_view json, std::string_view key);
[[nodiscard]] std::string cleanText(std::string_view text);
[[nodiscard]] LMSpeechResult parseResult(std::string_view json, bool final);

}
// LMAIC framework
