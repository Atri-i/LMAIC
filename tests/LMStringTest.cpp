// LMAIC framework
#include <LMAIC/LMException.h>
#include <LMAIC/LMString.h>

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

}

int main() {
    using V = std::vector<std::string>;
    expect(LMString::split("a, b, c", ", ") == V {"a", "b", "c"}, "split");
    expect(LMString::split("a,,b,", ',') == V {"a", "", "b", ""}, "split keeps empty parts");
    expect(LMString::split("", ',').empty(), "split empty");
    expect(LMString::join(V {"a", "b"}, ", ") == "a, b", "join");
    expect(LMString::trim("  hi  ") == "hi", "trim spaces");
    expect(LMString::trim("\nhi\n", '\n') == "hi", "trim char");
    expect(LMString::trim("\thi ") == "\thi", "trim only given char");
    expect(LMString::trim("    ").empty(), "trim all");
    expect(LMString::lower("HeLLo Мир") == "hello Мир", "lower ascii only");
    expect(LMString::upper("abc") == "ABC", "upper");
    expect(LMString::contains("hello", "ell") && !LMString::contains("hello", "x"), "contains");
    expect(LMString::replaceAll("a-b-c", "-", "+") == "a+b+c", "replaceAll");
    expect(LMString::replaceAll("aaa", "a", "aa") == "aaaaaa", "replaceAll no rescan");
    expect(LMString::replaceAll("abc", "", "x") == "abc", "replaceAll empty from");
    std::string text = "<x>body</x>";
    LMString::removeAll(text, "<x>");
    LMString::removeAll(text, "</x>");
    expect(text == "body", "removeAll");
    expect(LMString::toInt("42") == 42, "toInt");
    expect(LMString::toInt("-7") == -7, "toInt negative");
    expect(LMString::toInt("0xFF") == 255, "toInt hex");
    expect(!LMString::toInt("bad"), "toInt bad");
    expect(!LMString::toInt(" 1"), "toInt whitespace");
    expect(!LMString::toInt("+1"), "toInt plus");
    expect(!LMString::toInt("99999999999"), "toInt overflow");
    expect(LMString::toLong("8358306444") == 8358306444LL, "toLong");
    expect(LMString::toDouble("3.25") == 3.25, "toDouble");
    expect(!LMString::toDouble("1e5"), "toDouble no exponent");
    expect(LMString::number(42) == "42", "number int");
    expect(LMString::number(3.14f) == "3.14", "number float");
    expect(LMString::number(100.0) == "100", "number float integral");
    expect(LMString::number(true) == "true", "number bool");
    expect(LMString::utf8Length("Мир!") == 4, "utf8Length");
    expect(LMString::utf8Substr("Привет", 1, 3) == "рив", "utf8Substr");
    expect(LMString::utf8Substr("Привет", 4) == "ет", "utf8Substr tail");
    expect(LMString::fromUtf32(LMString::toUtf32("Мир 🌙 a")) == "Мир 🌙 a", "utf32 round trip");
    expect(LMString::toUtf32("я").size() == 1, "utf32 code point");
    expect(LMString::format("{} + {} = {}", 1, std::string("2"), 3.5) == "1 + 2 = 3.5", "format");
    expect(LMString::formatNamed("Hi {NAME}, {{ok}} {NAME}", {{"NAME", "Luna"}}) == "Hi Luna, {ok} Luna", "formatNamed");
    bool threw = false;
    try {
        (void)LMString::formatNamed("{MISSING}", {});
    } catch (const LMException&) {
        threw = true;
    }
    expect(threw, "formatNamed unknown throws");

    if (gFailures == 0) std::cout << "LMString: all tests passed\n";
    return gFailures == 0 ? 0 : 1;
}
