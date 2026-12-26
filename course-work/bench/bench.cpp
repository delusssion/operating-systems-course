// Замеры. Сервер должен быть уже запущен: ./bench_messenger <файл сервера>

#include <sched.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <exception>
#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "../src/connection.hpp"

namespace {

using Clock = std::chrono::steady_clock;

constexpr int kWarmup = 1000;
constexpr int kRoundTrips = 50000;
constexpr int kRepeats = 5;
constexpr int kStream = 300000;

void require(bool condition, const char* what) {
    if (!condition) {
        throw std::runtime_error(what);
    }
}

// Время одного обмена "туда и обратно": медиана и 99-й процентиль.
void measureRoundTrip(const char* name, const std::function<void()>& roundTrip) {
    for (int i = 0; i < kWarmup; ++i) {
        roundTrip();
    }
    std::vector<double> times(kRoundTrips);
    for (double& time : times) {
        const auto start = Clock::now();
        roundTrip();
        time = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
    }
    std::sort(times.begin(), times.end());
    std::printf("| %s | %.1f | %.1f |\n", name, times[times.size() / 2],
                times[times.size() * 99 / 100]);
    std::fflush(stdout);
}

template <class Child>
pid_t startChild(Child child) {
    const pid_t pid = fork();
    require(pid >= 0, "fork");
    if (pid == 0) {
        try {
            child();
        } catch (const std::exception& e) {
            std::cerr << "Ошибка в дочернем процессе: " << e.what() << '\n';
            _exit(1);
        }
        _exit(0);
    }
    return pid;
}

void waitChild(pid_t pid) {
    int status = 0;
    require(waitpid(pid, &status, 0) == pid && status == 0, "дочерний процесс завершился с ошибкой");
}

void readAll(int fd, Message& message) {
    size_t done = 0;
    while (done < sizeof(message)) {
        const ssize_t count = read(fd, reinterpret_cast<char*>(&message) + done, sizeof(message) - done);
        require(count > 0, "read");
        done += static_cast<size_t>(count);
    }
}

void writeAll(int fd, const Message& message) {
    size_t done = 0;
    while (done < sizeof(message)) {
        const ssize_t count =
            write(fd, reinterpret_cast<const char*>(&message) + done, sizeof(message) - done);
        require(count > 0, "write");
        done += static_cast<size_t>(count);
    }
}

// Два процесса обмениваются сообщениями напрямую через каналы.
void benchPipe() {
    int there[2];
    int back[2];
    require(pipe(there) == 0 && pipe(back) == 0, "pipe");
    const int total = kWarmup + kRoundTrips;
    const pid_t child = startChild([&] {
        Message message;
        for (int i = 0; i < total; ++i) {
            readAll(there[0], message);
            writeAll(back[1], message);
        }
    });
    Message message = makeMessage(Type::Direct, "", "ping");
    measureRoundTrip("два процесса, pipe", [&] {
        writeAll(there[1], message);
        readAll(back[0], message);
    });
    waitChild(child);
    for (const int fd : {there[0], there[1], back[0], back[1]}) {
        close(fd);
    }
}

// То же через кольцевые буферы в отображаемом файле и семафоры.
void benchMmap() {
    const std::string path = "/tmp/osi-bench-" + std::to_string(getpid());
    const MappedFile file = MappedFile::create(path);
    Slot& slot = file->slots[0];
    const std::string base = serverSemaphoreName(getpid());
    const Semaphore there = Semaphore::create(base);
    const Semaphore back = Semaphore::create(base + "-0");
    const auto receive = [](Ring& ring, const Semaphore& semaphore, Message& message) {
        while (!ring.pop(message)) {
            semaphore.wait();
        }
    };
    const int total = kWarmup + kRoundTrips;
    const pid_t child = startChild([&] {
        Message message;
        for (int i = 0; i < total; ++i) {
            receive(slot.toServer, there, message);
            slot.toClient.push(message);
            back.post();
        }
    });
    Message message = makeMessage(Type::Direct, "", "ping");
    measureRoundTrip("два процесса, memory map", [&] {
        slot.toServer.push(message);
        there.post();
        receive(slot.toClient, back, message);
    });
    waitChild(child);
    unlinkSemaphores(getpid());
    unlink(path.c_str());
}

// Поток сообщений в одну сторону: сколько передаётся за секунду (медиана повторов).
void measureStream(const char* name, const std::function<void()>& stream) {
    std::vector<double> times(kRepeats);
    for (double& time : times) {
        const auto start = Clock::now();
        stream();
        time = std::chrono::duration<double>(Clock::now() - start).count();
    }
    std::sort(times.begin(), times.end());
    std::printf("| %s | %.0f |\n", name, kStream / times[kRepeats / 2]);
    std::fflush(stdout);
}

void streamPipe() {
    int fds[2];
    require(pipe(fds) == 0, "pipe");
    const pid_t child = startChild([&] {
        Message message;
        for (int i = 0; i < kStream; ++i) {
            readAll(fds[0], message);
        }
    });
    const Message message = makeMessage(Type::Direct, "", "stream");
    for (int i = 0; i < kStream; ++i) {
        writeAll(fds[1], message);
    }
    waitChild(child);
    close(fds[0]);
    close(fds[1]);
}

void streamMmap() {
    const std::string path = "/tmp/osi-bench-" + std::to_string(getpid());
    const MappedFile file = MappedFile::create(path);
    Ring& ring = file->slots[0].toServer;
    const Semaphore ready = Semaphore::create(serverSemaphoreName(getpid()));
    const pid_t child = startChild([&] {
        Message message;
        for (int i = 0; i < kStream; ++i) {
            while (!ring.pop(message)) {
                ready.wait();
            }
        }
    });
    const Message message = makeMessage(Type::Direct, "", "stream");
    for (int i = 0; i < kStream; ++i) {
        while (!ring.push(message)) {
            sched_yield();
        }
        ready.post();
    }
    waitChild(child);
    unlinkSemaphores(getpid());
    unlink(path.c_str());
}

void waitFor(Connection& connection, Type type) {
    while (const auto message = connection.receive()) {
        if (message->type == type) {
            return;
        }
        require(message->type != Type::Error, "сервер вернул ошибку");
    }
    throw std::runtime_error("связь с сервером потеряна");
}

// Полный путь: клиент -> сервер -> клиент (сообщение самому себе).
void benchServer(const std::string& path) {
    Connection connection(path, "bench");
    const Message message = makeMessage(Type::Direct, "bench", "ping");
    measureRoundTrip("клиент - сервер - клиент", [&] {
        connection.send(message);
        waitFor(connection, Type::DirectMessage);
    });
}

// Один участник пишет в группу, получают все. Отправитель опережает самого медленного
// получателя не больше чем на kWindow сообщений: измеряется доставка, а не рост очереди.
double benchGroup(const std::string& path, int size, int messages) {
    constexpr int kWindow = 32;
    std::vector<std::unique_ptr<Connection>> members;
    for (int i = 0; i < size; ++i) {
        members.push_back(std::make_unique<Connection>(path, "b" + std::to_string(i)));
        members[i]->send(makeMessage(i == 0 ? Type::GroupCreate : Type::GroupJoin, "bench"));
        waitFor(*members[i], Type::Info);
    }
    std::vector<std::atomic<int>> received(size);
    std::atomic<bool> failed{false};
    const Message message = makeMessage(Type::GroupSend, "bench", "сообщение в группу");
    const auto start = Clock::now();
    std::vector<std::thread> readers;
    for (int i = 0; i < size; ++i) {
        readers.emplace_back([&, i] {
            try {
                for (int n = 1; n <= messages; ++n) {
                    waitFor(*members[i], Type::GroupMessage);
                    received[i].store(n);
                }
            } catch (const std::exception&) {
                failed.store(true);
            }
        });
    }
    for (int n = 0; n < messages && !failed; ++n) {
        for (const auto& count : received) {
            while (n - count.load() >= kWindow && !failed) {
                sched_yield();
            }
        }
        members[0]->send(message);
    }
    for (auto& reader : readers) {
        reader.join();
    }
    const double seconds = std::chrono::duration<double>(Clock::now() - start).count();
    require(!failed, "получатель потерял связь с сервером");
    return seconds;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Использование: " << argv[0] << " <файл сервера>\n";
        return 2;
    }
    try {
        std::printf("Размер сообщения: %zu байт, обменов: %d\n\n", sizeof(Message), kRoundTrips);
        std::printf("| обмен туда и обратно | медиана, мкс | 99%%, мкс |\n|---|---|---|\n");
        std::fflush(stdout);
        benchPipe();
        benchMmap();
        benchServer(argv[1]);

        std::printf("\n| поток в одну сторону | сообщений за 1 с |\n|---|---|\n");
        std::fflush(stdout);
        measureStream("два процесса, pipe", streamPipe);
        measureStream("два процесса, memory map", streamMmap);

        std::printf("\n| участников | сообщений в группу за 1 с | доставок за 1 с |\n|---|---|---|\n");
        for (const int size : {2, 4, 8, 16, 32, 64}) {
            const int messages = 80000 / size;
            std::vector<double> times;
            for (int i = 0; i < kRepeats; ++i) {
                times.push_back(benchGroup(argv[1], size, messages));
                // Сервер освобождает логины и группу после отключения клиентов.
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            std::sort(times.begin(), times.end());
            const double rate = messages / times[kRepeats / 2];
            std::printf("| %d | %.0f | %.0f |\n", size, rate, rate * size);
            std::fflush(stdout);
        }
    } catch (const std::exception& e) {
        std::cerr << "Ошибка: " << e.what() << '\n';
        return 1;
    }
    return 0;
}
