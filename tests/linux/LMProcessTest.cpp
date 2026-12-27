// LMAIC framework
#include <LMAIC/LMProcess.h>

#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

extern char** environ;

namespace {

int gFailures = 0;

void expect(bool condition, std::string_view what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++gFailures;
    }
}

using Clock = std::chrono::steady_clock;

int countZombieChildren() {
    int zombies = 0;
    const auto self = std::to_string(getpid());
    for (const auto& entry : std::filesystem::directory_iterator("/proc")) {
        const auto name = entry.path().filename().string();
        if (name.empty() || name.find_first_not_of("0123456789") != std::string::npos) {
            continue;
        }
        std::ifstream stat(entry.path() / "stat");
        std::string line;
        std::getline(stat, line);
        const auto close = line.rfind(')');
        if (close == std::string::npos || close + 4 >= line.size()) {
            continue;
        }
        const char state = line[close + 2];
        const auto ppidStart = close + 4;
        const auto ppid = line.substr(ppidStart, line.find(' ', ppidStart) - ppidStart);
        if (state == 'Z' && ppid == self) {
            ++zombies;
        }
    }
    return zombies;
}

void echoOutput() {
    auto result = LMProcess::run({"echo", "привет", "мир"});
    expect(result.ok(), "echo ok()");
    expect(result.exitCode == 0, "echo exit code 0");
    expect(result.out == "привет мир\n", "echo stdout");
    expect(result.err.empty(), "echo stderr empty");
}

void exitCodes() {
    auto three = LMProcess::run({"sh", "-c", "exit 3"});
    expect(three.exitCode == 3, "exit code 3 kept");
    expect(!three.ok(), "exit 3 is not ok()");
    auto falseResult = LMProcess::run({"false"});
    expect(falseResult.exitCode == 1, "false exits 1");
    auto killed = LMProcess::run({"sh", "-c", "kill -9 $$"});
    expect(killed.exitCode == -1, "killed by signal gives -1");
}

void stderrSeparate() {
    auto result = LMProcess::run({"sh", "-c", "echo out; echo err >&2"});
    expect(result.out == "out\n", "stdout separated");
    expect(result.err == "err\n", "stderr captured");
}

void stdinInput() {
    auto result = LMProcess::run({"cat"}, {.input = "мяу\nmeow"});
    expect(result.ok(), "cat ok()");
    expect(result.out == "мяу\nmeow", "cat echoes input");

    std::string big(4 * 1024 * 1024, 'x');
    auto large = LMProcess::run({"cat"}, {.input = big});
    expect(large.out.size() == big.size(), "4 MiB through cat without deadlock");

    auto noRead = LMProcess::run({"true"}, {.input = big});
    expect(noRead.exitCode == 0, "child ignoring stdin does not kill us with SIGPIPE");

    auto noInput = LMProcess::run({"cat"});
    expect(noInput.ok() && noInput.out.empty(), "no input means empty stdin");
}

void bigBothStreams() {
    auto result = LMProcess::run({"sh", "-c", "head -c 1000000 /dev/zero; head -c 1000000 /dev/zero >&2"});
    expect(result.out.size() == 1000000 && result.err.size() == 1000000, "large stdout and stderr read concurrently");
}

void envAndWorkdir() {
    auto env = LMProcess::run({"sh", "-c", "echo \"$LMAIC_A:$HOME\""}, {.env = {"LMAIC_A=кот"}});
    const char* home = std::getenv("HOME");
    expect(env.out == "кот:" + std::string(home ? home : "") + "\n", "extra env on top of current");
    auto overridden = LMProcess::run({"sh", "-c", "echo \"$HOME\""}, {.env = {"HOME=/nowhere"}});
    expect(overridden.out == "/nowhere\n", "extra env overrides existing key");
    auto repeated = LMProcess::run({"env"}, {.env = {"LMAIC_A=1", "LMAIC_B=x", "LMAIC_A=2"}});
    expect(repeated.out.find("LMAIC_A=1\n") == std::string::npos && repeated.out.find("LMAIC_A=2\n") != std::string::npos, "the last of equal names wins");
    auto dir = LMProcess::run({"pwd"}, {.workdir = "/tmp"});
    expect(dir.out == "/tmp\n", "workdir applied");
    bool threw = false;
    try {
        static_cast<void>(LMProcess::run({"pwd"}, {.workdir = "/definitely/not/here"}));
    } catch (const LMProcessError&) {
        threw = true;
    }
    expect(threw, "missing workdir throws");
}

void timeoutKills() {
    const auto start = Clock::now();
    auto result = LMProcess::run({"sleep", "5"}, {.timeout = std::chrono::milliseconds(100)});
    const auto took = Clock::now() - start;
    expect(result.timedOut, "timeout flagged");
    expect(!result.ok(), "timed out is not ok()");
    expect(result.exitCode == -1, "timed out child killed by signal");
    expect(took < std::chrono::milliseconds(500), "timeout respected");

    const auto stubbornStart = Clock::now();
    auto stubborn = LMProcess::run({"sh", "-c", "trap '' TERM; sleep 5 & wait; sleep 5"},
                                   {.timeout = std::chrono::milliseconds(100)});
    const auto stubbornTook = Clock::now() - stubbornStart;
    expect(stubborn.timedOut, "stubborn child timed out");
    expect(stubbornTook < std::chrono::milliseconds(800), "SIGKILL follows ignored SIGTERM");

    auto fast = LMProcess::run({"true"}, {.timeout = std::chrono::milliseconds(2000)});
    expect(fast.ok() && !fast.timedOut, "timeout not triggered for fast child");
    auto endless = LMProcess::run({"sleep", "0.05"}, {.timeout = std::chrono::milliseconds::max()});
    expect(endless.ok() && !endless.timedOut, "longest timeout does not overflow");
}

bool gone(pid_t pid) {
    for (int i = 0; i < 100; ++i) {
        std::ifstream stat("/proc/" + std::to_string(pid) + "/stat");
        std::string line;
        if (!std::getline(stat, line) || line[line.rfind(')') + 2] == 'Z') {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return false;
}

void timeoutEndsWholeGroup() {
    const auto start = Clock::now();
    auto result = LMProcess::run({"sh", "-c", "(trap '' TERM; echo ready; exec sleep 5) & echo $!; wait"},
                                 {.timeout = std::chrono::milliseconds(200)});
    const auto took = Clock::now() - start;
    pid_t child = 0;
    for (std::istringstream lines(result.out); lines.good() && child == 0;) {
        std::string line;
        std::getline(lines, line);
        if (line != "ready") {
            child = static_cast<pid_t>(std::strtol(line.c_str(), nullptr, 10));
        }
    }
    expect(result.timedOut && result.exitCode == -1, "parent of a stubborn child ended by SIGTERM");
    expect(child > 0 && result.out.find("ready") != std::string::npos, "stubborn child started");
    const bool ended = child > 0 && gone(child);
    expect(ended, "child ignoring SIGTERM is killed together with the group");
    if (child > 0 && !ended) {
        kill(child, SIGKILL);
    }
    expect(took >= std::chrono::milliseconds(390) && took < std::chrono::milliseconds(1500), "group gets the grace period");

    auto polite = LMProcess::run({"sh", "-c", "(trap 'sleep 0.05; echo bye; exit' TERM; echo ready; while :; do sleep 0.01; done) & wait"},
                                 {.timeout = std::chrono::milliseconds(200)});
    expect(polite.timedOut && polite.out == "ready\nbye\n", "child may finish its work during the grace period: " + polite.out);
}

void timeoutHoldsUnderFlood() {
    auto worst = Clock::duration::zero();
    for (int i = 0; i < 10; ++i) {
        const auto start = Clock::now();
        expect(LMProcess::run({"yes"}, {.timeout = std::chrono::milliseconds(50)}).timedOut, "endless output timed out");
        worst = std::max(worst, Clock::now() - start);
    }
    expect(worst < std::chrono::milliseconds(500), "endless output does not hold the timeout back: " +
                                                       std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(worst).count()) + " ms");
}

void missingProgramThrows() {
    std::string message;
    try {
        static_cast<void>(LMProcess::run({"lmaic-no-such-program-xyz"}));
    } catch (const LMProcessError& e) {
        message = e.what();
    }
    expect(message == "program not found: lmaic-no-such-program-xyz", "missing program throws 'program not found'");
    bool emptyThrew = false;
    try {
        static_cast<void>(LMProcess::run({}));
    } catch (const LMProcessError&) {
        emptyThrew = true;
    }
    expect(emptyThrew, "empty argv throws");
}

void whichFinds() {
    auto sh = LMProcess::which("sh");
    expect(sh.has_value(), "which(sh) found");
    expect(sh && sh->is_absolute() && std::filesystem::exists(*sh), "which(sh) absolute and exists");
    expect(!LMProcess::which("lmaic-no-such-program-xyz").has_value(), "which(missing) empty");
    expect(LMProcess::which("/bin/sh").has_value(), "which(absolute path)");
    expect(!LMProcess::which("").has_value(), "which(empty) empty");
}

void fdsNotInherited() {
    const int opened = open("/dev/null", O_RDONLY);
    const int leaked = dup2(opened, 77);
    close(opened);
    auto result = LMProcess::run({"ls", "/proc/self/fd"});
    close(leaked);
    expect(leaked == 77 && result.ok(), "fd probe ran");
    expect(result.out.find("77\n") == std::string::npos, "parent fd without CLOEXEC not inherited");
}

void detachedNoZombie() {
    const auto marker = std::filesystem::temp_directory_path() / ("lmaic-detached-" + std::to_string(getpid()));
    std::filesystem::remove(marker);
    const auto start = Clock::now();
    const bool started = LMProcess::spawnDetached({"sh", "-c", "sleep 0.5; ps -o sid= -p $$ > \"$0.part\"; mv \"$0.part\" \"$0\"", marker.string()});
    const auto took = Clock::now() - start;
    expect(started, "spawnDetached returns true");
    expect(took < std::chrono::milliseconds(400), "spawnDetached returns quickly");
    expect(!LMProcess::spawnDetached({"lmaic-no-such-program-xyz"}), "spawnDetached missing program false");

    for (int i = 0; i < 500 && !std::filesystem::exists(marker); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    expect(std::filesystem::exists(marker), "detached child ran");
    std::string sid;
    std::ifstream(marker) >> sid;
    expect(!sid.empty() && sid != std::to_string(getsid(0)), "detached child in its own session");
    std::filesystem::remove(marker);
    for (int i = 0; i < 500 && countZombieChildren() != 0; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    expect(countZombieChildren() == 0, "no zombie left after detached child");
}

void parallelRuns() {
    std::atomic_int good = 0;
    std::vector<std::thread> threads;
    for (int t = 0; t < 16; ++t) {
        threads.emplace_back([&good, t] {
            for (int i = 0; i < 20; ++i) {
                const auto word = std::to_string(t) + "-" + std::to_string(i);
                auto result = LMProcess::run({"cat"}, {.input = word});
                auto echo = LMProcess::run({"echo", word});
                if (result.out == word && echo.out == word + "\n") {
                    ++good;
                }
            }
        });
    }
    for (auto& thread : threads) {
        thread.join();
    }
    expect(good == 16 * 20, "parallel runs from 16 threads all correct");
    expect(countZombieChildren() == 0, "no zombies after parallel runs");
}

void measureOverhead() {
    static_cast<void>(LMProcess::run({"true"}));
    constexpr int runs = 200;
    const auto start = Clock::now();
    for (int i = 0; i < runs; ++i) {
        static_cast<void>(LMProcess::run({"true"}));
    }
    const auto total = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start);

    char program[] = "true";
    char* args[] = {program, nullptr};
    const auto rawStart = Clock::now();
    for (int i = 0; i < runs; ++i) {
        pid_t pid = -1;
        if (posix_spawnp(&pid, program, nullptr, nullptr, args, environ) == 0) {
            int status = 0;
            waitpid(pid, &status, 0);
        }
    }
    const auto raw = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - rawStart);
    std::cout << "LMProcess::run({\"true\"}) average: " << total.count() / runs << " us over " << runs << " runs\n";
    std::cout << "bare posix_spawnp+waitpid average: " << raw.count() / runs << " us, LMProcess overhead: "
              << (total.count() - raw.count()) / runs << " us\n";
}

}

int main() {
    echoOutput();
    exitCodes();
    stderrSeparate();
    stdinInput();
    bigBothStreams();
    envAndWorkdir();
    timeoutKills();
    timeoutEndsWholeGroup();
    timeoutHoldsUnderFlood();
    missingProgramThrows();
    whichFinds();
    fdsNotInherited();
    detachedNoZombie();
    parallelRuns();
    measureOverhead();

    if (gFailures == 0) {
        std::cout << "LMProcess tests passed\n";
        return 0;
    }
    std::cerr << gFailures << " LMProcess test(s) failed\n";
    return 1;
}
// LMAIC framework
