#pragma once

// Клиентская сторона связи с сервером. Один поток отправляет, один принимает.

#include <atomic>
#include <optional>
#include <stdexcept>
#include <string>

#include "ipc.hpp"

// Сервер работает, но логин не принял: можно попробовать другой.
class LoginError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class Connection {
public:
    // Занимает свободное место и входит под логином.
    Connection(const std::string& path, const std::string& login);
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;
    ~Connection();

    // Ждёт, если буфер полон. false — связи с сервером больше нет.
    bool send(const Message& message);
    // Ждёт сообщение. Пустой результат — связи с сервером больше нет.
    std::optional<Message> receive();
    // Проверяет, жив ли сервер; если нет, будит receive(). Вызывать периодически.
    bool checkServer();

private:
    bool lost() const;
    void takeSlot();
    void login(const std::string& name);
    void leave();

    MappedFile file_;
    Semaphore requests_;
    std::optional<Semaphore> replies_;
    Slot* slot_ = nullptr;
    std::atomic<bool> serverDead_{false};
};
