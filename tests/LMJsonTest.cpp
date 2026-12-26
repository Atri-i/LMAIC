// LMAIC framework
#include <LMAIC/LMJson.h>

#include "LMTestPlatform.h"

#include <atomic>
#include <chrono>
#include <limits>
#include <system_error>
#include <type_traits>
#include <utility>
#include <thread>
#include <vector>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace {

int gFailures = 0;

void expect(bool condition, std::string_view what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++gFailures;
    }
}

std::string parseError(std::string_view text) {
    try {
        (void)LMJson::parse(text);
    } catch (const LMJsonError& e) {
        return e.what();
    }
    return {};
}

void scalarsAndTypes() {
    expect(LMJson().isNull(), "default is null");
    expect(LMJson(nullptr).isNull(), "nullptr is null");
    expect(LMJson(true).asBool(), "bool");
    LMJson five = 5;
    expect(five.isInteger() && five.asInt() == 5, "int literal");
    LMJson half = 0.5;
    expect(half.isNumber() && !half.isInteger() && half.asNumber() == 0.5, "double literal");
    LMJson text = "text";
    expect(text.isString() && text.asString() == "text", "const char* literal");
    expect(LMJson(std::string("s")).asString() == "s", "std::string");
    expect(LMJson(std::string_view("v")).asString() == "v", "std::string_view");
    expect(LMJson(size_t{7}).asInt() == 7, "size_t");
    expect(LMJson(18446744073709551615ULL).isNumber(), "huge unsigned becomes double");
    expect(LMJson(int64_t{-3}).asInt() == -3, "int64_t");
    expect(LMJson("x").asNumber(42) == 42, "number fallback on string");
    expect(LMJson(1).asString("none") == "none", "string fallback on number");
    expect(LMJson(2.9).asInt() == 2, "asInt truncates double");
    expect(LMJson(1).asBool(true), "asBool fallback on number");
}

void roundTrip() {
    const std::string text =
        R"({"name":"Луна","age":19,"pi":3.14159,"tags":["a","b"],"nested":{"ok":true,"none":null},"empty":[],"obj":{}})";
    const LMJson json = LMJson::parse(text);
    expect(json.dump() == text, "compact dump equals input");
    expect(LMJson::parse(json.dump(2)) == json, "pretty dump parses back");
    expect(LMJson::parse(json.dump(0)) == json, "indent 0 parses back");
    expect(json.object()[0].first == "name" && json.object()[6].first == "obj", "insertion order kept");
    expect(LMJson::parse(R"({"a":[1,{"b":2}]})").dump(2) == "{\n  \"a\": [\n    1,\n    {\n      \"b\": 2\n    }\n  ]\n}",
           "pretty format");
}

void numbers() {
    expect(LMJson::parse("10").dump() == "10", "integer dump");
    expect(LMJson::parse("-0").asInt() == 0, "negative zero integer");
    expect(std::signbit(LMJson::parse(LMJson(-0.0).dump()).asNumber()), "negative zero keeps its sign");
    expect(LMJson::parse("1.0").dump() == "1", "integral double without .0");
    expect(LMJson::parse("0.1").dump() == "0.1", "shortest double");
    expect(LMJson::parse("1e3").asInt() == 1000, "exponent");
    expect(LMJson::parse("9223372036854775807").asInt() == 9223372036854775807LL, "int64 max");
    expect(!LMJson::parse("92233720368547758070").isInteger(), "overflow becomes double");
    const double third = 1.0 / 3.0;
    expect(LMJson::parse(LMJson(third).dump()).asNumber() == third, "double round trip");
    expect(LMJson(std::nan("")).dump() == "null", "nan dumps as null");
    expect(!parseError("1e400").empty(), "out of range rejected");
    expect(!parseError("01").empty(), "leading zero rejected");
    expect(!parseError("1.").empty(), "missing fraction rejected");
    expect(!parseError("+1").empty(), "plus rejected");
    expect(!parseError(".5").empty(), "leading dot rejected");
}

void escapes() {
    const LMJson json = LMJson::parse(R"("a\"b\\c\/d\b\f\n\r\t\u0001")");
    expect(json.asString() == "a\"b\\c/d\b\f\n\r\t\x01", "escapes decoded");
    expect(json.dump() == R"("a\"b\\c/d\b\f\n\r\t\u0001")", "escapes encoded");
    expect(LMJson(std::string("x\0y", 3)).dump() == R"("x\u0000y")", "nul escaped");
}

void unicode() {
    expect(LMJson::parse(R"("громче")").asString() == "громче", "cyrillic \\u");
    expect(LMJson::parse(R"("😀")").asString() == "\xF0\x9F\x98\x80", "surrogate pair");
    expect(LMJson("громче").dump() == "\"громче\"", "utf-8 kept as is in dump");
    expect(LMJson::parse("\"громче 😀\"").asString() == "громче 😀", "raw utf-8 parsed");
    expect(!parseError(R"("\uD83D")").empty(), "lone high surrogate");
    expect(!parseError(R"("\uDE00")").empty(), "lone low surrogate");
    expect(!parseError("\"\xC3\"").empty(), "truncated utf-8");
    expect(!parseError("\"\xC0\xAF\"").empty(), "overlong utf-8");
    expect(!parseError("\"\xED\xA0\x80\"").empty(), "encoded surrogate");
    expect(LMJson::parse("\xEF\xBB\xBF{}").isObject(), "bom skipped");
}

void errors() {
    const std::string message = parseError("{\n  \"a\": tru\n}");
    expect(message.find("line 2") != std::string::npos && message.find("column 8") != std::string::npos,
           "error has line and column: " + message);
    expect(!parseError("").empty(), "empty input");
    expect(!parseError("{} x").empty(), "trailing garbage");
    expect(!parseError("[1,]").empty(), "trailing comma");
    expect(!parseError("{\"a\" 1}").empty(), "missing colon");
    expect(!parseError("{a:1}").empty(), "unquoted key");
    expect(!parseError("\"a\nb\"").empty(), "raw newline in string");
    expect(!parseError("\"abc").empty(), "unterminated string");
    expect(!parseError(R"("\x")").empty(), "bad escape");
    expect(!parseError("'a'").empty(), "single quotes");
    expect(!parseError(std::string(600, '[') + std::string(600, ']')).empty(), "depth limit");
    expect(parseError(std::string(500, '[') + std::string(500, ']')).empty(), "depth 500 ok");
    expect(!LMJson::tryParse("{").has_value(), "tryParse nullopt");
    expect(LMJson::tryParse(" [1] ").has_value(), "tryParse value");
    expect(LMJson::parse(R"({"a":1,"a":2})")["a"].asInt() == 2, "duplicate key last wins");
}

void mutation() {
    LMJson json;
    json["k"] = "text";
    json["n"] = 0.5;
    json["i"] = 5;
    json["nested"]["deep"] = true;
    json["k"] = "replaced";
    json["list"].push(1);
    json["list"].push("two");
    expect(json.isObject() && json.size() == 5, "object built by operator[]");
    expect(json.dump() == R"({"k":"replaced","n":0.5,"i":5,"nested":{"deep":true},"list":[1,"two"]})",
           "mutation dump");
    expect(json.erase("n") && !json.contains("n") && !json.erase("n"), "erase");
    LMJson list;
    list[2] = "c";
    list[0] = "a";
    expect(list.size() == 3 && list[1].isNull() && list[size_t{0}].asString() == "a", "array grows");
    bool threw = false;
    try {
        LMJson number = 1;
        number["x"] = 1;
    } catch (const LMJsonError&) {
        threw = true;
    }
    expect(threw, "operator[] on number throws");
}

void assignmentFromInside() {
    const std::string text = R"({"result":{"items":[[1,2],{"deep":"a string long enough to live on the heap"}],"n":5},"name":"another string long enough for the heap"})";
    const LMJson source = LMJson::parse(text);
    LMJson json = source;
    json = json["result"];
    expect(json == source["result"], "copy of a child object into its parent");
    json = json["items"];
    json = json[1];
    json = json["deep"];
    expect(json.asString() == "a string long enough to live on the heap", "copy of children down to a string");
    json = source;
    json = std::move(json["result"]);
    json = std::move(json["items"]);
    expect(json == source["result"]["items"], "move of a child into its parent");
    json = json[size_t{0}];
    expect(json.dump() == "[1,2]", "array from its own array");
    json = std::move(json[1]);
    expect(json.asInt() == 2, "number from its own array");
    json = source;
    auto& self = json;
    json = self;
    expect(json == source, "copy to itself");
    json = std::move(self);
    expect(json == source, "move to itself");
    json = {};
    expect(json.isNull(), "empty braces are null");

    json = source;
    json["result"] = json;
    expect(json["result"] == source, "a value put into itself");
    json = LMJson();
    json["first"] = "a string long enough to live on the heap";
    for (int i = 0; i < 40; ++i) {
        const auto key = std::to_string(i);
        json["copy" + key] = json["first"];
        json["const" + key] = std::as_const(json)["copy" + key];
    }
    json["moved"] = std::move(json["copy0"]);
    expect(json["const39"] == json["first"] && json["moved"] == json["first"], "a field from another field of the same object");
    LMJson list;
    list[0] = "a string long enough to live on the heap";
    for (size_t i = 1; i < 40; ++i) list[i] = list[i - 1];
    expect(list[39] == list[size_t{0}], "an element from another element");
    for (int i = 0; i < 40; ++i) list.push(list[size_t{0}]);
    expect(list.size() == 80 && list[79] == list[size_t{0}], "push of an own element");
    list = LMJson::parse("[1]");
    list.push(list);
    list.push(std::move(list[1]));
    expect(list.size() == 3 && list[2].dump() == "[1]", "push of itself");
    static_assert(std::is_nothrow_move_constructible_v<LMJson> && std::is_nothrow_move_assignable_v<LMJson> && std::is_nothrow_swappable_v<LMJson>);
}

void dumpIsAlwaysValid() {
    const std::string bad = "\xEF\xBF\xBD";
    const auto check = [&](const std::string& input, const std::string& expected) {
        const auto text = LMJson(input).dump();
        const auto back = LMJson::tryParse(text);
        expect(back && back->asString() == expected, "invalid utf-8 is replaced: " + text);
    };
    check("a\xFFz", "a" + bad + "z");
    check("\x80", bad);
    check("\xD0", bad);
    check("\xD0q", bad + "q");
    check("\xC0\xAF", bad + bad);
    check("\xE0\x80\xAF", bad + bad + bad);
    check("\xED\xA0\x80", bad + bad + bad);
    check("\xF4\x90\x80\x80", bad + bad + bad + bad);
    check("\xF5\x80\x80\x80", bad + bad + bad + bad);
    check("\xF0\x9F\x98", bad + bad + bad);
    check("\xF0\x9F\x98\x80 \xF4\x8F\xBF\xBF \xED\x9F\xBF \xEE\x80\x80", "\xF0\x9F\x98\x80 \xF4\x8F\xBF\xBF \xED\x9F\xBF \xEE\x80\x80");
    LMJson json;
    json["key\xFF"] = 1;
    expect(LMJson::tryParse(json.dump(2)).has_value(), "invalid utf-8 in a key");
    int disagreements = 0;
    for (int first = 0; first < 256; ++first) {
        for (int second = 0; second < 256; ++second) {
            const std::string pair{static_cast<char>(first), static_cast<char>(second)};
            const auto back = LMJson::tryParse(LMJson(pair).dump());
            const auto raw = LMJson::tryParse('"' + pair + '"');
            if (!back || (raw && first >= 0x80 && !(*raw == *back))) ++disagreements;
        }
    }
    expect(disagreements == 0, "dump and parse agree on every pair of bytes");
    for (const double number : {std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity(),
                                std::numeric_limits<double>::quiet_NaN()}) {
        expect(LMJson(LMJson::Array{number}).dump() == "[null]", "non-finite number is null");
    }
    for (const double number : {std::numeric_limits<double>::max(), std::numeric_limits<double>::denorm_min(), -0.0, 1e21, 9223372036854775808.0}) {
        const auto back = LMJson::tryParse(LMJson(number).dump());
        expect(back && back->asNumber() == number, "extreme number round trip");
    }
}

void missingAccess() {
    const LMJson json = LMJson::parse(R"({"a":{"b":[10,20]}})");
    expect(json["a"]["b"][1].asInt() == 20, "nested access");
    expect(json["a"]["b"][size_t{0}].asInt() == 10, "size_t index");
    expect(json["a"]["b"][0].asInt() == 10, "literal 0 index");
    expect(json["missing"]["deeper"][3].isNull(), "missing chain is null");
    expect(json["a"]["b"][5].asInt(-1) == -1, "out of range index fallback");
    expect(json[0].isNull(), "index on object is null");
    expect(LMJson(5)["x"].isNull(), "key on number is null");
    expect(json["missing"].asString("default") == "default", "missing string fallback");
    expect(!json.contains("missing") && json.contains("a"), "contains");
    expect(json["missing"].array().empty() && json["missing"].object().empty(), "empty array/object views");
    expect(json.size() == 1 && LMJson(3).size() == 0, "size");
}

void voskResult() {
    const LMJson partial = LMJson::parse("{\n  \"partial\" : \"сделай громче\"\n}");
    expect(partial["partial"].asString() == "сделай громче", "vosk partial");
    expect(partial["text"].asString().empty(), "vosk missing text");
    const LMJson final = LMJson::parse(R"({"result":[{"conf":1.0,"word":"сделай"},{"conf":0.98,"word":"громче"}],"text":"сделай громче"})");
    expect(final["text"].asString() == "сделай громче", "vosk text");
    expect(final["result"].size() == 2 && final["result"][1]["word"].asString() == "громче", "vosk words");
    expect(final["result"][1]["conf"].asNumber() == 0.98, "vosk conf");
}

void numbersNearZero() {
    for (const std::string text : {"1e-400", "0.0000001e-350", "1e-99999999999999999999", "0e99999999999999999999"}) {
        const auto json = LMJson::tryParse(text);
        expect(json && json->isNumber() && json->asNumber(1) == 0, "becomes zero: " + text);
    }
    const auto negative = LMJson::tryParse("-1e-400");
    expect(negative && negative->asNumber(1) == 0 && std::signbit(negative->asNumber(1)), "negative zero keeps its sign");
    const std::string zeros(400, '0');
    expect(LMJson::tryParse("0." + zeros + "1").has_value(), "tiny number without an exponent");
    expect(LMJson::parse("0." + zeros + "1e401").asNumber() == 1, "tiny digits with a large exponent");
    expect(LMJson::parse("5e-324").asNumber() > 0, "smallest double is kept");
    for (const std::string text : {"1e400", "-1e400", "0.001e400", "1e99999999999999999999"}) {
        expect(!LMJson::tryParse(text), "still too large: " + text);
    }
    expect(!LMJson::tryParse("1" + zeros), "too large without an exponent");
}

void largeObjects() {
    constexpr int count = 100000;
    std::string text = "{";
    for (int i = 0; i < count; ++i) text += "\"key" + std::to_string(i) + "\":" + std::to_string(i) + ",";
    text += "\"key3\":-3,\"key50000\":-50000}";
    const auto begin = std::chrono::steady_clock::now();
    const auto json = LMJson::parse(text);
    expect(std::chrono::steady_clock::now() - begin < std::chrono::seconds(5), "large object is parsed quickly");
    const auto& members = json.object();
    expect(members.size() == count, "repeated keys are not added");
    bool ordered = true;
    for (int i = 0; i < count && ordered; ++i) {
        const auto& [key, value] = members[static_cast<size_t>(i)];
        ordered = key == "key" + std::to_string(i) && value.asInt() == (i == 3 || i == 50000 ? -i : i);
    }
    expect(ordered, "large object keeps the order, the last repeated value wins");
}

LMJson nested(int levels) {
    LMJson json;
    for (int i = 0; i < levels; ++i) {
        LMJson outer;
        if (i % 2) outer["a"] = std::move(json);
        else outer = LMJson(LMJson::Array{});
        if (i % 2 == 0) outer.push(std::move(json));
        json = std::move(outer);
    }
    return json;
}

void files() {
    const auto dir = std::filesystem::temp_directory_path() / ("lmaic-json-" + std::to_string(lmtest::processId()));
    std::filesystem::create_directories(dir);
    const auto path = dir / "test.json";
    LMJson json;
    json["voice"] = "громче";
    json["volume"] = 70;
    expect(json.save(path), "save");
    expect(!std::filesystem::exists(dir / "test.json.tmp"), "no temp file left");
    expect(LMJson::load(path) == json, "load equals saved");
    bool threw = false;
    try {
        (void)LMJson::load(dir / "nope.json");
    } catch (const LMJsonError&) {
        threw = true;
    }
    expect(threw, "missing file throws");
    std::ofstream(dir / "bad.json") << "{oops}";
    std::string message;
    try {
        (void)LMJson::load(dir / "bad.json");
    } catch (const LMJsonError& e) {
        message = e.what();
    }
    expect(message.find("bad.json") != std::string::npos && message.find("line 1") != std::string::npos,
           "load error names file and position");
    expect(nested(512).save(dir / "deep.json") && LMJson::load(dir / "deep.json") == nested(512), "512 levels can be saved and loaded");
    expect(!nested(513).save(dir / "deep.json"), "deeper value is not saved");
    expect(LMJson::load(dir / "deep.json") == nested(512), "refused save leaves the old file");
    expect(!json.save(dir / "no-such-dir" / "x.json"), "save to missing dir fails");
    const LMJson broken("\xD0");
    expect(broken.save(dir / "utf8.json") && LMJson::load(dir / "utf8.json").asString() == "\xEF\xBF\xBD", "saved broken utf-8 can be loaded");
    std::error_code linkError;
    std::filesystem::create_symlink("link-target.json", dir / "link.json", linkError);
    if (!linkError) {
        expect(json.save(dir / "link.json") && std::filesystem::is_symlink(dir / "link.json"), "save keeps a dangling link");
        expect(json.save(dir / "link.json") && std::filesystem::is_symlink(dir / "link.json"), "save keeps a link");
        expect(std::filesystem::exists(dir / "link-target.json") && LMJson::load(dir / "link-target.json") == json, "save writes through a link");
#ifndef _WIN32
        std::filesystem::permissions(dir / "link-target.json", std::filesystem::perms::owner_all | std::filesystem::perms::others_read);
        expect(json.save(dir / "link.json"), "save over an open file");
        expect(std::filesystem::status(dir / "link-target.json").permissions() ==
                   (std::filesystem::perms::owner_read | std::filesystem::perms::owner_write),
               "save makes the target private");
#endif
    } else {
        std::cout << "symlinks unavailable, link checks skipped\n";
    }
    std::atomic<int> failures{0};
    std::vector<std::thread> writers;
    for (int index = 0; index < 8; ++index) {
        writers.emplace_back([&, index] {
            const LMJson value(std::string(8192, static_cast<char>('a' + index)));
            for (int attempt = 0; attempt < 20; ++attempt) {
                if (!value.save(dir / "shared.json")) ++failures;
                try {
                    const auto loaded = LMJson::load(dir / "shared.json").asString();
                    if (loaded.size() != 8192 || loaded != std::string(8192, loaded.front())) ++failures;
                } catch (...) {
                    ++failures;
                }
            }
        });
    }
    for (auto& writer : writers) writer.join();
    expect(failures == 0, "concurrent saves produce complete documents");
    std::filesystem::remove_all(dir);
}

}

int main() {
    scalarsAndTypes();
    roundTrip();
    numbers();
    numbersNearZero();
    largeObjects();
    escapes();
    unicode();
    errors();
    mutation();
    assignmentFromInside();
    dumpIsAlwaysValid();
    missingAccess();
    voskResult();
    files();

    if (gFailures == 0) {
        std::cout << "LMJson tests passed\n";
        return 0;
    }
    std::cerr << gFailures << " LMJson test(s) failed\n";
    return 1;
}
// LMAIC framework
