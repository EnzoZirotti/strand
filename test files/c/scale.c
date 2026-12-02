#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

int main(void) {
    int64_t n = 1000;
    float *b = malloc(sizeof(float) * (size_t)n);
    for (int64_t i = 0; i < n; i++) {
        b[i] = 1.0f;
    }
    for (int64_t i = 0; i < n; i++) {
        b[i] = b[i] * 3.0f;
    }
    float sum = 0.0f;
    for (int64_t i = 0; i < n; i++) {
        sum += b[i];
    }
    if (sum == (float)(int)sum) {
        printf("%.0f\n", sum);
    } else {
        printf("%.9g\n", sum);
    }
    free(b);
    return 0;
}
