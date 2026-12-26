// Сервер мессенджера. Один поток: ждёт на семафоре, обходит места клиентов,
// передаёт запросы в Messenger и раскладывает ответы по буферам клиентов.

#include <fcntl.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/time.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <deque>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "ipc.hpp"
#include "messenger.hpp"

namespace {

constexpr size_t kMaxBacklog = 1000;  // сколько сообщений ждёт медленного клиента

const Semaphore* wakeup = nullptr;
volatile sig_atomic_t stopRequested = 0;
volatile sig_atomic_t timerFired = 0;

void onSignal(int signal) {
    const int savedErrno = errno;
    if (signal == SIGALRM) {
        timerFired = 1;
    } else {
        stopRequested = 1;
    }
    wakeup->post();
    errno = savedErrno;
}

class Server {
public:
    explicit Server(const std::string& path)
        : path_(path),
          file_(MappedFile::create(path)),
          requests_(Semaphore::create(serverSemaphoreName(getpid()))),
          backlog_(kMaxClients),
          messenger_([this](int client, const Message& message) { deliver(client, message); }) {
        for (int i = 0; i < kMaxClients; ++i) {
            replies_.push_back(Semaphore::create(clientSemaphoreName(getpid(), i)));
        }
    }

    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;

    ~Server() {
        file_->stopping.store(1);
        for (const auto& semaphore : replies_) {
            semaphore.post();
        }
        unlink(path_.c_str());
        unlinkSemaphores(getpid());
    }

    const Semaphore& requests() const { return requests_; }

    void run() {
        while (stopRequested == 0) {
            requests_.wait();
            const bool checkAlive = timerFired != 0;
            timerFired = 0;
            for (int i = 0; i < kMaxClients; ++i) {
                serve(i, checkAlive);
            }
            for (int i = 0; i < kMaxClients; ++i) {
                flush(i);
            }
        }
    }

private:
    void serve(int client, bool checkAlive) {
        Slot& slot = file_->slots[client];
        const pid_t owner = slot.owner.load(std::memory_order_acquire);
        if (owner == 0) {
            return;
        }
        // Признак ухода читается до разбора буфера: тогда всё, что клиент успел
        // отправить перед уходом, будет обработано.
        const bool gone = slot.closed.load(std::memory_order_acquire) != 0 ||
                          (checkAlive && !processAlive(owner));

        // Не больше одного полного буфера за проход, чтобы один клиент не занял весь сервер.
        Message request;
        uint32_t count = 0;
        while (count < kRingSize && slot.toServer.pop(request)) {
            ++count;
            if (slot.kicked.load(std::memory_order_relaxed) == 0) {
                messenger_.handle(client, request);
            }
        }
        if (count == kRingSize) {
            requests_.post();
        }

        if (gone) {
            messenger_.disconnect(client);
            release(client);
        }
    }

    // Сервер никогда не ждёт клиента: что не поместилось в буфер, остаётся в очереди.
    void deliver(int client, const Message& message) {
        Slot& slot = file_->slots[client];
        auto& backlog = backlog_[client];
        if (backlog.empty() && slot.toClient.push(message)) {
            replies_[client].post();
            return;
        }
        backlog.push_back(message);
        slot.waiting.store(1);
    }

    void flush(int client) {
        Slot& slot = file_->slots[client];
        auto& backlog = backlog_[client];
        if (backlog.empty()) {
            return;
        }
        // Флаг waiting должен стать виден клиенту раньше, чем мы проверим место в буфере.
        // Парный барьер — в Connection::receive(). Иначе обе стороны могли бы уснуть.
        std::atomic_thread_fence(std::memory_order_seq_cst);
        bool pushed = false;
        while (!backlog.empty() && slot.toClient.push(backlog.front())) {
            backlog.pop_front();
            pushed = true;
        }
        if (backlog.empty()) {
            slot.waiting.store(0);
        } else if (backlog.size() > kMaxBacklog) {
            std::cerr << "Клиент " << client << " не читает сообщения и отключён\n";
            backlog.clear();
            slot.waiting.store(0);
            slot.kicked.store(1);
            messenger_.disconnect(client);
            pushed = true;
        }
        if (pushed) {
            replies_[client].post();
        }
    }

    void release(int client) {
        Slot& slot = file_->slots[client];
        backlog_[client].clear();
        slot.toServer.reset();
        slot.toClient.reset();
        slot.closed.store(0, std::memory_order_relaxed);
        slot.kicked.store(0, std::memory_order_relaxed);
        slot.waiting.store(0, std::memory_order_relaxed);
        slot.owner.store(0, std::memory_order_release);
    }

    std::string path_;
    MappedFile file_;
    Semaphore requests_;
    std::vector<Semaphore> replies_;
    std::vector<std::deque<Message>> backlog_;
    Messenger messenger_;
};

// Второй сервер с тем же файлом запускать нельзя. Блокировку снимает само ядро,
// даже если сервер убит через SIGKILL. Файл блокировки намеренно не удаляется.
void lockOrThrow(const Descriptor& fd, const std::string& path) {
    if (fd.get() < 0) {
        throw std::runtime_error("не удалось открыть " + path + ".lock");
    }
    if (flock(fd.get(), LOCK_EX | LOCK_NB) != 0) {
        throw std::runtime_error("сервер с файлом " + path + " уже запущен");
    }
}

// Семафоры сервера, завершённого аварийно, остались в системе: удаляем их.
void cleanAfterCrash(const std::string& path) {
    try {
        const MappedFile old = MappedFile::open(path);
        unlinkSemaphores(old->serverPid);
    } catch (const std::exception&) {
        // Файла нет или он чужого формата — чистить нечего.
    }
}

// Пока объект жив, сигналы и таймер будят сервер через семафор. Деструктор отключает их
// раньше, чем семафор закроется, в том числе при исключении.
class SignalGuard {
public:
    explicit SignalGuard(const Semaphore& semaphore) {
        wakeup = &semaphore;
        struct sigaction action{};
        action.sa_handler = onSignal;
        sigemptyset(&action.sa_mask);
        for (const int signal : kSignals) {
            sigaction(signal, &action, nullptr);
        }
        // Раз в секунду проверяем, живы ли клиенты.
        itimerval timer{};
        timer.it_interval.tv_sec = 1;
        timer.it_value.tv_sec = 1;
        setitimer(ITIMER_REAL, &timer, nullptr);
    }

    SignalGuard(const SignalGuard&) = delete;
    SignalGuard& operator=(const SignalGuard&) = delete;

    ~SignalGuard() {
        for (const int signal : kSignals) {
            ::signal(signal, SIG_IGN);
        }
        wakeup = nullptr;
    }

private:
    static constexpr int kSignals[] = {SIGINT, SIGTERM, SIGHUP, SIGALRM};
};

}  // namespace

int main(int argc, char** argv) {
    if (argc > 2) {
        std::cerr << "Использование: " << argv[0] << " [файл]\n";
        return 2;
    }
    const std::string path = argc == 2 ? argv[1] : kDefaultPath;
    try {
        const Descriptor lock(
            open((path + ".lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600));
        lockOrThrow(lock, path);
        cleanAfterCrash(path);
        Server server(path);
        const SignalGuard guard(server.requests());
        std::cout << "Сервер запущен: " << path << " (pid " << getpid()
                  << "). Остановка — Ctrl+C" << std::endl;
        server.run();
        std::cout << "Сервер остановлен" << std::endl;
    } catch (const std::exception& e) {
        std::cerr << "Ошибка: " << e.what() << '\n';
        return 1;
    }
    return 0;
}
