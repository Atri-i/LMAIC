# LMBootScreen

[Contents](README.md) · [Русский](../ru/LMBootScreen.md)

Draws an animated start or shutdown screen for the terminal: two chips joined by lines, with modules lighting up around them as they get ready.

**Enable:** base module, always there. Header: `<LMAIC/LMBootScreen.h>`.

## Example

```cpp
#include <LMAIC/LMBanner.h>
#include <LMAIC/LMBootScreen.h>
#include <LMAIC/LMLogger.h>

#include <algorithm>
#include <chrono>
#include <string>
#include <thread>

int main() {
    const bool color = LMBanner::colorWanted();
    const std::string back = "\x1b[" + std::to_string(LMBootScreen::kHeight) + "A\x1b[J";
    constexpr int kFrames = 40;

    LMBootFrame frame;
    frame.label = "Luna 1.0";
    frame.framework = {{"Logger", "", LMBootState::Ready}, {"Http", "", LMBootState::Ready}};
    frame.modules = {{"Settings", "loaded", LMBootState::Ready}, {"Network", "offline", LMBootState::Failed}};

    for (int i = 0; i <= kFrames; ++i) {
        const double done = static_cast<double>(i) / kFrames;
        for (auto& module : frame.framework) module.link = std::min(1.0, done * 3);
        frame.bus = std::clamp(done * 3 - 1, 0.0, 1.0);
        for (auto& module : frame.modules) module.link = std::clamp(done * 3 - 2, 0.0, 1.0);
        frame.time = i * 0.04;
        frame.still = i == kFrames;
        frame.status = frame.still ? "ready" : "starting...";
        LMLogger::global().raw((i > 0 ? back : "") + LMBootScreen::render(frame, color));
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
    }
}
```

The module only turns a frame into text. The timing, the output and the return of the cursor are up to you, as above. If a log file is open, `raw`
writes every frame into it, so open the file after the animation.

## API

| Name | What it does |
|---|---|
| `LMBootScreen::render(frame, color)` | the whole frame: 20 lines, at most 79 columns |
| `LMBootScreen::renderLine(module, color)` | one module as one line without a line break at the end, for a narrow window or a log |
| `kWidth`, `kHeight` | 79 and 20 |
| `kMaxModules`, `kMaxFramework` | 12 and 6; the rest are not drawn |

| `LMBootFrame` field | Meaning |
|---|---|
| `framework` | modules to the left of the left chip, from top to bottom |
| `modules` | modules around the right chip |
| `bus` | the lines between the chips: `0` not started, `1` joined |
| `label` | text in the right chip, up to 23 characters |
| `status` | the line at the bottom |
| `time` | seconds since the start; it moves the lights |
| `still` | no moving lights |
| `alert` | the status line is shown as an error |

| `LMBootModule` field | Meaning |
|---|---|
| `title` | the name |
| `detail` | more about it; shown when `link` reaches 1 |
| `state` | `Waiting`, `Ready`, `Off` or `Failed` |
| `link` | how far it is connected, from `0` to `1` |

Places in `modules`: 0 top right, 1 bottom right, 2 and 3 top left, 4 and 5 bottom left, 6 to 11 down the right side.

## Behaviour to know

- The block letters in both chips are built in and cannot be changed. Put the name of your program into `label`.
- Long text is cut with `…`. There are 7 characters for `framework`, 25 for places 0 and 1, 31 for 2 to 5 (name and detail together), and 17 for 6 to 11.
- A failed module is shown as failed only after its `link` becomes greater than 0.
- `Waiting` and `Off` look the same.
- Spaces at the end of lines are removed, so clear the old frame before the next one (`\x1b[J` in the example).
- Width is counted in code points. Emoji and other wide characters will shift the picture.
- The window size is not checked. In a window narrower than 79 columns use `renderLine`.

## Errors

The module has no errors of its own. Values of `link` and `bus` outside the range from 0 to 1 are brought back into it.

## Threads

`render` and `renderLine` can be called from any thread. Do not change a frame while another thread draws it.

## Linux and Windows

The text is the same. On Windows print it through `LMLogger::global().raw()`, and call `LMBanner::colorWanted()` first: it switches on colour and cursor codes in the console.
