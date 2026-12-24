# LMException

[Contents](README.md) · [Русский](../ru/LMException.md)

An exception that remembers which error caused it. The logger prints the whole chain.

**Enable:** base module, always there. Header only: `<LMAIC/LMException.h>`.

## Example

```cpp
#include <LMAIC/LMException.h>
#include <LMAIC/LMFile.h>
#include <LMAIC/LMLogger.h>

#include <string>

std::string loadSettings() {
    try {
        return LMFile::read("/no/such/settings.json");
    } catch (const LMFileError&) {
        throw LMException("settings were not loaded");
    }
}

int main() {
    try {
        loadSettings();
    } catch (const std::exception& error) {
        LMLogger::err("App") << error;
    }
}
```

On Linux it prints:

```
[12:00:00][app][App][ERR]: (LMException) settings were not loaded
Caused by: (LMFileError) LMFile: cannot open /no/such/settings.json: No such file or directory
```

## API

| Name | What it does |
|---|---|
| `LMException(message)` | takes the error that is being handled right now as its cause |
| `LMException(message, cause)` | takes the given `std::exception_ptr`; `nullptr` means no cause |
| `what()` | the message, without causes |
| `cause()` | the cause as `std::exception_ptr`; empty if there is none |

Your own type gets the same behaviour:

```cpp
#include <LMAIC/LMException.h>

#include <iostream>

class DoorError : public LMException {
public:
    using LMException::LMException;
};

int main() {
    try {
        throw DoorError("the door is locked");
    } catch (const LMException& error) {
        std::cout << error.what() << ", cause: " << (error.cause() ? "yes" : "no") << '\n';
    }
}
```

## Behaviour to know

- The cause is taken by itself only inside a `catch` block (or a function called from it). Outside there is no cause.
- `what()` does not include the causes. To get the full text, log the exception or call `lmaic::text::appendException` from
  [LMText](LMString.md#lmtext).
- The printed chain has at most 8 causes. It continues only through `LMException` and types based on it; any other exception ends it.
  A cause that is not a `std::exception` is shown as `unknown exception`.
- There is no stack trace.

## Errors

`LMException` is based on `std::runtime_error`, so `catch (const std::exception&)` catches it. `LMFileError`, `LMJsonError` and `LMCancelled` are
based on `LMException`. `LMHttpError`, `LMProcessError`, `LMAudioError`, `LMSpeechError` and `LMDesktopError` are **not**: they come
straight from `std::runtime_error`.

## Threads

An exception can be passed to another thread through `std::exception_ptr`; the cause goes with it.

## Linux and Windows

The behaviour is the same. The type name is printed in a readable form with GCC, Clang and MinGW; the code for Visual Studio prints the name the compiler gives.
