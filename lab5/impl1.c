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
    double sum = 0;
    for (long i = 0; i < n; i++) {
        sum += sin(A + (i + 0.5) * h);
    }
    return sum * h;
}

float Pi(int K) {
    if (K <= 0) {
        return NAN;
    }

    double sum = 0;
    double sign = 1;
    for (int i = 0; i < K; i++) {
        sum += sign / (2.0 * i + 1);
        sign = -sign;
    }
    return 4 * sum;
}
