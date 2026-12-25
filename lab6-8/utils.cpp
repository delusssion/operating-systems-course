#include "utils.h"

#include <pthread.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <zmq.h>

#include <cerrno>
#include <chrono>
#include <climits>
#include <cstdio>
#include <cstdlib>

bool verbose = false;

long long nowMs() {
    auto now = std::chrono::steady_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
}

bool parseNumber(const std::string& text, int& number) {
    char* end;
    errno = 0;
    long value = strtol(text.c_str(), &end, 10);
    if (text.empty() || *end != '\0' || errno != 0 || value < INT_MIN || value > INT_MAX) {
        return false;
    }
    number = value;
    return true;
}

void printZmqError(const char* name) {
    fprintf(stderr, "%s: %s\n", name, zmq_strerror(errno));
}

unsigned long long threadId() {
#ifdef __APPLE__
    uint64_t id = 0;
    pthread_threadid_np(NULL, &id);
    return id;
#else
    return syscall(SYS_gettid);
#endif
}

void logEvent(const std::string& name, const std::string& text) {
    if (verbose) {
        fprintf(stderr, "[%s pid=%d tid=%llu] %s\n", name.c_str(), (int)getpid(), threadId(), text.c_str());
    }
}
