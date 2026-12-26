// Кольцевой буфер в отображаемом файле: границы и передача между процессами.

#include <sched.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../src/ipc.hpp"
#include "check.hpp"

int main() {
    constexpr int kCount = 200000;
    const std::string path = "/tmp/osi-ring-test-" + std::to_string(getpid());
    const MappedFile file = MappedFile::create(path);
    Ring& ring = file->slots[0].toServer;
    Message message{};

    CHECK(!ring.pop(message));
    for (uint32_t i = 0; i < kRingSize; ++i) {
        message.time = i;
        CHECK(ring.push(message));
    }
    CHECK(!ring.push(message));
    for (uint32_t i = 0; i < kRingSize; ++i) {
        CHECK(ring.pop(message) && message.time == i);
    }
    CHECK(!ring.pop(message));

    // Ребёнок открывает файл заново, как отдельная программа.
    const pid_t child = fork();
    CHECK(child >= 0);
    if (child == 0) {
        const MappedFile same = MappedFile::open(path);
        for (int i = 0; i < kCount; ++i) {
            const Message next = makeMessage(Type::Direct, "", std::to_string(i));
            while (!same->slots[0].toServer.push(next)) {
                sched_yield();
            }
        }
        _exit(0);
    }
    for (int i = 0; i < kCount; ++i) {
        while (!ring.pop(message)) {
            sched_yield();
        }
        CHECK(getField(message.text) == std::to_string(i));
    }
    int status = 0;
    CHECK(waitpid(child, &status, 0) == child && status == 0);
    unlink(path.c_str());
    std::cout << "test_ring: OK\n";
}
