#include <ctype.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "shared.h"

volatile sig_atomic_t dataReady = 0;

void onSignal(int signalNumber) {
    if (signalNumber == SIGUSR1) {
        dataReady = 1;
    }
}

int setHandlers(void) {
    struct sigaction action;
    memset(&action, 0, sizeof(action));
    action.sa_handler = onSignal;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGUSR1, &action, NULL) == -1 || sigaction(SIGALRM, &action, NULL) == -1) {
        return 0;
    }

    sigset_t blocked;
    sigemptyset(&blocked);
    sigaddset(&blocked, SIGUSR1);
    sigaddset(&blocked, SIGALRM);
    return sigprocmask(SIG_BLOCK, &blocked, NULL) == 0;
}

int waitForData(pid_t parentPid) {
    sigset_t empty;
    sigemptyset(&empty);
    while (!dataReady) {
        if (getppid() != parentPid) {
            return 0;
        }
        alarm(1);
        sigsuspend(&empty);
    }
    alarm(0);
    dataReady = 0;
    return 1;
}

int processLine(const char *line, FILE *file, char *answer) {
    const char *p = line;
    float sum = 0;
    int count = 0;

    while (1) {
        while (isspace((unsigned char)*p)) {
            p++;
        }
        if (*p == '\0') {
            break;
        }

        char *end;
        float number = strtof(p, &end);
        if (end == p) {
            snprintf(answer, ANSWER_SIZE, "error: line contains not a number");
            return 1;
        }
        sum += number;
        count++;
        p = end;
    }

    if (count == 0) {
        snprintf(answer, ANSWER_SIZE, "error: empty line");
        return 1;
    }

    if (fprintf(file, "%g\n", sum) < 0 || fflush(file) != 0) {
        perror("child: write to file");
        return 0;
    }
    snprintf(answer, ANSWER_SIZE, "sum = %g", sum);
    return 1;
}

int main(int argc, char *argv[]) {
    if (argc != 3) {
        fprintf(stderr, "usage: child <file name> <mapped file name>\n");
        return 1;
    }

    if (!setHandlers()) {
        perror("child: signals");
        return 1;
    }

    int fd = open(argv[2], O_RDWR);
    if (fd == -1) {
        perror("child: open mapped file");
        return 1;
    }
    SharedData *shared = mmap(NULL, sizeof(SharedData), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (shared == MAP_FAILED) {
        perror("child: mmap");
        return 1;
    }

    FILE *file = fopen(argv[1], "w");
    if (file == NULL) {
        perror("child: fopen");
        munmap(shared, sizeof(SharedData));
        return 1;
    }

    pid_t parentPid = shared->parentPid;
    char *line = NULL;
    size_t length = 0;
    int result = 0;

    while (1) {
        if (!waitForData(parentPid)) {
            fprintf(stderr, "child: parent process is dead\n");
            result = 1;
            break;
        }
        if (shared->finish) {
            break;
        }

        char *newLine = realloc(line, length + shared->length + 1);
        if (newLine == NULL) {
            perror("child: realloc");
            result = 1;
            break;
        }
        line = newLine;
        memcpy(line + length, shared->text, shared->length);
        length += shared->length;
        line[length] = '\0';

        if (shared->lastPart) {
            if (!processLine(line, file, shared->answer)) {
                result = 1;
                break;
            }
            length = 0;
        }

        if (kill(parentPid, SIGUSR2) == -1) {
            perror("child: kill");
            result = 1;
            break;
        }
    }

    free(line);
    fclose(file);
    munmap(shared, sizeof(SharedData));
    return result;
}
