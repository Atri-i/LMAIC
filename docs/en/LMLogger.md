# LMLogger

[Contents](README.md) · [Русский](../ru/LMLogger.md)

Writes log lines to the terminal and, if you want, to a file. `LMLogWriter` collects one line, `LMLogLevel` is its level.

**Enable:** base module, always there. Header: `<LMAIC/LMLogger.h>` (it includes `LMLogWriter.h` and `LMLogLevel.h`).

## Example

```cpp
#include <LMAIC/LMException.h>
#include <LMAIC/LMLogger.h>

int main() {
    LMLogger::setLogFileForGlobal("app.log");

    LMLogger::info("App") << "started, version " << 1.5;
    LMLogger::warn("App") << "disk is almost full";
    LMLOG_DEBUG("App") << "printed only in debug mode";

    try {
        throw LMException("cannot open the door");
    } catch (const std::exception& error) {
        LMLogger::err("App") << error;
    }
}
```

The output looks like this:

```
[12:00:00][app][Logger][INFO]: Log file: app.log
[12:00:00][app][App][INFO]: started, version 1.5
[12:00:00][app][App][WARN]: disk is almost full
[12:00:00][app][App][ERR]: (LMException) cannot open the door
```

The parts are: local time, thread name, tag, level, text.

## API

| Name | What it does |
|---|---|
| `LMLogger::info`, `warn`, `err`, `debug`, `trace` `(tag)` | start a line in the global logger; add text with `<<` |
| `LMLOG_DEBUG(tag)`, `LMLOG_TRACE(tag)` | the same, but only when the debug or trace mode is on; otherwise the text is not even computed |
| `LMLogger::global()` | the global logger |
| `LMLogger::setLogFileForGlobal(path)`, `setLogFile(path)` | also write to a file |
| `logFile()` | the path of the open file, or `std::nullopt` |
| `setPrefix(text)`, `prefix()` | text at the start of every line |
| `raw(text)` | writes text as it is: no time, no prefix, no line break added |
| `setDebugMode(on)`, `setTraceMode(on)`, `isDebug()`, `isTrace()` | the modes for the macros |
| `LMLogger logger;`, `logger.log(level, tag)` | a separate logger with its own file and prefix |
| `lmLogLevelName(level)` | `INFO`, `WARN`, `ERR`, `DEBUG` or `TRACE` |

`<<` accepts strings, numbers, anything that a standard stream can print, types with `toStdString()`, and exceptions. An exception is printed with its
type and, for [`LMException`](LMException.md), with the chain of causes.

## Behaviour to know

- **`debug` and `trace` always write.** Only the macros `LMLOG_DEBUG` and `LMLOG_TRACE` look at the modes. Levels are labels: there is no
  "warnings and above" filter.
- Debug mode is on at start if LMAIC was built without `NDEBUG`, that is, not as Release. In a Release build, set the environment variable
  `LMAIC_DEBUG` (any value, even an empty one). Trace mode is turned on by `LMAIC_TRACE`.
- The debug and trace modes are common to all loggers, even if you call `setDebugMode` on a separate one.
- Opening a log file **erases** its old content. There is no rotation. Lines have the time but no date.
- Everything goes to standard output, not to the error stream.
- The text is written as it is, with line breaks and terminal codes. If it comes from strangers, for example from the network, remove control characters first: they can imitate other lines or change the terminal.
- A line is written when its statement ends. If you keep the writer in a variable, it is written when the variable goes away.
- A line with no text after the tag prints the tag as the text: `LMLogger::info("Ready");`.
- `std::chrono::seconds` is printed as a date and paths are printed in quotes; see [LMText](LMString.md#behaviour-to-know).

## Errors

Logging does not throw because of output problems: a line that cannot be written is lost. If the log file cannot be opened, the logger writes a warning
to the terminal, `logFile()` returns `std::nullopt`, and the program goes on. If another file was open before, it is closed.

## Threads

Any thread can log: a line is written whole, and lines do not mix. Files, prefixes and `raw` are protected too.
`setDebugMode` and `setTraceMode` are not: call them at the start, before other threads log.

Each line is flushed at once, so the last lines survive a crash of the program, but thousands of lines per second will cost time.

## Linux and Windows

| | Linux | Windows |
|---|---|---|
| Thread name | the system name, at most 15 characters; by default the program name | the thread description; if there is none, the program name |
| Text in the terminal | bytes as they are | UTF-8 shown correctly in the console, whatever its code page |
| Log file | `\n` line ends | `\n` line ends too; other programs can read or delete the file while it is open |
