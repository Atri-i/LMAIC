// LMAIC framework
#include "LMAIC/LMDesktop.h"

#include "LMKeys.h"

#include <dwmapi.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <regex>
#include <thread>
#include <vector>

namespace {

using namespace std::chrono_literals;
using lmaic::windows::Handle;
using lmaic::windows::narrow;
using lmaic::windows::widen;

std::string windowId(HWND window) {
    char buffer[24];
    std::snprintf(buffer, sizeof(buffer), "0x%llx", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(window)));
    return buffer;
}

HWND parseWindow(const std::string& window) {
    static const std::regex pattern("(0x[0-9a-fA-F]{1,16}|[0-9]{1,19})");
    if (!std::regex_match(window, pattern)) {
        throw LMDesktopError("Некорректный идентификатор окна.");
    }
    return reinterpret_cast<HWND>(static_cast<std::uintptr_t>(std::stoull(window, nullptr, window.starts_with("0x") ? 16 : 10)));
}

struct Shortcut {
    std::vector<WORD> modifiers{};
    WORD key = 0;
};

Shortcut parseShortcut(const std::string& shortcut) {
    static const std::regex pattern("[A-Za-z0-9_][A-Za-z0-9_+\\-]*");
    if (shortcut.size() > 128 || !std::regex_match(shortcut, pattern)) {
        throw LMDesktopError("Некорректное сочетание клавиш.");
    }
    Shortcut result;
    std::string_view rest = shortcut;
    for (auto plus = rest.find('+'); plus != std::string_view::npos; plus = rest.find('+')) {
        const auto modifier = lmaic::windows::modifierFor(rest.substr(0, plus));
        if (!modifier) throw LMDesktopError("Некорректное сочетание клавиш.");
        result.modifiers.push_back(*modifier == MOD_WIN ? VK_LWIN : *modifier == MOD_CONTROL ? VK_CONTROL : *modifier == MOD_ALT ? VK_MENU : VK_SHIFT);
        rest.remove_prefix(plus + 1);
    }
    const auto key = lmaic::windows::keyFor(rest);
    if (!key) throw LMDesktopError("Неизвестная клавиша: " + std::string(rest));
    result.key = static_cast<WORD>(*key);
    return result;
}

bool extendedKey(WORD key) noexcept {
    return (key >= VK_PRIOR && key <= VK_DOWN) || key == VK_INSERT || key == VK_DELETE || key == VK_LWIN || key == VK_RWIN ||
           key == VK_APPS || key == VK_DIVIDE || key == VK_RMENU || key == VK_RCONTROL || (key >= VK_BROWSER_BACK && key <= VK_LAUNCH_APP2);
}

INPUT keyInput(WORD key, bool down) noexcept {
    INPUT input{};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = key;
    input.ki.wScan = static_cast<WORD>(::MapVirtualKeyW(key, MAPVK_VK_TO_VSC));
    input.ki.dwFlags = (extendedKey(key) ? KEYEVENTF_EXTENDEDKEY : 0) | (down ? 0 : KEYEVENTF_KEYUP);
    return input;
}

void send(std::vector<INPUT>& inputs) {
    if (::SendInput(static_cast<UINT>(inputs.size()), inputs.data(), sizeof(INPUT)) != inputs.size()) {
        throw LMDesktopError("Windows не приняла ввод: у окна больше прав или экран заблокирован.");
    }
}

HWND foreground() {
    const HWND window = ::GetForegroundWindow();
    if (!window) throw LMDesktopError("Нет активного окна.");
    return window;
}

std::wstring titleOf(HWND window) {
    std::wstring title(512, L'\0');
    title.resize(static_cast<std::size_t>(::GetWindowTextW(window, title.data(), static_cast<int>(title.size()))));
    return title;
}

bool cloaked(HWND window) noexcept {
    DWORD value = 0;
    return SUCCEEDED(::DwmGetWindowAttribute(window, DWMWA_CLOAKED, &value, sizeof(value))) && value != 0;
}

std::vector<HWND> topWindows() {
    std::vector<HWND> windows;
    ::EnumWindows(
        [](HWND window, LPARAM target) -> BOOL {
            if (::IsWindowVisible(window) && !::GetWindow(window, GW_OWNER) && !(::GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) {
                reinterpret_cast<std::vector<HWND>*>(target)->push_back(window);
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&windows));
    return windows;
}

std::string browserOf(HWND window) {
    DWORD process = 0;
    ::GetWindowThreadProcessId(window, &process);
    const Handle handle(::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process));
    if (!handle) return {};
    std::wstring path(32768, L'\0');
    auto size = static_cast<DWORD>(path.size());
    if (!::QueryFullProcessImageNameW(handle.get(), 0, path.data(), &size)) return {};
    std::string file = narrow({path.data(), size});
    std::ranges::transform(file, file.begin(), [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
    const auto name = file.substr(file.find_last_of('\\') + 1);
    if (name == "firefox.exe") return "firefox";
    if (name == "chrome.exe") return file.find("\\chromium\\") != std::string::npos ? "chromium" : "google-chrome";
    if (name == "chromium.exe") return "chromium";
    if (name == "brave.exe") return "brave-browser";
    if (name == "msedge.exe") return "microsoft-edge";
    return {};
}

void raise(HWND window) {
    if (::IsIconic(window)) ::ShowWindowAsync(window, SW_RESTORE);
    INPUT nothing{};
    nothing.type = INPUT_MOUSE;
    ::SendInput(1, &nothing, sizeof(INPUT));
    ::SetForegroundWindow(window);
    for (const auto deadline = std::chrono::steady_clock::now() + 2s; ::GetForegroundWindow() != window;) {
        if (std::chrono::steady_clock::now() >= deadline) throw LMDesktopError("Windows не дала переключиться на окно.");
        std::this_thread::sleep_for(10ms);
    }
}

void setClipboard(const std::string& text) {
    std::wstring wide;
    for (const wchar_t character : widen(text)) {
        if (character == L'\n' && (wide.empty() || wide.back() != L'\r')) wide += L'\r';
        wide += character;
    }
    const std::size_t bytes = (wide.size() + 1) * sizeof(wchar_t);
    const HGLOBAL memory = ::GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!memory) throw LMDesktopError("Не хватило памяти для буфера обмена.");
    std::copy_n(wide.c_str(), wide.size() + 1, static_cast<wchar_t*>(::GlobalLock(memory)));
    ::GlobalUnlock(memory);
    const HWND owner = ::CreateWindowExW(0, L"STATIC", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    bool stored = false;
    for (int attempt = 0; owner && attempt < 50 && !stored; ++attempt) {
        if (::OpenClipboard(owner)) {
            stored = ::EmptyClipboard() && ::SetClipboardData(CF_UNICODETEXT, memory);
            ::CloseClipboard();
            break;
        }
        std::this_thread::sleep_for(10ms);
    }
    if (owner) ::DestroyWindow(owner);
    if (!stored) {
        ::GlobalFree(memory);
        throw LMDesktopError("Буфер обмена занят другой программой.");
    }
}

}

std::string LMDesktop::activeWindow() {
    return windowId(foreground());
}

std::string LMDesktop::browserName(const std::string& window) {
    return browserOf(parseWindow(window));
}

std::string LMDesktop::browserWindow(const std::string&) {
    std::string elsewhere;
    for (const HWND window : topWindows()) {
        if (browserOf(window).empty()) continue;
        if (!cloaked(window) && !::IsIconic(window)) return windowId(window);
        if (elsewhere.empty()) elsewhere = windowId(window);
    }
    return elsewhere;
}

void LMDesktop::activateWindow(const std::string& window) {
    const HWND handle = parseWindow(window);
    if (!::IsWindow(handle)) throw LMDesktopError("Окно уже закрыто.");
    raise(handle);
}

void LMDesktop::key(const std::string& shortcut) {
    static_cast<void>(parseShortcut(shortcut));
    key(shortcut, activeWindow());
}

void LMDesktop::key(const std::string& shortcut, const std::string& expectedWindow) {
    const auto parsed = parseShortcut(shortcut);
    if (foreground() != parseWindow(expectedWindow)) throw LMDesktopError("Активное окно сменилось.");
    std::vector<INPUT> inputs;
    for (const WORD held : {VK_LSHIFT, VK_RSHIFT, VK_LCONTROL, VK_RCONTROL, VK_LMENU, VK_RMENU, VK_LWIN, VK_RWIN}) {
        if (::GetAsyncKeyState(held) & 0x8000) inputs.push_back(keyInput(held, false));
    }
    for (const WORD modifier : parsed.modifiers) inputs.push_back(keyInput(modifier, true));
    inputs.push_back(keyInput(parsed.key, true));
    inputs.push_back(keyInput(parsed.key, false));
    for (auto modifier = parsed.modifiers.rbegin(); modifier != parsed.modifiers.rend(); ++modifier) inputs.push_back(keyInput(*modifier, false));
    send(inputs);
}

void LMDesktop::browserKey(const std::string& shortcut, bool youtube) {
    static_cast<void>(parseShortcut(shortcut));
    const HWND window = foreground();
    if (browserOf(window).empty()) {
        throw LMDesktopError("Сначала открой браузер на переднем плане.");
    }
    if (youtube && titleOf(window).find(L" - YouTube") == std::wstring::npos) {
        throw LMDesktopError("Сначала открой вкладку с видео YouTube на переднем плане.");
    }
    key(shortcut, windowId(window));
}

void LMDesktop::scroll(bool up, int amount) {
    if (amount < 1 || amount > 30) throw LMDesktopError("Количество шагов должно быть от 1 до 30.");
    INPUT step{};
    step.type = INPUT_MOUSE;
    step.mi.dwFlags = MOUSEEVENTF_WHEEL;
    step.mi.mouseData = static_cast<DWORD>(up ? WHEEL_DELTA : -WHEEL_DELTA);
    std::vector<INPUT> inputs(static_cast<std::size_t>(amount), step);
    send(inputs);
}

void LMDesktop::typeText(const std::string& text) {
    if (text.empty() || text.size() > 16000 || text.find('\0') != std::string::npos) {
        throw LMDesktopError("Укажи непустой текст без NUL размером до 16000 байт.");
    }
    const auto window = activeWindow();
    setClipboard(text);
    key("ctrl+v", window);
}

void LMDesktop::restoreWindow() {
    for (const HWND window : topWindows()) {
        if (::IsIconic(window) && !cloaked(window)) return raise(window);
    }
    throw LMDesktopError("На рабочем столе нет свёрнутых окон.");
}

void LMDesktop::windowClose() {
    if (!::PostMessageW(foreground(), WM_CLOSE, 0, 0)) throw LMDesktopError("Windows не дала закрыть окно.");
}

void LMDesktop::windowMinimize() {
    ::ShowWindowAsync(foreground(), SW_MINIMIZE);
}

void LMDesktop::windowMaximize() {
    ::ShowWindowAsync(foreground(), SW_MAXIMIZE);
}

void LMDesktop::windowFullscreen() {
    key("F11");
}

void LMDesktop::windowFloat() {
    ::ShowWindowAsync(foreground(), SW_RESTORE);
}
// LMAIC framework
