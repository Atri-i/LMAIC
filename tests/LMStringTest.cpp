// LMAIC framework
#include <LMAIC/LMException.h>
#include <LMAIC/LMString.h>

#include <clocale>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <limits>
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

void integerLimits() {
    using namespace LMString;
    expect(toInt("2147483647") == 2147483647 && !toInt("2147483648"), "toInt max");
    expect(toInt("-2147483648") == std::numeric_limits<std::int32_t>::min() && !toInt("-2147483649"), "toInt min");
    expect(!toInt("4294967297") && !toInt("5000000000"), "toInt wrap");
    expect(toUInt("4294967295") == 4294967295u && !toUInt("4294967296") && !toUInt("5000000000"), "toUInt max");
    expect(!toUInt("-5") && !toULong("-1") && toUInt("-0") == 0u, "unsigned refuses negative");
    expect(toLong("9223372036854775807") == std::numeric_limits<std::int64_t>::max() && !toLong("9223372036854775808"), "toLong max");
    expect(toLong("-9223372036854775808") == std::numeric_limits<std::int64_t>::min() && !toLong("-9223372036854775809"), "toLong min");
    expect(toULong("18446744073709551615") == std::numeric_limits<std::uint64_t>::max() && !toULong("18446744073709551616"), "toULong max");
    expect(!toULong("30000000000000000000") && !toLong("99999999999999999999999"), "long overflow");
    expect(toInt("0x7fffffff") == 2147483647 && !toInt("0x80000000") && !toInt("0x100000001"), "toInt hex limits");
    expect(toUInt("0XfFfFfFfF") == 4294967295u && !toUInt("0x100000000"), "toUInt hex limits");
    expect(toULong("0xffffffffffffffff") == std::numeric_limits<std::uint64_t>::max() && !toULong("0x10000000000000000"), "toULong hex limits");
    expect(toInt("007") == 7 && toInt("00000000000000000000000000012") == 12, "accepted forms are kept");
    expect(!toInt("") && !toInt("-") && !toInt("0x") && !toULong("0X") && !toInt("--5") && !toInt("-0x10") && !toInt("0x-1") && !toInt("0x0x1") && !toInt("12a") && !toInt("+1"), "refused forms are kept");
}

void realLimits() {
    using namespace LMString;
    expect(toDouble("0.3") == 0.3 && toDouble("-123.456") == -123.456 && toFloat("0.7") == 0.7f, "nearest value");
    expect(toDouble("5.") == 5.0 && toDouble(".5") == 0.5 && toDouble("-.5") == -0.5, "accepted real forms are kept");
    expect(!toDouble("") && !toDouble(".") && !toDouble("-") && !toDouble("-.") && !toFloat(".") && !toDouble("1.2.3") && !toDouble("inf") && !toDouble("nan") && !toDouble("1e5") && !toDouble("+1") && !toDouble("--1") && !toDouble("0x1"), "refused real forms are kept");
    expect(!toDouble("1" + std::string(400, '0')) && !toFloat("1" + std::string(39, '0')), "real overflow");
    expect(!toDouble("-1" + std::string(400, '0')), "negative real overflow");
    expect(toDouble("0." + std::string(400, '0') + "1") == 0.0, "tiny real is zero");
    expect(toDouble("1." + std::string(400, '0')) == 1.0, "long fraction");
}

template <typename T>
std::string reference(T value) {
    char buffer[6000];
    std::snprintf(buffer, sizeof(buffer), std::is_same_v<T, long double> ? "%.6Lf" : "%.6f", value);
    std::string text = buffer;
    text.erase(text.find_last_not_of('0') + 1);
    text.erase(text.find_last_not_of('.') + 1);
    return text;
}

void numberIgnoresLocale() {
    for (const double value : {0.0, -0.0, 1.5, -2.0, 100.0, 1e22, 0.1234565, 0.0000005, 1e-7, 123456789.987654321, std::numeric_limits<double>::max(),
                               std::numeric_limits<double>::denorm_min(), std::numeric_limits<double>::infinity(),
                               -std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
        expect(LMString::number(value) == reference(value), "number equals %f: " + LMString::number(value));
        const auto single = static_cast<float>(std::isfinite(value) ? std::fmin(value, 1e38) : value);
        expect(LMString::number(single) == reference(static_cast<double>(single)), "number of a float equals %f: " + LMString::number(single));
    }
    for (const long double value : {1.25L, -0.1L, 0.0L, 100.0L, std::numeric_limits<long double>::lowest(), std::numeric_limits<long double>::infinity()}) {
        const auto text = LMString::number(value);
        expect(value != 1.25L || text == "1.25", "number of a long double: " + text);
        expect(value != -0.1L || text == "-0.1", "number of a long double: " + text);
        expect(value != 0.0L || text == "0", "number of a long double: " + text);
        expect(value != 100.0L || text == "100", "number of a long double: " + text);
        expect(text.find_first_not_of("0123456789.-") == std::string::npos || text == "inf", "number of a long double: " + text);
    }
    bool found = false;
    for (const char* name : {"de_DE.UTF-8", "ru_RU.UTF-8", "fr_FR.UTF-8", "de-DE", "German"}) {
        if (!std::setlocale(LC_ALL, name)) continue;
        char probe[16];
        std::snprintf(probe, sizeof(probe), "%.1f", 1.5);
        if (std::string(probe) != "1,5") continue;
        found = true;
        expect(LMString::number(1.5) == "1.5" && LMString::number(2.0) == "2" && LMString::number(1.5L) == "1.5" && LMString::number(-0.1L) == "-0.1", "number ignores setlocale");
        expect(LMString::toDouble("1.5") == 1.5 && !LMString::toDouble("1,5"), "toDouble ignores setlocale");
        break;
    }
    std::setlocale(LC_ALL, "C");
    if (!found) std::cout << "no locale with a decimal comma, that check is skipped\n";
}

}

int main() {
    integerLimits();
    realLimits();
    numberIgnoresLocale();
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
    expect(LMString::toUtf32("\xE2" "A") == U"\uFFFD" U"A", "text after a broken character at the end stays");
    expect(LMString::toUtf32("a\xE2\x82") == U"a\uFFFD", "a cut off character");
    expect(LMString::toUtf32("\xED\xA0\x80|\xF7\xBF\xBF\xBF") == U"\uFFFD|\uFFFD", "code points outside Unicode");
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
