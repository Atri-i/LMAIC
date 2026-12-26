// LMAIC framework
#include "LMAIC/LMJson.h"

#include "LMAIC/LMFile.h"
#include "LMFileReplace.h"

#include <algorithm>
#include <cstdlib>
#include <charconv>
#include <cmath>
#include <map>
#include <system_error>

namespace lmaic::json {

namespace {

constexpr int kMaxDepth = 512;
constexpr size_t kIndexedObjectSize = 16;

bool depthFits(const LMJson& json, int depth) {
    if (!json.isArray() && !json.isObject()) {
        return true;
    }
    if (depth >= kMaxDepth) {
        return false;
    }
    for (const auto& item : json.array()) {
        if (!depthFits(item, depth + 1)) {
            return false;
        }
    }
    for (const auto& member : json.object()) {
        if (!depthFits(member.second, depth + 1)) {
            return false;
        }
    }
    return true;
}

// Only for a valid JSON number that does not fit into double: tells a number too close to zero from a too large one.
bool tooSmall(std::string_view number) noexcept {
    if (number.starts_with('-')) {
        number.remove_prefix(1);
    }
    const auto mark = std::min(number.find_first_of("eE"), number.size());
    const auto digits = number.substr(0, mark);
    const auto first = digits.find_first_not_of("0.");
    if (first == std::string_view::npos) {
        return true;
    }
    const auto point = std::min(digits.find('.'), digits.size());
    const auto magnitude = static_cast<int64_t>(point) - static_cast<int64_t>(first);
    auto power = number.substr(std::min(mark + 1, number.size()));
    const bool negative = power.starts_with('-');
    if (negative || power.starts_with('+')) {
        power.remove_prefix(1);
    }
    int64_t exponent = 0;
    if (!power.empty() && std::from_chars(power.data(), power.data() + power.size(), exponent).ec != std::errc{}) {
        return negative;
    }
    return negative ? magnitude < exponent : magnitude < -exponent;
}

size_t utf8Sequence(std::string_view text) noexcept {
    const auto lead = static_cast<unsigned char>(text.front());
    size_t length = 0;
    unsigned code = 0;
    if (lead < 0x80) {
        return 1;
    }
    if (lead >= 0xC2 && lead <= 0xDF) {
        length = 2;
        code = lead & 0x1Fu;
    } else if (lead >= 0xE0 && lead <= 0xEF) {
        length = 3;
        code = lead & 0x0Fu;
    } else if (lead >= 0xF0 && lead <= 0xF4) {
        length = 4;
        code = lead & 0x07u;
    }
    if (length == 0 || text.size() < length) {
        return 0;
    }
    for (size_t i = 1; i < length; ++i) {
        const auto next = static_cast<unsigned char>(text[i]);
        if ((next & 0xC0u) != 0x80u) {
            return 0;
        }
        code = (code << 6) | (next & 0x3Fu);
    }
    if ((length == 3 && code < 0x800) || (length == 4 && (code < 0x10000 || code > 0x10FFFF)) ||
        (code >= 0xD800 && code <= 0xDFFF)) {
        return 0;
    }
    return length;
}

class Parser final {
public:
    explicit Parser(std::string_view text) : mText(text) {
        if (mText.starts_with("\xEF\xBB\xBF")) {
            mPos = 3;
        }
    }

    LMJson run() {
        skipSpace();
        LMJson result = value(0);
        skipSpace();
        if (mPos != mText.size()) {
            fail("unexpected trailing characters");
        }
        return result;
    }

private:
    std::string_view mText;
    size_t mPos = 0;

    [[noreturn]] void fail(std::string_view what) const { failAt(what, mPos); }

    [[noreturn]] void failAt(std::string_view what, size_t at) const {
        size_t line = 1;
        size_t column = 1;
        for (size_t i = 0; i < at && i < mText.size(); ++i) {
            if (mText[i] == '\n') {
                ++line;
                column = 1;
            } else {
                ++column;
            }
        }
        throw LMJsonError("LMJson: " + std::string(what) + " at line " + std::to_string(line) + ", column " +
                          std::to_string(column) + " (offset " + std::to_string(at) + ")");
    }

    [[nodiscard]] bool atEnd() const noexcept { return mPos >= mText.size(); }

    [[nodiscard]] char peek() const noexcept { return atEnd() ? '\0' : mText[mPos]; }

    void skipSpace() noexcept {
        while (!atEnd()) {
            const char c = mText[mPos];
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
                break;
            }
            ++mPos;
        }
    }

    void expectWord(std::string_view word) {
        if (mText.substr(mPos, word.size()) != word) {
            fail("invalid literal");
        }
        mPos += word.size();
    }

    LMJson value(int depth) {
        if (atEnd()) {
            fail("unexpected end of input");
        }
        switch (mText[mPos]) {
            case '{':
                return object(depth + 1);
            case '[':
                return array(depth + 1);
            case '"':
                return LMJson(string());
            case 't':
                expectWord("true");
                return LMJson(true);
            case 'f':
                expectWord("false");
                return LMJson(false);
            case 'n':
                expectWord("null");
                return LMJson();
            default:
                if (mText[mPos] == '-' || (mText[mPos] >= '0' && mText[mPos] <= '9')) {
                    return number();
                }
                fail("unexpected character");
        }
    }

    static size_t findMember(const LMJson::Object& members, std::map<std::string, size_t, std::less<>>& index, const std::string& key) {
        if (members.size() < kIndexedObjectSize) {
            const auto found = std::find_if(members.begin(), members.end(), [&](const auto& member) { return member.first == key; });
            return static_cast<size_t>(found - members.begin());
        }
        if (index.empty()) {
            for (size_t i = 0; i < members.size(); ++i) {
                index.emplace(members[i].first, i);
            }
        }
        return index.emplace(key, members.size()).first->second;
    }

    LMJson object(int depth) {
        if (depth > kMaxDepth) {
            fail("nesting too deep");
        }
        ++mPos;
        LMJson::Object result;
        std::map<std::string, size_t, std::less<>> index;
        skipSpace();
        if (peek() == '}') {
            ++mPos;
            return LMJson(std::move(result));
        }
        while (true) {
            skipSpace();
            if (peek() != '"') {
                fail("expected string key");
            }
            std::string key = string();
            skipSpace();
            if (peek() != ':') {
                fail("expected ':'");
            }
            ++mPos;
            skipSpace();
            LMJson item = value(depth);
            if (const size_t at = findMember(result, index, key); at < result.size()) {
                result[at].second = std::move(item);
            } else {
                result.emplace_back(std::move(key), std::move(item));
            }
            skipSpace();
            if (peek() == ',') {
                ++mPos;
                continue;
            }
            if (peek() == '}') {
                ++mPos;
                return LMJson(std::move(result));
            }
            fail(atEnd() ? "unexpected end of input" : "expected ',' or '}'");
        }
    }

    LMJson array(int depth) {
        if (depth > kMaxDepth) {
            fail("nesting too deep");
        }
        ++mPos;
        LMJson::Array result;
        skipSpace();
        if (peek() == ']') {
            ++mPos;
            return LMJson(std::move(result));
        }
        while (true) {
            skipSpace();
            result.push_back(value(depth));
            skipSpace();
            if (peek() == ',') {
                ++mPos;
                continue;
            }
            if (peek() == ']') {
                ++mPos;
                return LMJson(std::move(result));
            }
            fail(atEnd() ? "unexpected end of input" : "expected ',' or ']'");
        }
    }

    unsigned hex4() {
        if (mText.size() - mPos < 4) {
            fail("truncated \\u escape");
        }
        unsigned code = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = mText[mPos++];
            code <<= 4;
            if (c >= '0' && c <= '9') {
                code |= static_cast<unsigned>(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                code |= static_cast<unsigned>(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                code |= static_cast<unsigned>(c - 'A' + 10);
            } else {
                failAt("invalid hex digit in \\u escape", mPos - 1);
            }
        }
        return code;
    }

    static void appendUtf8(std::string& out, unsigned code) {
        if (code < 0x80) {
            out += static_cast<char>(code);
        } else if (code < 0x800) {
            out += static_cast<char>(0xC0 | (code >> 6));
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else if (code < 0x10000) {
            out += static_cast<char>(0xE0 | (code >> 12));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (code >> 18));
            out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        }
    }

    void escape(std::string& out) {
        const size_t start = mPos - 1;
        if (atEnd()) {
            fail("unexpected end of input");
        }
        const char c = mText[mPos++];
        switch (c) {
            case '"': out += '"'; return;
            case '\\': out += '\\'; return;
            case '/': out += '/'; return;
            case 'b': out += '\b'; return;
            case 'f': out += '\f'; return;
            case 'n': out += '\n'; return;
            case 'r': out += '\r'; return;
            case 't': out += '\t'; return;
            case 'u': break;
            default: failAt("invalid escape", start);
        }
        unsigned code = hex4();
        if (code >= 0xDC00 && code <= 0xDFFF) {
            failAt("lone low surrogate", start);
        }
        if (code >= 0xD800 && code <= 0xDBFF) {
            if (mText.substr(mPos, 2) != "\\u") {
                failAt("lone high surrogate", start);
            }
            mPos += 2;
            const unsigned low = hex4();
            if (low < 0xDC00 || low > 0xDFFF) {
                failAt("invalid surrogate pair", start);
            }
            code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
        }
        appendUtf8(out, code);
    }

    void utf8(std::string& out) {
        const size_t length = utf8Sequence(mText.substr(mPos));
        if (length == 0) {
            fail("invalid UTF-8");
        }
        out.append(mText.substr(mPos, length));
        mPos += length;
    }

    std::string string() {
        ++mPos;
        std::string out;
        while (true) {
            if (atEnd()) {
                fail("unterminated string");
            }
            const auto c = static_cast<unsigned char>(mText[mPos]);
            if (c == '"') {
                ++mPos;
                return out;
            }
            if (c == '\\') {
                ++mPos;
                escape(out);
            } else if (c < 0x20) {
                fail("control character in string");
            } else if (c < 0x80) {
                out += static_cast<char>(c);
                ++mPos;
            } else {
                utf8(out);
            }
        }
    }

    [[nodiscard]] bool digit() const noexcept { return peek() >= '0' && peek() <= '9'; }

    LMJson number() {
        const size_t start = mPos;
        bool integer = true;
        if (peek() == '-') {
            ++mPos;
        }
        if (peek() == '0') {
            ++mPos;
        } else if (digit()) {
            while (digit()) {
                ++mPos;
            }
        } else {
            fail("invalid number");
        }
        if (peek() == '.') {
            integer = false;
            ++mPos;
            if (!digit()) {
                fail("invalid number");
            }
            while (digit()) {
                ++mPos;
            }
        }
        if (peek() == 'e' || peek() == 'E') {
            integer = false;
            ++mPos;
            if (peek() == '+' || peek() == '-') {
                ++mPos;
            }
            if (!digit()) {
                fail("invalid number");
            }
            while (digit()) {
                ++mPos;
            }
        }
        const char* first = mText.data() + start;
        const char* last = mText.data() + mPos;
        if (integer) {
            int64_t value = 0;
            const auto [ptr, ec] = std::from_chars(first, last, value);
            if (ec == std::errc{} && ptr == last) {
                return LMJson(value);
            }
        }
        double value = 0;
        const auto [ptr, ec] = std::from_chars(first, last, value);
        if (ec == std::errc::result_out_of_range && tooSmall({first, last})) {
            return LMJson(*first == '-' ? -0.0 : 0.0);
        }
        if (ec != std::errc{} || ptr != last || !std::isfinite(value)) {
            failAt("number out of range", start);
        }
        return LMJson(value);
    }
};

void dumpString(std::string& out, std::string_view text) {
    static constexpr char kHex[] = "0123456789abcdef";
    out += '"';
    for (size_t i = 0; i < text.size();) {
        const auto c = static_cast<unsigned char>(text[i]);
        if (c >= 0x80) {
            const size_t length = utf8Sequence(text.substr(i));
            out += length == 0 ? std::string_view("\xEF\xBF\xBD") : text.substr(i, length);
            i += length == 0 ? 1 : length;
            continue;
        }
        ++i;
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20 || c == 0x7F) {
                    out += "\\u00";
                    out += kHex[c >> 4];
                    out += kHex[c & 0xF];
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    out += '"';
}

void dumpDouble(std::string& out, double value) {
    if (!std::isfinite(value)) {
        out += "null";
        return;
    }
    if (value == 0 && std::signbit(value)) {
        out += "-0.0";
        return;
    }
    char buffer[64];
    const auto [ptr, ec] = std::to_chars(buffer, buffer + sizeof(buffer), value);
    out.append(buffer, ec == std::errc{} ? ptr : buffer);
}

void newline(std::string& out, int indent, int level) {
    if (indent < 0) {
        return;
    }
    out += '\n';
    out.append(static_cast<size_t>(indent) * static_cast<size_t>(level), ' ');
}

void dumpValue(std::string& out, const LMJson& json, int indent, int level) {
    switch (json.type()) {
        case LMJson::Type::Null:
            out += "null";
            return;
        case LMJson::Type::Bool:
            out += json.asBool() ? "true" : "false";
            return;
        case LMJson::Type::Number:
            if (json.isInteger()) {
                out += std::to_string(json.asInt());
            } else {
                dumpDouble(out, json.asNumber());
            }
            return;
        case LMJson::Type::String:
            dumpString(out, json.asString());
            return;
        case LMJson::Type::Array: {
            const auto& items = json.array();
            if (items.empty()) {
                out += "[]";
                return;
            }
            out += '[';
            for (size_t i = 0; i < items.size(); ++i) {
                if (i > 0) {
                    out += ',';
                }
                newline(out, indent, level + 1);
                dumpValue(out, items[i], indent, level + 1);
            }
            newline(out, indent, level);
            out += ']';
            return;
        }
        case LMJson::Type::Object: {
            const auto& members = json.object();
            if (members.empty()) {
                out += "{}";
                return;
            }
            out += '{';
            for (size_t i = 0; i < members.size(); ++i) {
                if (i > 0) {
                    out += ',';
                }
                newline(out, indent, level + 1);
                dumpString(out, members[i].first);
                out += indent < 0 ? ":" : ": ";
                dumpValue(out, members[i].second, indent, level + 1);
            }
            newline(out, indent, level);
            out += '}';
            return;
        }
    }
}

const LMJson& nullValue() {
    static const LMJson value;
    return value;
}

}

}

LMJson::LMJson() = default;

LMJson::LMJson(std::nullptr_t) {}

LMJson::LMJson(bool value) : mValue(value) {}

LMJson::LMJson(int value) : mValue(static_cast<int64_t>(value)) {}

LMJson::LMJson(int64_t value) : mValue(value) {}

LMJson::LMJson(double value) : mValue(value) {}

LMJson::LMJson(const char* value) : mValue(std::string(value ? value : "")) {}

LMJson::LMJson(std::string value) : mValue(std::move(value)) {}

LMJson::LMJson(std::string_view value) : mValue(std::string(value)) {}

LMJson::LMJson(Array value) : mValue(std::move(value)) {}

LMJson::LMJson(Object value) : mValue(std::move(value)) {}

LMJson LMJson::parse(std::string_view text) {
    return lmaic::json::Parser(text).run();
}

std::optional<LMJson> LMJson::tryParse(std::string_view text) {
    try {
        return parse(text);
    } catch (const LMJsonError&) {
        return std::nullopt;
    }
}

LMJson LMJson::load(const std::filesystem::path& path) {
    std::string text;
    try {
        text = LMFile::read(path);
    } catch (const LMFileError&) {
        throw LMJsonError("LMJson: cannot open " + LMFile::toUtf8(path));
    }
    try {
        return parse(text);
    } catch (const LMJsonError& error) {
        throw LMJsonError(LMFile::toUtf8(path) + ": " + error.what());
    }
}

bool LMJson::save(const std::filesystem::path& path, int indent) const {
    if (!lmaic::json::depthFits(*this, 0)) {
        return false;
    }
    try {
        lmaic::file::replaceAtomically(path, dump(indent) + '\n', lmaic::file::Mode::Private);
        return true;
    } catch (...) {
        return false;
    }
}

std::string LMJson::dump(int indent) const {
    std::string out;
    lmaic::json::dumpValue(out, *this, indent, 0);
    return out;
}

LMJson::Type LMJson::type() const noexcept {
    switch (mValue.index()) {
        case 0: return Type::Null;
        case 1: return Type::Bool;
        case 2:
        case 3: return Type::Number;
        case 4: return Type::String;
        case 5: return Type::Array;
        default: return Type::Object;
    }
}

bool LMJson::isNull() const noexcept { return type() == Type::Null; }

bool LMJson::isBool() const noexcept { return type() == Type::Bool; }

bool LMJson::isNumber() const noexcept { return type() == Type::Number; }

bool LMJson::isInteger() const noexcept { return std::holds_alternative<int64_t>(mValue); }

bool LMJson::isString() const noexcept { return type() == Type::String; }

bool LMJson::isArray() const noexcept { return type() == Type::Array; }

bool LMJson::isObject() const noexcept { return type() == Type::Object; }

bool LMJson::asBool(bool fallback) const noexcept {
    const auto* value = std::get_if<bool>(&mValue);
    return value ? *value : fallback;
}

double LMJson::asNumber(double fallback) const noexcept {
    if (const auto* value = std::get_if<int64_t>(&mValue)) {
        return static_cast<double>(*value);
    }
    if (const auto* value = std::get_if<double>(&mValue)) {
        return *value;
    }
    return fallback;
}

int64_t LMJson::asInt(int64_t fallback) const noexcept {
    if (const auto* value = std::get_if<int64_t>(&mValue)) {
        return *value;
    }
    if (const auto* value = std::get_if<double>(&mValue)) {
        if (std::isfinite(*value) && *value >= -9223372036854775808.0 && *value < 9223372036854775808.0) {
            return static_cast<int64_t>(*value);
        }
    }
    return fallback;
}

std::string LMJson::asString(std::string_view fallback) const {
    const auto* value = std::get_if<std::string>(&mValue);
    return value ? *value : std::string(fallback);
}

const LMJson& LMJson::operator[](std::string_view key) const& {
    if (const auto* members = std::get_if<Object>(&mValue)) {
        for (const auto& [name, value] : *members) {
            if (name == key) {
                return value;
            }
        }
    }
    return lmaic::json::nullValue();
}

const LMJson& LMJson::operator[](size_t index) const& {
    if (const auto* items = std::get_if<Array>(&mValue)) {
        if (index < items->size()) {
            return (*items)[index];
        }
    }
    return lmaic::json::nullValue();
}

LMJson& LMJson::operator[](std::string_view key) & {
    if (isNull()) {
        mValue = Object{};
    }
    auto* members = std::get_if<Object>(&mValue);
    if (!members) {
        throw LMJsonError("LMJson: operator[](key) on a non-object value");
    }
    for (auto& [name, value] : *members) {
        if (name == key) {
            return value;
        }
    }
    return members->emplace_back(std::string(key), LMJson()).second;
}

LMJson& LMJson::operator[](size_t index) & {
    if (isNull()) {
        mValue = Array{};
    }
    auto* items = std::get_if<Array>(&mValue);
    if (!items) {
        throw LMJsonError("LMJson: operator[](index) on a non-array value");
    }
    if (index >= items->size()) {
        items->resize(index + 1);
    }
    return (*items)[index];
}

void LMJson::push(LMJson value) {
    if (isNull()) {
        mValue = Array{};
    }
    auto* items = std::get_if<Array>(&mValue);
    if (!items) {
        throw LMJsonError("LMJson: push on a non-array value");
    }
    items->push_back(std::move(value));
}

bool LMJson::erase(std::string_view key) {
    auto* members = std::get_if<Object>(&mValue);
    if (!members) {
        return false;
    }
    for (auto it = members->begin(); it != members->end(); ++it) {
        if (it->first == key) {
            members->erase(it);
            return true;
        }
    }
    return false;
}

bool LMJson::contains(std::string_view key) const noexcept {
    if (const auto* members = std::get_if<Object>(&mValue)) {
        for (const auto& member : *members) {
            if (member.first == key) {
                return true;
            }
        }
    }
    return false;
}

size_t LMJson::size() const noexcept {
    if (const auto* items = std::get_if<Array>(&mValue)) {
        return items->size();
    }
    if (const auto* members = std::get_if<Object>(&mValue)) {
        return members->size();
    }
    return 0;
}

const LMJson::Array& LMJson::array() const noexcept {
    static const Array empty;
    const auto* items = std::get_if<Array>(&mValue);
    return items ? *items : empty;
}

const LMJson::Object& LMJson::object() const noexcept {
    static const Object empty;
    const auto* members = std::get_if<Object>(&mValue);
    return members ? *members : empty;
}

bool LMJson::operator==(const LMJson& other) const noexcept {
    if (type() != other.type()) {
        return false;
    }
    switch (type()) {
        case Type::Null:
            return true;
        case Type::Bool:
            return asBool() == other.asBool();
        case Type::Number:
            if (isInteger() && other.isInteger()) {
                return asInt() == other.asInt();
            }
            return asNumber() == other.asNumber();
        case Type::String:
            return std::get<std::string>(mValue) == std::get<std::string>(other.mValue);
        case Type::Array: {
            const auto& left = array();
            const auto& right = other.array();
            if (left.size() != right.size()) {
                return false;
            }
            for (size_t i = 0; i < left.size(); ++i) {
                if (!(left[i] == right[i])) {
                    return false;
                }
            }
            return true;
        }
        case Type::Object: {
            const auto& left = object();
            if (left.size() != other.size()) {
                return false;
            }
            for (const auto& [name, value] : left) {
                if (!other.contains(name) || !(value == other[name])) {
                    return false;
                }
            }
            return true;
        }
    }
    return false;
}
// LMAIC framework
