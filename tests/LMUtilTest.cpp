// LMAIC framework
#include <LMAIC/LMUtil.h>

#include <iostream>
#include <memory>
#include <string>
#include <stdexcept>
#include <variant>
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
    std::optional<int> some = 5;
    std::optional<int> none;
    expect(LMRequire(some, "x") == 5, "require lvalue");
    LMRequire(some, "x") = 7;
    expect(*some == 7, "require returns reference");
    const std::optional<std::string> constant = "c";
    expect(LMRequire(constant, "x") == "c", "require const");
    auto moved = LMRequire(std::optional<std::unique_ptr<int>>(std::make_unique<int>(3)), "x");
    expect(moved && *moved == 3, "require rvalue moves");
    try {
        LMRequire(none, "chat_id is required");
        expect(false, "require throws");
    } catch (const LMException& e) {
        expect(std::string(e.what()) == "chat_id is required", "require message");
    }
    int target = 1;
    expect(LMRequire(&target, "x") == &target, "require pointer");
    bool threw = false;
    try {
        LMRequire(static_cast<int*>(nullptr), "null");
    } catch (const LMException&) {
        threw = true;
    }
    expect(threw, "require null pointer throws");

    int calls = 0;
    expect(LMValueOrElse(some, [&] { ++calls; return 0; }) == 7, "value or else keeps value");
    expect(calls == 0, "fallback not called");
    expect(LMValueOrElse(none, [&] { ++calls; return 42; }) == 42, "value or else fallback");
    expect(calls == 1, "fallback called once");

    const std::vector<std::string> names = {"a", "b"};
    expect(LMContains(names, "b"), "contains");
    expect(!LMContains(names, "c"), "not contains");

    int x = 1;
    try {
        LM_ASSERT(x == 1);
    } catch (...) {
        expect(false, "assert passes");
    }
    try {
        LM_ASSERT(x == 2);
        expect(false, "assert throws");
    } catch (const LMException& e) {
        expect(std::string(e.what()) == "assertion failed: x == 2", "assert message");
    }
    try {
        LM_ASSERTX(x > 5, "x must be big");
        expect(false, "assertx throws");
    } catch (const LMException& e) {
        expect(std::string(e.what()) == "assertion failed: x > 5: x must be big", "assertx message");
    }

    std::string log;
    {
        LM_DEFER { log += "a"; };
        LM_DEFER { log += "b"; };
        log += "x";
    }
    expect(log == "xba", "defer order");
    bool ran = false;
    try {
        LM_DEFER { ran = true; };
        throw std::runtime_error("boom");
    } catch (const std::runtime_error&) {
    }
    expect(ran, "defer on exception");

    int onceCount = 0;
    for (int i = 0; i < 3; ++i) {
        LM_DO_ONCE { ++onceCount; }
    }
    expect(onceCount == 1, "do once");

    std::variant<int, std::string> v = std::string("hi");
    auto visited = std::visit(LMOverloaded { [](int) { return std::string("int"); }, [](const std::string& s) { return s; } }, v);
    expect(visited == "hi", "overloaded");

    int lazyCalls = 0;
    LMLazy<std::vector<int>> lazy = [&] { ++lazyCalls; return std::vector<int> {1, 2, 3}; };
    expect(!lazy.hasValue() && lazyCalls == 0, "lazy not evaluated early");
    expect(lazy->size() == 3 && (*lazy)[1] == 2, "lazy value");
    lazy->push_back(4);
    expect(lazy->size() == 4 && lazyCalls == 1, "lazy evaluated once");
    lazy = std::vector<int> {9};
    expect(lazy->size() == 1 && lazyCalls == 1, "lazy assign");
    lazy.reset();
    expect(lazy->size() == 3 && lazyCalls == 2, "lazy reset");
    LMLazy<int> failing = []() -> int { throw std::runtime_error("x"); };
    bool lazyThrew = false;
    try {
        (void)*failing;
    } catch (const std::runtime_error&) {
        lazyThrew = true;
    }
    expect(lazyThrew && !failing.hasValue(), "lazy rethrows and stays empty");

    struct Plain { int a; double b; const char* c; };
    Plain plain { 5, 1.5, "x" };
    LMZero(plain);
    expect(plain.a == 0 && plain.b == 0.0 && plain.c == nullptr, "zero");

    static_assert(!std::is_copy_constructible_v<LMNonCopyable>);
    static_assert(LMFactory<decltype([] { return 1; }), long>);
    static_assert(!LMFactory<decltype([] { return "s"; }), int>);

    if (gFailures == 0) std::cout << "LMUtil: all tests passed\n";
    return gFailures == 0 ? 0 : 1;
}

