# LMAsync

[Оглавление](README.md) · [English](../en/LMAsync.md)

Цикл событий, таймеры, future с корутинами C++20, пул потоков и сигналы. Логика программы работает в одном потоке, долгая работа уходит в другие, а результаты возвращаются в цикл.

## Как включить

Дополнительный модуль `Async`:

```cmake
set(LMAIC_MODULES Async)
add_subdirectory(third_party/LMAIC)
target_link_libraries(app PRIVATE LMAIC::LMAIC)
```

Кроме базовой библиотеки и самой системы, ему ничего не нужно. Подробнее — в разделе [Сборка](Building.md).

| Заголовок | Что в нём |
|---|---|
| `LMAIC/LMEventLoop.h` | `LMEventLoop`, `LMTimer`, `LMWatch`, `LMLoopHandle` |
| `LMAIC/LMFuture.h` | `LMFuture<T>`, поддержка корутин |
| `LMAIC/LMAsync.h` | `LMSleep`, `LMCancel`, `LMThreadPool`, `LMRunInPool`, `LMAsyncScope`, `LMRunUntilReady`; подключает оба заголовка выше |
| `LMAIC/LMSignal.h` | `LMSignal`, `LMConnection`, `LMConnections` |

## Пример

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
    // Выполняется в потоке пула. Цикл свободен.
    auto text = co_await LMRunInPool([name] { return slowGreeting(name); });
    // Снова в потоке цикла.
    co_await LMSleep(10ms);
    co_return text + "!";
}

int main() {
    LMEventLoop loop;
    std::cout << LMRunUntilReady(loop, greet("Luna")) << '\n';
}
```

## LMEventLoop

Цикл принадлежит потоку, который его создал. Пока цикл жив, `LMEventLoop::current()` возвращает его в этом потоке. Если в одном потоке создано несколько циклов, текущим считается последний.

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

| Метод | Что делает |
|---|---|
| `post(task)` | Выполнить задачу в цикле, в порядке постановки. Задача, поставленная из другой задачи, выполнится на следующем шаге |
| `postAfter(delay, task)` | Разовый таймер, отменить нельзя |
| `after(delay, task)` | Разовый таймер, возвращает `LMTimer` |
| `every(interval, task)` | Повторяющийся таймер, возвращает `LMTimer`. Интервал должен быть больше нуля, иначе `LMException` |
| `watch(fd, events, callback)` | Вызывать функцию, пока дескриптор готов; возвращает `LMWatch`; `events` — флаги `poll`, например `POLLIN` и `POLLOUT` |
| `beforeWait(hook)` | Вызывать функцию на каждом шаге перед тем, как цикл уснёт. Если она вернёт `true`, в этот раз цикл не спит. Возвращает `LMWatch`; функция вызывается, пока вы его храните |
| `run()` | Работать до `stop()` |
| `runFor(duration)` | Работать заданное время |
| `runUntil(predicate)` | Работать, пока условие не вернёт `true` |
| `iteration()` | Один шаг. Если дел нет, ждёт до 100 мс |
| `drain()` | Один шаг без ожидания |
| `stop()` | Попросить `run()` завершиться после текущего шага |
| `handle()` | `std::shared_ptr<LMLoopHandle>`; его `post()` безопасен и после смерти цикла, тогда он вернёт `false` |
| `setMaxWait(ms)` | Предел одного ожидания. Отрицательное значение — без ограничения, так и по умолчанию |
| `isLoopThread()`, `running()` | Состояние |
| `iterations()`, `taskErrors()`, `lastNotifier()` | Счётчики и номер потока, который разбудил цикл последним |

`LMTimer` и `LMWatch` можно только перемещать. Деструктор отменяет таймер или наблюдение, поэтому храните их в переменной или поле класса. `cancel()` отменяет, `active()` говорит, действует ли ещё.

### Что может удивить

- Исключение из задачи, таймера или наблюдения не останавливает цикл. Оно пишется в лог с меткой `LMEventLoop` и попадает в счётчик `taskErrors()`.
- Когда дел нет, `run()` спит без ограничения по времени. `post()` и `stop()` из другого потока его будят.
- `runUntil()` проверяет условие после каждого шага, а в простое — примерно раз в 100 мс. Если условие меняет другой поток, поставьте любую задачу через `post()`, и цикл заметит это сразу.
- `runFor()` не реагирует на `stop()`. Просьба запоминается, и следующий `run()` сразу завершится. То же будет, если вызвать `stop()` до `run()`.
- `setMaxWait(0ms)` означает, что цикл не спит вообще и занимает целое ядро процессора.
- `every()` не догоняет пропущенное. Если цикл был занят и прошло несколько тиков, вызов будет один.
- Цикл можно крутить и изнутри задачи, таймера или наблюдения, например через `LMRunUntilReady()`. Такое вложенное ожидание сначала выполняет уже поставленные задачи по порядку, а потом новые, таймеры и наблюдения. Внешняя задача продолжится, только когда вернётся всё, что запустилось внутри неё, поэтому, где можно, используйте `co_await`.
- Повторяющийся таймер не вызывается повторно, пока его обработчик ещё работает, даже из вложенного ожидания. Наблюдение и функция из `beforeWait()` — могут: прочитайте данные до того, как начать вложенное ожидание.
- Отменённый таймер не сработает, но всё, что захватила его задача, освободится только в назначенный срок.
- `watch()` сообщает о состоянии, а не об изменении: функция вызывается снова и снова, пока вы не прочитаете данные. Отмените наблюдение до того, как закроете дескриптор.
- Задачи, оставшиеся в очереди к моменту уничтожения цикла, пропадают.

## LMFuture и корутины

В функции, которая возвращает `LMFuture<T>`, можно писать `co_await` и `co_return`. `LMFuture<>` — это `LMFuture<void>`.

- Корутина стартует сразу и идёт до первого настоящего ожидания.
- После `co_await` она продолжается в том цикле, который был текущим в начале ожидания. Если у потока не было цикла — в потоке, который выдал результат.
- Исключение из корутины без изменений доходит до того, кто её ждёт.
- **Корутина живёт, пока кто-то держит её future.** Когда исчезает последний `LMFuture`, корутина остановится, как только проснётся после очередного `co_await`: внутри неё бросается `LMInterrupted`, и локальные объекты разрушаются. Поэтому просто вызов `greet("Luna");` дойдёт лишь до первого ожидания. Фоновую работу кладите в `LMAsyncScope`.
- `LMInterrupted` — не `std::exception`. Но `catch (...)` внутри корутины его поймает, так что оттуда его нужно бросить дальше.

Результат можно выдать и вручную, из любого потока:

```cpp
LMFuture<int> number;
number.onValue([](int value) { std::cout << "got " << value << '\n'; });
number.onError([](std::exception_ptr) { std::cout << "failed\n"; });
number.supplyValue(5);      // true
number.supplyValue(6);      // false, остаётся первый результат
```

| Метод | Что делает |
|---|---|
| `isReady()`, `hasValue()`, `hasException()` | Состояние |
| `supplyValue(v)`, `supplyException(ptr)` | Задать результат. `false`, если он уже есть |
| `value()`, `*f`, `f->` | Ссылка на значение. Бросает сохранённое исключение, а если результата ещё нет — `LMException` |
| `take()` | Само значение. Копируется, если результат делят несколько future, и перемещается, если future один или тип не копируется |
| `exception()` | Сохранённый `std::exception_ptr`, пустой, если есть значение |
| `onReady(f)`, `onValue(f)`, `onError(f)` | Обработчики. Выполняются в потоке, который выдал результат, а если он уже есть — сразу |
| `fromValue(v)`, `fromException(ptr)` | Готовый future |

Один future могут ждать в нескольких местах, каждое получит копию. Если тип только перемещается, значение достанется первому, остальные получат пустой после перемещения объект.

Если цикл уничтожен, пока корутина ждёт, она уже не продолжится, а её память не освободится. Завершайте работу до уничтожения цикла, как в примере ниже.

### Лямбды-корутины

Лямбда-корутина читает захваченные переменные из самого объекта лямбды. Если это временный объект, после первого ожидания его уже нет:

```cpp
// Неправильно: лямбда умирает на точке с запятой, а корутина работает дальше без захваченного.
// scope << [name]() -> LMFuture<> { co_await LMSleep(1s); std::cout << name; }();

// Правильно: передать данные параметром, он копируется в корутину.
scope << [](std::string text) -> LMFuture<> {
    co_await LMSleep(1s);
    std::cout << text << '\n';
}(name);
```

## Фоновая работа, отмена, завершение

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

| Что | Пояснение |
|---|---|
| `LMSleep(d)`, `LMSleep(d, cancel)` | Пауза на таймере текущего цикла. Если цикла нет — `LMException`. С флагом отмены завершается исключением `LMCancelled` примерно в пределах 50 мс после отмены |
| `LMCancel` | Общий флаг: все копии связаны. `cancel()`, `cancelled()`, `throwIfCancelled()`. Сам он ничего не прерывает, код должен его проверять |
| `LMCancelled` | Исключение отменённой операции, наследник `LMException` |
| `LMRunInPool(f)`, `LMRunInPool(pool, f)` | Выполнить `f` в потоке пула и получить `LMFuture` с результатом. Функция должна копироваться |
| `LMThreadPool(count, name)` | Собственный пул. Деструктор сначала выполняет всё, что стоит в очереди |
| `LMThreadPool::global()` | Общий пул, от 2 до 8 потоков в зависимости от процессора |
| `LMAsyncScope` | `scope << future` не даёт задаче исчезнуть, пока она не закончится, и пишет в лог её ошибку, кроме `LMCancelled` и `LMInterrupted`. Законченные задачи освобождаются по ходу дела. `empty()`, `size()`, `waitAll(loop)` |
| `LMRunUntilReady(loop, future)` | Крутить цикл, пока future не готов, и вернуть значение или бросить его ошибку. Это для `main` и тестов, в корутине используйте `co_await` |

`LMAsyncScope` не ждёт в деструкторе: незаконченные задачи будут прерваны. Если им нужно дойти до конца, вызовите `waitAll()`.

Задача, которая надолго блокируется, занимает поток пула. Если таких операций много, заведите отдельный `LMThreadPool`.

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

- Слоты из `connect()` вызываются сразу, в потоке, где вызван `emit()`, в порядке подключения.
- `connectQueued()` копирует аргументы и вызывает слот в указанном цикле. Если цикл не указан, берётся текущий, а если и его нет — `LMException`. Вызов, который ещё стоит в очереди, при отключении пропадает.
- `LMConnection` отключает слот в деструкторе. Не отбрасывайте возвращённое значение, иначе слот отключится тут же. `release()` оставляет слот на всё время жизни сигнала. `LMConnections` хранит несколько подключений: `connections += signal.connect(...)`.
- Подключать и отключать слоты можно прямо во время `emit()`. Новый слот начнёт вызываться со следующего `emit()`.
- Исключение из обычного слота вылетает из `emit()`, и слоты после него не вызываются.
- `disconnect()` из другого потока не ждёт вызова, который уже выполняется.

## Потоки

| Из любого потока | Только из потока цикла |
|---|---|
| `post`, `postAfter`, `after`, `every`, `watch`, `stop`, `handle()->post` | `run`, `runFor`, `runUntil`, `iteration`, `drain`, `beforeWait`, `setMaxWait` |
| `supplyValue`, `supplyException`, добавление обработчиков к future | уничтожение цикла |
| `LMThreadPool::submit`, `LMCancel`, `LMSignal` | `LMAsyncScope` (в нём нет блокировок, работайте с ним из одного потока) |

Запуск цикла или вызов `beforeWait` из чужого потока бросает `LMException`. Одним и тем же объектом `LMTimer`, `LMWatch` или `LMConnection` нельзя пользоваться из двух потоков одновременно. Отмена из чужого потока не ждёт обработчика, который уже выполняется.

## Ошибки

| Ошибка | Когда |
|---|---|
| `LMException` | Чужой поток, неверный интервал или дескриптор, значение прочитано раньше времени, у потока нет цикла, `submit` в пул, который завершается |
| `LMCancelled` | Отменённый `LMSleep`, `throwIfCancelled()` |
| `LMInterrupted` | Внутри корутины, чей future никто не держит |

Обработчики future не должны бросать исключений. `std::exception` из них пишется в лог с меткой `LMFuture`, всё остальное молча пропадает.

## Linux и Windows

| | Linux | Windows |
|---|---|---|
| Ожидание | `poll` и `eventfd` | Событие и таймер высокой точности |
| Что принимает `watch()` | Любой дескриптор, который понимает `poll`: сокеты, каналы, stdin | Только сокеты (`LMSocket` — это `SOCKET`), через `WSAPoll` |
| Откуда `POLLIN` и остальные | `<poll.h>` | `<winsock2.h>`. `WSAStartup` ваш код вызывает сам, до создания сокетов |
| Таймеры, пока есть хотя бы один `watch()` | Как обычно | Менее точны, ошибка примерно до 15 мс |

На Windows этот цикл не обрабатывает сообщения окон.
