// LMAIC framework
#include <LMAIC/LMException.h>
#include <LMAIC/LMFile.h>
#include <LMAIC/LMJson.h>
#include <LMAIC/LMText.h>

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

class CustomError : public LMException {
public:
    using LMException::LMException;
};

}

int main() {
    try {
        throw LMException("plain");
    } catch (const std::exception& e) {
        expect(std::string(e.what()) == "plain", "what() is the message");
        expect(dynamic_cast<const LMException&>(e).cause() == nullptr, "no cause outside a handler");
        std::string out;
        lmaic::text::append(out, e);
        expect(out == "(LMException) plain", "formatted without cause: " + out);
    }

    try {
        try {
            throw std::runtime_error("disk full");
        } catch (...) {
            try {
                throw CustomError("cannot save");
            } catch (...) {
                throw LMException("diary entry lost");
            }
        }
    } catch (const LMException& e) {
        expect(e.cause() != nullptr, "cause captured from the active exception");
        std::string out;
        lmaic::text::append(out, e);
        const std::string expected =
            "(LMException) diary entry lost\nCaused by: ((anonymous namespace)::CustomError) cannot save\nCaused by: (std::runtime_error) disk full";
        expect(out == expected, "cause chain formatted: " + out);
    }

    try {
        throw LMException("explicit", nullptr);
    } catch (const LMException& e) {
        expect(e.cause() == nullptr, "explicit null cause");
    }

    bool caught = false;
    try {
        (void)LMJson::parse("{");
    } catch (const LMException&) {
        caught = true;
    }
    expect(caught, "LMJsonError is an LMException");
    caught = false;
    try {
        (void)LMFile::read("/nonexistent/lmaic/file");
    } catch (const LMException&) {
        caught = true;
    }
    expect(caught, "LMFileError is an LMException");

    if (gFailures == 0) std::cout << "LMException: all tests passed\n";
    return gFailures == 0 ? 0 : 1;
}
