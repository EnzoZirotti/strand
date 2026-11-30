#include "strand_rt.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STRAND_MAX_THREADS 64
#define STRAND_GRAIN 8192

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <process.h>
#else
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#endif

static void strand_init(void);

void *strand_alloc(int64_t nbytes) {
    if (nbytes < 0) {
        return NULL;
    }
    if (nbytes == 0) {
        nbytes = 1;
    }
    return malloc((size_t)nbytes);
}

void strand_free(void *ptr) {
    free(ptr);
}

typedef struct {
    int64_t len;
    int64_t elem;
} StrandData;

void *strand_data_new(int64_t count, int64_t elem) {
    if (count < 0 || elem <= 0) {
        return NULL;
    }
    if ((uint64_t)count > (SIZE_MAX - sizeof(StrandData)) / (uint64_t)elem) {
        return NULL;
    }
    size_t bytes = sizeof(StrandData) + (size_t)count * (size_t)elem;
    StrandData *header = (StrandData *)calloc(1, bytes);
    if (!header) {
        return NULL;
    }
    header->len = count;
    header->elem = elem;
    return header + 1;
}

static StrandData *strand_data_header(const void *ptr) {
    return ((StrandData *)ptr) - 1;
}

int64_t strand_data_len(const void *ptr) {
    if (!ptr) {
        return 0;
    }
    return strand_data_header(ptr)->len;
}

void strand_data_free(void *ptr) {
    if (!ptr) {
        return;
    }
    free(strand_data_header(ptr));
}

void strand_data_set_len(void *ptr, int64_t len) {
    if (!ptr) {
        return;
    }
    strand_data_header(ptr)->len = len;
}

int64_t strand_data_sum_i64(const int64_t *ptr) {
    if (!ptr) {
        return 0;
    }
    int64_t n = strand_data_len(ptr);
    int64_t sum = 0;
    for (int64_t i = 0; i < n; i++) {
        sum += ptr[i];
    }
    return sum;
}

double strand_data_sum_f64(const double *ptr) {
    if (!ptr) {
        return 0;
    }
    int64_t n = strand_data_len(ptr);
    double sum = 0;
    for (int64_t i = 0; i < n; i++) {
        sum += ptr[i];
    }
    return sum;
}

float strand_data_sum_f32(const float *ptr) {
    if (!ptr) {
        return 0;
    }
    int64_t n = strand_data_len(ptr);
    float sum = 0;
    for (int64_t i = 0; i < n; i++) {
        sum += ptr[i];
    }
    return sum;
}

typedef struct {
    FILE *fp;
} FileSlot;

#ifdef _WIN32
static CRITICAL_SECTION file_mu;
static CRITICAL_SECTION handle_mu;
static CRITICAL_SECTION pool_mu;
#else
static pthread_mutex_t file_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t handle_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t pool_mu = PTHREAD_MUTEX_INITIALIZER;
#endif

static FileSlot *files = NULL;
static size_t file_count = 0;
static size_t file_cap = 0;

static int64_t file_store(FILE *fp) {
#ifdef _WIN32
    EnterCriticalSection(&file_mu);
#else
    pthread_mutex_lock(&file_mu);
#endif
    int64_t id = -1;
    for (size_t i = 0; i < file_count; i++) {
        if (files[i].fp == NULL) {
            files[i].fp = fp;
            id = (int64_t)i;
            break;
        }
    }
    if (id < 0) {
        if (file_count == file_cap) {
            size_t cap = file_cap ? file_cap * 2 : 8;
            FileSlot *next = (FileSlot *)realloc(files, cap * sizeof(FileSlot));
            if (!next) {
#ifdef _WIN32
                LeaveCriticalSection(&file_mu);
#else
                pthread_mutex_unlock(&file_mu);
#endif
                fclose(fp);
                return -1;
            }
            files = next;
            file_cap = cap;
        }
        files[file_count].fp = fp;
        id = (int64_t)file_count;
        file_count++;
    }
#ifdef _WIN32
    LeaveCriticalSection(&file_mu);
#else
    pthread_mutex_unlock(&file_mu);
#endif
    return id;
}

static FILE *file_get(int64_t fd) {
    if (fd < 0) {
        return NULL;
    }
#ifdef _WIN32
    EnterCriticalSection(&file_mu);
#else
    pthread_mutex_lock(&file_mu);
#endif
    FILE *fp = NULL;
    if ((size_t)fd < file_count) {
        fp = files[fd].fp;
    }
#ifdef _WIN32
    LeaveCriticalSection(&file_mu);
#else
    pthread_mutex_unlock(&file_mu);
#endif
    return fp;
}

static char *clean_user_path(const char *path);

int64_t strand_open(const char *path, int64_t mode) {
    strand_init();
    if (!path) {
        return -1;
    }
    const char *how = NULL;
    if (mode == 0) {
        how = "rb";
    } else if (mode == 1) {
        how = "wb";
    } else if (mode == 2) {
        how = "ab";
    } else {
        return -1;
    }
    char *cleaned = clean_user_path(path);
    FILE *fp = fopen(cleaned ? cleaned : path, how);
    free(cleaned);
    if (!fp) {
        return -1;
    }
    return file_store(fp);
}

int64_t strand_open_mode(const char *path, const char *mode) {
    if (!mode) {
        return -1;
    }
    if (strcmp(mode, "r") == 0 || strcmp(mode, "read") == 0) {
        return strand_open(path, 0);
    }
    if (strcmp(mode, "w") == 0 || strcmp(mode, "write") == 0) {
        return strand_open(path, 1);
    }
    if (strcmp(mode, "a") == 0 || strcmp(mode, "append") == 0) {
        return strand_open(path, 2);
    }
    return -1;
}

static char *clean_user_path(const char *path) {
    const char *s;
    size_t n;
    char *out;
    if (!path) {
        return NULL;
    }
    s = path;
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') {
        s++;
    }
    n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) {
        n--;
    }
    if (n >= 2 && ((s[0] == '"' && s[n - 1] == '"') || (s[0] == '\'' && s[n - 1] == '\''))) {
        s++;
        n -= 2;
    }
    if (n >= 7 && strncmp(s, "file://", 7) == 0) {
        s += 7;
        n -= 7;
        if (n >= 3 && s[0] == '/' && ((s[1] >= 'A' && s[1] <= 'Z') || (s[1] >= 'a' && s[1] <= 'z')) && s[2] == ':') {
            s++;
            n--;
        }
    }
    out = (char *)malloc(n + 1);
    if (!out) {
        return NULL;
    }
    if (n > 0) {
        memcpy(out, s, n);
    }
    out[n] = 0;
    return out;
}

uint8_t *strand_read_file(const char *path, int64_t *out_len) {
    char *cleaned;
    if (out_len) {
        *out_len = 0;
    }
    cleaned = clean_user_path(path);
    path = cleaned ? cleaned : path;
    if (!path) {
        return NULL;
    }
    FILE *fp = fopen(path, "rb");
    free(cleaned);
    if (!fp) {
        return NULL;
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return NULL;
    }
    long sz = ftell(fp);
    if (sz < 0 || fseek(fp, 0, SEEK_SET) != 0) {
        fclose(fp);
        return NULL;
    }
    uint8_t *buf = (uint8_t *)malloc((size_t)sz + 1);
    if (!buf) {
        fclose(fp);
        return NULL;
    }
    if (sz > 0 && fread(buf, 1, (size_t)sz, fp) != (size_t)sz) {
        fclose(fp);
        free(buf);
        return NULL;
    }
    fclose(fp);
    buf[sz] = 0;
    if (out_len) {
        *out_len = (int64_t)sz;
    }
    return buf;
}

int64_t strand_write_text(const char *path, const char *text) {
    if (!path || !text) {
        return -1;
    }
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        return -1;
    }
    size_t n = strlen(text);
    size_t wrote = fwrite(text, 1, n, fp);
    fclose(fp);
    if (wrote != n) {
        return -1;
    }
    return (int64_t)wrote;
}

static StrandCsv *csv_ok(const void *table) {
    StrandCsv *csv = (StrandCsv *)table;
    if (!csv || csv->magic != STRAND_CSV_MAGIC) {
        return NULL;
    }
    return csv;
}

static double *csv_nums(StrandCsv *csv) {
    return csv->nums;
}

static int64_t *csv_offs(StrandCsv *csv) {
    return csv->offs;
}

static char *csv_blob(StrandCsv *csv) {
    return csv->blob;
}

static int grow_bytes(char **buf, size_t *len, size_t *cap, char c) {
    if (*len + 1 > *cap) {
        size_t next_cap = *cap ? *cap * 2 : 64;
        char *next = (char *)realloc(*buf, next_cap);
        if (!next) {
            return 0;
        }
        *buf = next;
        *cap = next_cap;
    }
    (*buf)[(*len)++] = c;
    return 1;
}

static int grow_i64(int64_t **buf, size_t *len, size_t *cap, int64_t value) {
    if (*len + 1 > *cap) {
        size_t next_cap = *cap ? *cap * 2 : 16;
        int64_t *next = (int64_t *)realloc(*buf, next_cap * sizeof(int64_t));
        if (!next) {
            return 0;
        }
        *buf = next;
        *cap = next_cap;
    }
    (*buf)[(*len)++] = value;
    return 1;
}

double strand_cell_number(const char *text) {
    if (!text) {
        return NAN;
    }
    while (*text == ' ' || *text == '\t') {
        text++;
    }
    if (*text == 0) {
        return NAN;
    }
    char *end = NULL;
    double value = strtod(text, &end);
    if (end == text) {
        return NAN;
    }
    while (*end == ' ' || *end == '\t') {
        end++;
    }
    if (*end != 0) {
        return NAN;
    }
    return value;
}

typedef struct {
    const char *blob;
    const int64_t *offs;
    double *nums;
} CsvParse;

static void csv_parse_range(int64_t begin, int64_t end, void *ctx, void *acc) {
    (void)acc;
    CsvParse *job = (CsvParse *)ctx;
    for (int64_t i = begin; i < end; i++) {
        job->nums[i] = strand_cell_number(job->blob + job->offs[i]);
    }
}

typedef struct {
    const double *nums;
} CsvSum;

static void csv_sum_range(int64_t begin, int64_t end, void *ctx, void *acc) {
    const double *nums = ((CsvSum *)ctx)->nums;
    double part = 0;
    for (int64_t i = begin; i < end; i++) {
        if (isfinite(nums[i])) {
            part += nums[i];
        }
    }
    *(double *)acc += part;
}

void *strand_table_parse(const char *text, int64_t n, char sep) {
    if (!text || n < 0) {
        return NULL;
    }
    char *blob = NULL;
    size_t blob_len = 0;
    size_t blob_cap = 0;
    int64_t *fields = NULL;
    size_t field_count = 0;
    size_t field_cap = 0;
    int64_t *row_counts = NULL;
    size_t row_count = 0;
    size_t row_cap = 0;
    if (!grow_bytes(&blob, &blob_len, &blob_cap, 0)) {
        return NULL;
    }
    int64_t i = 0;
    int64_t row_cols = 0;
    int failed = 0;
    while (i < n && !failed) {
        int64_t off = (int64_t)blob_len;
        if (text[i] == '"') {
            i++;
            while (i < n) {
                if (text[i] == '"') {
                    if (i + 1 < n && text[i + 1] == '"') {
                        failed = !grow_bytes(&blob, &blob_len, &blob_cap, '"');
                        i += 2;
                        continue;
                    }
                    i++;
                    break;
                }
                failed = !grow_bytes(&blob, &blob_len, &blob_cap, text[i]);
                i++;
            }
        } else {
            while (i < n && text[i] != sep && text[i] != '\n' && text[i] != '\r') {
                failed = !grow_bytes(&blob, &blob_len, &blob_cap, text[i]);
                i++;
            }
        }
        failed = failed || !grow_bytes(&blob, &blob_len, &blob_cap, 0);
        failed = failed || !grow_i64(&fields, &field_count, &field_cap, off);
        row_cols++;
        if (i < n && text[i] == sep) {
            i++;
            continue;
        }
        failed = failed || !grow_i64(&row_counts, &row_count, &row_cap, row_cols);
        row_cols = 0;
        if (i < n && text[i] == '\r') {
            i++;
        }
        if (i < n && text[i] == '\n') {
            i++;
        }
    }
    if (row_cols > 0 && !failed) {
        failed = !grow_i64(&row_counts, &row_count, &row_cap, row_cols);
    }
    if (failed) {
        free(blob);
        free(fields);
        free(row_counts);
        return NULL;
    }
    int64_t rows = (int64_t)row_count;
    int64_t cols = 0;
    for (size_t r = 0; r < row_count; r++) {
        if (row_counts[r] > cols) {
            cols = row_counts[r];
        }
    }
    int64_t cells = rows * cols;
    if (rows < 0 || cols < 0 || (cols != 0 && rows > INT64_MAX / cols)) {
        free(blob);
        free(fields);
        free(row_counts);
        return NULL;
    }
    StrandCsv *csv = (StrandCsv *)calloc(1, sizeof(StrandCsv));
    if (!csv) {
        free(blob);
        free(fields);
        free(row_counts);
        return NULL;
    }
    csv->nums = (double *)calloc((size_t)(cells > 0 ? cells : 1), sizeof(double));
    csv->offs = (int64_t *)calloc((size_t)(cells > 0 ? cells : 1), sizeof(int64_t));
    csv->blob = (char *)malloc(blob_len > 0 ? blob_len : 1);
    if (!csv->nums || !csv->offs || !csv->blob) {
        free(csv->nums);
        free(csv->offs);
        free(csv->blob);
        free(csv);
        free(blob);
        free(fields);
        free(row_counts);
        return NULL;
    }
    csv->magic = STRAND_CSV_MAGIC;
    csv->rows = rows;
    csv->cols = cols;
    csv->blob_len = (int64_t)blob_len;
    csv->blob_cap = (int64_t)blob_len;
    if (blob_len > 0) {
        memcpy(csv->blob, blob, blob_len);
    } else {
        csv->blob[0] = 0;
    }
    int64_t cursor = 0;
    for (int64_t r = 0; r < rows; r++) {
        int64_t have = row_counts[r];
        for (int64_t c = 0; c < cols; c++) {
            int64_t slot = r * cols + c;
            if (c < have) {
                csv_offs(csv)[slot] = fields[cursor++];
            } else {
                csv_offs(csv)[slot] = 0;
            }
        }
    }
    free(blob);
    free(fields);
    free(row_counts);
    if (cells > 0) {
        CsvParse job;
        job.blob = csv_blob(csv);
        job.offs = csv_offs(csv);
        job.nums = csv_nums(csv);
        strand_parallel_for(0, cells, &job, csv_parse_range);
    }
    return csv;
}

int64_t strand_csv_rows(const void *table) {
    StrandCsv *csv = csv_ok(table);
    return csv ? csv->rows : 0;
}

int64_t strand_csv_cols(const void *table) {
    StrandCsv *csv = csv_ok(table);
    return csv ? csv->cols : 0;
}

const char *strand_csv_at(const void *table, int64_t row, int64_t col) {
    StrandCsv *csv = csv_ok(table);
    if (!csv || row < 0 || col < 0 || row >= csv->rows || col >= csv->cols) {
        return "";
    }
    return csv_blob(csv) + csv_offs(csv)[row * csv->cols + col];
}

double strand_csv_num(const void *table, int64_t row, int64_t col) {
    StrandCsv *csv = csv_ok(table);
    if (!csv || row < 0 || col < 0 || row >= csv->rows || col >= csv->cols) {
        return NAN;
    }
    return csv_nums(csv)[row * csv->cols + col];
}

double strand_csv_sum(const void *table) {
    StrandCsv *csv = csv_ok(table);
    if (!csv || csv->rows <= 0 || csv->cols <= 0) {
        return 0;
    }
    double sum = 0;
    CsvSum job;
    job.nums = csv_nums(csv);
    strand_reduce_add_f64(0, csv->rows * csv->cols, &job, csv_sum_range, &sum);
    return sum;
}

void strand_csv_free(void *table) {
    StrandCsv *csv = csv_ok(table);
    if (csv) {
        csv->magic = 0;
        free(csv->nums);
        free(csv->offs);
        free(csv->blob);
        free(csv);
    }
}

static void csv_print_cell(const char *text) {
    fputc('"', stdout);
    if (text) {
        for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
            if (*p == '"' || *p == '\\') {
                fputc('\\', stdout);
                fputc(*p, stdout);
            } else if (*p == '\n') {
                fputs("\\n", stdout);
            } else if (*p == '\r') {
                fputs("\\r", stdout);
            } else {
                fputc(*p, stdout);
            }
        }
    }
    fputc('"', stdout);
}

void strand_print_csv(const void *table) {
    StrandCsv *csv = csv_ok(table);
    if (!csv) {
        printf("null\n");
        fflush(stdout);
        return;
    }
    if (csv->rows == 0) {
        printf("[]\n");
        fflush(stdout);
        return;
    }
    for (int64_t r = 0; r < csv->rows; r++) {
        fputc('[', stdout);
        for (int64_t c = 0; c < csv->cols; c++) {
            if (c > 0) {
                fputs(", ", stdout);
            }
            csv_print_cell(strand_csv_at(csv, r, c));
        }
        fputs("]\n", stdout);
    }
    fflush(stdout);
}

int64_t strand_read(int64_t fd, void *buf, int64_t n) {
    strand_init();
    FILE *fp = file_get(fd);
    if (!fp || !buf || n < 0) {
        return -1;
    }
    return (int64_t)fread(buf, 1, (size_t)n, fp);
}

int64_t strand_write(int64_t fd, const void *buf, int64_t n) {
    strand_init();
    FILE *fp = file_get(fd);
    if (!fp || !buf || n < 0) {
        return -1;
    }
    return (int64_t)fwrite(buf, 1, (size_t)n, fp);
}

void strand_close(int64_t fd) {
    strand_init();
    if (fd < 0) {
        return;
    }
#ifdef _WIN32
    EnterCriticalSection(&file_mu);
#else
    pthread_mutex_lock(&file_mu);
#endif
    if ((size_t)fd < file_count && files[fd].fp) {
        fclose(files[fd].fp);
        files[fd].fp = NULL;
    }
#ifdef _WIN32
    LeaveCriticalSection(&file_mu);
#else
    pthread_mutex_unlock(&file_mu);
#endif
}

static void print_float(double value, int digits) {
    if (isfinite(value)) {
        double whole = trunc(value);
        if (value == whole && fabs(value) < 1e15) {
            printf("%.0f\n", value);
            fflush(stdout);
            return;
        }
    }
    printf("%.*g\n", digits, value);
    fflush(stdout);
}

void strand_print_i64(int64_t value) {
    printf("%lld\n", (long long)value);
    fflush(stdout);
}

void strand_print_f32(float value) {
    print_float((double)value, 9);
}

void strand_print_f64(double value) {
    print_float(value, 17);
}

void strand_print_bool(bool value) {
    printf("%s\n", value ? "true" : "false");
    fflush(stdout);
}

void strand_print_str(const char *value) {
    if (!value) {
        printf("null\n");
    } else {
        printf("%s\n", value);
    }
    fflush(stdout);
}

void strand_print_ptr(const void *value) {
    printf("%p\n", value);
    fflush(stdout);
}

#ifdef _WIN32
static LARGE_INTEGER strand_qpc_freq;

int64_t strand_clock_ns(void) {
    strand_init();
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return (int64_t)((now.QuadPart * 1000000000ull) / (unsigned long long)strand_qpc_freq.QuadPart);
}
#else
int64_t strand_clock_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000ll + (int64_t)ts.tv_nsec;
}
#endif

static int strand_pool_cpus(void) {
#ifdef _WIN32
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    int n = (int)info.dwNumberOfProcessors;
#else
    long n = sysconf(_SC_NPROCESSORS_ONLN);
#endif
    if (n < 1) {
        n = 1;
    }
    if (n > STRAND_MAX_THREADS) {
        n = STRAND_MAX_THREADS;
    }
    return (int)n;
}

static int strand_pick_threads_grain(int64_t span, int64_t grain) {
    if (span < grain) {
        return 1;
    }
    int n = strand_pool_cpus();
    if ((int64_t)n > span) {
        n = (int)span;
    }
    if (n < 1) {
        n = 1;
    }
    return n;
}

typedef struct {
    int64_t begin;
    int64_t end;
    void *ctx;
    void *acc;
    strand_range_fn fn;
} RangeTask;

static void run_task(RangeTask *task) {
    task->fn(task->begin, task->end, task->ctx, task->acc);
}

#ifdef _WIN32
typedef struct {
    RangeTask task;
    HANDLE start;
    HANDLE done;
    HANDLE ready;
    HANDLE thread;
    volatile LONG stop;
} StrandWorker;

static StrandWorker workers[STRAND_MAX_THREADS];
static int worker_count = 0;
static int pool_busy = 0;

static unsigned __stdcall worker_main(void *param) {
    StrandWorker *worker = (StrandWorker *)param;
    SetEvent(worker->ready);
    for (;;) {
        WaitForSingleObject(worker->start, INFINITE);
        if (worker->stop) {
            return 0;
        }
        run_task(&worker->task);
        SetEvent(worker->done);
    }
}

static unsigned __stdcall private_entry(void *param) {
    run_task((RangeTask *)param);
    return 0;
}

static void strand_run_tasks(RangeTask *tasks, int n) {
    if (n <= 0) {
        return;
    }
    if (n == 1) {
        run_task(&tasks[0]);
        return;
    }
    strand_init();
    int extra = n - 1;
    int use_pool = 0;
    EnterCriticalSection(&pool_mu);
    if (!pool_busy && worker_count >= extra) {
        pool_busy = 1;
        use_pool = 1;
        for (int i = 0; i < extra; i++) {
            ResetEvent(workers[i].done);
            workers[i].task = tasks[i + 1];
            SetEvent(workers[i].start);
        }
    }
    LeaveCriticalSection(&pool_mu);
    if (use_pool) {
        run_task(&tasks[0]);
        for (int i = 0; i < extra; i++) {
            WaitForSingleObject(workers[i].done, INFINITE);
        }
        EnterCriticalSection(&pool_mu);
        pool_busy = 0;
        LeaveCriticalSection(&pool_mu);
        return;
    }
    HANDLE handles[STRAND_MAX_THREADS];
    for (int i = 0; i < extra; i++) {
        handles[i] = (HANDLE)_beginthreadex(NULL, 0, private_entry, &tasks[i + 1], 0, NULL);
    }
    run_task(&tasks[0]);
    for (int i = 0; i < extra; i++) {
        if (handles[i]) {
            WaitForSingleObject(handles[i], INFINITE);
            CloseHandle(handles[i]);
        } else {
            run_task(&tasks[i + 1]);
        }
    }
}
#else
typedef struct {
    RangeTask task;
    pthread_mutex_t mu;
    pthread_cond_t start_cv;
    pthread_cond_t done_cv;
    int ready;
    int has_job;
    int finished;
    int stop;
    pthread_t thread;
} StrandWorker;

static StrandWorker workers[STRAND_MAX_THREADS];
static int worker_count = 0;
static int pool_busy = 0;

static void *worker_main(void *param) {
    StrandWorker *worker = (StrandWorker *)param;
    pthread_mutex_lock(&worker->mu);
    worker->ready = 1;
    pthread_cond_signal(&worker->done_cv);
    while (!worker->stop) {
        while (!worker->has_job && !worker->stop) {
            pthread_cond_wait(&worker->start_cv, &worker->mu);
        }
        if (worker->stop) {
            break;
        }
        RangeTask task = worker->task;
        worker->has_job = 0;
        pthread_mutex_unlock(&worker->mu);
        run_task(&task);
        pthread_mutex_lock(&worker->mu);
        worker->finished = 1;
        pthread_cond_signal(&worker->done_cv);
    }
    pthread_mutex_unlock(&worker->mu);
    return NULL;
}

static void *private_entry(void *param) {
    run_task((RangeTask *)param);
    return NULL;
}

static void strand_run_tasks(RangeTask *tasks, int n) {
    if (n <= 0) {
        return;
    }
    if (n == 1) {
        run_task(&tasks[0]);
        return;
    }
    int extra = n - 1;
    int use_pool = 0;
    pthread_mutex_lock(&pool_mu);
    if (!pool_busy && worker_count >= extra) {
        pool_busy = 1;
        use_pool = 1;
        for (int i = 0; i < extra; i++) {
            pthread_mutex_lock(&workers[i].mu);
            workers[i].task = tasks[i + 1];
            workers[i].finished = 0;
            workers[i].has_job = 1;
            pthread_cond_signal(&workers[i].start_cv);
            pthread_mutex_unlock(&workers[i].mu);
        }
    }
    pthread_mutex_unlock(&pool_mu);
    if (use_pool) {
        run_task(&tasks[0]);
        for (int i = 0; i < extra; i++) {
            pthread_mutex_lock(&workers[i].mu);
            while (!workers[i].finished) {
                pthread_cond_wait(&workers[i].done_cv, &workers[i].mu);
            }
            pthread_mutex_unlock(&workers[i].mu);
        }
        pthread_mutex_lock(&pool_mu);
        pool_busy = 0;
        pthread_mutex_unlock(&pool_mu);
        return;
    }
    pthread_t threads[STRAND_MAX_THREADS];
    int live[STRAND_MAX_THREADS];
    for (int i = 0; i < extra; i++) {
        live[i] = pthread_create(&threads[i], NULL, private_entry, &tasks[i + 1]) == 0;
    }
    run_task(&tasks[0]);
    for (int i = 0; i < extra; i++) {
        if (live[i]) {
            pthread_join(threads[i], NULL);
        } else {
            run_task(&tasks[i + 1]);
        }
    }
}
#endif

static void fill_tasks(RangeTask *tasks, int n, int64_t begin, int64_t end, void *ctx, void *acc, strand_range_fn fn) {
    int64_t span = end - begin;
    int64_t chunk = (span + n - 1) / n;
    int actual = 0;
    for (int t = 0; t < n; t++) {
        int64_t b = begin + (int64_t)t * chunk;
        if (b >= end) {
            break;
        }
        int64_t e = b + chunk;
        if (e > end) {
            e = end;
        }
        tasks[actual].begin = b;
        tasks[actual].end = e;
        tasks[actual].ctx = ctx;
        tasks[actual].acc = acc;
        tasks[actual].fn = fn;
        actual++;
    }
    /* n was chosen so every slot is used when span >= n. */
    (void)actual;
}

static int strand_pick_threads(int64_t span) {
    return strand_pick_threads_grain(span, STRAND_GRAIN);
}

static void parallel_for_grain(int64_t begin, int64_t end, void *ctx, strand_range_fn fn, int64_t grain) {
    if (!fn || end <= begin) {
        return;
    }
    int n = strand_pick_threads_grain(end - begin, grain);
    RangeTask tasks[STRAND_MAX_THREADS];
    fill_tasks(tasks, n, begin, end, ctx, NULL, fn);
    int actual = 0;
    int64_t span = end - begin;
    int64_t chunk = (span + n - 1) / n;
    for (int t = 0; t < n; t++) {
        int64_t b = begin + (int64_t)t * chunk;
        if (b >= end) {
            break;
        }
        actual++;
    }
    strand_run_tasks(tasks, actual);
}

void strand_parallel_for(int64_t begin, int64_t end, void *ctx, strand_range_fn fn) {
    parallel_for_grain(begin, end, ctx, fn, STRAND_GRAIN);
}

void strand_parallel_rows(int64_t begin, int64_t end, void *ctx, strand_range_fn fn) {
    parallel_for_grain(begin, end, ctx, fn, 256);
}

#define STRAND_DEFINE_REDUCE(name, ctype, ident, op)                                      \
    void name(int64_t begin, int64_t end, void *ctx, strand_range_fn fn, ctype *acc) {   \
        if (!fn || !acc || end <= begin) {                                                \
            return;                                                                       \
        }                                                                                 \
        int n = strand_pick_threads(end - begin);                                         \
        if (n <= 1) {                                                                     \
            fn(begin, end, ctx, acc);                                                     \
            return;                                                                       \
        }                                                                                 \
        ctype partials[STRAND_MAX_THREADS];                                               \
        RangeTask tasks[STRAND_MAX_THREADS];                                              \
        int64_t span = end - begin;                                                       \
        int64_t chunk = (span + n - 1) / n;                                               \
        int actual = 0;                                                                   \
        for (int t = 0; t < n; t++) {                                                     \
            int64_t b = begin + (int64_t)t * chunk;                                       \
            if (b >= end) {                                                               \
                break;                                                                    \
            }                                                                             \
            int64_t e = b + chunk;                                                        \
            if (e > end) {                                                                \
                e = end;                                                                  \
            }                                                                             \
            partials[actual] = (ctype)(ident);                                            \
            tasks[actual].begin = b;                                                      \
            tasks[actual].end = e;                                                        \
            tasks[actual].ctx = ctx;                                                      \
            tasks[actual].acc = &partials[actual];                                        \
            tasks[actual].fn = fn;                                                        \
            actual++;                                                                     \
        }                                                                                 \
        strand_run_tasks(tasks, actual);                                                  \
        for (int t = 0; t < actual; t++) {                                                \
            *acc = (*acc) op partials[t];                                                 \
        }                                                                                 \
    }

STRAND_DEFINE_REDUCE(strand_reduce_add_i8, int8_t, 0, +)
STRAND_DEFINE_REDUCE(strand_reduce_add_i32, int32_t, 0, +)
STRAND_DEFINE_REDUCE(strand_reduce_add_i64, int64_t, 0, +)
STRAND_DEFINE_REDUCE(strand_reduce_add_f32, float, 0, +)
STRAND_DEFINE_REDUCE(strand_reduce_add_f64, double, 0, +)
STRAND_DEFINE_REDUCE(strand_reduce_mul_i8, int8_t, 1, *)
STRAND_DEFINE_REDUCE(strand_reduce_mul_i32, int32_t, 1, *)
STRAND_DEFINE_REDUCE(strand_reduce_mul_i64, int64_t, 1, *)
STRAND_DEFINE_REDUCE(strand_reduce_mul_f32, float, 1, *)
STRAND_DEFINE_REDUCE(strand_reduce_mul_f64, double, 1, *)

#ifdef _WIN32
typedef struct {
    void (*fn)(void *);
    void *arg;
} SpawnPack;

static HANDLE *handles = NULL;
static size_t handle_len = 0;
static size_t handle_cap = 0;

static unsigned __stdcall thread_entry(void *param) {
    SpawnPack *pack = (SpawnPack *)param;
    void (*fn)(void *) = pack->fn;
    void *arg = pack->arg;
    free(pack);
    fn(arg);
    return 0;
}

static int64_t store_handle(HANDLE handle) {
    EnterCriticalSection(&handle_mu);
    if (handle_len == handle_cap) {
        size_t cap = handle_cap ? handle_cap * 2 : 16;
        HANDLE *next = (HANDLE *)realloc(handles, cap * sizeof(HANDLE));
        if (!next) {
            LeaveCriticalSection(&handle_mu);
            return -1;
        }
        handles = next;
        handle_cap = cap;
    }
    handles[handle_len] = handle;
    int64_t id = (int64_t)handle_len + 1;
    handle_len++;
    LeaveCriticalSection(&handle_mu);
    return id;
}

int64_t strand_spawn(void (*fn)(void *), void *arg) {
    strand_init();
    if (!fn) {
        return -1;
    }
    SpawnPack *pack = (SpawnPack *)malloc(sizeof(SpawnPack));
    if (!pack) {
        return -1;
    }
    pack->fn = fn;
    pack->arg = arg;
    HANDLE handle = (HANDLE)_beginthreadex(NULL, 0, thread_entry, pack, 0, NULL);
    if (!handle) {
        free(pack);
        return -1;
    }
    int64_t id = store_handle(handle);
    if (id < 0) {
        WaitForSingleObject(handle, INFINITE);
        CloseHandle(handle);
    }
    return id;
}

void strand_join(int64_t id) {
    strand_init();
    if (id < 1) {
        return;
    }
    EnterCriticalSection(&handle_mu);
    HANDLE handle = NULL;
    size_t index = (size_t)id - 1;
    if (index < handle_len) {
        handle = handles[index];
        handles[index] = NULL;
    }
    LeaveCriticalSection(&handle_mu);
    if (!handle) {
        return;
    }
    WaitForSingleObject(handle, INFINITE);
    CloseHandle(handle);
}
#else
typedef struct {
    void (*fn)(void *);
    void *arg;
} SpawnPack;

static pthread_t *handles = NULL;
static int *handle_live = NULL;
static size_t handle_len = 0;
static size_t handle_cap = 0;

static void *thread_entry(void *param) {
    SpawnPack *pack = (SpawnPack *)param;
    void (*fn)(void *) = pack->fn;
    void *arg = pack->arg;
    free(pack);
    fn(arg);
    return NULL;
}

int64_t strand_spawn(void (*fn)(void *), void *arg) {
    if (!fn) {
        return -1;
    }
    SpawnPack *pack = (SpawnPack *)malloc(sizeof(SpawnPack));
    if (!pack) {
        return -1;
    }
    pack->fn = fn;
    pack->arg = arg;
    pthread_t thread;
    if (pthread_create(&thread, NULL, thread_entry, pack) != 0) {
        free(pack);
        return -1;
    }
    pthread_mutex_lock(&handle_mu);
    if (handle_len == handle_cap) {
        size_t cap = handle_cap ? handle_cap * 2 : 16;
        pthread_t *next = (pthread_t *)realloc(handles, cap * sizeof(pthread_t));
        int *live = (int *)realloc(handle_live, cap * sizeof(int));
        if (!next || !live) {
            pthread_mutex_unlock(&handle_mu);
            pthread_join(thread, NULL);
            return -1;
        }
        handles = next;
        handle_live = live;
        handle_cap = cap;
    }
    handles[handle_len] = thread;
    handle_live[handle_len] = 1;
    int64_t id = (int64_t)handle_len + 1;
    handle_len++;
    pthread_mutex_unlock(&handle_mu);
    return id;
}

void strand_join(int64_t id) {
    if (id < 1) {
        return;
    }
    pthread_mutex_lock(&handle_mu);
    pthread_t thread;
    int live = 0;
    size_t index = (size_t)id - 1;
    if (index < handle_len && handle_live[index]) {
        thread = handles[index];
        handle_live[index] = 0;
        live = 1;
    }
    pthread_mutex_unlock(&handle_mu);
    if (live) {
        pthread_join(thread, NULL);
    }
}
#endif

#ifdef _WIN32
int32_t strand_atomic_load_i32(const int32_t *ptr) {
    return (int32_t)InterlockedCompareExchange((volatile LONG *)ptr, 0, 0);
}

int64_t strand_atomic_load_i64(const int64_t *ptr) {
    return (int64_t)InterlockedCompareExchange64((volatile LONG64 *)ptr, 0, 0);
}

void strand_atomic_store_i32(int32_t *ptr, int32_t value) {
    InterlockedExchange((volatile LONG *)ptr, (LONG)value);
}

void strand_atomic_store_i64(int64_t *ptr, int64_t value) {
    InterlockedExchange64((volatile LONG64 *)ptr, (LONG64)value);
}

int32_t strand_atomic_add_i32(int32_t *ptr, int32_t value) {
    return (int32_t)InterlockedExchangeAdd((volatile LONG *)ptr, (LONG)value) + value;
}

int64_t strand_atomic_add_i64(int64_t *ptr, int64_t value) {
    return (int64_t)InterlockedExchangeAdd64((volatile LONG64 *)ptr, (LONG64)value) + value;
}

static INIT_ONCE strand_once = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK strand_init_once(PINIT_ONCE once, PVOID param, PVOID *context) {
    (void)once;
    (void)param;
    (void)context;
    InitializeCriticalSection(&file_mu);
    InitializeCriticalSection(&handle_mu);
    InitializeCriticalSection(&pool_mu);
    QueryPerformanceFrequency(&strand_qpc_freq);
    int n = strand_pool_cpus();
    int workers_n = n - 1;
    if (workers_n < 0) {
        workers_n = 0;
    }
    for (int i = 0; i < workers_n; i++) {
        workers[i].start = CreateEvent(NULL, FALSE, FALSE, NULL);
        workers[i].done = CreateEvent(NULL, TRUE, FALSE, NULL);
        workers[i].ready = CreateEvent(NULL, TRUE, FALSE, NULL);
        workers[i].stop = 0;
        workers[i].thread = (HANDLE)_beginthreadex(NULL, 0, worker_main, &workers[i], 0, NULL);
    }
    for (int i = 0; i < workers_n; i++) {
        WaitForSingleObject(workers[i].ready, INFINITE);
    }
    worker_count = workers_n;
    return TRUE;
}

static void strand_init(void) {
    InitOnceExecuteOnce(&strand_once, strand_init_once, NULL, NULL);
}
#else
static pthread_once_t strand_once = PTHREAD_ONCE_INIT;

static void strand_init_once(void) {
    int n = strand_pool_cpus();
    int workers_n = n - 1;
    if (workers_n < 0) {
        workers_n = 0;
    }
    for (int i = 0; i < workers_n; i++) {
        pthread_mutex_init(&workers[i].mu, NULL);
        pthread_cond_init(&workers[i].start_cv, NULL);
        pthread_cond_init(&workers[i].done_cv, NULL);
        workers[i].ready = 0;
        workers[i].has_job = 0;
        workers[i].finished = 0;
        workers[i].stop = 0;
        pthread_create(&workers[i].thread, NULL, worker_main, &workers[i]);
        pthread_mutex_lock(&workers[i].mu);
        while (!workers[i].ready) {
            pthread_cond_wait(&workers[i].done_cv, &workers[i].mu);
        }
        pthread_mutex_unlock(&workers[i].mu);
    }
    worker_count = workers_n;
}

static void strand_init(void) {
    pthread_once(&strand_once, strand_init_once);
}
#endif
