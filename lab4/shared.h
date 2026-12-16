#ifndef SHARED_H
#define SHARED_H

#include <stddef.h>
#include <sys/types.h>

#define TEXT_SIZE 4096
#define ANSWER_SIZE 256

typedef struct {
    pid_t parentPid;
    int finish;
    int lastPart;
    size_t length;
    char text[TEXT_SIZE];
    char answer[ANSWER_SIZE];
} SharedData;

#endif
