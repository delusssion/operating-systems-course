#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include "shared.h"

volatile sig_atomic_t answerReady = 0;
volatile sig_atomic_t childFinished = 0;

void onSignal(int signalNumber) {
    if (signalNumber == SIGUSR2) {
        answerReady = 1;
    } else if (signalNumber == SIGCHLD) {
        childFinished = 1;
    }
}

int setHandlers(void) {
    struct sigaction action;
    memset(&action, 0, sizeof(action));
    action.sa_handler = onSignal;
    action.sa_flags = SA_NOCLDSTOP;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGUSR2, &action, NULL) == -1 || sigaction(SIGCHLD, &action, NULL) == -1) {
        return 0;
    }

    sigset_t blocked;
    sigemptyset(&blocked);
    sigaddset(&blocked, SIGUSR1);
    sigaddset(&blocked, SIGUSR2);
    sigaddset(&blocked, SIGCHLD);
    return sigprocmask(SIG_BLOCK, &blocked, NULL) == 0;
}

int waitForAnswer(void) {
    sigset_t empty;
    sigemptyset(&empty);
    while (!answerReady && !childFinished) {
        sigsuspend(&empty);
    }
    if (!answerReady) {
        return 0;
    }
    answerReady = 0;
    return 1;
}

int sendLine(SharedData *shared, pid_t pid, const char *line, size_t length) {
    size_t sent = 0;
    while (sent < length) {
        size_t part = length - sent;
        if (part > TEXT_SIZE) {
            part = TEXT_SIZE;
        }
        memcpy(shared->text, line + sent, part);
        shared->length = part;
        sent += part;
        shared->lastPart = sent == length;

        if (kill(pid, SIGUSR1) == -1) {
            perror("kill");
            return 0;
        }
        if (!waitForAnswer()) {
            fprintf(stderr, "error: child process does not answer\n");
            return 0;
        }
    }
    return 1;
}

SharedData *createShared(char *mapName) {
    int fd = mkstemp(mapName);
    if (fd == -1) {
        perror("mkstemp");
        return NULL;
    }
    if (ftruncate(fd, sizeof(SharedData)) == -1) {
        perror("ftruncate");
        close(fd);
        unlink(mapName);
        return NULL;
    }
    SharedData *shared = mmap(NULL, sizeof(SharedData), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (shared == MAP_FAILED) {
        perror("mmap");
        unlink(mapName);
        return NULL;
    }
    return shared;
}

int main(void) {
    char *fileName = NULL;
    size_t capacity = 0;

    printf("Enter file name: ");
    fflush(stdout);
    ssize_t nameLength = getline(&fileName, &capacity, stdin);
    if (nameLength == -1) {
        fprintf(stderr, "error: file name is empty\n");
        free(fileName);
        return 1;
    }
    if (nameLength > 0 && fileName[nameLength - 1] == '\n') {
        fileName[nameLength - 1] = '\0';
    }
    if (fileName[0] == '\0') {
        fprintf(stderr, "error: file name is empty\n");
        free(fileName);
        return 1;
    }

    if (!setHandlers()) {
        perror("signals");
        free(fileName);
        return 1;
    }

    char mapName[] = "/tmp/lab4_XXXXXX";
    SharedData *shared = createShared(mapName);
    if (shared == NULL) {
        free(fileName);
        return 1;
    }
    shared->parentPid = getpid();

    pid_t pid = fork();
    if (pid == -1) {
        perror("fork");
        munmap(shared, sizeof(SharedData));
        unlink(mapName);
        free(fileName);
        return 1;
    }

    if (pid == 0) {
        execl("./child", "child", fileName, mapName, (char *)NULL);
        perror("execl ./child");
        _exit(1);
    }

    printf("Enter numbers separated by spaces (Ctrl+D to finish):\n");

    char *line = NULL;
    size_t lineCapacity = 0;
    ssize_t lineLength;

    while ((lineLength = getline(&line, &lineCapacity, stdin)) != -1) {
        if (!sendLine(shared, pid, line, lineLength)) {
            break;
        }
        printf("%s\n", shared->answer);
    }
    free(line);

    shared->finish = 1;
    if (kill(pid, SIGUSR1) == -1 && !childFinished) {
        perror("kill");
    }

    int status = 0;
    pid_t waited = waitpid(pid, &status, 0);
    if (waited == -1) {
        perror("waitpid");
    }
    munmap(shared, sizeof(SharedData));
    if (unlink(mapName) == -1) {
        perror("unlink");
    }

    if (waited == -1) {
        free(fileName);
        return 1;
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        fprintf(stderr, "error: child process finished with error\n");
        free(fileName);
        return 1;
    }

    printf("Results are saved to %s\n", fileName);
    free(fileName);
    return 0;
}
