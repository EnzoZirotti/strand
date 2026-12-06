/* Numeric column work and the GPU core count. Linked only when nvcc builds the program. */

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <cuda_runtime.h>

static int64_t gpu_busy_us = 0;
static int64_t gpu_core_cache = -1;

static int cores_per_sm(int major, int minor) {
    if (major == 8 && minor == 0) return 64;
    if (major == 7) return 64;
    if (major == 6 && minor == 0) return 64;
    if (major == 3) return 192;
    if (major == 2 && minor == 0) return 32;
    if (major == 2) return 48;
    if (major >= 5) return 128;
    return 0;
}

static void arm_report(void);

extern "C" int64_t strand_gpu_cores(void) {
    arm_report();
    if (gpu_core_cache >= 0) {
        return gpu_core_cache;
    }
    int count = 0;
    if (cudaGetDeviceCount(&count) != cudaSuccess || count < 1) {
        gpu_core_cache = 0;
        return 0;
    }
    int sm = 0, major = 0, minor = 0;
    if (cudaDeviceGetAttribute(&sm, cudaDevAttrMultiProcessorCount, 0) != cudaSuccess ||
        cudaDeviceGetAttribute(&major, cudaDevAttrComputeCapabilityMajor, 0) != cudaSuccess ||
        cudaDeviceGetAttribute(&minor, cudaDevAttrComputeCapabilityMinor, 0) != cudaSuccess ||
        sm < 1) {
        gpu_core_cache = 0;
        return 0;
    }
    int each = cores_per_sm(major, minor);
    gpu_core_cache = each > 0 ? (int64_t)sm * each : 0;
    return gpu_core_cache;
}

static void strand_gpu_report(void) {
    const char *flag = getenv("STRAND_GPU_REPORT");
    if (!flag || flag[0] == 0 || flag[0] == '0') {
        return;
    }
    fprintf(stderr, "@@strand-gpu %lld %lld\n", (long long)gpu_busy_us, (long long)strand_gpu_cores());
}

static int report_armed = 0;

static void arm_report(void) {
    if (!report_armed) {
        report_armed = 1;
        atexit(strand_gpu_report);
    }
}

extern "C" void strand_gpu_charge(int64_t us) {
    arm_report();
    if (us > 0) {
        gpu_busy_us += us;
    }
}

static void charge_pair(cudaEvent_t start, cudaEvent_t stop) {
    float ms = 0;
    if (cudaEventElapsedTime(&ms, start, stop) == cudaSuccess && ms > 0) {
        strand_gpu_charge((int64_t)(ms * 1000.0));
    }
}

__global__ void strand_scale_kernel(double *col, int64_t n, double amount, int add) {
    int64_t i = (int64_t)blockIdx.x * blockDim.x + threadIdx.x;
    if (i >= n) return;
    double value = col[i];
    if (!isfinite(value)) return;
    col[i] = add ? value + amount : value * amount;
}

__global__ void strand_filter_kernel(const double *col, uint8_t *hit, int64_t n, int op, double lo, double hi) {
    int64_t i = (int64_t)blockIdx.x * blockDim.x + threadIdx.x;
    if (i >= n) return;
    double value = col[i];
    int ok = 0;
    if (isfinite(value)) {
        if (op == 0) ok = value == lo;
        else if (op == 1) ok = value < lo;
        else if (op == 2) ok = value > lo;
        else if (op == 3) ok = value <= lo;
        else if (op == 4) ok = value >= lo;
        else if (op == 5) ok = value >= lo && value <= hi;
    }
    hit[i] = (uint8_t)ok;
}

__global__ void strand_map_kernel(const double *col, double *out, int64_t n, int kind, double extra, double extra2) {
    int64_t i = (int64_t)blockIdx.x * blockDim.x + threadIdx.x;
    if (i >= n) return;
    double value = col[i];
    double result = nan("");
    if (isfinite(value)) {
        if (kind == 0 && value > 0) result = log(value);
        else if (kind == 1 && value > 0) result = log10(value);
        else if (kind == 2) result = exp(value);
        else if (kind == 3 && value >= 0) result = sqrt(value);
        else if (kind == 4) result = pow(value, extra);
        else if (kind == 5) {
            if (value < extra) value = extra;
            if (value > extra2) value = extra2;
            result = value;
        } else if (kind == 6) result = round(value * extra) / extra;
        else if (kind == 7) result = fabs(value);
    }
    out[i] = result;
}

static int copy_column(const double *nums, int64_t cols, int64_t col, int64_t begin, int64_t n, double **host) {
    double *buf = (double *)malloc((size_t)n * sizeof(double));
    if (!buf) return 0;
    for (int64_t i = 0; i < n; i++) {
        buf[i] = nums[(begin + i) * cols + col];
    }
    *host = buf;
    return 1;
}

extern "C" int strand_gpu_scale(double *nums, int64_t rows, int64_t cols, int64_t col, double amount, int add, int64_t begin, int64_t end) {
    (void)rows;
    if (!nums || strand_gpu_cores() <= 0 || col < 0 || cols <= 0 || end <= begin) return 0;
    int64_t n = end - begin;
    double *host = 0;
    if (!copy_column(nums, cols, col, begin, n, &host)) return 0;
    double *dev = 0;
    int ok = 0;
    cudaEvent_t ev0, ev1;
    if (cudaMalloc((void **)&dev, (size_t)n * sizeof(double)) == cudaSuccess &&
        cudaMemcpy(dev, host, (size_t)n * sizeof(double), cudaMemcpyHostToDevice) == cudaSuccess &&
        cudaEventCreate(&ev0) == cudaSuccess && cudaEventCreate(&ev1) == cudaSuccess) {
        int block = 256;
        int grid = (int)((n + block - 1) / block);
        if (grid < 1) grid = 1;
        cudaEventRecord(ev0);
        strand_scale_kernel<<<grid, block>>>(dev, n, amount, add);
        cudaEventRecord(ev1);
        if (cudaMemcpy(host, dev, (size_t)n * sizeof(double), cudaMemcpyDeviceToHost) == cudaSuccess &&
            cudaDeviceSynchronize() == cudaSuccess) {
            for (int64_t i = 0; i < n; i++) nums[(begin + i) * cols + col] = host[i];
            ok = 1;
        }
        charge_pair(ev0, ev1);
        cudaEventDestroy(ev0);
        cudaEventDestroy(ev1);
    }
    if (dev) cudaFree(dev);
    free(host);
    return ok;
}

extern "C" int strand_gpu_filter(const double *nums, int64_t rows, int64_t cols, int64_t col, int op, double lo, double hi, uint8_t *hit, int64_t begin, int64_t end) {
    (void)rows;
    if (!nums || !hit || strand_gpu_cores() <= 0 || col < 0 || cols <= 0 || end <= begin || op < 0) return 0;
    int64_t n = end - begin;
    double *host = 0;
    uint8_t *marks = (uint8_t *)malloc((size_t)n);
    if (!marks || !copy_column(nums, cols, col, begin, n, &host)) {
        free(marks);
        free(host);
        return 0;
    }
    double *dev = 0;
    uint8_t *dev_hit = 0;
    int ok = 0;
    cudaEvent_t ev0, ev1;
    if (cudaMalloc((void **)&dev, (size_t)n * sizeof(double)) == cudaSuccess &&
        cudaMalloc((void **)&dev_hit, (size_t)n) == cudaSuccess &&
        cudaMemcpy(dev, host, (size_t)n * sizeof(double), cudaMemcpyHostToDevice) == cudaSuccess &&
        cudaEventCreate(&ev0) == cudaSuccess && cudaEventCreate(&ev1) == cudaSuccess) {
        int block = 256;
        int grid = (int)((n + block - 1) / block);
        if (grid < 1) grid = 1;
        cudaEventRecord(ev0);
        strand_filter_kernel<<<grid, block>>>(dev, dev_hit, n, op, lo, hi);
        cudaEventRecord(ev1);
        if (cudaMemcpy(marks, dev_hit, (size_t)n, cudaMemcpyDeviceToHost) == cudaSuccess &&
            cudaDeviceSynchronize() == cudaSuccess) {
            for (int64_t i = 0; i < n; i++) hit[begin + i] = marks[i];
            ok = 1;
        }
        charge_pair(ev0, ev1);
        cudaEventDestroy(ev0);
        cudaEventDestroy(ev1);
    }
    if (dev) cudaFree(dev);
    if (dev_hit) cudaFree(dev_hit);
    free(host);
    free(marks);
    return ok;
}

extern "C" int strand_gpu_map(const double *nums, int64_t rows, int64_t cols, int64_t col, int kind, double extra, double extra2, double *next, int64_t begin, int64_t end) {
    (void)rows;
    if (!nums || !next || strand_gpu_cores() <= 0 || col < 0 || cols <= 0 || end <= begin || kind < 0 || kind > 7) return 0;
    int64_t n = end - begin;
    double *host = 0;
    double *out = (double *)malloc((size_t)n * sizeof(double));
    if (!out || !copy_column(nums, cols, col, begin, n, &host)) {
        free(out);
        free(host);
        return 0;
    }
    double *dev = 0;
    double *dev_out = 0;
    int ok = 0;
    cudaEvent_t ev0, ev1;
    if (cudaMalloc((void **)&dev, (size_t)n * sizeof(double)) == cudaSuccess &&
        cudaMalloc((void **)&dev_out, (size_t)n * sizeof(double)) == cudaSuccess &&
        cudaMemcpy(dev, host, (size_t)n * sizeof(double), cudaMemcpyHostToDevice) == cudaSuccess &&
        cudaEventCreate(&ev0) == cudaSuccess && cudaEventCreate(&ev1) == cudaSuccess) {
        int block = 256;
        int grid = (int)((n + block - 1) / block);
        if (grid < 1) grid = 1;
        cudaEventRecord(ev0);
        strand_map_kernel<<<grid, block>>>(dev, dev_out, n, kind, extra, extra2);
        cudaEventRecord(ev1);
        if (cudaMemcpy(out, dev_out, (size_t)n * sizeof(double), cudaMemcpyDeviceToHost) == cudaSuccess &&
            cudaDeviceSynchronize() == cudaSuccess) {
            for (int64_t i = 0; i < n; i++) next[begin + i] = out[i];
            ok = 1;
        }
        charge_pair(ev0, ev1);
        cudaEventDestroy(ev0);
        cudaEventDestroy(ev1);
    }
    if (dev) cudaFree(dev);
    if (dev_out) cudaFree(dev_out);
    free(host);
    free(out);
    return ok;
}

extern "C" int64_t strand_cpu_share(int64_t n);

__global__ void strand_reduce_kernel(const double *vals, int64_t n, int op, double *partial) {
    __shared__ double buf[256];
    int64_t i = (int64_t)blockIdx.x * blockDim.x + threadIdx.x;
    double acc = op == 0 ? 0.0 : nan("");
    int seen = 0;
    for (int64_t j = i; j < n; j += (int64_t)gridDim.x * blockDim.x) {
        double v = vals[j];
        if (op == 0) {
            acc += v;
            seen = 1;
        } else if (!seen || (op == 1 && v < acc) || (op == 2 && v > acc)) {
            acc = v;
            seen = 1;
        }
    }
    buf[threadIdx.x] = seen ? acc : nan("");
    __syncthreads();
    for (int span = 128; span > 0; span >>= 1) {
        if (threadIdx.x < span) {
            double other = buf[threadIdx.x + span];
            double mine = buf[threadIdx.x];
            int other_ok = isfinite(other);
            int mine_ok = isfinite(mine);
            if (op == 0) {
                buf[threadIdx.x] = (mine_ok ? mine : 0) + (other_ok ? other : 0);
            } else if (other_ok && (!mine_ok || (op == 1 && other < mine) || (op == 2 && other > mine))) {
                buf[threadIdx.x] = other;
            }
        }
        __syncthreads();
    }
    if (threadIdx.x == 0) partial[blockIdx.x] = buf[0];
}

extern "C" int strand_gpu_reduce(const double *vals, int64_t n, int op, double *out) {
    if (!vals || !out || n < 1 || op < 0 || op > 2 || strand_gpu_cores() <= 0) return 0;
    double *dev = 0;
    double *part = 0;
    int blocks = (int)((n + 255) / 256);
    if (blocks < 1) blocks = 1;
    if (blocks > 256) blocks = 256;
    double host_part[256];
    int ok = 0;
    cudaEvent_t ev0, ev1;
    if (cudaMalloc((void **)&dev, (size_t)n * sizeof(double)) == cudaSuccess &&
        cudaMalloc((void **)&part, (size_t)blocks * sizeof(double)) == cudaSuccess &&
        cudaMemcpy(dev, vals, (size_t)n * sizeof(double), cudaMemcpyHostToDevice) == cudaSuccess &&
        cudaEventCreate(&ev0) == cudaSuccess && cudaEventCreate(&ev1) == cudaSuccess) {
        cudaEventRecord(ev0);
        strand_reduce_kernel<<<blocks, 256>>>(dev, n, op, part);
        cudaEventRecord(ev1);
        if (cudaMemcpy(host_part, part, (size_t)blocks * sizeof(double), cudaMemcpyDeviceToHost) == cudaSuccess &&
            cudaDeviceSynchronize() == cudaSuccess) {
            double acc = op == 0 ? 0.0 : nan("");
            int seen = 0;
            for (int i = 0; i < blocks; i++) {
                double v = host_part[i];
                if (!isfinite(v)) continue;
                if (op == 0) acc += v;
                else if (!seen || (op == 1 && v < acc) || (op == 2 && v > acc)) acc = v;
                seen = 1;
            }
            if (seen) {
                *out = acc;
                ok = 1;
            }
        }
        charge_pair(ev0, ev1);
        cudaEventDestroy(ev0);
        cudaEventDestroy(ev1);
    }
    if (dev) cudaFree(dev);
    if (part) cudaFree(part);
    return ok;
}

__global__ void strand_dot_kernel(const float *a, const float *b, int64_t begin, int64_t n, float *partial) {
    __shared__ float buf[256];
    int64_t i = begin + (int64_t)blockIdx.x * blockDim.x + threadIdx.x;
    int64_t step = (int64_t)gridDim.x * blockDim.x;
    float acc = 0;
    for (int64_t j = i; j < n; j += step) acc += a[j] * b[j];
    buf[threadIdx.x] = acc;
    __syncthreads();
    for (int span = 128; span > 0; span >>= 1) {
        if (threadIdx.x < span) buf[threadIdx.x] += buf[threadIdx.x + span];
        __syncthreads();
    }
    if (threadIdx.x == 0) partial[blockIdx.x] = buf[0];
}

extern "C" int strand_gpu_dot(const float *a, const float *b, int64_t n, float *out) {
    if (!a || !b || !out || n < 2 || strand_gpu_cores() <= 0) return 0;
    int64_t cpu_n = strand_cpu_share(n);
    if (cpu_n < 0) cpu_n = 0;
    if (cpu_n > n) cpu_n = n;
    float cpu = 0;
    for (int64_t i = 0; i < cpu_n; i++) cpu += a[i] * b[i];
    if (cpu_n >= n) {
        *out = cpu;
        return 1;
    }
    float *da = 0, *db = 0, *part = 0;
    int64_t gpu_n = n - cpu_n;
    int blocks = (int)((gpu_n + 255) / 256);
    if (blocks < 1) blocks = 1;
    if (blocks > 256) blocks = 256;
    float host_part[256];
    int ok = 0;
    cudaEvent_t ev0, ev1;
    if (cudaMalloc((void **)&da, (size_t)n * sizeof(float)) == cudaSuccess &&
        cudaMalloc((void **)&db, (size_t)n * sizeof(float)) == cudaSuccess &&
        cudaMalloc((void **)&part, (size_t)blocks * sizeof(float)) == cudaSuccess &&
        cudaMemcpy(da, a, (size_t)n * sizeof(float), cudaMemcpyHostToDevice) == cudaSuccess &&
        cudaMemcpy(db, b, (size_t)n * sizeof(float), cudaMemcpyHostToDevice) == cudaSuccess &&
        cudaEventCreate(&ev0) == cudaSuccess && cudaEventCreate(&ev1) == cudaSuccess) {
        cudaEventRecord(ev0);
        strand_dot_kernel<<<blocks, 256>>>(da, db, cpu_n, n, part);
        cudaEventRecord(ev1);
        if (cudaMemcpy(host_part, part, (size_t)blocks * sizeof(float), cudaMemcpyDeviceToHost) == cudaSuccess &&
            cudaDeviceSynchronize() == cudaSuccess) {
            float gpu = 0;
            for (int i = 0; i < blocks; i++) gpu += host_part[i];
            *out = cpu + gpu;
            ok = 1;
        }
        charge_pair(ev0, ev1);
        cudaEventDestroy(ev0);
        cudaEventDestroy(ev1);
    }
    if (da) cudaFree(da);
    if (db) cudaFree(db);
    if (part) cudaFree(part);
    return ok;
}

__global__ void strand_matmul_kernel(const float *a, const float *b, float *c, int64_t m, int64_t n, int64_t k, int64_t row0) {
    int64_t idx = (int64_t)blockIdx.x * blockDim.x + threadIdx.x;
    int64_t rows = m - row0;
    if (rows < 0) rows = 0;
    if (idx >= rows * k) return;
    int64_t row = row0 + idx / k;
    int64_t col = idx % k;
    float sum = 0;
    for (int64_t t = 0; t < n; t++) sum += a[row * n + t] * b[t * k + col];
    c[row * k + col] = sum;
}

extern "C" int strand_gpu_matmul(const float *a, const float *b, float *c, int64_t m, int64_t n, int64_t k) {
    if (!a || !b || !c || m < 1 || n < 1 || k < 1 || strand_gpu_cores() <= 0) return 0;
    int64_t cpu_n = strand_cpu_share(m);
    if (cpu_n < 0) cpu_n = 0;
    if (cpu_n > m) cpu_n = m;
    for (int64_t row = 0; row < cpu_n; row++) {
        for (int64_t col = 0; col < k; col++) {
            float sum = 0;
            for (int64_t t = 0; t < n; t++) sum += a[row * n + t] * b[t * k + col];
            c[row * k + col] = sum;
        }
    }
    if (cpu_n >= m) return 1;
    float *da = 0, *db = 0, *dc = 0;
    int64_t gpu_rows = m - cpu_n;
    int64_t cells = gpu_rows * k;
    int blocks = (int)((cells + 255) / 256);
    if (blocks < 1) blocks = 1;
    int ok = 0;
    cudaEvent_t ev0, ev1;
    if (cudaMalloc((void **)&da, (size_t)m * (size_t)n * sizeof(float)) == cudaSuccess &&
        cudaMalloc((void **)&db, (size_t)n * (size_t)k * sizeof(float)) == cudaSuccess &&
        cudaMalloc((void **)&dc, (size_t)m * (size_t)k * sizeof(float)) == cudaSuccess &&
        cudaMemcpy(da, a, (size_t)m * (size_t)n * sizeof(float), cudaMemcpyHostToDevice) == cudaSuccess &&
        cudaMemcpy(db, b, (size_t)n * (size_t)k * sizeof(float), cudaMemcpyHostToDevice) == cudaSuccess &&
        cudaEventCreate(&ev0) == cudaSuccess && cudaEventCreate(&ev1) == cudaSuccess) {
        cudaEventRecord(ev0);
        strand_matmul_kernel<<<blocks, 256>>>(da, db, dc, m, n, k, cpu_n);
        cudaEventRecord(ev1);
        if (cudaMemcpy(c + cpu_n * k, dc + cpu_n * k, (size_t)gpu_rows * (size_t)k * sizeof(float), cudaMemcpyDeviceToHost) == cudaSuccess &&
            cudaDeviceSynchronize() == cudaSuccess) {
            ok = 1;
        }
        charge_pair(ev0, ev1);
        cudaEventDestroy(ev0);
        cudaEventDestroy(ev1);
    }
    if (da) cudaFree(da);
    if (db) cudaFree(db);
    if (dc) cudaFree(dc);
    return ok;
}

#define DL_TILE 16

__global__ void strand_dl_gemm_kernel(const double *A, const double *B, double *C,
                                      int M, int K, int N, int transA, int transB, int accum) {
    __shared__ double As[DL_TILE][DL_TILE];
    __shared__ double Bs[DL_TILE][DL_TILE];
    int row = blockIdx.y * DL_TILE + threadIdx.y;
    int col = blockIdx.x * DL_TILE + threadIdx.x;
    double sum = 0.0;
    int tiles = (K + DL_TILE - 1) / DL_TILE;
    for (int t = 0; t < tiles; t++) {
        int ak = t * DL_TILE + threadIdx.x;
        int bk = t * DL_TILE + threadIdx.y;
        if (row < M && ak < K) {
            As[threadIdx.y][threadIdx.x] = transA ? A[(int64_t)ak * M + row] : A[(int64_t)row * K + ak];
        } else {
            As[threadIdx.y][threadIdx.x] = 0.0;
        }
        if (bk < K && col < N) {
            Bs[threadIdx.y][threadIdx.x] = transB ? B[(int64_t)col * K + bk] : B[(int64_t)bk * N + col];
        } else {
            Bs[threadIdx.y][threadIdx.x] = 0.0;
        }
        __syncthreads();
        for (int i = 0; i < DL_TILE; i++) {
            sum += As[threadIdx.y][i] * Bs[i][threadIdx.x];
        }
        __syncthreads();
    }
    if (row < M && col < N) {
        int64_t idx = (int64_t)row * N + col;
        C[idx] = accum ? (C[idx] + sum) : sum;
    }
}

extern "C" int strand_gpu_dl_gemm(const double *A, const double *B, double *C,
                                  int M, int K, int N, int transA, int transB, int accum) {
    if (!A || !B || !C || M < 1 || K < 1 || N < 1 || strand_gpu_cores() <= 0) return 0;
    size_t szA = (size_t)M * (size_t)K * sizeof(double);
    size_t szB = (size_t)K * (size_t)N * sizeof(double);
    size_t szC = (size_t)M * (size_t)N * sizeof(double);
    double *dA = 0, *dB = 0, *dC = 0;
    int ok = 0;
    cudaEvent_t ev0, ev1;
    if (cudaMalloc((void **)&dA, szA) == cudaSuccess &&
        cudaMalloc((void **)&dB, szB) == cudaSuccess &&
        cudaMalloc((void **)&dC, szC) == cudaSuccess &&
        cudaMemcpy(dA, A, szA, cudaMemcpyHostToDevice) == cudaSuccess &&
        cudaMemcpy(dB, B, szB, cudaMemcpyHostToDevice) == cudaSuccess &&
        (!accum || cudaMemcpy(dC, C, szC, cudaMemcpyHostToDevice) == cudaSuccess) &&
        cudaEventCreate(&ev0) == cudaSuccess && cudaEventCreate(&ev1) == cudaSuccess) {
        dim3 block(DL_TILE, DL_TILE);
        dim3 grid((N + DL_TILE - 1) / DL_TILE, (M + DL_TILE - 1) / DL_TILE);
        cudaEventRecord(ev0);
        strand_dl_gemm_kernel<<<grid, block>>>(dA, dB, dC, M, K, N, transA, transB, accum);
        cudaEventRecord(ev1);
        if (cudaMemcpy(C, dC, szC, cudaMemcpyDeviceToHost) == cudaSuccess &&
            cudaDeviceSynchronize() == cudaSuccess) {
            ok = 1;
        }
        charge_pair(ev0, ev1);
        cudaEventDestroy(ev0);
        cudaEventDestroy(ev1);
    }
    if (dA) cudaFree(dA);
    if (dB) cudaFree(dB);
    if (dC) cudaFree(dC);
    return ok;
}
