// LMAIC framework
#include <LMAIC/LMSpeech.h>

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

namespace {

int gFailures = 0;

void expect(bool condition, std::string_view what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++gFailures;
    }
}

void grammarJsonIsEscaped() {
    using lmaic::speech::buildGrammarJson;
    expect(buildGrammarJson({}) == R"(["[unk]"])", "empty grammar gives only [unk]");
    expect(buildGrammarJson({"луна", "стоп"}) == R"(["луна", "стоп", "[unk]"])",
           "cyrillic phrases kept as utf-8 and [unk] appended");
    expect(buildGrammarJson({"да", "[unk]"}) == R"(["да", "[unk]"])", "[unk] not duplicated");
    expect(buildGrammarJson({R"(скажи "привет")", R"(a\b)"}) == R"(["скажи \"привет\"", "a\\b", "[unk]"])",
           "quotes and backslashes escaped");
    expect(buildGrammarJson({"a\nb\x01"}) == R"(["a\nb\u0001", "[unk]"])", "control characters escaped");
}

void resultJsonIsParsed() {
    using lmaic::speech::extractJsonString;
    using lmaic::speech::parseResult;
    expect(extractJsonString("{\n  \"partial\" : \"привет мир\"\n}", "partial") == "привет мир", "partial extracted");
    expect(extractJsonString(R"({"text" : "say \"hi\" \\ ok"})", "text") == R"(say "hi" \ ok)",
           "quote and backslash escapes decoded");
    expect(extractJsonString(R"({"text":"при"})", "text") == "при", "\\u escapes decoded to utf-8");
    expect(extractJsonString(R"({"text":"😀"})", "text") == "\xF0\x9F\x98\x80", "surrogate pair decoded");
    expect(extractJsonString("{\"text\":\"a\\ud83d b\"}", "text") == "a\xEF\xBF\xBD b", "half of a surrogate pair stays valid utf-8");
    expect(extractJsonString(R"({"note":"text","text":"real"})", "text") == "real", "key not matched inside a value");
    expect(!extractJsonString(R"({"partial":"x"})", "text"), "missing key gives nullopt");
    expect(!extractJsonString(R"({"text":"broken)", "text"), "unterminated string gives nullopt");
    expect(extractJsonString(R"({"result":[{"word":"a"}],"text":"a b"})", "text") == "a b",
           "text after nested result array");

    const auto final = parseResult("{\n  \"text\" : \"  [unk] включи [unk]  свет [unk] \"\n}", true);
    expect(final.final && final.text == "включи свет", "[unk] dropped and text trimmed");
    const auto partial = parseResult(R"({"partial" : "[unk]"})", false);
    expect(!partial.final && partial.text.empty(), "only [unk] gives empty partial");
    expect(parseResult("{}", true).text.empty(), "empty json gives empty text");
}

void missingLibraryIsReported() {
    if (LMSpeechModel::available()) {
        std::cout << "libvosk found, skipping missing-library checks\n";
        return;
    }
    expect(!LMSpeechModel::available(), "available() stays false");
    std::string message;
    try {
        (void)LMSpeechModel::load("/nonexistent/model");
    } catch (const LMSpeechError& e) {
        message = e.what();
    }
    expect(message.find("libvosk.") != std::string::npos && message.find(" not found") != std::string::npos, "load() without library throws LMSpeechError");
    expect(message.find("LMAIC_VOSK_LIB") != std::string::npos, "error mentions LMAIC_VOSK_LIB");
    expect(message.find("tried:") != std::string::npos, "error lists tried paths");
    expect(!LMSpeechModel::libraryError().empty(), "libraryError() describes the failure");
}

void missingModelIsReported() {
    if (!LMSpeechModel::available()) {
        return;
    }
    std::string message;
    try {
        (void)LMSpeechModel::load("/nonexistent/model");
    } catch (const LMSpeechError& e) {
        message = e.what();
    }
    expect(message.find("/nonexistent/model") != std::string::npos, "missing model throws LMSpeechError with path");
}

void silenceGivesEmptyText() {
    const char* modelDir = std::getenv("LMAIC_VOSK_MODEL");
    if (!modelDir || !*modelDir || !LMSpeechModel::available()) {
        std::cout << "LMAIC_VOSK_MODEL not set or libvosk missing, skipping live recognition\n";
        return;
    }
    try {
        auto model = LMSpeechModel::load(modelDir);
        LMSpeechRecognizer recognizer(model, 16000.0f);
        const std::vector<int16_t> silence(16000, 0);
        for (int i = 0; i < 3; ++i) {
            expect(recognizer.feed(silence).text.empty(), "silence gives empty text");
        }
        expect(recognizer.finish().text.empty(), "finish after silence gives empty text");
        recognizer.setGrammar({"да", "нет"});
        expect(recognizer.feed(silence).text.empty(), "silence with grammar gives empty text");
        recognizer.setGrammar({});
        recognizer.reset();
        expect(recognizer.finish().final, "finish is final");
    } catch (const LMSpeechError& e) {
        expect(false, std::string("live recognition threw: ") + e.what());
    }
}

}

int main() {
    grammarJsonIsEscaped();
    resultJsonIsParsed();
    missingLibraryIsReported();
    missingModelIsReported();
    silenceGivesEmptyText();

    if (gFailures == 0) {
        std::cout << "LMSpeech tests passed\n";
        return 0;
    }
    std::cerr << gFailures << " LMSpeech test(s) failed\n";
    return 1;
}
// LMAIC framework
