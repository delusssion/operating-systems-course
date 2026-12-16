#include <dlfcn.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef float (*SinIntegralFunc)(float, float, float);
typedef float (*PiFunc)(int);

typedef struct {
    void *handle;
    SinIntegralFunc sinIntegral;
    PiFunc pi;
} Library;

const char *libraryPaths[] = {"./libimpl1.so", "./libimpl2.so"};

int loadLibrary(const char *path, Library *library) {
    library->handle = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (library->handle == NULL) {
        fprintf(stderr, "dlopen: %s\n", dlerror());
        return 0;
    }

    library->sinIntegral = (SinIntegralFunc)dlsym(library->handle, "SinIntegral");
    if (library->sinIntegral == NULL) {
        fprintf(stderr, "dlsym: %s\n", dlerror());
        dlclose(library->handle);
        return 0;
    }
    library->pi = (PiFunc)dlsym(library->handle, "Pi");
    if (library->pi == NULL) {
        fprintf(stderr, "dlsym: %s\n", dlerror());
        dlclose(library->handle);
        return 0;
    }
    return 1;
}

void printResult(const char *name, float result) {
    if (isnan(result)) {
        printf("error: wrong arguments\n");
    } else {
        printf("%s = %.7g\n", name, result);
    }
}

int main(void) {
    int current = 0;
    Library library;
    if (!loadLibrary(libraryPaths[current], &library)) {
        return 1;
    }

    printf("0        - switch library\n");
    printf("1 A B e  - integral of sin(x) on [A, B] with step e\n");
    printf("2 K      - Pi with K terms\n");
    printf("Ctrl+D to finish\n");
    printf("library: %s\n", libraryPaths[current]);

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

        if (strcmp(command, "0") == 0) {
            Library newLibrary;
            if (!loadLibrary(libraryPaths[1 - current], &newLibrary)) {
                printf("error: library is not switched\n");
                continue;
            }
            if (dlclose(library.handle) != 0) {
                fprintf(stderr, "dlclose: %s\n", dlerror());
            }
            library = newLibrary;
            current = 1 - current;
            printf("library: %s\n", libraryPaths[current]);
        } else if (strcmp(command, "1") == 0) {
            float a, b, e;
            if (sscanf(args, "%f %f %f %c", &a, &b, &e, &extra) != 3) {
                printf("error: usage: 1 A B e\n");
                continue;
            }
            printResult("SinIntegral", library.sinIntegral(a, b, e));
        } else if (strcmp(command, "2") == 0) {
            long k;
            if (sscanf(args, "%ld %c", &k, &extra) != 1 || k <= 0 || k > INT_MAX) {
                printf("error: usage: 2 K, K is a positive integer\n");
                continue;
            }
            printResult("Pi", library.pi(k));
        } else {
            printf("error: unknown command\n");
        }
    }

    free(line);
    dlclose(library.handle);
    return 0;
}
