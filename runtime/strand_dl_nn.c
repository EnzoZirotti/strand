/* Pure-C11 Deep Learning Layers, Sequential Container, Serialization & Optimizers */
#include "strand_dl_int.h"

typedef enum {
    LAYER_LINEAR = 1,
    LAYER_CONV2D,
    LAYER_MAXPOOL2D,
    LAYER_FLATTEN,
    LAYER_RNN,
    LAYER_RNN_LAST,
    LAYER_ATTENTION,
    LAYER_LAYERNORM,
    LAYER_EMBEDDING,
    LAYER_DROPOUT,
    LAYER_RELU,
    LAYER_GELU,
    LAYER_TANH,
    LAYER_SIGMOID,
    LAYER_SEQUENTIAL
} LayerKind;

typedef struct StrandLayer StrandLayer;

struct StrandLayer {
    uint32_t magic;
    LayerKind kind;
    bool training;
    int32_t in_dim;
    int32_t out_dim;
    int32_t k_size;
    int32_t stride;
    int32_t padding;
    int32_t n_heads;
    double drop_p;
    /* Learnable parameters (owned by this layer, is_param = true) */
    int32_t n_params;
    StrandTensor *params[10];
    /* Sequential child layers (referenced, freed on seq free if owned) */
    StrandLayer **children;
    int32_t n_children;
    int32_t cap_children;
};

static inline StrandLayer *layer_check(const void *p) {
    if (!p) return NULL;
    const StrandLayer *l = (const StrandLayer *)p;
    if (l->magic != STRAND_LAYER_MAGIC) return NULL;
    return (StrandLayer *)l;
}

static StrandLayer *layer_alloc(LayerKind kind) {
    StrandLayer *l = (StrandLayer *)calloc(1, sizeof(StrandLayer));
    if (!l) return NULL;
    l->magic = STRAND_LAYER_MAGIC;
    l->kind = kind;
    l->training = true;
    return l;
}

static void init_xavier(StrandTensor *t, double fan_in, double fan_out) {
    double std = sqrt(2.0 / (fan_in + fan_out));
    for (int64_t i = 0; i < t->size; i++) t->data[i] = dl_rng_normal() * std;
}

static void init_he(StrandTensor *t, double fan_in) {
    double std = sqrt(2.0 / (fan_in > 0.0 ? fan_in : 1.0));
    for (int64_t i = 0; i < t->size; i++) t->data[i] = dl_rng_normal() * std;
}

/* ============================================================================
 * Layer Constructors
 * ============================================================================ */

void *strand_nn_linear(int64_t in_f, int64_t out_f) {
    StrandLayer *l = layer_alloc(LAYER_LINEAR);
    if (!l) return NULL;
    l->in_dim = (int32_t)in_f;
    l->out_dim = (int32_t)out_f;
    l->params[0] = dl_tensor_alloc_2d(in_f, out_f, true, true);
    l->params[1] = dl_tensor_alloc_1d(out_f, true, true);
    init_xavier(l->params[0], (double)in_f, (double)out_f);
    l->n_params = 2;
    return l;
}

void *strand_nn_conv2d(int64_t in_ch, int64_t out_ch, int64_t k, int64_t stride, int64_t pad) {
    StrandLayer *l = layer_alloc(LAYER_CONV2D);
    if (!l) return NULL;
    l->in_dim = (int32_t)in_ch;
    l->out_dim = (int32_t)out_ch;
    l->k_size = (int32_t)(k > 0 ? k : 3);
    l->stride = (int32_t)(stride > 0 ? stride : 1);
    l->padding = (int32_t)(pad >= 0 ? pad : 0);
    int64_t kcol = in_ch * l->k_size * l->k_size;
    l->params[0] = dl_tensor_alloc_2d(out_ch, kcol, true, true);
    l->params[1] = dl_tensor_alloc_1d(out_ch, true, true);
    init_he(l->params[0], (double)kcol);
    l->n_params = 2;
    return l;
}

void *strand_nn_maxpool2d(int64_t k, int64_t stride) {
    StrandLayer *l = layer_alloc(LAYER_MAXPOOL2D);
    if (!l) return NULL;
    l->k_size = (int32_t)(k > 0 ? k : 2);
    l->stride = (int32_t)(stride > 0 ? stride : l->k_size);
    return l;
}

void *strand_nn_flatten(void) {
    return layer_alloc(LAYER_FLATTEN);
}

static void *make_rnn_layer(LayerKind kind, int64_t in_sz, int64_t hid_sz) {
    StrandLayer *l = layer_alloc(kind);
    if (!l) return NULL;
    l->in_dim = (int32_t)in_sz;
    l->out_dim = (int32_t)hid_sz;
    l->params[0] = dl_tensor_alloc_2d(in_sz, hid_sz, true, true);  /* W_ih */
    l->params[1] = dl_tensor_alloc_2d(hid_sz, hid_sz, true, true); /* W_hh */
    l->params[2] = dl_tensor_alloc_1d(hid_sz, true, true);         /* b_h */
    init_xavier(l->params[0], (double)in_sz, (double)hid_sz);
    init_xavier(l->params[1], (double)hid_sz, (double)hid_sz);
    l->n_params = 3;
    return l;
}

void *strand_nn_rnn(int64_t in_sz, int64_t hid_sz) {
    return make_rnn_layer(LAYER_RNN, in_sz, hid_sz);
}

void *strand_nn_rnn_last(int64_t in_sz, int64_t hid_sz) {
    return make_rnn_layer(LAYER_RNN_LAST, in_sz, hid_sz);
}

void *strand_nn_attention(int64_t d_model, int64_t n_heads) {
    StrandLayer *l = layer_alloc(LAYER_ATTENTION);
    if (!l) return NULL;
    int32_t D = (int32_t)(d_model > 0 ? d_model : 1);
    int32_t H = (int32_t)(n_heads > 0 ? n_heads : 1);
    if (D % H != 0) H = 1;
    l->in_dim = D;
    l->out_dim = D;
    l->n_heads = H;
    /* W_q, b_q, W_k, b_k, W_v, b_v, W_o, b_o */
    for (int i = 0; i < 4; i++) {
        l->params[i * 2] = dl_tensor_alloc_2d(D, D, true, true);
        l->params[i * 2 + 1] = dl_tensor_alloc_1d(D, true, true);
        init_xavier(l->params[i * 2], (double)D, (double)D);
    }
    l->n_params = 8;
    return l;
}

void *strand_nn_layernorm(int64_t features) {
    StrandLayer *l = layer_alloc(LAYER_LAYERNORM);
    if (!l) return NULL;
    l->in_dim = (int32_t)features;
    l->out_dim = (int32_t)features;
    l->params[0] = dl_tensor_alloc_1d(features, true, true); /* gamma */
    l->params[1] = dl_tensor_alloc_1d(features, true, true); /* beta */
    for (int64_t i = 0; i < features; i++) l->params[0]->data[i] = 1.0;
    l->n_params = 2;
    return l;
}

void *strand_nn_embedding(int64_t vocab_size, int64_t embed_dim) {
    StrandLayer *l = layer_alloc(LAYER_EMBEDDING);
    if (!l) return NULL;
    l->in_dim = (int32_t)vocab_size;
    l->out_dim = (int32_t)embed_dim;
    l->params[0] = dl_tensor_alloc_2d(vocab_size, embed_dim, true, true);
    for (int64_t i = 0; i < l->params[0]->size; i++) l->params[0]->data[i] = dl_rng_normal() * 0.1;
    l->n_params = 1;
    return l;
}

void *strand_nn_dropout(double p) {
    StrandLayer *l = layer_alloc(LAYER_DROPOUT);
    if (!l) return NULL;
    l->drop_p = (p >= 0.0 && p < 1.0) ? p : 0.0;
    return l;
}

void *strand_nn_act_relu(void)    { return layer_alloc(LAYER_RELU); }
void *strand_nn_act_gelu(void)    { return layer_alloc(LAYER_GELU); }
void *strand_nn_act_tanh(void)    { return layer_alloc(LAYER_TANH); }
void *strand_nn_act_sigmoid(void) { return layer_alloc(LAYER_SIGMOID); }
void *strand_nn_sequential(void)  { return layer_alloc(LAYER_SEQUENTIAL); }

void strand_layer_add(void *pseq, void *pchild) {
    StrandLayer *seq = layer_check(pseq);
    StrandLayer *ch = layer_check(pchild);
    if (!seq || seq->kind != LAYER_SEQUENTIAL || !ch) return;
    if (seq->n_children >= seq->cap_children) {
        int32_t nc = seq->cap_children ? seq->cap_children * 2 : 8;
        StrandLayer **arr = (StrandLayer **)realloc(seq->children, (size_t)nc * sizeof(StrandLayer *));
        if (!arr) return;
        seq->children = arr;
        seq->cap_children = nc;
    }
    seq->children[seq->n_children++] = ch;
}

void strand_layer_train(void *pl, bool mode) {
    StrandLayer *l = layer_check(pl);
    if (!l) return;
    l->training = mode;
    if (l->kind == LAYER_SEQUENTIAL) {
        for (int32_t i = 0; i < l->n_children; i++) strand_layer_train(l->children[i], mode);
    }
}

void *strand_layer_weight(const void *pl) {
    const StrandLayer *l = layer_check(pl);
    if (!l || l->n_params < 1) return NULL;
    return l->params[0];
}

void *strand_layer_bias(const void *pl) {
    const StrandLayer *l = layer_check(pl);
    if (!l || l->n_params < 2) return NULL;
    return l->params[1];
}

int64_t strand_layer_param_count(const void *pl) {
    const StrandLayer *l = layer_check(pl);
    if (!l) return 0;
    int64_t tot = 0;
    for (int32_t i = 0; i < l->n_params; i++) {
        if (l->params[i]) tot += l->params[i]->size;
    }
    if (l->kind == LAYER_SEQUENTIAL) {
        for (int32_t i = 0; i < l->n_children; i++) tot += strand_layer_param_count(l->children[i]);
    }
    return tot;
}

/* ============================================================================
 * Specialized Layer Forward & Analytical Backward Implementations
 * ============================================================================ */

/* --- Conv2D (im2col + GEMM) --- */
static void im2col_single(const double *img, int C, int H, int W, int k, int s, int p,
                          int Ho, int Wo, double *col) {
    int HW = Ho * Wo;
    int row = 0;
    for (int c = 0; c < C; c++) {
        for (int kh = 0; kh < k; kh++) {
            for (int kw = 0; kw < k; kw++) {
                double *dst = col + (int64_t)row * HW;
                for (int oh = 0; oh < Ho; oh++) {
                    int ih = oh * s - p + kh;
                    for (int ow = 0; ow < Wo; ow++) {
                        int iw = ow * s - p + kw;
                        if (ih >= 0 && ih < H && iw >= 0 && iw < W) {
                            dst[oh * Wo + ow] = img[((int64_t)c * H + ih) * W + iw];
                        } else {
                            dst[oh * Wo + ow] = 0.0;
                        }
                    }
                }
                row++;
            }
        }
    }
}

static void col2im_single(const double *col, int C, int H, int W, int k, int s, int p,
                          int Ho, int Wo, double *dimg) {
    int HW = Ho * Wo;
    int row = 0;
    for (int c = 0; c < C; c++) {
        for (int kh = 0; kh < k; kh++) {
            for (int kw = 0; kw < k; kw++) {
                const double *src = col + (int64_t)row * HW;
                for (int oh = 0; oh < Ho; oh++) {
                    int ih = oh * s - p + kh;
                    if (ih < 0 || ih >= H) continue;
                    for (int ow = 0; ow < Wo; ow++) {
                        int iw = ow * s - p + kw;
                        if (iw >= 0 && iw < W) {
                            dimg[((int64_t)c * H + ih) * W + iw] += src[oh * Wo + ow];
                        }
                    }
                }
                row++;
            }
        }
    }
}

static void conv2d_bw(StrandTensor *out) {
    StrandTensor *X = out->parents[0];
    StrandTensor *W = out->parents[1];
    StrandTensor *b = out->parents[2];
    int N = (int)X->shape[0], Cin = (int)X->shape[1], H = (int)X->shape[2], Win = (int)X->shape[3];
    int Cout = (int)out->shape[1], Ho = (int)out->shape[2], Wo = (int)out->shape[3];
    int k = (int)out->aux_i[0], s = (int)out->aux_i[1], p = (int)out->aux_i[2];
    int Kcol = Cin * k * k, HW = Ho * Wo;

    if (b->requires_grad) {
        dl_tensor_ensure_grad(b);
        for (int n = 0; n < N; n++) {
            for (int oc = 0; oc < Cout; oc++) {
                const double *g = out->grad + ((int64_t)n * Cout + oc) * HW;
                double sum = 0.0;
                for (int i = 0; i < HW; i++) sum += g[i];
                b->grad[oc] += sum;
            }
        }
    }
    if (W->requires_grad) dl_tensor_ensure_grad(W);
    if (X->requires_grad) dl_tensor_ensure_grad(X);

    double *col = (double *)malloc((size_t)Kcol * (size_t)HW * sizeof(double));
    double *dcol = X->requires_grad ? (double *)malloc((size_t)Kcol * (size_t)HW * sizeof(double)) : NULL;
    for (int n = 0; n < N; n++) {
        const double *g_n = out->grad + (int64_t)n * Cout * HW;
        if (W->requires_grad) {
            im2col_single(X->data + (int64_t)n * Cin * H * Win, Cin, H, Win, k, s, p, Ho, Wo, col);
            dl_gemm(g_n, col, W->grad, Cout, HW, Kcol, false, true, true);
        }
        if (X->requires_grad && dcol) {
            dl_gemm(W->data, g_n, dcol, Kcol, Cout, HW, true, false, false);
            col2im_single(dcol, Cin, H, Win, k, s, p, Ho, Wo, X->grad + (int64_t)n * Cin * H * Win);
        }
    }
    free(col);
    free(dcol);
}

static StrandTensor *conv2d_forward(StrandLayer *l, StrandTensor *X) {
    if (!X || X->ndim != 4 || X->shape[1] != l->in_dim) return dl_tensor_alloc_4d(0, 0, 0, 0, false, false);
    int N = (int)X->shape[0], Cin = (int)X->shape[1], H = (int)X->shape[2], Win = (int)X->shape[3];
    int Cout = l->out_dim, k = l->k_size, s = l->stride, p = l->padding;
    int Ho = (H + 2 * p - k) / s + 1;
    int Wo = (Win + 2 * p - k) / s + 1;
    if (Ho <= 0 || Wo <= 0) return dl_tensor_alloc_4d(0, 0, 0, 0, false, false);

    StrandTensor *W = l->params[0], *b = l->params[1];
    bool req = X->requires_grad || W->requires_grad || b->requires_grad;
    StrandTensor *out = dl_tensor_alloc_4d(N, Cout, Ho, Wo, req, false);
    int Kcol = Cin * k * k, HW = Ho * Wo;
    double *col = (double *)malloc((size_t)Kcol * (size_t)HW * sizeof(double));
    for (int n = 0; n < N; n++) {
        im2col_single(X->data + (int64_t)n * Cin * H * Win, Cin, H, Win, k, s, p, Ho, Wo, col);
        double *yn = out->data + (int64_t)n * Cout * HW;
        dl_gemm(W->data, col, yn, Cout, Kcol, HW, false, false, false);
        for (int oc = 0; oc < Cout; oc++) {
            double bv = b->data[oc];
            double *yoc = yn + (int64_t)oc * HW;
            for (int i = 0; i < HW; i++) yoc[i] += bv;
        }
    }
    free(col);
    if (out->requires_grad) {
        out->op = TOP_CUSTOM;
        out->custom_bw = conv2d_bw;
        out->aux_i[0] = k;
        out->aux_i[1] = s;
        out->aux_i[2] = p;
        dl_tensor_add_parent(out, X);
        dl_tensor_add_parent(out, W);
        dl_tensor_add_parent(out, b);
    }
    return out;
}

/* --- MaxPool2D --- */
static void maxpool2d_bw(StrandTensor *out) {
    StrandTensor *X = out->parents[0];
    if (!X || !X->requires_grad || !out->aux_buf) return;
    dl_tensor_ensure_grad(X);
    const int64_t *argmax = (const int64_t *)out->aux_buf;
    for (int64_t i = 0; i < out->size; i++) {
        int64_t idx = argmax[i];
        if (idx >= 0 && idx < X->size) X->grad[idx] += out->grad[i];
    }
}

static StrandTensor *maxpool2d_forward(StrandLayer *l, StrandTensor *X) {
    if (!X || X->ndim != 4) return dl_tensor_alloc_4d(0, 0, 0, 0, false, false);
    int N = (int)X->shape[0], C = (int)X->shape[1], H = (int)X->shape[2], W = (int)X->shape[3];
    int k = l->k_size, s = l->stride;
    int Ho = (H - k) / s + 1, Wo = (W - k) / s + 1;
    if (Ho <= 0 || Wo <= 0) return dl_tensor_alloc_4d(0, 0, 0, 0, false, false);

    StrandTensor *out = dl_tensor_alloc_4d(N, C, Ho, Wo, X->requires_grad, false);
    int64_t *argmax = out->requires_grad ? (int64_t *)malloc((size_t)out->size * sizeof(int64_t)) : NULL;
    for (int n = 0; n < N; n++) {
        for (int c = 0; c < C; c++) {
            for (int oh = 0; oh < Ho; oh++) {
                for (int ow = 0; ow < Wo; ow++) {
                    double best = -DBL_MAX;
                    int64_t best_idx = 0;
                    for (int kh = 0; kh < k; kh++) {
                        for (int kw = 0; kw < k; kw++) {
                            int ih = oh * s + kh, iw = ow * s + kw;
                            int64_t idx = (((int64_t)n * C + c) * H + ih) * W + iw;
                            if (X->data[idx] > best) { best = X->data[idx]; best_idx = idx; }
                        }
                    }
                    int64_t oidx = (((int64_t)n * C + c) * Ho + oh) * Wo + ow;
                    out->data[oidx] = best;
                    if (argmax) argmax[oidx] = best_idx;
                }
            }
        }
    }
    if (out->requires_grad) {
        out->op = TOP_CUSTOM;
        out->custom_bw = maxpool2d_bw;
        out->aux_buf = argmax;
        dl_tensor_add_parent(out, X);
    } else {
        free(argmax);
    }
    return out;
}

/* --- Elman RNN with Full BPTT --- */
static void rnn_bw(StrandTensor *out) {
    StrandTensor *X = out->parents[0];
    StrandTensor *Wih = out->parents[1];
    StrandTensor *Whh = out->parents[2];
    StrandTensor *bh = out->parents[3];
    const double *H_all = (const double *)out->aux_buf;
    if (!H_all) return;

    int B = (int)X->shape[0], T = (int)X->shape[1], D = (int)X->shape[2];
    int H = (int)Wih->shape[1];
    bool last_only = out->aux_i[0] != 0;

    if (X->requires_grad) dl_tensor_ensure_grad(X);
    if (Wih->requires_grad) dl_tensor_ensure_grad(Wih);
    if (Whh->requires_grad) dl_tensor_ensure_grad(Whh);
    if (bh->requires_grad) dl_tensor_ensure_grad(bh);

    double *dh_next = (double *)calloc((size_t)B * (size_t)H, sizeof(double));
    double *dtanh = (double *)malloc((size_t)B * (size_t)H * sizeof(double));
    double *xt = (double *)malloc((size_t)B * (size_t)D * sizeof(double));
    double *dxt = X->requires_grad ? (double *)malloc((size_t)B * (size_t)D * sizeof(double)) : NULL;

    for (int t = T - 1; t >= 0; t--) {
        const double *ht = H_all + (int64_t)t * B * H;
        for (int bi = 0; bi < B; bi++) {
            for (int j = 0; j < H; j++) {
                double dh = dh_next[bi * H + j];
                if (!last_only) {
                    dh += out->grad[((int64_t)bi * T + t) * H + j];
                } else if (t == T - 1) {
                    dh += out->grad[(int64_t)bi * H + j];
                }
                double hval = ht[bi * H + j];
                dtanh[bi * H + j] = dh * (1.0 - hval * hval);
            }
        }
        if (bh->requires_grad) {
            for (int bi = 0; bi < B; bi++)
                for (int j = 0; j < H; j++) bh->grad[j] += dtanh[bi * H + j];
        }
        /* Gather X[:, t, :] into xt (B, D) */
        for (int bi = 0; bi < B; bi++)
            memcpy(xt + (int64_t)bi * D, X->data + ((int64_t)bi * T + t) * D, (size_t)D * sizeof(double));
        if (Wih->requires_grad) {
            dl_gemm(xt, dtanh, Wih->grad, D, B, H, true, false, true);
        }
        if (t > 0 && Whh->requires_grad) {
            const double *hprev = H_all + (int64_t)(t - 1) * B * H;
            dl_gemm(hprev, dtanh, Whh->grad, H, B, H, true, false, true);
        }
        if (X->requires_grad && dxt) {
            dl_gemm(dtanh, Wih->data, dxt, B, H, D, false, true, false);
            for (int bi = 0; bi < B; bi++) {
                double *dst = X->grad + ((int64_t)bi * T + t) * D;
                const double *src = dxt + (int64_t)bi * D;
                for (int j = 0; j < D; j++) dst[j] += src[j];
            }
        }
        if (t > 0) {
            dl_gemm(dtanh, Whh->data, dh_next, B, H, H, false, true, false);
        }
    }
    free(dh_next); free(dtanh); free(xt); free(dxt);
}

static StrandTensor *rnn_forward(StrandLayer *l, StrandTensor *X, bool last_only) {
    if (!X || X->ndim != 3 || X->shape[2] != l->in_dim) {
        return last_only ? dl_tensor_alloc_2d(0, 0, false, false) : dl_tensor_alloc_3d(0, 0, 0, false, false);
    }
    int B = (int)X->shape[0], T = (int)X->shape[1], D = (int)X->shape[2], H = l->out_dim;
    StrandTensor *Wih = l->params[0], *Whh = l->params[1], *bh = l->params[2];
    bool req = X->requires_grad || Wih->requires_grad || Whh->requires_grad || bh->requires_grad;
    StrandTensor *out = last_only ? dl_tensor_alloc_2d(B, H, req, false) : dl_tensor_alloc_3d(B, T, H, req, false);

    /* H_all layout: [t][b][h] for contiguous GEMMs */
    double *H_all = (double *)calloc((size_t)T * (size_t)B * (size_t)H, sizeof(double));
    double *xt = (double *)malloc((size_t)B * (size_t)D * sizeof(double));
    for (int t = 0; t < T; t++) {
        for (int bi = 0; bi < B; bi++)
            memcpy(xt + (int64_t)bi * D, X->data + ((int64_t)bi * T + t) * D, (size_t)D * sizeof(double));
        double *ht = H_all + (int64_t)t * B * H;
        dl_gemm(xt, Wih->data, ht, B, D, H, false, false, false);
        if (t > 0) {
            dl_gemm(H_all + (int64_t)(t - 1) * B * H, Whh->data, ht, B, H, H, false, false, true);
        }
        for (int bi = 0; bi < B; bi++) {
            for (int j = 0; j < H; j++) {
                double v = tanh(ht[bi * H + j] + bh->data[j]);
                ht[bi * H + j] = v;
                if (!last_only) out->data[((int64_t)bi * T + t) * H + j] = v;
            }
        }
    }
    if (last_only && T > 0) {
        memcpy(out->data, H_all + (int64_t)(T - 1) * B * H, (size_t)B * (size_t)H * sizeof(double));
    }
    free(xt);
    if (out->requires_grad) {
        out->op = TOP_CUSTOM;
        out->custom_bw = rnn_bw;
        out->aux_i[0] = last_only ? 1 : 0;
        out->aux_buf = H_all;
        dl_tensor_add_parent(out, X);
        dl_tensor_add_parent(out, Wih);
        dl_tensor_add_parent(out, Whh);
        dl_tensor_add_parent(out, bh);
    } else {
        free(H_all);
    }
    return out;
}

/* --- Multi-Head Scaled Dot-Product Self-Attention --- */
static void sdpa_bw(StrandTensor *out) {
    StrandTensor *Q = out->parents[0];
    StrandTensor *K = out->parents[1];
    StrandTensor *V = out->parents[2];
    const double *attn = (const double *)out->aux_buf;
    if (!attn) return;

    int B = (int)Q->shape[0], T = (int)Q->shape[1], D = (int)Q->shape[2];
    int H = (int)out->aux_i[0], dk = D / H;
    double scale = 1.0 / sqrt((double)dk);

    if (Q->requires_grad) dl_tensor_ensure_grad(Q);
    if (K->requires_grad) dl_tensor_ensure_grad(K);
    if (V->requires_grad) dl_tensor_ensure_grad(V);

    double *dA = (double *)malloc((size_t)T * (size_t)T * sizeof(double));
    double *dS = (double *)malloc((size_t)T * (size_t)T * sizeof(double));

    for (int bi = 0; bi < B; bi++) {
        for (int h = 0; h < H; h++) {
            const double *A = attn + ((int64_t)bi * H + h) * T * T;
            int off = h * dk;
            /* 1. dV_{b,h}[t2, d] += sum_{t1} A[t1, t2] * dOut[b, t1, off+d] */
            if (V->requires_grad) {
                for (int t2 = 0; t2 < T; t2++) {
                    double *dv = V->grad + ((int64_t)bi * T + t2) * D + off;
                    for (int t1 = 0; t1 < T; t1++) {
                        double w = A[t1 * T + t2];
                        const double *go = out->grad + ((int64_t)bi * T + t1) * D + off;
                        for (int j = 0; j < dk; j++) dv[j] += w * go[j];
                    }
                }
            }
            /* 2. dA[t1, t2] = dOut[b, t1, h] . V[b, t2, h] */
            for (int t1 = 0; t1 < T; t1++) {
                const double *go = out->grad + ((int64_t)bi * T + t1) * D + off;
                for (int t2 = 0; t2 < T; t2++) {
                    const double *v = V->data + ((int64_t)bi * T + t2) * D + off;
                    double s = 0.0;
                    for (int j = 0; j < dk; j++) s += go[j] * v[j];
                    dA[t1 * T + t2] = s;
                }
            }
            /* 3. Softmax backward + scale */
            for (int t1 = 0; t1 < T; t1++) {
                double dot = 0.0;
                for (int t2 = 0; t2 < T; t2++) dot += dA[t1 * T + t2] * A[t1 * T + t2];
                for (int t2 = 0; t2 < T; t2++) {
                    dS[t1 * T + t2] = A[t1 * T + t2] * (dA[t1 * T + t2] - dot) * scale;
                }
            }
            /* 4. dQ and dK */
            if (Q->requires_grad) {
                for (int t1 = 0; t1 < T; t1++) {
                    double *dq = Q->grad + ((int64_t)bi * T + t1) * D + off;
                    for (int t2 = 0; t2 < T; t2++) {
                        double ds = dS[t1 * T + t2];
                        const double *kv = K->data + ((int64_t)bi * T + t2) * D + off;
                        for (int j = 0; j < dk; j++) dq[j] += ds * kv[j];
                    }
                }
            }
            if (K->requires_grad) {
                for (int t2 = 0; t2 < T; t2++) {
                    double *dkg = K->grad + ((int64_t)bi * T + t2) * D + off;
                    for (int t1 = 0; t1 < T; t1++) {
                        double ds = dS[t1 * T + t2];
                        const double *qv = Q->data + ((int64_t)bi * T + t1) * D + off;
                        for (int j = 0; j < dk; j++) dkg[j] += ds * qv[j];
                    }
                }
            }
        }
    }
    free(dA); free(dS);
}

static StrandTensor *attention_forward(StrandLayer *l, StrandTensor *X) {
    if (!X || X->ndim != 3 || X->shape[2] != l->in_dim) return dl_tensor_alloc_3d(0, 0, 0, false, false);
    int B = (int)X->shape[0], T = (int)X->shape[1], D = l->in_dim, H = l->n_heads, dk = D / H;
    double scale = 1.0 / sqrt((double)dk);

    /* Q, K, V projections via autograd primitives (automatically GPU-accelerated!) */
    StrandTensor *Q = (StrandTensor *)strand_tensor_add(strand_tensor_matmul(X, l->params[0]), l->params[1]);
    StrandTensor *K = (StrandTensor *)strand_tensor_add(strand_tensor_matmul(X, l->params[2]), l->params[3]);
    StrandTensor *V = (StrandTensor *)strand_tensor_add(strand_tensor_matmul(X, l->params[4]), l->params[5]);

    bool req = Q->requires_grad || K->requires_grad || V->requires_grad;
    StrandTensor *ctx = dl_tensor_alloc_3d(B, T, D, req, false);
    double *attn = (double *)malloc((size_t)B * (size_t)H * (size_t)T * (size_t)T * sizeof(double));

    for (int bi = 0; bi < B; bi++) {
        for (int h = 0; h < H; h++) {
            double *A = attn + ((int64_t)bi * H + h) * T * T;
            int off = h * dk;
            for (int t1 = 0; t1 < T; t1++) {
                const double *qv = Q->data + ((int64_t)bi * T + t1) * D + off;
                double mx = -DBL_MAX;
                for (int t2 = 0; t2 < T; t2++) {
                    const double *kv = K->data + ((int64_t)bi * T + t2) * D + off;
                    double s = 0.0;
                    for (int j = 0; j < dk; j++) s += qv[j] * kv[j];
                    s *= scale;
                    A[t1 * T + t2] = s;
                    if (s > mx) mx = s;
                }
                double esum = 0.0;
                for (int t2 = 0; t2 < T; t2++) { A[t1 * T + t2] = exp(A[t1 * T + t2] - mx); esum += A[t1 * T + t2]; }
                for (int t2 = 0; t2 < T; t2++) A[t1 * T + t2] /= (esum > 1e-300 ? esum : 1e-300);

                double *co = ctx->data + ((int64_t)bi * T + t1) * D + off;
                for (int j = 0; j < dk; j++) co[j] = 0.0;
                for (int t2 = 0; t2 < T; t2++) {
                    double w = A[t1 * T + t2];
                    const double *vv = V->data + ((int64_t)bi * T + t2) * D + off;
                    for (int j = 0; j < dk; j++) co[j] += w * vv[j];
                }
            }
        }
    }
    if (ctx->requires_grad) {
        ctx->op = TOP_CUSTOM;
        ctx->custom_bw = sdpa_bw;
        ctx->aux_i[0] = H;
        ctx->aux_buf = attn;
        dl_tensor_add_parent(ctx, Q);
        dl_tensor_add_parent(ctx, K);
        dl_tensor_add_parent(ctx, V);
    } else {
        free(attn);
    }
    /* Output projection */
    return (StrandTensor *)strand_tensor_add(strand_tensor_matmul(ctx, l->params[6]), l->params[7]);
}

/* --- LayerNorm --- */
typedef struct {
    double *xhat;
    double *inv_std;
} LnAux;

static void ln_aux_free(void *p) {
    LnAux *a = (LnAux *)p;
    if (a) { free(a->xhat); free(a->inv_std); free(a); }
}

static void layernorm_bw(StrandTensor *out) {
    StrandTensor *X = out->parents[0];
    StrandTensor *gm = out->parents[1];
    StrandTensor *bt = out->parents[2];
    const LnAux *aux = (const LnAux *)out->aux_buf;
    if (!aux) return;
    int64_t rows = out->aux_i[0], D = out->aux_i[1];

    if (gm->requires_grad) dl_tensor_ensure_grad(gm);
    if (bt->requires_grad) dl_tensor_ensure_grad(bt);
    if (X->requires_grad) dl_tensor_ensure_grad(X);

    for (int64_t r = 0; r < rows; r++) {
        const double *g = out->grad + r * D;
        const double *xh = aux->xhat + r * D;
        double istd = aux->inv_std[r];
        double sum_dxhat = 0.0, sum_dxhat_xh = 0.0;
        for (int64_t j = 0; j < D; j++) {
            if (gm->requires_grad) gm->grad[j] += g[j] * xh[j];
            if (bt->requires_grad) bt->grad[j] += g[j];
            double dxh = g[j] * gm->data[j];
            sum_dxhat += dxh;
            sum_dxhat_xh += dxh * xh[j];
        }
        if (X->requires_grad) {
            double *dx = X->grad + r * D;
            double sc = istd / (double)D;
            for (int64_t j = 0; j < D; j++) {
                double dxh = g[j] * gm->data[j];
                dx[j] += sc * ((double)D * dxh - sum_dxhat - xh[j] * sum_dxhat_xh);
            }
        }
    }
}

static StrandTensor *layernorm_forward(StrandLayer *l, StrandTensor *X) {
    if (!X || X->shape[X->ndim - 1] != l->in_dim) return dl_tensor_alloc_1d(0, false, false);
    int64_t D = l->in_dim, rows = X->size / D;
    StrandTensor *gm = l->params[0], *bt = l->params[1];
    bool req = X->requires_grad || gm->requires_grad || bt->requires_grad;
    StrandTensor *out = dl_tensor_alloc(X->ndim, X->shape, req, false);
    LnAux *aux = out->requires_grad ? (LnAux *)calloc(1, sizeof(LnAux)) : NULL;
    if (aux) {
        aux->xhat = (double *)malloc((size_t)X->size * sizeof(double));
        aux->inv_std = (double *)malloc((size_t)rows * sizeof(double));
    }
    const double eps = 1e-5;
    for (int64_t r = 0; r < rows; r++) {
        const double *xr = X->data + r * D;
        double *yr = out->data + r * D;
        double mean = 0.0;
        for (int64_t j = 0; j < D; j++) mean += xr[j];
        mean /= (double)D;
        double var = 0.0;
        for (int64_t j = 0; j < D; j++) { double d = xr[j] - mean; var += d * d; }
        var /= (double)D;
        double istd = 1.0 / sqrt(var + eps);
        if (aux) aux->inv_std[r] = istd;
        for (int64_t j = 0; j < D; j++) {
            double xh = (xr[j] - mean) * istd;
            if (aux) aux->xhat[r * D + j] = xh;
            yr[j] = gm->data[j] * xh + bt->data[j];
        }
    }
    if (out->requires_grad) {
        out->op = TOP_CUSTOM;
        out->custom_bw = layernorm_bw;
        out->aux_buf = aux;
        out->aux_free = ln_aux_free;
        out->aux_i[0] = rows;
        out->aux_i[1] = D;
        dl_tensor_add_parent(out, X);
        dl_tensor_add_parent(out, gm);
        dl_tensor_add_parent(out, bt);
    }
    return out;
}

/* --- Embedding --- */
static void embedding_bw(StrandTensor *out) {
    StrandTensor *ids = out->parents[0];
    StrandTensor *W = out->parents[1];
    if (!W || !W->requires_grad || !ids) return;
    dl_tensor_ensure_grad(W);
    int64_t V = W->shape[0], D = W->shape[1];
    for (int64_t i = 0; i < ids->size; i++) {
        int64_t id = (int64_t)llround(ids->data[i]);
        if (id >= 0 && id < V) {
            double *wg = W->grad + id * D;
            const double *og = out->grad + i * D;
            for (int64_t j = 0; j < D; j++) wg[j] += og[j];
        }
    }
}

static StrandTensor *embedding_forward(StrandLayer *l, StrandTensor *ids) {
    if (!ids || ids->ndim < 1 || ids->ndim > 2) return dl_tensor_alloc_2d(0, 0, false, false);
    StrandTensor *W = l->params[0];
    int64_t V = l->in_dim, D = l->out_dim;
    int64_t sh[3];
    int32_t ond = ids->ndim + 1;
    for (int i = 0; i < ids->ndim; i++) sh[i] = ids->shape[i];
    sh[ids->ndim] = D;
    StrandTensor *out = dl_tensor_alloc(ond, sh, W->requires_grad, false);
    for (int64_t i = 0; i < ids->size; i++) {
        int64_t id = (int64_t)llround(ids->data[i]);
        if (id >= 0 && id < V) {
            memcpy(out->data + i * D, W->data + id * D, (size_t)D * sizeof(double));
        }
    }
    if (out->requires_grad) {
        out->op = TOP_CUSTOM;
        out->custom_bw = embedding_bw;
        dl_tensor_add_parent(out, ids);
        dl_tensor_add_parent(out, W);
    }
    return out;
}

/* --- Dropout --- */
static void dropout_bw(StrandTensor *out) {
    StrandTensor *X = out->parents[0];
    const double *mask = (const double *)out->aux_buf;
    if (!X || !X->requires_grad || !mask) return;
    dl_tensor_ensure_grad(X);
    for (int64_t i = 0; i < X->size; i++) X->grad[i] += out->grad[i] * mask[i];
}

static StrandTensor *dropout_forward(StrandLayer *l, StrandTensor *X) {
    if (!X) return dl_tensor_alloc_1d(0, false, false);
    if (!l->training || l->drop_p <= 0.0) {
        return (StrandTensor *)strand_tensor_mul_s(X, 1.0);
    }
    StrandTensor *out = dl_tensor_alloc(X->ndim, X->shape, X->requires_grad, false);
    double *mask = (double *)malloc((size_t)X->size * sizeof(double));
    double keep = 1.0 - l->drop_p;
    double scale = 1.0 / keep;
    for (int64_t i = 0; i < X->size; i++) {
        double m = (dl_rng_uniform() < keep) ? scale : 0.0;
        mask[i] = m;
        out->data[i] = X->data[i] * m;
    }
    if (out->requires_grad) {
        out->op = TOP_CUSTOM;
        out->custom_bw = dropout_bw;
        out->aux_buf = mask;
        dl_tensor_add_parent(out, X);
    } else {
        free(mask);
    }
    return out;
}

/* ============================================================================
 * Unified Layer Forward, Summary, Save/Load & Free
 * ============================================================================ */

void *strand_layer_forward(void *pl, void *px) {
    StrandLayer *l = layer_check(pl);
    StrandTensor *X = tensor_check(px);
    if (!l || !X) return dl_tensor_alloc_1d(0, false, false);
    switch (l->kind) {
        case LAYER_LINEAR: {
            void *mm = strand_tensor_matmul(X, l->params[0]);
            return strand_tensor_add(mm, l->params[1]);
        }
        case LAYER_CONV2D: return conv2d_forward(l, X);
        case LAYER_MAXPOOL2D: return maxpool2d_forward(l, X);
        case LAYER_FLATTEN: {
            int64_t n = X->ndim > 0 ? X->shape[0] : 1;
            int64_t feat = n > 0 ? X->size / n : 0;
            char spec[64];
            snprintf(spec, sizeof(spec), "%lld,%lld", (long long)n, (long long)feat);
            return strand_tensor_reshape(X, spec);
        }
        case LAYER_RNN: return rnn_forward(l, X, false);
        case LAYER_RNN_LAST: return rnn_forward(l, X, true);
        case LAYER_ATTENTION: return attention_forward(l, X);
        case LAYER_LAYERNORM: return layernorm_forward(l, X);
        case LAYER_EMBEDDING: return embedding_forward(l, X);
        case LAYER_DROPOUT: return dropout_forward(l, X);
        case LAYER_RELU: return strand_tensor_relu(X);
        case LAYER_GELU: return strand_tensor_gelu(X);
        case LAYER_TANH: return strand_tensor_tanh(X);
        case LAYER_SIGMOID: return strand_tensor_sigmoid(X);
        case LAYER_SEQUENTIAL: {
            void *cur = X;
            for (int32_t i = 0; i < l->n_children; i++) {
                cur = strand_layer_forward(l->children[i], cur);
            }
            return cur;
        }
        default: return dl_tensor_alloc_1d(0, false, false);
    }
}

char *strand_layer_summary(const void *pl) {
    const StrandLayer *l = layer_check(pl);
    static const char *names[] = {
        "Unknown", "Linear", "Conv2D", "MaxPool2D", "Flatten", "RNN", "RNNLast",
        "MultiHeadAttention", "LayerNorm", "Embedding", "Dropout",
        "ReLU", "GELU", "Tanh", "Sigmoid", "Sequential"
    };
    const char *nm = (l && l->kind >= 1 && l->kind <= LAYER_SEQUENTIAL) ? names[l->kind] : "Unknown";
    char buf[256];
    snprintf(buf, sizeof(buf), "%s(params=%lld, train=%s)",
             nm, (long long)strand_layer_param_count(pl), (l && l->training) ? "true" : "false");
    size_t len = strlen(buf);
    char *out = (char *)strand_data_new((int64_t)(len + 1), 1);
    if (out) { memcpy(out, buf, len + 1); strand_data_set_len(out, (int64_t)len); }
    return out;
}

void strand_layer_print(const void *pl) {
    char *s = strand_layer_summary(pl);
    if (s) { printf("%s\n", s); strand_data_free(s); }
}

static void collect_params(StrandLayer *l, StrandTensor ***arr, int32_t *len, int32_t *cap) {
    if (!l) return;
    for (int32_t i = 0; i < l->n_params; i++) {
        if (!l->params[i]) continue;
        if (*len >= *cap) {
            int32_t nc = *cap ? *cap * 2 : 16;
            StrandTensor **na = (StrandTensor **)realloc(*arr, (size_t)nc * sizeof(StrandTensor *));
            if (!na) return;
            *arr = na; *cap = nc;
        }
        (*arr)[(*len)++] = l->params[i];
    }
    if (l->kind == LAYER_SEQUENTIAL) {
        for (int32_t i = 0; i < l->n_children; i++) collect_params(l->children[i], arr, len, cap);
    }
}

bool strand_layer_save(const void *pl, const char *path) {
    StrandLayer *l = layer_check(pl);
    if (!l || !path || !*path) return false;
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    StrandTensor **ps = NULL;
    int32_t len = 0, cap = 0;
    collect_params(l, &ps, &len, &cap);
    const char magic[8] = {'S','T','N','N','0','0','0','1'};
    bool ok = (fwrite(magic, 1, 8, f) == 8) && (fwrite(&len, sizeof(int32_t), 1, f) == 1);
    for (int32_t i = 0; ok && i < len; i++) {
        int64_t sz = ps[i]->size;
        ok = (fwrite(&sz, sizeof(int64_t), 1, f) == 1)
          && (sz == 0 || fwrite(ps[i]->data, sizeof(double), (size_t)sz, f) == (size_t)sz);
    }
    free(ps);
    fclose(f);
    return ok;
}

bool strand_layer_load(void *pl, const char *path) {
    StrandLayer *l = layer_check(pl);
    if (!l || !path || !*path) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    char magic[8];
    int32_t file_len = 0;
    if (fread(magic, 1, 8, f) != 8 || memcmp(magic, "STNN0001", 8) != 0
        || fread(&file_len, sizeof(int32_t), 1, f) != 1) {
        fclose(f);
        return false;
    }
    StrandTensor **ps = NULL;
    int32_t len = 0, cap = 0;
    collect_params(l, &ps, &len, &cap);
    bool ok = (file_len == len);
    for (int32_t i = 0; ok && i < len; i++) {
        int64_t sz = 0;
        ok = (fread(&sz, sizeof(int64_t), 1, f) == 1) && (sz == ps[i]->size)
          && (sz == 0 || fread(ps[i]->data, sizeof(double), (size_t)sz, f) == (size_t)sz);
    }
    free(ps);
    fclose(f);
    return ok;
}

void strand_layer_free(void *pl) {
    StrandLayer *l = layer_check(pl);
    if (!l) return;
    for (int32_t i = 0; i < l->n_params; i++) {
        if (l->params[i]) dl_tensor_free_internal(l->params[i]);
    }
    free(l->children);
    l->magic = 0;
    free(l);
}

/* ============================================================================
 * Optimizers: SGD (Momentum + Weight Decay) & Adam (Bias-Corrected + Weight Decay)
 * ============================================================================ */

typedef enum {
    OPT_SGD = 1,
    OPT_ADAM
} OptimKind;

typedef struct {
    uint32_t magic;
    OptimKind kind;
    double lr;
    double beta1;
    double beta2;
    double eps;
    double momentum;
    double weight_decay;
    int64_t step_t;
    int32_t n_params;
    int32_t cap_params;
    StrandTensor **params;
    double **m1; /* velocity for SGD or 1st moment for Adam */
    double **m2; /* 2nd moment for Adam */
} StrandOptim;

static inline StrandOptim *optim_check(const void *p) {
    if (!p) return NULL;
    const StrandOptim *o = (const StrandOptim *)p;
    if (o->magic != STRAND_OPTIM_MAGIC) return NULL;
    return (StrandOptim *)o;
}

void *strand_nn_sgd(double lr, double momentum, double weight_decay) {
    StrandOptim *o = (StrandOptim *)calloc(1, sizeof(StrandOptim));
    if (!o) return NULL;
    o->magic = STRAND_OPTIM_MAGIC;
    o->kind = OPT_SGD;
    o->lr = lr > 0.0 ? lr : 0.01;
    o->momentum = momentum >= 0.0 ? momentum : 0.0;
    o->weight_decay = weight_decay >= 0.0 ? weight_decay : 0.0;
    return o;
}

void *strand_nn_adam(double lr, double beta1, double beta2, double weight_decay) {
    StrandOptim *o = (StrandOptim *)calloc(1, sizeof(StrandOptim));
    if (!o) return NULL;
    o->magic = STRAND_OPTIM_MAGIC;
    o->kind = OPT_ADAM;
    o->lr = lr > 0.0 ? lr : 0.001;
    o->beta1 = (beta1 > 0.0 && beta1 < 1.0) ? beta1 : 0.9;
    o->beta2 = (beta2 > 0.0 && beta2 < 1.0) ? beta2 : 0.999;
    o->eps = 1e-8;
    o->weight_decay = weight_decay >= 0.0 ? weight_decay : 0.0;
    return o;
}

void strand_optim_add_tensor(void *po, void *pt) {
    StrandOptim *o = optim_check(po);
    StrandTensor *t = tensor_check(pt);
    if (!o || !t) return;
    for (int32_t i = 0; i < o->n_params; i++) if (o->params[i] == t) return;
    if (o->n_params >= o->cap_params) {
        int32_t nc = o->cap_params ? o->cap_params * 2 : 16;
        o->params = (StrandTensor **)realloc(o->params, (size_t)nc * sizeof(StrandTensor *));
        o->m1 = (double **)realloc(o->m1, (size_t)nc * sizeof(double *));
        o->m2 = (double **)realloc(o->m2, (size_t)nc * sizeof(double *));
        o->cap_params = nc;
    }
    int32_t idx = o->n_params++;
    o->params[idx] = t;
    o->m1[idx] = (double *)calloc((size_t)(t->size > 0 ? t->size : 1), sizeof(double));
    o->m2[idx] = (o->kind == OPT_ADAM) ? (double *)calloc((size_t)(t->size > 0 ? t->size : 1), sizeof(double)) : NULL;
}

void strand_optim_add_layer(void *po, void *pl) {
    StrandOptim *o = optim_check(po);
    StrandLayer *l = layer_check(pl);
    if (!o || !l) return;
    StrandTensor **ps = NULL;
    int32_t len = 0, cap = 0;
    collect_params(l, &ps, &len, &cap);
    for (int32_t i = 0; i < len; i++) strand_optim_add_tensor(o, ps[i]);
    free(ps);
}

void strand_optim_zero_grad(void *po) {
    StrandOptim *o = optim_check(po);
    if (!o) return;
    for (int32_t i = 0; i < o->n_params; i++) {
        StrandTensor *t = o->params[i];
        if (t && t->grad && t->size > 0) memset(t->grad, 0, (size_t)t->size * sizeof(double));
    }
}

void strand_optim_clip_grad(void *po, double max_norm) {
    StrandOptim *o = optim_check(po);
    if (!o || max_norm <= 0.0) return;
    double norm2 = 0.0;
    for (int32_t i = 0; i < o->n_params; i++) {
        StrandTensor *t = o->params[i];
        if (!t || !t->grad) continue;
        for (int64_t j = 0; j < t->size; j++) norm2 += t->grad[j] * t->grad[j];
    }
    double norm = sqrt(norm2);
    if (norm > max_norm && norm > 1e-12) {
        double sc = max_norm / norm;
        for (int32_t i = 0; i < o->n_params; i++) {
            StrandTensor *t = o->params[i];
            if (!t || !t->grad) continue;
            for (int64_t j = 0; j < t->size; j++) t->grad[j] *= sc;
        }
    }
}

void strand_optim_set_lr(void *po, double lr) {
    StrandOptim *o = optim_check(po);
    if (o && lr > 0.0) o->lr = lr;
}

void strand_optim_step(void *po) {
    StrandOptim *o = optim_check(po);
    if (!o) return;
    o->step_t++;
    if (o->kind == OPT_SGD) {
        for (int32_t i = 0; i < o->n_params; i++) {
            StrandTensor *t = o->params[i];
            if (!t || !t->grad) continue;
            double *v = o->m1[i];
            for (int64_t j = 0; j < t->size; j++) {
                double g = t->grad[j] + o->weight_decay * t->data[j];
                if (o->momentum > 0.0) {
                    v[j] = o->momentum * v[j] + g;
                    t->data[j] -= o->lr * v[j];
                } else {
                    t->data[j] -= o->lr * g;
                }
            }
        }
    } else if (o->kind == OPT_ADAM) {
        double b1 = o->beta1, b2 = o->beta2;
        double bc1 = 1.0 - pow(b1, (double)o->step_t);
        double bc2 = 1.0 - pow(b2, (double)o->step_t);
        for (int32_t i = 0; i < o->n_params; i++) {
            StrandTensor *t = o->params[i];
            if (!t || !t->grad) continue;
            double *m = o->m1[i], *v = o->m2[i];
            for (int64_t j = 0; j < t->size; j++) {
                double g = t->grad[j] + o->weight_decay * t->data[j];
                m[j] = b1 * m[j] + (1.0 - b1) * g;
                v[j] = b2 * v[j] + (1.0 - b2) * g * g;
                double mh = m[j] / bc1;
                double vh = v[j] / bc2;
                t->data[j] -= o->lr * mh / (sqrt(vh) + o->eps);
            }
        }
    }
}

void strand_optim_free(void *po) {
    StrandOptim *o = optim_check(po);
    if (!o) return;
    for (int32_t i = 0; i < o->n_params; i++) {
        free(o->m1[i]);
        free(o->m2[i]);
    }
    free(o->params);
    free(o->m1);
    free(o->m2);
    o->magic = 0;
    free(o);
}
