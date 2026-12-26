// LMAIC framework
#include <LMAIC/LMFile.h>
#include <LMAIC/LMProcess.h>

#include <windows.h>
#include <fcntl.h>
#include <io.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
namespace fs = std::filesystem;

int gFailures = 0;
std::string gSelf;

void expect(bool condition, std::string_view what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++gFailures;
    }
}

std::string narrow(const std::wstring& text) { return LMFile::toUtf8(fs::path(text)); }

int helper(int argc, wchar_t** argv) {
    const std::wstring command = argv[2];
    ::_setmode(0, _O_BINARY);
    ::_setmode(1, _O_BINARY);
    ::_setmode(2, _O_BINARY);
    const auto put = [](std::FILE* target, const std::string& text) { std::fwrite(text.data(), 1, text.size(), target); };
    if (command == L"args") {
        for (int i = 3; i < argc; ++i) put(stdout, "[" + narrow(argv[i]) + "]");
    } else if (command == L"exit") {
        return std::stoi(argv[3]);
    } else if (command == L"crash") {
        ::TerminateProcess(::GetCurrentProcess(), 0xC0000005);
    } else if (command == L"both") {
        const std::string block(1000000, 'x');
        put(stdout, block);
        put(stderr, block);
    } else if (command == L"cat") {
        char buffer[65536];
        for (std::size_t got; (got = std::fread(buffer, 1, sizeof(buffer), stdin)) > 0;) std::fwrite(buffer, 1, got, stdout);
    } else if (command == L"env") {
        wchar_t value[1024] = {};
        ::GetEnvironmentVariableW(argv[3], value, 1024);
        put(stdout, narrow(value));
    } else if (command == L"cwd") {
        put(stdout, LMFile::toUtf8(fs::current_path()));
    } else if (command == L"sleep") {
        ::Sleep(static_cast<DWORD>(std::stoul(argv[3])));
    } else if (command == L"tree") {
        static_cast<void>(LMProcess::run({gSelf, "--helper", "touch", narrow(argv[3]), "1500"}));
    } else if (command == L"touch") {
        ::Sleep(static_cast<DWORD>(std::stoul(argv[4])));
        LMFile::write(argv[3], "x");
    } else if (command == L"orphan") {
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION info{};
        std::wstring line = L"\"" + fs::path(LMFile::fromUtf8(gSelf)).wstring() + L"\" --helper sleep 1500";
        ::CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &info);
        put(stdout, "parent done");
    }
    return 0;
}

std::vector<std::string> self(std::vector<std::string> arguments) {
    arguments.insert(arguments.begin(), {gSelf, "--helper"});
    return arguments;
}

template <typename F>
std::string errorOf(F&& operation) {
    try {
        operation();
    } catch (const LMProcessError& error) {
        return error.what();
    }
    return {};
}

void arguments() {
    const std::vector<std::string> tricky = {"привет", "два слова", "", "a\"b", "c:\\dir\\", "end \\\"q", "%PATH%", "&|<>^", "月"};
    auto command = self({"args"});
    command.insert(command.end(), tricky.begin(), tricky.end());
    std::string expected;
    for (const auto& argument : tricky) expected += "[" + argument + "]";
    expect(LMProcess::run(command).out == expected, "arguments arrive unchanged");
}

void exitCodes() {
    expect(LMProcess::run(self({"exit", "3"})).exitCode == 3, "exit code kept");
    expect(LMProcess::run(self({"exit", "0"})).ok(), "ok");
    expect(LMProcess::run(self({"crash"})).exitCode == -1, "crash gives -1");
}

void streams() {
    const auto both = LMProcess::run(self({"both"}));
    expect(both.out.size() == 1000000 && both.err.size() == 1000000, "stdout and stderr read concurrently");
    const std::string big(4 * 1024 * 1024, 'x');
    expect(LMProcess::run(self({"cat"}), {.input = big}).out == big, "4 MiB through cat");
    expect(LMProcess::run(self({"cat"}), {.input = "мяу\nmeow"}).out == "мяу\nmeow", "utf-8 input");
    expect(LMProcess::run(self({"exit", "0"}), {.input = big}).ok(), "child ignoring stdin");
    const auto empty = LMProcess::run(self({"cat"}));
    expect(empty.ok() && empty.out.empty(), "no input means empty stdin");
}

void environmentAndWorkdir(const fs::path& directory) {
    expect(LMProcess::run(self({"env", "LMAIC_A"}), {.env = {"LMAIC_A=кот"}}).out == "кот", "extra variable");
    expect(!LMProcess::run(self({"env", "PATH"}), {.env = {"LMAIC_A=1"}}).out.empty(), "current environment kept");
    expect(LMProcess::run(self({"env", "OS"}), {.env = {"os=X"}}).out == "X", "names ignore case");
    expect(fs::equivalent(LMFile::fromUtf8(LMProcess::run(self({"cwd"}), {.workdir = directory}).out), directory), "workdir applied");
    expect(errorOf([&] { static_cast<void>(LMProcess::run(self({"cwd"}), {.workdir = directory / "missing"})); }).starts_with("workdir not found"), "missing workdir");
}

void timeouts(const fs::path& directory) {
    auto start = Clock::now();
    const auto slow = LMProcess::run(self({"sleep", "5000"}), {.timeout = 200ms});
    expect(slow.timedOut && slow.exitCode == -1 && !slow.ok(), "timeout flagged");
    expect(Clock::now() - start < 1500ms, "timeout respected");
    const auto endless = LMProcess::run(self({"sleep", "50"}), {.timeout = std::chrono::milliseconds::max()});
    expect(endless.ok() && !endless.timedOut, "longest timeout does not overflow");
    const auto marker = directory / "grandchild";
    expect(LMProcess::run(self({"tree", LMFile::toUtf8(marker)}), {.timeout = 700ms}).timedOut, "tree timed out");
    std::this_thread::sleep_for(1800ms);
    expect(!fs::exists(marker), "timeout stops grandchildren too");
    start = Clock::now();
    const auto orphan = LMProcess::run(self({"orphan"}));
    expect(orphan.out == "parent done", "output of a finished parent");
    expect(Clock::now() - start < 1200ms, "run does not wait for a grandchild holding the pipe");
}

void programs(const fs::path& directory) {
    expect(errorOf([] { static_cast<void>(LMProcess::run({"lmaic-no-such-program-xyz"})); }) == "program not found: lmaic-no-such-program-xyz", "missing program");
    expect(!errorOf([] { static_cast<void>(LMProcess::run({})); }).empty(), "empty argv");
    const auto text = directory / "note.txt";
    LMFile::write(text, "x");
    expect(errorOf([&] { static_cast<void>(LMProcess::run({LMFile::toUtf8(text)})); }).starts_with("program not executable"), "text file is not a program");
    const auto cmd = LMProcess::which("cmd");
    expect(cmd && cmd->is_absolute() && fs::exists(*cmd), "which(cmd)");
    expect(LMProcess::which("cmd.exe").has_value(), "which(cmd.exe)");
    expect(!LMProcess::which("") && !LMProcess::which("lmaic-no-such-program-xyz"), "which(missing)");

    const auto batch = directory / LMFile::fromUtf8("скрипт один.bat");
    LMFile::write(batch, "@echo off\r\necho [%1][%2]\r\nexit /b 4\r\n");
    const auto result = LMProcess::run({LMFile::toUtf8(batch), "a & b", "c"});
    expect(result.exitCode == 4 && result.out == "[\"a & b\"][\"c\"]\r\n", "batch file runs, & is not a command separator: " + result.out + result.err);
    expect(errorOf([&] { static_cast<void>(LMProcess::run({LMFile::toUtf8(batch), "x\" & calc & \""})); }).starts_with("unsafe argument"), "quote injection into batch rejected");
    expect(errorOf([&] { static_cast<void>(LMProcess::run({LMFile::toUtf8(batch), "%PATH%"})); }).starts_with("unsafe argument"), "variable expansion in batch rejected");
}

void detached(const fs::path& directory) {
    const auto marker = directory / "detached";
    const auto start = Clock::now();
    expect(LMProcess::spawnDetached(self({"touch", LMFile::toUtf8(marker), "300"})), "spawnDetached");
    expect(Clock::now() - start < 250ms, "spawnDetached returns quickly");
    for (int i = 0; i < 200 && !fs::exists(marker); ++i) std::this_thread::sleep_for(20ms);
    expect(fs::exists(marker), "detached child ran");
    expect(!LMProcess::spawnDetached({"lmaic-no-such-program-xyz"}), "spawnDetached missing program");
}

void parallel() {
    std::atomic_int good = 0;
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t) {
        threads.emplace_back([&good, t] {
            for (int i = 0; i < 5; ++i) {
                const auto word = std::to_string(t) + "-" + std::to_string(i);
                if (LMProcess::run(self({"cat"}), {.input = word}).out == word) ++good;
            }
        });
    }
    for (auto& thread : threads) thread.join();
    expect(good == 40, "parallel runs");
}

}

int main() {
    int argc = 0;
    wchar_t** argv = ::CommandLineToArgvW(::GetCommandLineW(), &argc);
    wchar_t path[32768];
    ::GetModuleFileNameW(nullptr, path, 32768);
    gSelf = narrow(path);
    if (argc > 2 && std::wstring_view(argv[1]) == L"--helper") return helper(argc, argv);

    const auto directory = fs::temp_directory_path() / ("lmaic-process-" + std::to_string(::GetCurrentProcessId()));
    fs::create_directories(directory);
    arguments();
    exitCodes();
    streams();
    environmentAndWorkdir(directory);
    timeouts(directory);
    programs(directory);
    detached(directory);
    parallel();

    const auto start = Clock::now();
    for (int i = 0; i < 20; ++i) static_cast<void>(LMProcess::run(self({"exit", "0"})));
    std::cout << "LMProcess::run average: " << std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count() / 20 << " us\n";
    std::error_code ignored;
    fs::remove_all(directory, ignored);
    if (gFailures == 0) std::cout << "LMProcess tests passed\n";
    return gFailures == 0 ? 0 : 1;
}
// LMAIC framework
