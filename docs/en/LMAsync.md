# LMAsync

[Contents](README.md) · [Русский](../ru/LMAsync.md)

An event loop, timers, futures with C++20 coroutines, a thread pool and signals. Your program logic runs on one thread, slow work goes to other threads, and results come back to the loop.

## Enable

Optional module `Async`:

```cmake
set(LMAIC_MODULES Async)
add_subdirectory(third_party/LMAIC)
target_link_libraries(app PRIVATE LMAIC::LMAIC)
```

It has no dependencies besides the base library and the system. See [Building](Building.md).

| Header | Contents |
|---|---|
| `LMAIC/LMEventLoop.h` | `LMEventLoop`, `LMTimer`, `LMWatch`, `LMLoopHandle` |
| `LMAIC/LMFuture.h` | `LMFuture<T>`, coroutine support |
| `LMAIC/LMAsync.h` | `LMSleep`, `LMCancel`, `LMThreadPool`, `LMRunInPool`, `LMAsyncScope`, `LMRunUntilReady`; includes the two headers above |
| `LMAIC/LMSignal.h` | `LMSignal`, `LMConnection`, `LMConnections` |

## Example

```cpp
#include <LMAIC/LMAsync.h>

#include <chrono>
#include <iostream>
#include <string>
#include <thread>

using namespace std::chrono_literals;

std::string slowGreeting(const std::string& name) {
    std::this_thread::sleep_for(50ms);
    return "Hello, " + name;
}

LMFuture<std::string> greet(std::string name) {
    // Runs on a pool thread. The loop stays free.
    auto text = co_await LMRunInPool([name] { return slowGreeting(name); });
    // Back on the loop thread.
    co_await LMSleep(10ms);
    co_return text + "!";
}

int main() {
    LMEventLoop loop;
    std::cout << LMRunUntilReady(loop, greet("Luna")) << '\n';
}
```

## LMEventLoop

A loop belongs to the thread that created it. While it exists, `LMEventLoop::current()` returns it on that thread. If you create several loops on one thread, the last one is current; when it is destroyed, the newest of the others takes its place.

```cpp
loop.post([] { std::cout << "soon\n"; });
loop.postAfter(2s, [] { std::cout << "later, cannot be cancelled\n"; });
LMTimer once = loop.after(1s, [] { std::cout << "once\n"; });
LMTimer tick = loop.every(500ms, [] { std::cout << "tick\n"; });
LMWatch input = loop.watch(socket, POLLIN, [](short revents) {
    std::cout << "events: " << revents << '\n';
});
loop.run();
```

| Method | What it does |
|---|---|
| `post(task)` | Run the task on the loop, in the order of posting. A task posted from a task runs in the next iteration |
| `postAfter(delay, task)` | One-shot timer without a handle |
| `after(delay, task)` | One-shot timer, returns `LMTimer` |
| `every(interval, task)` | Repeating timer, returns `LMTimer`. The interval must be positive, otherwise `LMException` |
| `watch(fd, events, callback)` | Call back while the descriptor is ready, returns `LMWatch`; `events` are `poll` flags such as `POLLIN` and `POLLOUT` |
| `beforeWait(hook)` | Call the hook in every iteration before the loop sleeps. Return `true` to skip the sleep this time. Returns `LMWatch`; the hook works while you keep it |
| `run()` | Work until `stop()` |
| `runFor(duration)` | Work for the given time |
| `runUntil(predicate)` | Work until the predicate returns `true` |
| `iteration()` | One step. Waits up to 100 ms if there is nothing to do |
| `drain()` | One step without waiting |
| `stop()` | Ask `run()` to return after the current step |
| `handle()` | `std::shared_ptr<LMLoopHandle>`; its `post()` is safe after the loop is gone and then returns `false` |
| `setMaxWait(ms)` | Upper limit for one sleep. `iteration()` and `runUntil()` then use it instead of their 100 ms, also if it is longer. A negative value means no limit, which is the default |
| `isLoopThread()`, `running()` | State |
| `iterations()`, `taskErrors()`, `lastNotifier()` | Counters and the id of the thread that woke the loop last |

`LMTimer` and `LMWatch` are move-only handles. The destructor cancels them, so keep them in a variable or a class member. `cancel()` and `active()` do what their names say.

### Things that may surprise

- An exception from a task, a timer or a watch does not stop the loop. It is logged with the tag `LMEventLoop` and counted in `taskErrors()`.
- `run()` sleeps without a time limit when there is nothing to do. `post()` and `stop()` from another thread wake it.
- `runUntil()` checks the predicate after every step, and at least about every 100 ms when idle. If another thread changes the condition, `post()` something to make the loop notice at once.
- `runFor()` does not react to `stop()`. The request is kept, and the next `run()` returns immediately. The same happens if you call `stop()` before `run()`.
- `setMaxWait(0ms)` means that the loop never sleeps and uses a whole CPU core.
- `every()` does not catch up. If the loop was busy and several ticks were missed, you get one call.
- You may run the loop from inside a task, a timer or a watch, for example with `LMRunUntilReady()`. Such a nested wait first runs the tasks that were already queued, in their order, and then new ones, timers and watches. The outer task goes on only when everything started inside it has returned, so prefer `co_await` where you can. Every such wait stays on the stack until it returns: thousands of queued tasks that all wait like this can exhaust it.
- A repeating timer is never entered again while its own callback is still running, not even from a nested wait. A watch and a hook can be: read the data before you start a nested wait.
- A cancelled timer never fires, but the objects captured by its task are released later: when the loop gets many new timers, at the latest when the time of the cancelled one comes.
- `watch()` reports a state, not a change: the callback is called again and again until you read the data. Cancel the watch before you close the descriptor.
- Tasks that are still in the queue when the loop is destroyed are dropped.

## LMFuture and coroutines

A function that returns `LMFuture<T>` can use `co_await` and `co_return`. `LMFuture<>` means `LMFuture<void>`.

- The coroutine starts at once and runs up to its first real wait.
- After `co_await` it continues on the loop that was current when the wait began. If the thread had no loop, it continues on the thread that supplied the result.
- An exception in the coroutine goes to whoever awaits it, unchanged.
- **A coroutine lives as long as somebody holds its future.** When the last `LMFuture` goes away, the coroutine stops at its next resume after `co_await`: `LMInterrupted` is thrown inside it and local objects are destroyed. So a bare call `greet("Luna");` runs only up to the first wait. Put background work into an `LMAsyncScope`.
- `LMInterrupted` is not a `std::exception`. A `catch (...)` inside a coroutine does catch it, so rethrow it there.

You can also fill a future by hand, from any thread:

```cpp
LMFuture<int> number;
number.onValue([](int value) { std::cout << "got " << value << '\n'; });
number.onError([](std::exception_ptr) { std::cout << "failed\n"; });
number.supplyValue(5);      // true
number.supplyValue(6);      // false, the first result stays
```

| Method | What it does |
|---|---|
| `isReady()`, `hasValue()`, `hasException()` | State |
| `supplyValue(v)`, `supplyException(ptr)` | Set the result. `false` if there is one already |
| `value()`, `*f`, `f->` | Reference to the value. Throws the stored exception, or `LMException` if the future is not ready |
| `take()` | The value itself. It is copied if other futures share the result, and moved out if this is the only one or the type cannot be copied |
| `exception()` | The stored `std::exception_ptr`, null if there is a value |
| `onReady(f)`, `onValue(f)`, `onError(f)` | Callbacks. They run on the thread that supplies the result, or immediately if it is already there |
| `fromValue(v)`, `fromException(ptr)` | A ready future |

Several places may await one future and each gets a copy. With a move-only type, only the first gets the value, the others get a moved-from object.

If the loop is destroyed while a coroutine waits, the coroutine is not resumed and its frame is never freed. Finish the work before the loop goes away, as in the example below.

### Coroutine lambdas

A lambda coroutine reads its captures from the lambda object. If that object is a temporary, it is gone after the first wait:

```cpp
// Wrong: the lambda dies at the semicolon, the coroutine goes on without its captures.
// scope << [name]() -> LMFuture<> { co_await LMSleep(1s); std::cout << name; }();

// Right: pass the data as a parameter, it is copied into the coroutine.
scope << [](std::string text) -> LMFuture<> {
    co_await LMSleep(1s);
    std::cout << text << '\n';
}(name);
```

## Background work, cancelling, shutdown

```cpp
#include <LMAIC/LMAsync.h>

#include <chrono>
#include <iostream>

using namespace std::chrono_literals;

LMFuture<> ticker(LMCancel cancel) {
    for (int number = 1;; ++number) {
        co_await LMSleep(100ms, cancel);
        std::cout << "tick " << number << '\n';
    }
}

int main() {
    LMEventLoop loop;
    LMAsyncScope tasks;
    LMCancel cancel;

    tasks << ticker(cancel);
    loop.postAfter(350ms, [&] {
        cancel.cancel();
        loop.stop();
    });

    loop.run();
    tasks.waitAll(loop);
    std::cout << "all tasks finished\n";
}
```

| What | Notes |
|---|---|
| `LMSleep(d)`, `LMSleep(d, cancel)` | A pause on a timer of the current loop. Without a current loop: `LMException`. With a cancel flag it ends with `LMCancelled`, within about 50 ms of the cancel |
| `LMCancel` | A shared flag. Copies refer to the same flag. `cancel()`, `cancelled()`, `throwIfCancelled()`. It does not interrupt anything by itself, the code has to look at it |
| `LMCancelled` | The exception for a cancelled operation, derives from `LMException` |
| `LMRunInPool(f)`, `LMRunInPool(pool, f)` | Run `f` on a pool thread and get an `LMFuture` of its result. The function object must be copyable |
| `LMThreadPool(count, name)` | Your own pool. The destructor finishes all queued tasks first. If the system cannot start all the threads, the constructor throws `std::system_error` |
| `LMThreadPool::global()` | The shared pool, 2 to 8 threads depending on the CPU |
| `LMAsyncScope` | `scope << future` keeps the task alive until it ends and logs its error, except `LMCancelled` and `LMInterrupted`. Finished tasks are freed along the way. `empty()`, `size()`, `waitAll(loop)` |
| `LMRunUntilReady(loop, future)` | Run the loop until the future is ready and return its value or throw its error. Meant for `main` and tests, inside a coroutine use `co_await` |

`LMAsyncScope` does not wait in its destructor: unfinished tasks in it are interrupted. Call `waitAll()` when you need them to finish.

A task that blocks for long occupies a pool thread. For many blocking operations make a separate `LMThreadPool`.

## LMSignal

```cpp
#include <LMAIC/LMSignal.h>

#include <iostream>
#include <string>

int main() {
    LMEventLoop loop;
    LMSignal<int, std::string> changed;

    LMConnection direct = changed.connect([](int id, const std::string& name) {
        std::cout << "direct " << id << ' ' << name << '\n';
    });
    LMConnection simple = changed.connect([] { std::cout << "no arguments needed\n"; });
    LMConnection queued = changed.connectQueued(loop, [](int id, const std::string&) {
        std::cout << "queued " << id << '\n';
    });

    changed.emit(1, "Luna");
    direct.disconnect();
    changed(2, "Luna");
    loop.iteration();
}
```

- `connect()` slots are called synchronously, on the thread that calls `emit()`, in the order of connection.
- `connectQueued()` copies the arguments and calls the slot on the given loop. Without a loop argument it takes the current one and throws `LMException` if there is none. A delivery that is still queued is dropped when you disconnect.
- `LMConnection` disconnects in its destructor. Do not ignore the returned value, or the slot is gone at once. `release()` leaves the slot connected for the whole life of the signal. `LMConnections` keeps several connections: `connections += signal.connect(...)`.
- You may connect and disconnect during `emit()`. A new slot is called from the next `emit()` on.
- A disconnected slot is freed at the next `emit()` or together with the signal. The signal holds no lock while it calls or frees slots, so a slot may use the same signal, even in the destructor of an object that it captured.
- An exception from a direct slot leaves `emit()`, and the slots after it are not called.
- `disconnect()` from another thread does not wait for a call that is already running.

## Threads

| Any thread | Only the thread of the loop |
|---|---|
| `post`, `postAfter`, `after`, `every`, `watch`, `stop`, `handle()->post` | `run`, `runFor`, `runUntil`, `iteration`, `drain`, `beforeWait`, `setMaxWait` |
| `supplyValue`, `supplyException`, adding callbacks to a future | destroying the loop |
| `LMThreadPool::submit`, `LMCancel`, `LMSignal` | `LMAsyncScope` (it has no lock, use it from one thread) |

Running the loop or calling `beforeWait` from a foreign thread throws `LMException`. A single `LMTimer`, `LMWatch` or `LMConnection` object must not be used by two threads at the same time. Cancelling from a foreign thread does not wait for a callback that is already running.

## Errors

| Error | When |
|---|---|
| `LMException` | Wrong thread, bad interval or descriptor, value read before it is ready, no loop on this thread, `submit` to a pool that is shutting down |
| `LMCancelled` | A cancelled `LMSleep`, `throwIfCancelled()` |
| `LMInterrupted` | Inside a coroutine whose future nobody holds |

Callbacks of a future must not throw. A `std::exception` from them is logged with the tag `LMFuture`, anything else is swallowed.

## Linux and Windows

| | Linux | Windows |
|---|---|---|
| Waiting | `poll` and `eventfd` | An event and a high-resolution timer |
| `watch()` accepts | Any descriptor that `poll` accepts: sockets, pipes, stdin | Sockets only (`LMSocket` is a `SOCKET`), through `WSAPoll` |
| `POLLIN` and others come from | `<poll.h>` | `<winsock2.h>`. Your code calls `WSAStartup` before it creates sockets |
| Timers while a `watch()` exists | As usual | Less exact, expect errors of up to about 15 ms |

On Windows the loop is not a window message loop.
