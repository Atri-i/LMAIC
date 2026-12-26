# LMFile

[Contents](README.md) · [Русский](../ru/LMFile.md)

Reads and writes whole files, replaces a file safely, converts paths to and from UTF-8, and encodes Base64.

**Enable:** base module, always there. Header: `<LMAIC/LMFile.h>`.

## Example

```cpp
#include <LMAIC/LMFile.h>

#include <filesystem>
#include <iostream>

int main() {
    const auto path = std::filesystem::temp_directory_path() / "luna-notes.txt";
    try {
        LMFile::writeAtomic(path, "first line\n");
        LMFile::append(path, "second line\n");
        std::cout << LMFile::read(path);
    } catch (const LMFileError& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::filesystem::remove(path);

    if (!LMFile::tryRead(path)) std::cout << "the file is gone\n";
    std::cout << LMFile::toBase64("Luna") << '\n';
}
```

It prints `first line`, `second line`, `the file is gone` and `THVuYQ==`.

## API

Everything is in the namespace `LMFile`; the exception `LMFileError` is outside it.

| Function | What it does |
|---|---|
| `read(path)` | returns the whole file as `std::string`; throws if it cannot |
| `tryRead(path)` | the same, but gives `std::nullopt` instead of `LMFileError` |
| `write(path, bytes)` | creates the file or overwrites it in place |
| `writeAtomic(path, bytes)` | writes a temporary file next to the target, then renames it over the target |
| `append(path, bytes)` | adds to the end; creates the file if there is none |
| `toUtf8(path)` | `std::filesystem::path` to a UTF-8 string |
| `fromUtf8(text)` | a UTF-8 string to `std::filesystem::path` |
| `toBase64(bytes)` | standard Base64 with `=` padding, in one line |
| `fromBase64(text)` | the bytes, or `std::nullopt` for bad text |

## Behaviour to know

- Bytes go through unchanged: no newline conversion, no encoding check, no byte order mark handling.
- Missing folders are not created. Call `std::filesystem::create_directories` first.
- `write` empties the file before it writes. If the program stops halfway, the old content is lost. For settings and other
  important files use `writeAtomic`: readers see either the old file or the new one.
- `writeAtomic` flushes the file data to disk before the rename. On Linux it does not flush the folder, so after a power
  failure the old file may still be there.
- `writeAtomic` makes a new file. Hard links to the old one keep the old content.
- If the target is a symbolic link, `writeAtomic` keeps the link and replaces the file it points to, also through several links.
  If a link points to a file which does not exist yet, that file is created. Links that lead in a circle give an error.
- `tryRead` hides the reason: "no such file" and "no permission" look the same.
- `fromBase64` also accepts the URL-safe alphabet (`-` and `_`), spaces and line breaks, and missing padding.
  Other characters, or data after `=`, give `std::nullopt`.

## Errors

`read`, `write`, `writeAtomic` and `append` throw `LMFileError`, which is based on [`LMException`](LMException.md). The text names the path and
the system reason, for example `LMFile: cannot open /no/such: No such file or directory`.
If `writeAtomic` fails, it deletes its temporary file and leaves the target as it was.

## Threads

The functions can be called from any thread. Several `writeAtomic` calls to one path are safe: each has its own temporary
file, and the last rename wins. `write` and `append` have no locks, so protect a shared file yourself.

## Linux and Windows

| | Linux | Windows |
|---|---|---|
| Permissions of a new file | `write`, `append`: `0644` minus umask; `writeAtomic`: `0666` minus umask | inherited from the folder |
| Permissions when `writeAtomic` replaces a file | the mode is kept; owner and ACL are not copied | taken from the folder again |
| Symbolic links in `writeAtomic` | followed | followed when built with Visual Studio; a MinGW build does not see links and replaces them |
| Target is open in another program | does not matter | `writeAtomic` retries for a moment, then throws |
| Language of the system reason | the C locale of the program | the system language |

For text from users or JSON use `fromUtf8` and `toUtf8`, not `path.string()`: on Windows the latter uses the local code page.
