#include <math.h>

#include "contract.h"

#define MAX_STEPS 1e9

float SinIntegral(float A, float B, float e) {
    double steps = ceil(fabs((double)B - A) / e);
    if (!(e > 0) || !(steps <= MAX_STEPS)) {
        return NAN;
    }
    if (steps == 0) {
        return 0;
    }

    long n = (long)steps;
    double h = ((double)B - A) / n;
    double sum = (sin(A) + sin(B)) / 2;
    for (long i = 1; i < n; i++) {
        sum += sin(A + i * h);
    }
    return sum * h;
}

float Pi(int K) {
    if (K <= 0) {
        return NAN;
    }

    double product = 1;
    for (int i = 0; i < K; i++) {
        double n = i + 1.0;
        product *= 4 * n * n / (4 * n * n - 1);
    }
    return 2 * product;
}
