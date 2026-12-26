// LMAIC framework
#include <LMAIC/LMJsonConv.h>

#include <clocale>
#include <cstdint>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

int gFailures = 0;

void expect(bool condition, std::string_view what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++gFailures;
    }
}

struct Inner {
    int id = 0;
    std::string text;
};

struct Outer {
    std::string prompt;
    double cfg = 2.0;
    bool flag = false;
    long long seed = -1;
    std::vector<std::string> styles;
    std::map<std::string, std::string> settings;
    std::optional<int> maybe;
    std::vector<Inner> inner;
    LMJson raw;
};

struct Small {
    std::uint16_t port = 1;
    float gain = 0;
};

template <typename T>
bool refuses(const LMJson& json) {
    try {
        (void)fromLMJson<T>(json);
    } catch (const LMJsonError& error) {
        return std::string_view(error.what()).find("number out of range") != std::string_view::npos;
    }
    return false;
}

void integerRange() {
    constexpr auto max64 = std::numeric_limits<std::int64_t>::max();
    constexpr auto min64 = std::numeric_limits<std::int64_t>::min();
    expect(fromLMJson<std::uint16_t>(65535) == 65535 && refuses<std::uint16_t>(65536) && refuses<std::uint16_t>(70000), "uint16_t upper limit");
    expect(fromLMJson<std::uint16_t>(0) == 0 && refuses<std::uint16_t>(-1), "uint16_t lower limit");
    expect(fromLMJson<std::int8_t>(-128) == -128 && refuses<std::int8_t>(-129) && refuses<std::int8_t>(128), "int8_t limits");
    expect(refuses<int>(8358306444LL) && refuses<int>(-8358306444LL) && fromLMJson<int>(-2147483647 - 1) == -2147483647 - 1, "int limits");
    expect(fromLMJson<std::int64_t>(max64) == max64 && fromLMJson<std::int64_t>(min64) == min64, "int64_t limits");
    expect(refuses<std::uint64_t>(-1) && refuses<std::uint32_t>(-1) && fromLMJson<std::uint64_t>(max64) == static_cast<std::uint64_t>(max64), "unsigned limits");
    expect(fromLMJson<int>(2.9) == 2 && fromLMJson<int>(-2.9) == -2, "fraction is cut off");
    expect(fromLMJson<std::uint8_t>(255.9) == 255 && refuses<std::uint8_t>(256.0) && fromLMJson<std::uint8_t>(-0.9) == 0 && refuses<std::uint8_t>(-1.0), "double into uint8_t");
    expect(refuses<std::int64_t>(9223372036854775808.0) && fromLMJson<std::int64_t>(-9223372036854775808.0) == min64, "double into int64_t");
    expect(fromLMJson<std::uint64_t>(9223372036854775808.0) == std::uint64_t{1} << 63 && refuses<std::uint64_t>(18446744073709555712.0), "double into uint64_t");
    constexpr auto maxU64 = std::numeric_limits<std::uint64_t>::max();
    expect(fromLMJson<std::uint64_t>(LMJson::parse(toLMJson(maxU64).dump())) == maxU64, "largest uint64_t round trip");
    expect(refuses<int>(std::numeric_limits<double>::infinity()) && refuses<int>(std::numeric_limits<double>::quiet_NaN()) && refuses<long long>(1e300), "not a number into int");
    expect(refuses<std::vector<std::uint8_t>>(LMJson::parse("[1,300]")), "range inside a vector");
}

void floatRange() {
    constexpr auto max = std::numeric_limits<float>::max();
    expect(refuses<float>(1e39) && refuses<float>(-1e39), "float overflow");
    expect(fromLMJson<float>(toLMJson(max)) == max && fromLMJson<float>(LMJson::parse(toLMJson(-max).dump())) == -max, "largest float round trip");
    expect(fromLMJson<float>(1e-60) == 0.0f && fromLMJson<float>(5) == 5.0f, "small and integer into float");
    for (const char* name : {"de_DE.UTF-8", "ru_RU.UTF-8", "fr_FR.UTF-8", "de-DE", "German"}) {
        if (std::setlocale(LC_ALL, name)) break;
    }
    expect(toLMJson(0.3f).dump() == "0.3", "float to json ignores setlocale: " + toLMJson(0.3f).dump());
    std::setlocale(LC_ALL, "C");
}

}   // namespace

LMJSON_FIELDS(Small, port, gain)
LMJSON_REQUIRED_KEYS(Inner, id)
LMJSON_FIELDS(Inner, id, text)
LMJSON_FIELDS(Outer, prompt, cfg, flag, seed, styles, settings, maybe, inner, raw)

int main() {
    integerRange();
    floatRange();
    try {
        (void)fromLMJson<Small>(LMJson::parse(R"({"port":70000})"));
        expect(false, "field out of range throws");
    } catch (const LMJsonError& error) {
        expect(std::string(error.what()) == "port: number out of range", std::string("range error names the field: ") + error.what());
    }
    Outer o;
    o.prompt = "луна";
    o.cfg = 3.5;
    o.flag = true;
    o.seed = 1234567890123LL;
    o.styles = {"a", "b"};
    o.settings = {{"sd_model_checkpoint", "x.safetensors"}};
    o.inner = {{1, "one"}, {2, "two"}};
    o.raw = LMJson::parse(R"({"k":[1,2]})");

    const LMJson j = toLMJson(o);
    expect(j.dump() == R"({"prompt":"луна","cfg":3.5,"flag":true,"seed":1234567890123,"styles":["a","b"],"settings":{"sd_model_checkpoint":"x.safetensors"},"maybe":null,"inner":[{"id":1,"text":"one"},{"id":2,"text":"two"}],"raw":{"k":[1,2]}})",
           "toJson keeps field order and types: " + j.dump());

    const auto back = fromLMJson<Outer>(LMJson::parse(j.dump()));
    expect(back.prompt == o.prompt && back.cfg == o.cfg && back.flag && back.seed == o.seed, "scalars round-trip");
    expect(back.styles == o.styles && back.settings == o.settings, "containers round-trip");
    expect(!back.maybe && back.inner.size() == 2 && back.inner[1].text == "two", "optional and nested round-trip");
    expect(back.raw == o.raw, "raw LMJson field round-trip");

    const auto partial = fromLMJson<Outer>(LMJson::parse(R"({"prompt":"p","maybe":7})"));
    expect(partial.prompt == "p" && partial.cfg == 2.0 && partial.seed == -1, "missing keys keep defaults");
    expect(partial.maybe && *partial.maybe == 7, "optional with value");

    const auto fromDouble = fromLMJson<Inner>(LMJson::parse(R"({"id":3.0,"text":"t"})"));
    expect(fromDouble.id == 3, "integer field accepts 3.0");

    try {
        (void)fromLMJson<Outer>(LMJson::parse(R"({"cfg":"high"})"));
        expect(false, "type mismatch throws");
    } catch (const LMJsonError& e) {
        expect(std::string(e.what()).find("cfg") != std::string::npos, std::string("error names the field: ") + e.what());
    }
    try {
        (void)fromLMJson<Inner>(LMJson::parse("[1]"));
        expect(false, "non-object throws");
    } catch (const LMJsonError&) {
    }

    try {
        (void)fromLMJson<Inner>(LMJson::parse(R"({"text":"no id"})"));
        expect(false, "missing required key throws");
    } catch (const LMJsonError& e) {
        expect(std::string(e.what()).find("id") != std::string::npos, "error names the missing key");
    }
    expect(fromLMJson<Inner>(LMJson::parse(R"({"id":null})")).id == 0, "required key may be null");

    expect(toLMJson(0.3f).dump() == "0.3", "float dumps shortest: " + toLMJson(0.3f).dump());
    std::valarray<double> va{0.125, -1.5, 3};
    expect(toLMJson(va).dump() == "[0.125,-1.5,3]", "valarray dumps: " + toLMJson(va).dump());
    auto vb = fromLMJson<std::valarray<double>>(toLMJson(va));
    expect(vb.size() == 3 && vb[1] == -1.5, "valarray round-trip");
    double precise = 0.1234567890123456789;
    expect(fromLMJson<double>(LMJson::parse(toLMJson(precise).dump())) == precise, "double round-trips exactly");

    if (gFailures == 0) std::cout << "LMJsonConv: all checks passed\n";
    return gFailures == 0 ? 0 : 1;
}
// LMAIC framework
