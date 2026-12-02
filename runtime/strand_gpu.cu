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
