#pragma once

// RAII-обёртки над дескрипторами, mmap и именованными семафорами.

#include <semaphore.h>
#include <sys/types.h>
#include <unistd.h>

#include <string>

#include "protocol.hpp"

class Descriptor {
public:
    explicit Descriptor(int fd) : fd_(fd) {}
    Descriptor(const Descriptor&) = delete;
    Descriptor& operator=(const Descriptor&) = delete;
    ~Descriptor() {
        if (fd_ >= 0) {
            ::close(fd_);
        }
    }
    int get() const { return fd_; }

private:
    int fd_;
};

class MappedFile {
public:
    // Создаёт новый файл и инициализирует в нём SharedRegion. Готовый файл появляется
    // под именем path сразу целиком (rename), поэтому клиент не увидит его наполовину.
    static MappedFile create(const std::string& path);
    // Открывает существующий файл и проверяет его размер, сигнатуру и версию.
    static MappedFile open(const std::string& path);

    MappedFile(MappedFile&& other) noexcept;
    MappedFile& operator=(MappedFile&&) = delete;
    MappedFile(const MappedFile&) = delete;
    MappedFile& operator=(const MappedFile&) = delete;
    ~MappedFile();

    SharedRegion* operator->() const { return region_; }

private:
    explicit MappedFile(SharedRegion* region) : region_(region) {}

    SharedRegion* region_;
};

class Semaphore {
public:
    static Semaphore create(const std::string& name);
    static Semaphore open(const std::string& name);

    Semaphore(Semaphore&& other) noexcept;
    Semaphore& operator=(Semaphore&&) = delete;
    Semaphore(const Semaphore&) = delete;
    Semaphore& operator=(const Semaphore&) = delete;
    ~Semaphore();

    void post() const;  // безопасно вызывать из обработчика сигнала
    // Ждёт и забирает все накопленные сигналы. Может вернуться раньше времени,
    // поэтому после вызова нужно заново проверить буфер.
    void wait() const;

private:
    explicit Semaphore(sem_t* sem) : sem_(sem) {}

    sem_t* sem_;
};

// Имена содержат pid сервера: на macOS длина имени не больше 31 символа.
std::string serverSemaphoreName(pid_t serverPid);
std::string clientSemaphoreName(pid_t serverPid, int slot);
void unlinkSemaphores(pid_t serverPid);

bool processAlive(pid_t pid);
