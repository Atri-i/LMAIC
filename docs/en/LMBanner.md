# LMBanner

[Contents](README.md) · [Русский](../ru/LMBanner.md)

Draws a start banner for the terminal: the LMAIC logo on the left, a title and information about the system on the right.

**Enable:** base module, always there. Header: `<LMAIC/LMBanner.h>`.

## Example

```cpp
#include <LMAIC/LMBanner.h>
#include <LMAIC/LMLogger.h>

#include <vector>

int main() {
    std::vector<LMBannerField> fields = {{"App", "Luna 1.0"}};
    for (const auto& field : LMBanner::systemFields()) fields.push_back(field);
    LMLogger::global().raw(LMBanner::render("Luna", fields, LMBanner::colorWanted()));
}
```

`raw` writes the banner without the time and also puts it into the log file, if one is open. Without colours the beginning looks like this:

```
        ▄  ▄  ▄  ▄  ▄  ▄         Luna
     ▄▄▄█▄▄█▄▄█▄▄█▄▄█▄▄█▄▄▄      ----
  ▀▀▀█                    █▀▀▀   App: Luna 1.0
```

## API

| Name | What it does |
|---|---|
| `LMBannerField{key, value}` | one line on the right |
| `LMBanner::systemFields()` | OS, kernel, architecture, CPU, memory, compiler, LMAIC version, modules |
| `LMBanner::render(title, fields, color)` | the banner as text; it prints nothing itself |
| `LMBanner::colorWanted()` | whether colours should be used |
| `LMBanner::version()` | the LMAIC version |
| `LMBanner::modules()` | the optional modules in this build, separated by spaces |

## Behaviour to know

- `colorWanted` is `false` if the variable `NO_COLOR` is set, even to an empty value. Otherwise `LMAIC_COLOR` turns colours on, and `TERM=dumb` turns them off.
- **`colorWanted` does not check whether the output is a terminal.** If you send the output to a file, the colour codes go there too. Pass `false` yourself or set `NO_COLOR`.
- Colours are 24-bit; an old terminal may show them wrongly.
- The logo is 30 columns wide and cannot be changed. Long lines on the right are not cut, so a narrow window will wrap them.
- Fields that the system does not give are left out. On Linux this can happen to the CPU name on ARM.
- The field `Modules` names the base modules, which are always there: `Logger`, `File`, `Http`, `Image`, `String`, `Text`, `Util`, `Exception`, `Banner`, `BootScreen`. After them come the optional ones from `modules()`.
- A module that CMake skipped, because its library was missing, is not in the list.

## Errors

The module has no errors of its own. If something about the system cannot be found out, that field is missing.

## Threads

The functions can be called from any thread.

## Linux and Windows

| | Linux | Windows |
|---|---|---|
| Source of the information | `/etc/os-release`, `/proc`, `uname` | the registry and system functions |
| Colours | always considered supported | `colorWanted` also switches on colour codes in the console; if that fails, it returns `false` (unless `LMAIC_COLOR` is set) |

On Windows print the banner through `LMLogger::global().raw()`: it shows UTF-8 correctly, while `std::cout` depends on the console code page.
