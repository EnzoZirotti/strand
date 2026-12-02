#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static int64_t now_ns(void) {
    static LARGE_INTEGER freq;
    if (freq.QuadPart == 0) {
        QueryPerformanceFrequency(&freq);
    }
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return (int64_t)((now.QuadPart * 1000000000ull) / (unsigned long long)freq.QuadPart);
}
#else
#include <time.h>
static int64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000ll + (int64_t)ts.tv_nsec;
}
#endif

int main(void) {
    int64_t n = 4000000;
    int64_t *restrict a = malloc(sizeof(int64_t) * (size_t)n);
    int64_t *restrict b = malloc(sizeof(int64_t) * (size_t)n);
    for (int64_t i = 0; i < n; i++) {
        a[i] = 1;
        b[i] = 2;
    }
    int64_t t0 = now_ns();
    int64_t sum = 0;
    for (int64_t i = 0; i < n; i++) {
        sum += a[i] * b[i];
    }
    int64_t t1 = now_ns();
    printf("%lld\n%lld\n", (long long)sum, (long long)(t1 - t0));
    free(a);
    free(b);
    return 0;
}
