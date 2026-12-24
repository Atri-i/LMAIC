// LMAIC framework
#include <LMAIC/LMJsonConv.h>

#include <iostream>
#include <map>
#include <optional>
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

}   // namespace

LMJSON_REQUIRED_KEYS(Inner, id)
LMJSON_FIELDS(Inner, id, text)
LMJSON_FIELDS(Outer, prompt, cfg, flag, seed, styles, settings, maybe, inner, raw)

int main() {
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
