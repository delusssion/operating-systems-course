#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "contract.h"

void printResult(const char *name, float result) {
    if (isnan(result)) {
        printf("error: wrong arguments\n");
    } else {
        printf("%s = %.7g\n", name, result);
    }
}

int main(void) {
    printf("1 A B e  - integral of sin(x) on [A, B] with step e\n");
    printf("2 K      - Pi with K terms\n");
    printf("Ctrl+D to finish\n");

    char *line = NULL;
    size_t capacity = 0;

    while (getline(&line, &capacity, stdin) != -1) {
        char command[16];
        int position = 0;
        if (sscanf(line, "%15s%n", command, &position) != 1) {
            continue;
        }
        const char *args = line + position;
        char extra;

        if (strcmp(command, "1") == 0) {
            float a, b, e;
            if (sscanf(args, "%f %f %f %c", &a, &b, &e, &extra) != 3) {
                printf("error: usage: 1 A B e\n");
                continue;
            }
            printResult("SinIntegral", SinIntegral(a, b, e));
        } else if (strcmp(command, "2") == 0) {
            long k;
            if (sscanf(args, "%ld %c", &k, &extra) != 1 || k <= 0 || k > INT_MAX) {
                printf("error: usage: 2 K, K is a positive integer\n");
                continue;
            }
            printResult("Pi", Pi(k));
        } else {
            printf("error: unknown command\n");
        }
    }

    free(line);
    return 0;
}
