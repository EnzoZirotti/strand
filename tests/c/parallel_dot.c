#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <process.h>

typedef struct {
    int64_t *a;
    int64_t begin;
    int64_t end;
    int64_t partial;
} Chunk;

static unsigned __stdcall worker(void *param) {
    Chunk *chunk = (Chunk *)param;
    int64_t sum = 0;
    for (int64_t i = chunk->begin; i < chunk->end; i++) {
        sum += chunk->a[i];
    }
    chunk->partial = sum;
    return 0;
}

int main(void) {
    int64_t n = 100000;
    int64_t *a = malloc(sizeof(int64_t) * (size_t)n);
    for (int64_t i = 0; i < n; i++) {
        a[i] = 1;
    }
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    int threads = (int)info.dwNumberOfProcessors;
    if (threads < 1) {
        threads = 1;
    }
    if (threads > 8) {
        threads = 8;
    }
    Chunk chunks[8];
    HANDLE handles[8];
    int64_t chunk = (n + threads - 1) / threads;
    int used = 0;
    for (int t = 0; t < threads; t++) {
        int64_t begin = (int64_t)t * chunk;
        if (begin >= n) {
            break;
        }
        int64_t end = begin + chunk;
        if (end > n) {
            end = n;
        }
        chunks[used].a = a;
        chunks[used].begin = begin;
        chunks[used].end = end;
        chunks[used].partial = 0;
        handles[used] = (HANDLE)_beginthreadex(NULL, 0, worker, &chunks[used], 0, NULL);
        used++;
    }
    int64_t sum = 0;
    for (int t = 0; t < used; t++) {
        WaitForSingleObject(handles[t], INFINITE);
        CloseHandle(handles[t]);
        sum += chunks[t].partial;
    }
    printf("%lld\n", (long long)sum);
    free(a);
    return 0;
}
#else
#include <pthread.h>

typedef struct {
    int64_t *a;
    int64_t begin;
    int64_t end;
    int64_t partial;
} Chunk;

static void *worker(void *param) {
    Chunk *chunk = (Chunk *)param;
    int64_t sum = 0;
    for (int64_t i = chunk->begin; i < chunk->end; i++) {
        sum += chunk->a[i];
    }
    chunk->partial = sum;
    return NULL;
}

int main(void) {
    int64_t n = 100000;
    int64_t *a = malloc(sizeof(int64_t) * (size_t)n);
    for (int64_t i = 0; i < n; i++) {
        a[i] = 1;
    }
    Chunk chunk = {a, 0, n, 0};
    worker(&chunk);
    printf("%lld\n", (long long)chunk.partial);
    free(a);
    return 0;
}
#endif
