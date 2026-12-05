#ifndef STRAND_NUM_INT_H
#define STRAND_NUM_INT_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <float.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define STRAND_ND_MAGIC 0x4E444152 /* 'NDAR' */
#define STRAND_ND_MAX_DIMS 8

typedef struct StrandArray {
    uint32_t magic;
    int32_t ndim;
    int64_t shape[STRAND_ND_MAX_DIMS];
    int64_t strides[STRAND_ND_MAX_DIMS];
    int64_t size;
    double *data;
} StrandArray;

static inline StrandArray *nd_check(const void *p) {
    if (!p) return NULL;
    const StrandArray *a = (const StrandArray *)p;
    if (a->magic != STRAND_ND_MAGIC) return NULL;
    return (StrandArray *)a;
}

StrandArray *nd_alloc(int32_t ndim, const int64_t *shape);
StrandArray *nd_alloc_1d(int64_t n);
StrandArray *nd_alloc_2d(int64_t rows, int64_t cols);
StrandArray *nd_clone(const StrandArray *a);
int nd_parse_shape(const char *spec, int64_t *dims, int max_dims);
bool nd_broadcast_shape(const StrandArray *a, const StrandArray *b,
                        int32_t *out_ndim, int64_t *out_shape);
void nd_compute_strides(int32_t ndim, const int64_t *shape, int64_t *strides);

/* Internal shared helper from strand_linalg.c used by strand_sci.c */
bool linalg_solve_raw(const double *A, const double *b, double *x, int n);
bool linalg_svd_raw(const double *A, int m, int n, double *U, double *S, double *Vt);

#endif /* STRAND_NUM_INT_H */
