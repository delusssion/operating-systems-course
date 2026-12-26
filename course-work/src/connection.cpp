#include "connection.hpp"

#include <unistd.h>

#include <chrono>
#include <thread>

using namespace std::chrono_literals;

Connection::Connection(const std::string& path, const std::string& name)
    : file_(MappedFile::open(path)), requests_(Semaphore::open(serverSemaphoreName(file_->serverPid))) {
    if (!processAlive(file_->serverPid)) {
        throw std::runtime_error("сервер не запущен");
    }
    takeSlot();
    try {
        replies_.emplace(Semaphore::open(
            clientSemaphoreName(file_->serverPid, static_cast<int>(slot_ - file_->slots))));
        login(name);
    } catch (...) {
        leave();
        throw;
    }
}

Connection::~Connection() {
    leave();
}

void Connection::takeSlot() {
    for (Slot& slot : file_->slots) {
        int32_t free = 0;
        if (slot.owner.compare_exchange_strong(free, getpid(), std::memory_order_acq_rel)) {
            slot_ = &slot;
            return;
        }
    }
    throw std::runtime_error("на сервере нет свободных мест");
}

void Connection::login(const std::string& name) {
    // Длинный логин нельзя молча обрезать: получился бы другой.
    if (name.size() >= kNameSize) {
        throw LoginError("Логин длиннее 31 байта");
    }
    send(makeMessage(Type::Login, name));
    // sem_timedwait нет на macOS, поэтому ответ на вход ждём опросом.
    Message reply;
    for (const auto deadline = std::chrono::steady_clock::now() + 3s; !slot_->toClient.pop(reply);) {
        if (std::chrono::steady_clock::now() > deadline || !checkServer()) {
            throw std::runtime_error("сервер не отвечает");
        }
        std::this_thread::sleep_for(1ms);
    }
    if (reply.type != Type::LoginOk) {
        throw LoginError(getField(reply.text));
    }
}

// После closed = 1 клиент к месту не обращается, и сервер может отдать его другому.
void Connection::leave() {
    slot_->closed.store(1, std::memory_order_release);
    requests_.post();
}

bool Connection::lost() const {
    return serverDead_.load() || file_->stopping.load() != 0 || slot_->kicked.load() != 0;
}

bool Connection::send(const Message& message) {
    while (!slot_->toServer.push(message)) {
        if (!checkServer()) {
            return false;
        }
        std::this_thread::sleep_for(1ms);
    }
    requests_.post();
    return !lost();
}

std::optional<Message> Connection::receive() {
    Message message;
    while (!slot_->toClient.pop(message)) {
        if (lost()) {
            return std::nullopt;
        }
        // Буфер вычитан, а у сервера есть ещё сообщения для нас: просим продолжить.
        std::atomic_thread_fence(std::memory_order_seq_cst);
        if (slot_->waiting.load() != 0) {
            requests_.post();
        }
        replies_->wait();
    }
    return message;
}

bool Connection::checkServer() {
    if (!processAlive(file_->serverPid)) {
        serverDead_.store(true);
    }
    if (lost()) {
        if (replies_) {
            replies_->post();
        }
        return false;
    }
    return true;
}
