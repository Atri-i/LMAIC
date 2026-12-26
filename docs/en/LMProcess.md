# LMProcess

[Contents](README.md) · [Русский](../ru/LMProcess.md)

Runs other programs: get their output, feed their input, limit their time, or start them and forget. There is no shell in between, so spaces and quotes in arguments are safe.

## Enable

Optional module `Process`:

```cmake
set(LMAIC_MODULES Process)
add_subdirectory(third_party/LMAIC)
target_link_libraries(app PRIVATE LMAIC::LMAIC)
```

It has no dependencies besides the system. The module `Desktop` turns it on by itself. See [Building](Building.md).

## Example

```cpp
#include <LMAIC/LMProcess.h>

#include <chrono>
#include <iostream>

using namespace std::chrono_literals;

int main() {
    try {
        const auto result = LMProcess::run({"sort"}, {.timeout = 2s, .input = "pear\napple\n"});
        if (result.ok()) {
            std::cout << result.out;
        } else if (result.timedOut) {
            std::cerr << "sort took too long\n";
        } else {
            std::cerr << "sort returned " << result.exitCode << ": " << result.err;
        }
    } catch (const LMProcessError& error) {
        std::cerr << error.what() << '\n';
    }
}
```

## API

| Function | What it does |
|---|---|
| `LMProcess::run(argv, options)` | Start the program, wait for it, return an `LMProcessResult` |
| `LMProcess::spawnDetached(argv)` | Start the program and return at once. `false` if it could not be started |
| `LMProcess::which(program)` | Find a program in `PATH`, `std::nullopt` if there is none. A name with a path separator is checked as it is |

`LMProcessOptions`:

| Field | Default | Meaning |
|---|---|---|
| `timeout` | `0` | Time limit, `0` means none |
| `input` | empty | Bytes for stdin, which is closed after them. Empty means an empty stdin |
| `env` | empty | Strings `"NAME=value"` added to the current environment. They replace variables with the same name |
| `workdir` | empty | Working directory of the program. Empty means the current one |

`LMProcessResult`:

| Field | Meaning |
|---|---|
| `exitCode` | Exit code, `-1` if the program crashed or was killed |
| `out`, `err` | Everything it wrote to stdout and stderr, byte for byte |
| `timedOut` | The time limit was reached |
| `ok()` | Exit code `0` and no timeout |

```cpp
if (const auto git = LMProcess::which("git")) {
    std::cout << "git is " << git->string() << '\n';
}
if (!LMProcess::spawnDetached({"xdg-open", "https://example.com"})) {
    std::cerr << "cannot open the browser\n";
}
```

## Things that may surprise

- `run()` blocks the calling thread. In a program with an event loop use the pool: `co_await LMRunInPool([] { return LMProcess::run({"git", "status"}); })`, see [LMAsync](LMAsync.md).
- A non-zero exit code is not an exception. Look at `ok()` or `exitCode`.
- The output is collected in memory without a limit, and you get it only at the end.
- A running `run()` can be stopped only by its `timeout`.
- `run()` waits for the program itself, not for its children. If the program leaves a child behind that keeps stdout open, `run()` still returns. After a timeout it is different: `run()` returns only when the whole group has ended or has been killed, at most about 200 ms after the limit.
- `argv[0]` is looked up in the `PATH` of your program. A `PATH` in `env` does not change the search.
- Shell features such as `*`, `|` and `$HOME` do not work. If you need them, run a shell: `{"sh", "-c", "..."}`. Never build that string from untrusted text.
- `spawnDetached()` throws away the output of the program and takes no options.

## Errors

`LMProcessError` (derives from `std::runtime_error`, not from `LMException`) means that the program did not start or the system failed. Typical texts:

| Text | Reason |
|---|---|
| `empty argv` | No program name |
| `program not found: <name>` | Not in `PATH`, or no such file |
| `program not executable: <name>` | The file exists but cannot be run |
| `workdir not found: <path>` | No such directory |
| `unsafe argument for batch file: <name>` | Windows only, see below |

`spawnDetached()` returns `false` instead of throwing these errors.

## Threads

All functions may be called from any number of threads at the same time.

## Linux and Windows

| | Linux | Windows |
|---|---|---|
| How a program is started | `posix_spawnp`, in its own process group | `CreateProcessW` without a console window, in its own job |
| Timeout | `SIGTERM` to the whole group, 200 ms later `SIGKILL` to all that is left of it. `exitCode` is `-1`, or the code the program returned if it handled `SIGTERM` | All its processes are ended at once, `exitCode` is `-1` |
| Crash | Killed by a signal: `-1` | A system error code (`0xC…`): `-1` |
| Program names | An executable file | `.exe` may be left out, extensions come from `PATHEXT` |
| Relative program path with `workdir` | Counted from `workdir` | Counted from `workdir` |
| Scripts | Need the execute permission and a `#!` line | `.bat` and `.cmd` work, but arguments with `"`, `%` or line breaks are refused, because `cmd.exe` could run them as commands |
| NUL inside an argument | The argument is cut there | `LMProcessError` |
| Output | As written | As written, so lines usually end with `\r\n`, and the encoding is up to the program |
| `spawnDetached` | A new session. One small waiting thread in your program for each started program | A new process group |

Linux needs glibc 2.34 or newer. With a kernel older than 5.3, or where `pidfd_open` is forbidden, the end of a program is noticed by polling every 2 to 20 ms.

On Linux, do not set `SIGCHLD` to `SIG_IGN` and do not call `waitpid(-1, …)` elsewhere in your program: the exit code is lost then and becomes `-1`.
