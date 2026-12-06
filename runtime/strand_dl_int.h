#ifndef STRAND_DL_INT_H
#define STRAND_DL_INT_H

#include "strand_num_int.h"
#include "strand_rt.h"

#define STRAND_TENSOR_MAGIC 0x54454E53 /* 'TENS' */
#define STRAND_LAYER_MAGIC  0x4C415952 /* 'LAYR' */
#define STRAND_OPTIM_MAGIC  0x4F50544D /* 'OPTM' */
#define STRAND_TENSOR_MAX_DIMS 4
#define STRAND_TENSOR_MAX_PARENTS 12

typedef enum {
    TOP_LEAF = 0,
    TOP_ADD,
    TOP_SUB,
    TOP_MUL,
    TOP_DIV,
    TOP_ADD_S,
    TOP_SUB_S,
    TOP_RSUB_S,
    TOP_MUL_S,
    TOP_DIV_S,
    TOP_RDIV_S,
    TOP_NEG,
    TOP_MATMUL,
    TOP_TRANSPOSE,
    TOP_RESHAPE,
    TOP_SUM,
    TOP_MEAN,
    TOP_SUM_AXIS,
    TOP_MEAN_AXIS,
    TOP_POW,
    TOP_EXP,
    TOP_LOG,
    TOP_SQRT,
    TOP_ABS,
    TOP_RELU,
    TOP_LEAKY_RELU,
    TOP_SIGMOID,
    TOP_TANH,
    TOP_GELU,
    TOP_SILU,
    TOP_SOFTMAX,
    TOP_LOG_SOFTMAX,
    TOP_MSE,
    TOP_MAE,
    TOP_BCE,
    TOP_CROSS_ENTROPY,
    TOP_CUSTOM
} TensorOp;

typedef struct StrandTensor StrandTensor;
typedef void (*TensorBackwardFn)(StrandTensor *out);
typedef void (*TensorAuxFreeFn)(void *aux);

struct StrandTensor {
    uint32_t magic;
    int32_t ndim;
    int64_t shape[STRAND_TENSOR_MAX_DIMS];
    int64_t strides[STRAND_TENSOR_MAX_DIMS];
    int64_t size;
    double *data;
    double *grad;
    bool requires_grad;
    bool is_param;     /* owned by layer or user leaf; never auto-freed by clear_graph */
    bool on_tape;      /* tracked in autograd tape for clear_graph */
    int32_t tape_idx;
    TensorOp op;
    int32_t n_parents;
    StrandTensor *parents[STRAND_TENSOR_MAX_PARENTS];
    int64_t aux_i[8];
    double aux_d[4];
    void *aux_buf;
    TensorBackwardFn custom_bw;
    TensorAuxFreeFn aux_free;
    int32_t visit_mark;
};

static inline StrandTensor *tensor_check(const void *p) {
    if (!p) return NULL;
    const StrandTensor *t = (const StrandTensor *)p;
    if (t->magic != STRAND_TENSOR_MAGIC) return NULL;
    return (StrandTensor *)t;
}

/* Internal autograd helpers shared between strand_dl_autograd.c and strand_dl_nn.c */
StrandTensor *dl_tensor_alloc(int32_t ndim, const int64_t *shape, bool req_grad, bool is_param);
StrandTensor *dl_tensor_alloc_1d(int64_t n, bool req_grad, bool is_param);
StrandTensor *dl_tensor_alloc_2d(int64_t r, int64_t c, bool req_grad, bool is_param);
StrandTensor *dl_tensor_alloc_3d(int64_t d0, int64_t d1, int64_t d2, bool req_grad, bool is_param);
StrandTensor *dl_tensor_alloc_4d(int64_t d0, int64_t d1, int64_t d2, int64_t d3, bool req_grad, bool is_param);
void dl_tensor_add_parent(StrandTensor *out, StrandTensor *parent);
void dl_tensor_ensure_grad(StrandTensor *t);
void dl_tensor_free_internal(StrandTensor *t);

/* Deterministic RNG for weight initialization & dropout */
uint64_t dl_rng_next(void);
double dl_rng_uniform(void);
double dl_rng_normal(void);

/* High-performance GEMM with optional CUDA GPU offload:
 * C = (accum ? C : 0) + op(A) * op(B)
 * op(A) is (M, K), op(B) is (K, N), C is (M, N) row-major.
 */
void dl_gemm(const double *A, const double *B, double *C,
             int M, int K, int N, bool transA, bool transB, bool accum);

#endif /* STRAND_DL_INT_H */
