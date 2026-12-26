#include "ipc.hpp"

#include <fcntl.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <new>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace {

[[noreturn]] void fail(int error, const std::string& what) {
    throw std::system_error(error, std::generic_category(), what);
}

// После mmap дескриптор можно закрывать: отображение остаётся.
void* mapShared(int fd, const std::string& path) {
    void* memory =
        mmap(nullptr, sizeof(SharedRegion), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (memory == MAP_FAILED) {
        fail(errno, "mmap " + path);
    }
    return memory;
}

}  // namespace

MappedFile MappedFile::create(const std::string& path) {
    const std::string temporary = path + ".new";
    unlink(temporary.c_str());
    Descriptor fd(::open(temporary.c_str(), O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600));
    if (fd.get() < 0) {
        fail(errno, "open " + temporary);
    }
    if (ftruncate(fd.get(), sizeof(SharedRegion)) != 0) {
        fail(errno, "ftruncate " + temporary);
    }
    // Без (): иначе весь файл заполнялся бы нулями, а он и так нулевой после ftruncate.
    MappedFile file(new (mapShared(fd.get(), temporary)) SharedRegion);
    file->serverPid = getpid();
    if (rename(temporary.c_str(), path.c_str()) != 0) {
        const int error = errno;
        unlink(temporary.c_str());
        fail(error, "rename " + path);
    }
    return file;
}

MappedFile MappedFile::open(const std::string& path) {
    Descriptor fd(::open(path.c_str(), O_RDWR | O_CLOEXEC));
    if (fd.get() < 0) {
        fail(errno, "open " + path);
    }
    struct stat info{};
    if (fstat(fd.get(), &info) != 0) {
        fail(errno, "fstat " + path);
    }
    if (info.st_size != static_cast<off_t>(sizeof(SharedRegion))) {
        throw std::runtime_error(path + ": неподходящий размер файла");
    }
    MappedFile file(static_cast<SharedRegion*>(mapShared(fd.get(), path)));
    if (file->magic != kMagic || file->version != kVersion) {
        throw std::runtime_error(path + ": это не файл мессенджера или другая версия");
    }
    return file;
}

MappedFile::MappedFile(MappedFile&& other) noexcept
    : region_(std::exchange(other.region_, nullptr)) {}

MappedFile::~MappedFile() {
    if (region_ != nullptr) {
        munmap(region_, sizeof(SharedRegion));
    }
}

Semaphore Semaphore::create(const std::string& name) {
    sem_unlink(name.c_str());
    sem_t* sem = sem_open(name.c_str(), O_CREAT | O_EXCL, 0600, 0);
    if (sem == SEM_FAILED) {
        fail(errno, "sem_open " + name);
    }
    return Semaphore(sem);
}

Semaphore Semaphore::open(const std::string& name) {
    sem_t* sem = sem_open(name.c_str(), 0);
    if (sem == SEM_FAILED) {
        fail(errno, "sem_open " + name);
    }
    return Semaphore(sem);
}

Semaphore::Semaphore(Semaphore&& other) noexcept : sem_(std::exchange(other.sem_, nullptr)) {}

Semaphore::~Semaphore() {
    if (sem_ != nullptr) {
        sem_close(sem_);
    }
}

void Semaphore::post() const {
    // Единственная возможная ошибка — переполнение счётчика. Она не страшна:
    // счётчик больше нуля, значит ждущий процесс всё равно проснётся.
    sem_post(sem_);
}

void Semaphore::wait() const {
    if (sem_wait(sem_) != 0) {
        if (errno == EINTR) {
            return;
        }
        fail(errno, "sem_wait");
    }
    while (sem_trywait(sem_) == 0) {
    }
}

std::string serverSemaphoreName(pid_t serverPid) {
    return "/osi-msg-" + std::to_string(serverPid);
}

std::string clientSemaphoreName(pid_t serverPid, int slot) {
    return serverSemaphoreName(serverPid) + "-" + std::to_string(slot);
}

void unlinkSemaphores(pid_t serverPid) {
    sem_unlink(serverSemaphoreName(serverPid).c_str());
    for (int i = 0; i < kMaxClients; ++i) {
        sem_unlink(clientSemaphoreName(serverPid, i).c_str());
    }
}

bool processAlive(pid_t pid) {
    return kill(pid, 0) == 0 || errno == EPERM;
}
