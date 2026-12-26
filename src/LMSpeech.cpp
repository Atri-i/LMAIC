// LMAIC framework
#include "LMAIC/LMSpeech.h"

#include "LMAIC/LMFile.h"
#include "LMPlatform.h"

#include <climits>
#include <mutex>
#include <system_error>

namespace {

#ifdef _WIN32
constexpr const char* kLibraryName = "libvosk.dll";
#else
constexpr const char* kLibraryName = "libvosk.so";
#endif

struct VoskApi {
    void* library{};
    void* (*modelNew)(const char*){};
    void (*modelFree)(void*){};
    void* (*recognizerNew)(void*, float){};
    void* (*recognizerNewGrm)(void*, float, const char*){};
    void (*recognizerSetGrm)(void*, const char*){};
    int (*acceptWaveformS)(void*, const short*, int){};
    const char* (*result)(void*){};
    const char* (*partialResult)(void*){};
    const char* (*finalResult)(void*){};
    void (*reset)(void*){};
    void (*recognizerFree)(void*){};
    void (*setLogLevel)(int){};
};

struct LibraryState {
    std::mutex mutex{};
    std::vector<std::filesystem::path> extraPaths{};
    bool attempted = false;
    bool loaded = false;
    std::string error{};
    VoskApi api{};
};

LibraryState& state() {
    static LibraryState instance;
    return instance;
}

template <typename Function>
bool resolve(void* library, const char* name, Function& target) {
    void* symbol = lmaic::platform::librarySymbol(library, name);
    if (!symbol) {
        return false;
    }
    target = reinterpret_cast<Function>(symbol);
    return true;
}

std::filesystem::path asLibraryFile(const std::filesystem::path& path) {
    std::error_code ec;
    if (std::filesystem::is_directory(path, ec)) {
        return path / kLibraryName;
    }
    return path;
}

std::vector<std::string> candidates(const LibraryState& s) {
    std::vector<std::string> result;
    if (const auto env = lmaic::platform::environment("LMAIC_VOSK_LIB"); env && !env->empty()) {
        result.emplace_back(LMFile::toUtf8(asLibraryFile(LMFile::fromUtf8(*env))));
    }
    for (const auto& path : s.extraPaths) {
        result.emplace_back(LMFile::toUtf8(asLibraryFile(path)));
    }
    if (const auto exe = lmaic::platform::executablePath(); !exe.empty()) {
        const auto dir = exe.parent_path();
        result.emplace_back(LMFile::toUtf8(dir / "lib" / kLibraryName));
        result.emplace_back(LMFile::toUtf8((dir / ".." / "lib" / kLibraryName).lexically_normal()));
    }
    result.emplace_back(kLibraryName);
    return result;
}

bool tryLoad(LibraryState& s, const std::string& candidate, std::string& reason) {
    void* library = lmaic::platform::openLibrary(candidate, reason);
    if (!library) {
        return false;
    }
    VoskApi api{};
    api.library = library;
    const bool ok = resolve(library, "vosk_model_new", api.modelNew)
                    && resolve(library, "vosk_model_free", api.modelFree)
                    && resolve(library, "vosk_recognizer_new", api.recognizerNew)
                    && resolve(library, "vosk_recognizer_new_grm", api.recognizerNewGrm)
                    && resolve(library, "vosk_recognizer_accept_waveform_s", api.acceptWaveformS)
                    && resolve(library, "vosk_recognizer_result", api.result)
                    && resolve(library, "vosk_recognizer_partial_result", api.partialResult)
                    && resolve(library, "vosk_recognizer_final_result", api.finalResult)
                    && resolve(library, "vosk_recognizer_reset", api.reset)
                    && resolve(library, "vosk_recognizer_free", api.recognizerFree);
    if (!ok) {
        lmaic::platform::closeLibrary(library);
        reason = "not a usable libvosk (missing vosk_* symbols)";
        return false;
    }
    resolve(library, "vosk_recognizer_set_grm", api.recognizerSetGrm);
    resolve(library, "vosk_set_log_level", api.setLogLevel);
    if (api.setLogLevel) {
        api.setLogLevel(-1);
    }
    s.api = api;
    return true;
}

const VoskApi* loadLocked(LibraryState& s) {
    if (s.loaded) {
        return &s.api;
    }
    if (s.attempted) {
        return nullptr;
    }
    s.attempted = true;
    std::string tried;
    for (const auto& candidate : candidates(s)) {
        std::string reason;
        if (tryLoad(s, candidate, reason)) {
            s.loaded = true;
            s.error.clear();
            return &s.api;
        }
        tried += "\n  " + candidate + ": " + reason;
    }
    s.error = std::string(kLibraryName) + " not found (set LMAIC_VOSK_LIB or put it into <exe dir>/lib); tried:" + tried;
    return nullptr;
}

const VoskApi& api() {
    auto& s = state();
    std::lock_guard lock(s.mutex);
    if (const auto* loaded = loadLocked(s)) {
        return *loaded;
    }
    throw LMSpeechError(s.error);
}

void appendEscaped(std::string& out, std::string_view text) {
    static constexpr char hex[] = "0123456789abcdef";
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        default:
            if (byte < 0x20) {
                out += "\\u00";
                out += hex[byte >> 4];
                out += hex[byte & 0x0f];
            } else {
                out += c;
            }
        }
    }
}

void appendUtf8(std::string& out, uint32_t code) {
    if (code < 0x80) {
        out += static_cast<char>(code);
    } else if (code < 0x800) {
        out += static_cast<char>(0xc0 | (code >> 6));
        out += static_cast<char>(0x80 | (code & 0x3f));
    } else if (code < 0x10000) {
        out += static_cast<char>(0xe0 | (code >> 12));
        out += static_cast<char>(0x80 | ((code >> 6) & 0x3f));
        out += static_cast<char>(0x80 | (code & 0x3f));
    } else {
        out += static_cast<char>(0xf0 | (code >> 18));
        out += static_cast<char>(0x80 | ((code >> 12) & 0x3f));
        out += static_cast<char>(0x80 | ((code >> 6) & 0x3f));
        out += static_cast<char>(0x80 | (code & 0x3f));
    }
}

std::optional<uint32_t> readHex4(std::string_view json, size_t at) {
    if (at + 4 > json.size()) {
        return std::nullopt;
    }
    uint32_t value = 0;
    for (size_t i = at; i < at + 4; ++i) {
        const char c = json[i];
        value <<= 4;
        if (c >= '0' && c <= '9') {
            value |= static_cast<uint32_t>(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            value |= static_cast<uint32_t>(c - 'a' + 10);
        } else if (c >= 'A' && c <= 'F') {
            value |= static_cast<uint32_t>(c - 'A' + 10);
        } else {
            return std::nullopt;
        }
    }
    return value;
}

std::optional<std::string> readString(std::string_view json, size_t& pos) {
    if (pos >= json.size() || json[pos] != '"') {
        return std::nullopt;
    }
    ++pos;
    std::string out;
    while (pos < json.size()) {
        const char c = json[pos++];
        if (c == '"') {
            return out;
        }
        if (c != '\\') {
            out += c;
            continue;
        }
        if (pos >= json.size()) {
            return std::nullopt;
        }
        const char e = json[pos++];
        switch (e) {
        case '"': out += '"'; break;
        case '\\': out += '\\'; break;
        case '/': out += '/'; break;
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'u': {
            auto code = readHex4(json, pos);
            if (!code) {
                return std::nullopt;
            }
            pos += 4;
            if (*code >= 0xd800 && *code < 0xdc00 && pos + 6 <= json.size() && json[pos] == '\\'
                && json[pos + 1] == 'u') {
                const auto low = readHex4(json, pos + 2);
                if (low && *low >= 0xdc00 && *low < 0xe000) {
                    *code = 0x10000 + ((*code - 0xd800) << 10) + (*low - 0xdc00);
                    pos += 6;
                }
            }
            // Half of a surrogate pair is not a character.
            appendUtf8(out, *code >= 0xd800 && *code < 0xe000 ? 0xfffd : *code);
            break;
        }
        default:
            return std::nullopt;
        }
    }
    return std::nullopt;
}

bool isSpace(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

void skipSpace(std::string_view json, size_t& pos) {
    while (pos < json.size() && isSpace(json[pos])) {
        ++pos;
    }
}

bool hasUnk(const std::vector<std::string>& phrases) {
    for (const auto& phrase : phrases) {
        if (phrase == "[unk]") {
            return true;
        }
    }
    return false;
}

}

std::string lmaic::speech::buildGrammarJson(const std::vector<std::string>& phrases) {
    std::string out = "[";
    bool first = true;
    auto add = [&](std::string_view phrase) {
        if (!first) {
            out += ", ";
        }
        first = false;
        out += '"';
        appendEscaped(out, phrase);
        out += '"';
    };
    for (const auto& phrase : phrases) {
        add(phrase);
    }
    if (!hasUnk(phrases)) {
        add("[unk]");
    }
    out += ']';
    return out;
}

std::optional<std::string> lmaic::speech::extractJsonString(std::string_view json, std::string_view key) {
    size_t pos = 0;
    while (pos < json.size()) {
        if (json[pos] != '"') {
            ++pos;
            continue;
        }
        auto token = readString(json, pos);
        if (!token) {
            return std::nullopt;
        }
        size_t after = pos;
        skipSpace(json, after);
        if (after >= json.size() || json[after] != ':') {
            continue;
        }
        ++after;
        skipSpace(json, after);
        if (*token != key) {
            pos = after;
            continue;
        }
        if (after >= json.size() || json[after] != '"') {
            return std::nullopt;
        }
        return readString(json, after);
    }
    return std::nullopt;
}

std::string lmaic::speech::cleanText(std::string_view text) {
    std::string out;
    size_t pos = 0;
    while (pos < text.size()) {
        while (pos < text.size() && isSpace(text[pos])) {
            ++pos;
        }
        const size_t start = pos;
        while (pos < text.size() && !isSpace(text[pos])) {
            ++pos;
        }
        const auto word = text.substr(start, pos - start);
        if (word.empty() || word == "[unk]") {
            continue;
        }
        if (!out.empty()) {
            out += ' ';
        }
        out += word;
    }
    return out;
}

LMSpeechResult lmaic::speech::parseResult(std::string_view json, bool final) {
    const auto text = extractJsonString(json, final ? "text" : "partial");
    return {.text = text ? cleanText(*text) : std::string{}, .final = final};
}

void LMSpeechModel::setLibraryPath(std::filesystem::path path) {
    auto& s = state();
    std::lock_guard lock(s.mutex);
    s.extraPaths.push_back(std::move(path));
    if (!s.loaded) {
        s.attempted = false;
    }
}

bool LMSpeechModel::available() {
    auto& s = state();
    std::lock_guard lock(s.mutex);
    return loadLocked(s) != nullptr;
}

std::string LMSpeechModel::libraryError() {
    auto& s = state();
    std::lock_guard lock(s.mutex);
    loadLocked(s);
    return s.error;
}

std::shared_ptr<LMSpeechModel> LMSpeechModel::load(const std::filesystem::path& modelDir) {
    const auto& vosk = api();
    std::error_code ec;
    if (!std::filesystem::is_directory(modelDir, ec)) {
        throw LMSpeechError("vosk model directory not found: " + LMFile::toUtf8(modelDir));
    }
    void* handle = vosk.modelNew(LMFile::toUtf8(modelDir).c_str());
    if (!handle) {
        throw LMSpeechError("vosk failed to load model from " + LMFile::toUtf8(modelDir));
    }
    return std::shared_ptr<LMSpeechModel>(new LMSpeechModel(handle));
}

LMSpeechModel::LMSpeechModel(void* handle) noexcept : mHandle(handle) {}

LMSpeechModel::~LMSpeechModel() {
    if (mHandle) {
        state().api.modelFree(mHandle);
    }
}

LMSpeechRecognizer::LMSpeechRecognizer(std::shared_ptr<LMSpeechModel> model, float sampleRate,
                                       std::vector<std::string> grammar)
    : mModel(std::move(model)), mSampleRate(sampleRate), mGrammar(std::move(grammar)) {
    if (!mModel) {
        throw LMSpeechError("LMSpeechRecognizer needs a model");
    }
    if (!(mSampleRate > 0.0f)) {
        throw LMSpeechError("LMSpeechRecognizer needs a positive sample rate");
    }
    create();
}

LMSpeechRecognizer::~LMSpeechRecognizer() {
    destroy();
}

void LMSpeechRecognizer::create() {
    const auto& vosk = api();
    if (mGrammar.empty()) {
        mRecognizer = vosk.recognizerNew(mModel->mHandle, mSampleRate);
    } else {
        const auto json = lmaic::speech::buildGrammarJson(mGrammar);
        mRecognizer = vosk.recognizerNewGrm(mModel->mHandle, mSampleRate, json.c_str());
    }
    if (!mRecognizer) {
        throw LMSpeechError("vosk failed to create a recognizer");
    }
}

void LMSpeechRecognizer::destroy() noexcept {
    if (mRecognizer) {
        state().api.recognizerFree(mRecognizer);
        mRecognizer = nullptr;
    }
}

LMSpeechResult LMSpeechRecognizer::feed(std::span<const int16_t> samples) {
    if (samples.size() > static_cast<size_t>(INT_MAX)) {
        throw LMSpeechError("LMSpeechRecognizer::feed: too many samples in one call");
    }
    const auto& vosk = state().api;
    const int status = vosk.acceptWaveformS(mRecognizer, reinterpret_cast<const short*>(samples.data()),
                                            static_cast<int>(samples.size()));
    if (status < 0) {
        throw LMSpeechError("vosk failed to process audio");
    }
    if (status > 0) {
        return lmaic::speech::parseResult(vosk.result(mRecognizer), true);
    }
    return lmaic::speech::parseResult(vosk.partialResult(mRecognizer), false);
}

LMSpeechResult LMSpeechRecognizer::finish() {
    return lmaic::speech::parseResult(state().api.finalResult(mRecognizer), true);
}

void LMSpeechRecognizer::reset() {
    state().api.reset(mRecognizer);
}

void LMSpeechRecognizer::setGrammar(std::vector<std::string> grammar) {
    const auto& vosk = state().api;
    if (!grammar.empty() && !mGrammar.empty() && vosk.recognizerSetGrm) {
        const auto json = lmaic::speech::buildGrammarJson(grammar);
        vosk.reset(mRecognizer);
        vosk.recognizerSetGrm(mRecognizer, json.c_str());
        mGrammar = std::move(grammar);
        return;
    }
    auto previous = std::move(mGrammar);
    mGrammar = std::move(grammar);
    void* old = mRecognizer;
    mRecognizer = nullptr;
    try {
        create();
    } catch (...) {
        mRecognizer = old;
        mGrammar = std::move(previous);
        throw;
    }
    vosk.recognizerFree(old);
}
// LMAIC framework
