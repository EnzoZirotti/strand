#include "strand_rt.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <direct.h>
#ifdef _MSC_VER
#define popen _popen
#define pclose _pclose
#ifndef S_ISREG
#define S_ISREG(mode) (((mode) & _S_IFMT) == _S_IFREG)
#endif
#ifndef S_ISDIR
#define S_ISDIR(mode) (((mode) & _S_IFMT) == _S_IFDIR)
#endif
#endif
#else
#include <dirent.h>
#include <unistd.h>
#include <errno.h>
#endif

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} Buf;

static int buf_need(Buf *b, size_t extra) {
    if (b->len + extra + 1 <= b->cap) {
        return 1;
    }
    size_t cap = b->cap ? b->cap : 64;
    while (b->len + extra + 1 > cap) {
        if (cap > SIZE_MAX / 2) {
            return 0;
        }
        cap *= 2;
    }
    char *next = (char *)realloc(b->data, cap);
    if (!next) {
        return 0;
    }
    b->data = next;
    b->cap = cap;
    return 1;
}

static int buf_add(Buf *b, const void *bytes, size_t n) {
    if (!buf_need(b, n)) {
        return 0;
    }
    if (n > 0) {
        memcpy(b->data + b->len, bytes, n);
    }
    b->len += n;
    b->data[b->len] = 0;
    return 1;
}

static int buf_ch(Buf *b, char c) {
    return buf_add(b, &c, 1);
}

static int buf_str(Buf *b, const char *s) {
    return buf_add(b, s ? s : "", s ? strlen(s) : 0);
}

static void buf_free(Buf *b) {
    free(b->data);
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

static char *text_new(const char *s, int64_t n) {
    if (n < 0) {
        return NULL;
    }
    char *buf = (char *)strand_data_new(n + 1, 1);
    if (!buf) {
        return NULL;
    }
    if (s && n > 0) {
        memcpy(buf, s, (size_t)n);
    }
    buf[n] = 0;
    strand_data_set_len(buf, n);
    return buf;
}

static char *text_dup(const char *s) {
    if (!s) {
        return NULL;
    }
    return text_new(s, (int64_t)strlen(s));
}

static char *buf_finish(Buf *b) {
    char *out = text_new(b->data ? b->data : "", (int64_t)b->len);
    buf_free(b);
    return out;
}

static StrandCsv *live(const void *table) {
    StrandCsv *csv = (StrandCsv *)table;
    if (!csv || csv->magic != STRAND_CSV_MAGIC) {
        return NULL;
    }
    return csv;
}

static const char *cell_at(const StrandCsv *csv, int64_t row, int64_t col) {
    if (!csv || row < 0 || col < 0 || row >= csv->rows || col >= csv->cols || !csv->blob || !csv->offs) {
        return "";
    }
    return csv->blob + csv->offs[row * csv->cols + col];
}

static int blob_add(StrandCsv *csv, const char *text, int64_t *off) {
    size_t n = text ? strlen(text) : 0;
    int64_t need = csv->blob_len + (int64_t)n + 1;
    if (need < csv->blob_len) {
        return 0;
    }
    if (need > csv->blob_cap) {
        int64_t cap = csv->blob_cap > 0 ? csv->blob_cap : 64;
        while (cap < need) {
            if (cap > INT64_MAX / 2) {
                return 0;
            }
            cap *= 2;
        }
        char *next = (char *)realloc(csv->blob, (size_t)cap);
        if (!next) {
            return 0;
        }
        csv->blob = next;
        csv->blob_cap = cap;
    }
    *off = csv->blob_len;
    if (n > 0) {
        memcpy(csv->blob + csv->blob_len, text, n);
    }
    csv->blob_len += (int64_t)n;
    csv->blob[csv->blob_len++] = 0;
    return 1;
}

static void csv_store(StrandCsv *csv, int64_t row, int64_t col, const char *text) {
    int64_t off = 0;
    if (!blob_add(csv, text, &off)) {
        return;
    }
    int64_t slot = row * csv->cols + col;
    csv->offs[slot] = off;
    csv->nums[slot] = strand_cell_number(text);
}

static StrandCsv *csv_blank(int64_t rows, int64_t cols) {
    if (rows < 0 || cols < 0 || (cols != 0 && rows > INT64_MAX / cols)) {
        return NULL;
    }
    int64_t cells = rows * cols;
    StrandCsv *csv = (StrandCsv *)calloc(1, sizeof(StrandCsv));
    if (!csv) {
        return NULL;
    }
    csv->magic = STRAND_CSV_MAGIC;
    csv->rows = rows;
    csv->cols = cols;
    csv->nums = (double *)calloc((size_t)(cells > 0 ? cells : 1), sizeof(double));
    csv->offs = (int64_t *)calloc((size_t)(cells > 0 ? cells : 1), sizeof(int64_t));
    csv->blob = (char *)malloc(1);
    if (!csv->nums || !csv->offs || !csv->blob) {
        strand_csv_free(csv);
        return NULL;
    }
    csv->blob[0] = 0;
    csv->blob_len = 1;
    csv->blob_cap = 1;
    for (int64_t i = 0; i < cells; i++) {
        csv->nums[i] = NAN;
    }
    return csv;
}

void *strand_csv_from_grid(char **cells, int64_t rows, int64_t cols) {
    int64_t n = 0;
    if (rows > 0 && cols > 0 && rows <= INT64_MAX / cols) {
        n = rows * cols;
    }
    if (rows <= 0 || cols <= 0) {
        if (cells) {
            for (int64_t i = 0; i < n; i++) {
                strand_data_free(cells[i]);
            }
            free(cells);
        }
        return strand_table_parse("", 0, ',');
    }
    StrandCsv *csv = csv_blank(rows, cols);
    if (!csv) {
        if (cells) {
            for (int64_t i = 0; i < n; i++) {
                strand_data_free(cells[i]);
            }
            free(cells);
        }
        return NULL;
    }
    for (int64_t i = 0; i < n; i++) {
        const char *text = cells && cells[i] ? cells[i] : "";
        csv_store(csv, i / cols, i % cols, text);
        if (cells && cells[i]) {
            strand_data_free(cells[i]);
        }
    }
    free(cells);
    return csv;
}

static int grid_alloc(int64_t rows, int64_t cols, double **nums, int64_t **offs) {
    if (rows < 0 || cols < 0 || (cols != 0 && rows > INT64_MAX / cols)) {
        return 0;
    }
    int64_t cells = rows * cols;
    *nums = (double *)calloc((size_t)(cells > 0 ? cells : 1), sizeof(double));
    *offs = (int64_t *)calloc((size_t)(cells > 0 ? cells : 1), sizeof(int64_t));
    if (!*nums || !*offs) {
        free(*nums);
        free(*offs);
        return 0;
    }
    for (int64_t i = 0; i < cells; i++) {
        (*nums)[i] = NAN;
    }
    return 1;
}

static void grid_swap(StrandCsv *csv, double *nums, int64_t *offs, int64_t rows, int64_t cols) {
    free(csv->nums);
    free(csv->offs);
    csv->nums = nums;
    csv->offs = offs;
    csv->rows = rows;
    csv->cols = cols;
}

static void format_num(char *dst, size_t n, double value) {
    if (!isfinite(value)) {
        dst[0] = 0;
        return;
    }
    if (value >= (double)INT64_MIN && value <= (double)INT64_MAX) {
        int64_t iv = (int64_t)value;
        if ((double)iv == value) {
            snprintf(dst, n, "%lld", (long long)iv);
            return;
        }
    }
    snprintf(dst, n, "%.17g", value);
}

typedef enum {
    ENC_BAD,
    ENC_AUTO,
    ENC_UTF8,
    ENC_UTF8_SIG,
    ENC_UTF16,
    ENC_UTF16LE,
    ENC_UTF16BE,
    ENC_LATIN1,
    ENC_CP1252,
    ENC_ASCII
} Enc;

static Enc enc_of(const char *name) {
    if (!name || name[0] == 0) {
        return ENC_AUTO;
    }
    if (strcmp(name, "utf-8") == 0) return ENC_UTF8;
    if (strcmp(name, "utf-8-sig") == 0) return ENC_UTF8_SIG;
    if (strcmp(name, "utf-16") == 0) return ENC_UTF16;
    if (strcmp(name, "utf-16le") == 0) return ENC_UTF16LE;
    if (strcmp(name, "utf-16be") == 0) return ENC_UTF16BE;
    if (strcmp(name, "latin-1") == 0) return ENC_LATIN1;
    if (strcmp(name, "windows-1252") == 0) return ENC_CP1252;
    if (strcmp(name, "ascii") == 0) return ENC_ASCII;
    return ENC_BAD;
}

static const uint16_t CP1252[32] = {
    0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
    0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
    0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178
};

static int utf8_put(Buf *b, uint32_t cp) {
    uint8_t tmp[4];
    int n = 0;
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
        return 0;
    }
    if (cp < 0x80) {
        tmp[0] = (uint8_t)cp;
        n = 1;
    } else if (cp < 0x800) {
        tmp[0] = (uint8_t)(0xC0 | (cp >> 6));
        tmp[1] = (uint8_t)(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp < 0x10000) {
        tmp[0] = (uint8_t)(0xE0 | (cp >> 12));
        tmp[1] = (uint8_t)(0x80 | ((cp >> 6) & 0x3F));
        tmp[2] = (uint8_t)(0x80 | (cp & 0x3F));
        n = 3;
    } else {
        tmp[0] = (uint8_t)(0xF0 | (cp >> 18));
        tmp[1] = (uint8_t)(0x80 | ((cp >> 12) & 0x3F));
        tmp[2] = (uint8_t)(0x80 | ((cp >> 6) & 0x3F));
        tmp[3] = (uint8_t)(0x80 | (cp & 0x3F));
        n = 4;
    }
    return buf_add(b, tmp, (size_t)n);
}

static int utf8_next(const uint8_t *s, int64_t n, int64_t *i, uint32_t *cp) {
    if (*i >= n) {
        return 0;
    }
    uint8_t c = s[*i];
    if (c < 0x80) {
        *cp = c;
        *i += 1;
        return 1;
    }
    int need = c < 0xE0 ? 1 : c < 0xF0 ? 2 : c < 0xF8 ? 3 : -1;
    uint32_t value = c & (c < 0xE0 ? 0x1F : c < 0xF0 ? 0x0F : 0x07);
    if (need < 0 || *i + need >= n) {
        return -1;
    }
    for (int k = 1; k <= need; k++) {
        if ((s[*i + k] & 0xC0) != 0x80) {
            return -1;
        }
        value = (value << 6) | (s[*i + k] & 0x3F);
    }
    *i += (int64_t)need + 1;
    int over = (need == 1 && value < 0x80) || (need == 2 && value < 0x800) || (need == 3 && value < 0x10000);
    if (over || value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF)) {
        return -1;
    }
    *cp = value;
    return 1;
}

static int utf8_ok(const uint8_t *s, int64_t n) {
    int64_t i = 0;
    while (i < n) {
        uint32_t cp = 0;
        int got = utf8_next(s, n, &i, &cp);
        if (got != 1) {
            return 0;
        }
    }
    return 1;
}

static int decode_utf16(Buf *b, const uint8_t *s, int64_t n, int be) {
    int64_t i = 0;
    while (i + 1 < n) {
        uint32_t u = be ? ((uint32_t)s[i] << 8) | s[i + 1] : (uint32_t)s[i] | ((uint32_t)s[i + 1] << 8);
        i += 2;
        if (u >= 0xD800 && u <= 0xDBFF && i + 1 < n) {
            uint32_t v = be ? ((uint32_t)s[i] << 8) | s[i + 1] : (uint32_t)s[i] | ((uint32_t)s[i + 1] << 8);
            if (v >= 0xDC00 && v <= 0xDFFF) {
                u = 0x10000 + (((u - 0xD800) << 10) | (v - 0xDC00));
                i += 2;
            }
        }
        if (!utf8_put(b, u)) {
            return 0;
        }
    }
    return 1;
}

static int cp_to_1252(uint32_t cp, uint8_t *out) {
    if (cp < 0x80 || (cp >= 0xA0 && cp <= 0xFF)) {
        *out = (uint8_t)cp;
        return 1;
    }
    for (int i = 0; i < 32; i++) {
        if (CP1252[i] == cp) {
            *out = (uint8_t)(0x80 + i);
            return 1;
        }
    }
    return 0;
}

static char *decode_raw(const uint8_t *raw, int64_t n, Enc enc, Enc *used) {
    if (enc == ENC_BAD) {
        return NULL;
    }
    int64_t i = 0;
    Enc kind = enc;
    if (enc == ENC_AUTO || enc == ENC_UTF16 || enc == ENC_UTF8_SIG) {
        if (n >= 3 && raw[0] == 0xEF && raw[1] == 0xBB && raw[2] == 0xBF && enc != ENC_UTF16) {
            i = 3;
            kind = ENC_UTF8;
        } else if (n >= 2 && raw[0] == 0xFF && raw[1] == 0xFE) {
            i = 2;
            kind = ENC_UTF16LE;
        } else if (n >= 2 && raw[0] == 0xFE && raw[1] == 0xFF) {
            i = 2;
            kind = ENC_UTF16BE;
        } else if (enc == ENC_UTF16) {
            kind = ENC_UTF16LE;
        } else if (enc == ENC_AUTO) {
            kind = utf8_ok(raw, n) ? ENC_UTF8 : ENC_CP1252;
        } else {
            kind = ENC_UTF8;
        }
    }
    if (used) {
        *used = kind;
    }
    Buf b = {0};
    int ok = 1;
    if (kind == ENC_UTF8 || kind == ENC_UTF8_SIG) {
        if (!utf8_ok(raw + i, n - i)) {
            ok = 0;
        } else {
            ok = buf_add(&b, raw + i, (size_t)(n - i));
        }
    } else if (kind == ENC_UTF16LE || kind == ENC_UTF16BE) {
        ok = decode_utf16(&b, raw + i, n - i, kind == ENC_UTF16BE);
    } else if (kind == ENC_ASCII) {
        for (int64_t k = i; k < n && ok; k++) {
            if (raw[k] >= 0x80) {
                ok = 0;
            }
        }
        if (ok) {
            ok = buf_add(&b, raw + i, (size_t)(n - i));
        }
    } else {
        for (int64_t k = i; k < n && ok; k++) {
            uint32_t cp = raw[k];
            if (kind == ENC_CP1252 && cp >= 0x80 && cp <= 0x9F) {
                cp = CP1252[cp - 0x80];
            }
            ok = utf8_put(&b, cp);
        }
    }
    if (!ok) {
        buf_free(&b);
        return NULL;
    }
    return buf_finish(&b);
}

static uint8_t *encode_text(const char *text, Enc enc, int64_t *out_n) {
    if (!text) {
        text = "";
    }
    Buf b = {0};
    int ok = 1;
    if (enc == ENC_UTF8_SIG) {
        ok = buf_add(&b, "\xEF\xBB\xBF", 3);
    } else if (enc == ENC_UTF16 || enc == ENC_UTF16LE) {
        ok = buf_add(&b, "\xFF\xFE", 2);
    } else if (enc == ENC_UTF16BE) {
        ok = buf_add(&b, "\xFE\xFF", 2);
    }
    int64_t i = 0;
    int64_t n = (int64_t)strlen(text);
    const uint8_t *s = (const uint8_t *)text;
    while (ok && i < n) {
        uint32_t cp = 0;
        if (utf8_next(s, n, &i, &cp) != 1) {
            ok = 0;
            break;
        }
        if (enc == ENC_UTF8 || enc == ENC_UTF8_SIG || enc == ENC_AUTO) {
            ok = utf8_put(&b, cp);
        } else if (enc == ENC_ASCII) {
            if (cp >= 0x80) {
                ok = 0;
            } else {
                ok = buf_ch(&b, (char)cp);
            }
        } else if (enc == ENC_LATIN1) {
            if (cp > 0xFF) {
                ok = 0;
            } else {
                ok = buf_ch(&b, (char)cp);
            }
        } else if (enc == ENC_CP1252) {
            uint8_t byte = 0;
            if (!cp_to_1252(cp, &byte)) {
                ok = 0;
            } else {
                ok = buf_ch(&b, (char)byte);
            }
        } else {
            uint16_t unit[2];
            int count = 1;
            if (cp > 0xFFFF) {
                cp -= 0x10000;
                unit[0] = (uint16_t)(0xD800 + (cp >> 10));
                unit[1] = (uint16_t)(0xDC00 + (cp & 0x3FF));
                count = 2;
            } else {
                unit[0] = (uint16_t)cp;
            }
            int be = enc == ENC_UTF16BE;
            for (int u = 0; u < count && ok; u++) {
                uint8_t pair[2];
                pair[0] = be ? (uint8_t)(unit[u] >> 8) : (uint8_t)unit[u];
                pair[1] = be ? (uint8_t)unit[u] : (uint8_t)(unit[u] >> 8);
                ok = buf_add(&b, pair, 2);
            }
        }
    }
    if (!ok) {
        buf_free(&b);
        return NULL;
    }
    uint8_t *out = (uint8_t *)malloc(b.len + 1);
    if (!out) {
        buf_free(&b);
        return NULL;
    }
    if (b.len > 0) {
        memcpy(out, b.data, b.len);
    }
    out[b.len] = 0;
    *out_n = (int64_t)b.len;
    buf_free(&b);
    return out;
}

static int64_t write_raw(const char *path, const void *data, int64_t n, const char *mode) {
    if (!path || n < 0) {
        return -1;
    }
    FILE *fp = fopen(path, mode);
    if (!fp) {
        return -1;
    }
    size_t wrote = n == 0 ? 0 : fwrite(data, 1, (size_t)n, fp);
    fclose(fp);
    if (wrote != (size_t)n) {
        return -1;
    }
    return n;
}

char *strand_open_text_enc(const char *path, const char *encoding) {
    Enc enc = enc_of(encoding);
    if (enc == ENC_BAD) {
        return NULL;
    }
    int64_t n = 0;
    uint8_t *raw = strand_read_file(path, &n);
    if (!raw) {
        return NULL;
    }
    char *text = decode_raw(raw, n, enc, NULL);
    free(raw);
    return text;
}

char *strand_open_text(const char *path) {
    return strand_open_text_enc(path, NULL);
}

int64_t strand_write_text_enc(const char *path, const char *text, const char *encoding) {
    Enc enc = enc_of(encoding);
    if (enc == ENC_BAD || enc == ENC_AUTO) {
        enc = ENC_UTF8;
    }
    int64_t n = 0;
    uint8_t *bytes = encode_text(text, enc, &n);
    if (!bytes) {
        return -1;
    }
    int64_t wrote = write_raw(path, bytes, n, "wb");
    free(bytes);
    return wrote;
}

char *strand_open_bytes(const char *path) {
    int64_t n = 0;
    uint8_t *raw = strand_read_file(path, &n);
    if (!raw) {
        return NULL;
    }
    char *text = text_new((const char *)raw, n);
    free(raw);
    return text;
}

int64_t strand_write_bytes(const char *path, const void *buf, int64_t n) {
    return write_raw(path, buf, n, "wb");
}

int64_t strand_append_text(const char *path, const char *text) {
    if (!text) {
        return -1;
    }
    return write_raw(path, text, (int64_t)strlen(text), "ab");
}

int64_t strand_append_bytes(const char *path, const void *buf, int64_t n) {
    return write_raw(path, buf, n, "ab");
}

static const char *cstr(const char *s) {
    return s ? s : "";
}

int64_t strand_text_len(const char *text) {
    return (int64_t)strlen(cstr(text));
}

int64_t strand_text_find(const char *text, const char *needle) {
    text = cstr(text);
    needle = cstr(needle);
    if (needle[0] == 0) {
        return 0;
    }
    const char *found = strstr(text, needle);
    return found ? (int64_t)(found - text) : -1;
}

static int64_t count_hits(const char *text, const char *needle) {
    int64_t n = (int64_t)strlen(text);
    int64_t m = (int64_t)strlen(needle);
    if (m == 0) {
        return n + 1;
    }
    int64_t count = 0;
    for (int64_t i = 0; i + m <= n; ) {
        if (memcmp(text + i, needle, (size_t)m) == 0) {
            count++;
            i += m;
        } else {
            i++;
        }
    }
    return count;
}

typedef struct {
    const char *text;
    int64_t n;
    const char *needle;
    int64_t m;
    int64_t *marks;
} TextCount;

static void text_mark_range(int64_t begin, int64_t end, void *ctx, void *acc) {
    (void)acc;
    TextCount *job = (TextCount *)ctx;
    for (int64_t i = begin; i < end; i++) {
        if (i + job->m <= job->n && memcmp(job->text + i, job->needle, (size_t)job->m) == 0) {
            job->marks[i] = 1;
        }
    }
}

int64_t strand_text_count(const char *text, const char *needle) {
    text = cstr(text);
    needle = cstr(needle);
    int64_t n = (int64_t)strlen(text);
    int64_t m = (int64_t)strlen(needle);
    if (m == 0) {
        return n + 1;
    }
    if (n < 8192) {
        return count_hits(text, needle);
    }
    int64_t *marks = (int64_t *)calloc((size_t)n, sizeof(int64_t));
    if (!marks) {
        return count_hits(text, needle);
    }
    TextCount job = {text, n, needle, m, marks};
    strand_parallel_for(0, n, &job, text_mark_range);
    int64_t count = 0;
    for (int64_t i = 0; i + m <= n; ) {
        if (marks[i]) {
            count++;
            i += m;
        } else {
            i++;
        }
    }
    free(marks);
    return count;
}

bool strand_text_contains(const char *text, const char *needle) {
    return strand_text_find(text, needle) >= 0;
}

bool strand_text_starts(const char *text, const char *needle) {
    text = cstr(text);
    needle = cstr(needle);
    size_t n = strlen(needle);
    return strncmp(text, needle, n) == 0;
}

bool strand_text_ends(const char *text, const char *needle) {
    text = cstr(text);
    needle = cstr(needle);
    size_t n = strlen(text);
    size_t m = strlen(needle);
    return m <= n && memcmp(text + n - m, needle, m) == 0;
}

char *strand_text_slice(const char *text, int64_t start, int64_t n) {
    text = cstr(text);
    int64_t len = (int64_t)strlen(text);
    if (start < 0) {
        start = 0;
    }
    if (n < 0 || start >= len) {
        return text_new("", 0);
    }
    if (n > len - start) {
        n = len - start;
    }
    return text_new(text + start, n);
}

static char *map_ascii(const char *text, int upper) {
    text = cstr(text);
    int64_t n = (int64_t)strlen(text);
    char *out = text_new(text, n);
    if (!out) {
        return NULL;
    }
    for (int64_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)out[i];
        if (upper && c >= 'a' && c <= 'z') {
            out[i] = (char)(c - 32);
        }
        if (!upper && c >= 'A' && c <= 'Z') {
            out[i] = (char)(c + 32);
        }
    }
    return out;
}

char *strand_text_lower(const char *text) {
    return map_ascii(text, 0);
}

char *strand_text_upper(const char *text) {
    return map_ascii(text, 1);
}

char *strand_text_trim(const char *text) {
    text = cstr(text);
    while (*text == ' ' || *text == '\t' || *text == '\n' || *text == '\r') {
        text++;
    }
    int64_t n = (int64_t)strlen(text);
    while (n > 0) {
        char c = text[n - 1];
        if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
            break;
        }
        n--;
    }
    return text_new(text, n);
}

static char *replace_text(const char *text, const char *find, const char *repl, int all) {
    text = cstr(text);
    find = cstr(find);
    repl = cstr(repl);
    if (find[0] == 0) {
        return text_dup(text);
    }
    Buf b = {0};
    size_t m = strlen(find);
    size_t r = strlen(repl);
    const char *p = text;
    int replaced = 0;
    while (*p) {
        if ((all || !replaced) && strncmp(p, find, m) == 0) {
            if (!buf_add(&b, repl, r)) {
                buf_free(&b);
                return NULL;
            }
            p += m;
            replaced = 1;
        } else {
            if (!buf_ch(&b, *p)) {
                buf_free(&b);
                return NULL;
            }
            p++;
        }
    }
    return buf_finish(&b);
}

char *strand_text_replace(const char *text, const char *find, const char *repl) {
    return replace_text(text, find, repl, 0);
}

char *strand_text_replace_all(const char *text, const char *find, const char *repl) {
    return replace_text(text, find, repl, 1);
}

int64_t strand_replace_file(const char *path, const char *find, const char *repl) {
    int64_t n = 0;
    uint8_t *raw = strand_read_file(path, &n);
    if (!raw) {
        return -1;
    }
    Enc used = ENC_UTF8;
    char *text = decode_raw(raw, n, ENC_AUTO, &used);
    free(raw);
    if (!text) {
        return -1;
    }
    char *next = strand_text_replace_all(text, find, repl);
    strand_data_free(text);
    if (!next) {
        return -1;
    }
    int64_t wrote = strand_write_text_enc(path, next, used == ENC_UTF16LE ? "utf-16le" : used == ENC_UTF16BE ? "utf-16be" : used == ENC_CP1252 ? "windows-1252" : used == ENC_LATIN1 ? "latin-1" : used == ENC_ASCII ? "ascii" : "utf-8");
    strand_data_free(next);
    return wrote;
}

static void *one_col(const char *title, char **cells, int64_t n) {
    int headed = title && title[0];
    StrandCsv *csv = csv_blank(n + (headed ? 1 : 0), 1);
    if (!csv) {
        return NULL;
    }
    if (headed) {
        csv_store(csv, 0, 0, title);
    }
    for (int64_t i = 0; i < n; i++) {
        csv_store(csv, i + (headed ? 1 : 0), 0, cells[i]);
    }
    return csv;
}

void *strand_text_lines(const char *text) {
    text = cstr(text);
    char **cells = NULL;
    int64_t count = 0;
    int64_t cap = 0;
    const char *p = text;
    while (*p) {
        const char *start = p;
        while (*p && *p != '\n') {
            p++;
        }
        int64_t n = (int64_t)(p - start);
        if (n > 0 && start[n - 1] == '\r') {
            n--;
        }
        char *copy = text_new(start, n);
        if (!copy || (count + 1 > cap && !(cells = (char **)realloc(cells, (size_t)(cap = cap ? cap * 2 : 8) * sizeof(char *))))) {
            free(cells);
            strand_data_free(copy);
            return NULL;
        }
        cells[count++] = copy;
        if (*p == '\n') {
            p++;
        }
    }
    void *table = one_col("line", cells, count);
    for (int64_t i = 0; i < count; i++) {
        strand_data_free(cells[i]);
    }
    free(cells);
    return table;
}

void *strand_text_split(const char *text, const char *sep) {
    text = cstr(text);
    sep = cstr(sep);
    if (sep[0] == 0) {
        char *only = text_dup(text);
        void *table = one_col("part", &only, 1);
        strand_data_free(only);
        return table;
    }
    char **cells = NULL;
    int64_t count = 0;
    int64_t cap = 0;
    size_t m = strlen(sep);
    const char *p = text;
    while (1) {
        const char *found = strstr(p, sep);
        int64_t n = found ? (int64_t)(found - p) : (int64_t)strlen(p);
        char *copy = text_new(p, n);
        if (!copy) {
            break;
        }
        if (count + 1 > cap) {
            int64_t next = cap ? cap * 2 : 8;
            char **grown = (char **)realloc(cells, (size_t)next * sizeof(char *));
            if (!grown) {
                strand_data_free(copy);
                break;
            }
            cells = grown;
            cap = next;
        }
        cells[count++] = copy;
        if (!found) {
            void *table = one_col("part", cells, count);
            for (int64_t i = 0; i < count; i++) {
                strand_data_free(cells[i]);
            }
            free(cells);
            return table;
        }
        p = found + m;
    }
    for (int64_t i = 0; i < count; i++) {
        strand_data_free(cells[i]);
    }
    free(cells);
    return NULL;
}

char *strand_text_join(const void *table, const char *sep) {
    StrandCsv *csv = live(table);
    sep = cstr(sep);
    if (!csv) {
        return NULL;
    }
    Buf b = {0};
    for (int64_t r = 0; r < csv->rows; r++) {
        if (r > 0 && !buf_str(&b, sep)) {
            buf_free(&b);
            return NULL;
        }
        if (!buf_str(&b, cell_at(csv, r, 0))) {
            buf_free(&b);
            return NULL;
        }
    }
    return buf_finish(&b);
}

int64_t strand_bytes_find(const void *buf, const char *needle) {
    if (!buf) {
        return -1;
    }
    needle = cstr(needle);
    int64_t n = strand_data_len(buf);
    int64_t m = (int64_t)strlen(needle);
    if (m == 0) {
        return 0;
    }
    const char *s = (const char *)buf;
    for (int64_t i = 0; i + m <= n; i++) {
        if (memcmp(s + i, needle, (size_t)m) == 0) {
            return i;
        }
    }
    return -1;
}

void *strand_bytes_slice(const void *buf, int64_t start, int64_t n) {
    if (!buf) {
        return NULL;
    }
    int64_t len = strand_data_len(buf);
    if (start < 0) {
        start = 0;
    }
    if (n < 0 || start >= len) {
        return text_new("", 0);
    }
    if (n > len - start) {
        n = len - start;
    }
    return text_new((const char *)buf + start, n);
}

void *strand_bytes_replace(const void *buf, const char *find, const char *repl) {
    if (!buf) {
        return NULL;
    }
    find = cstr(find);
    repl = cstr(repl);
    int64_t n = strand_data_len(buf);
    int64_t m = (int64_t)strlen(find);
    int64_t r = (int64_t)strlen(repl);
    const char *s = (const char *)buf;
    if (m == 0) {
        return text_new(s, n);
    }
    Buf b = {0};
    int64_t i = 0;
    while (i < n) {
        if (i + m <= n && memcmp(s + i, find, (size_t)m) == 0) {
            if (!buf_add(&b, repl, (size_t)r)) {
                buf_free(&b);
                return NULL;
            }
            i += m;
        } else {
            if (!buf_ch(&b, s[i])) {
                buf_free(&b);
                return NULL;
            }
            i++;
        }
    }
    return buf_finish(&b);
}

static int field_write(Buf *b, const char *text, char sep) {
    int quote = 0;
    for (const char *p = cstr(text); *p; p++) {
        if (*p == sep || *p == '"' || *p == '\n' || *p == '\r') {
            quote = 1;
            break;
        }
    }
    if (!quote) {
        return buf_str(b, text);
    }
    if (!buf_ch(b, '"')) {
        return 0;
    }
    for (const char *p = cstr(text); *p; p++) {
        if (*p == '"' && !buf_ch(b, '"')) {
            return 0;
        }
        if (!buf_ch(b, *p)) {
            return 0;
        }
    }
    return buf_ch(b, '"');
}

static char *table_delim(const StrandCsv *csv, char sep) {
    Buf b = {0};
    for (int64_t r = 0; r < csv->rows; r++) {
        for (int64_t c = 0; c < csv->cols; c++) {
            if (c > 0 && !buf_ch(&b, sep)) {
                buf_free(&b);
                return NULL;
            }
            if (!field_write(&b, cell_at(csv, r, c), sep)) {
                buf_free(&b);
                return NULL;
            }
        }
        if (!buf_ch(&b, '\n')) {
            buf_free(&b);
            return NULL;
        }
    }
    return buf_finish(&b);
}

char *strand_csv_text(const void *table) {
    StrandCsv *csv = live(table);
    return csv ? table_delim(csv, ',') : NULL;
}

char *strand_tsv_text(const void *table) {
    StrandCsv *csv = live(table);
    return csv ? table_delim(csv, '\t') : NULL;
}

static int ini_shape(const StrandCsv *csv) {
    return csv && csv->cols == 3;
}

char *strand_ini_text(const void *table) {
    StrandCsv *csv = live(table);
    if (!ini_shape(csv)) {
        return NULL;
    }
    Buf b = {0};
    const char *section = NULL;
    int64_t start = 0;
    if (csv->rows > 0 && strcmp(cell_at(csv, 0, 0), "section") == 0 && strcmp(cell_at(csv, 0, 1), "key") == 0 && strcmp(cell_at(csv, 0, 2), "value") == 0) {
        start = 1;
    }
    for (int64_t r = start; r < csv->rows; r++) {
        const char *sec = cell_at(csv, r, 0);
        if (!section || strcmp(section, sec) != 0) {
            if (!buf_ch(&b, '[') || !buf_str(&b, sec) || !buf_str(&b, "]\n")) {
                buf_free(&b);
                return NULL;
            }
            section = sec;
        }
        if (!buf_str(&b, cell_at(csv, r, 1)) || !buf_ch(&b, '=') || !buf_str(&b, cell_at(csv, r, 2)) || !buf_ch(&b, '\n')) {
            buf_free(&b);
            return NULL;
        }
    }
    return buf_finish(&b);
}

static int json_escape(Buf *b, const char *text) {
    if (!buf_ch(b, '"')) {
        return 0;
    }
    for (const unsigned char *p = (const unsigned char *)cstr(text); *p; p++) {
        const char *rep = NULL;
        if (*p == '"') rep = "\\\"";
        else if (*p == '\\') rep = "\\\\";
        else if (*p == '\n') rep = "\\n";
        else if (*p == '\r') rep = "\\r";
        else if (*p == '\t') rep = "\\t";
        if (rep) {
            if (!buf_str(b, rep)) {
                return 0;
            }
        } else if (!buf_ch(b, (char)*p)) {
            return 0;
        }
    }
    return buf_ch(b, '"');
}

static int row0_is_header(const StrandCsv *csv) {
    if (!csv || csv->rows == 0 || csv->cols == 0) {
        return 0;
    }
    for (int64_t c = 0; c < csv->cols; c++) {
        const char *text = cell_at(csv, 0, c);
        if (text[0] == 0 || isfinite(strand_cell_number(text))) {
            return 0;
        }
        for (int64_t k = 0; k < c; k++) {
            if (strcmp(text, cell_at(csv, 0, k)) == 0) {
                return 0;
            }
        }
    }
    return 1;
}

char *strand_json_text(const void *table) {
    StrandCsv *csv = live(table);
    if (!csv) {
        return NULL;
    }
    Buf b = {0};
    if (!buf_ch(&b, '[')) {
        buf_free(&b);
        return NULL;
    }
    int objects = row0_is_header(csv);
    int64_t start = objects ? 1 : 0;
    for (int64_t r = start; r < csv->rows; r++) {
        if (r > start && !buf_ch(&b, ',')) {
            buf_free(&b);
            return NULL;
        }
        if (objects) {
            if (!buf_ch(&b, '{')) {
                buf_free(&b);
                return NULL;
            }
            for (int64_t c = 0; c < csv->cols; c++) {
                if (c > 0 && !buf_ch(&b, ',')) {
                    buf_free(&b);
                    return NULL;
                }
                if (!json_escape(&b, cell_at(csv, 0, c)) || !buf_ch(&b, ':') || !json_escape(&b, cell_at(csv, r, c))) {
                    buf_free(&b);
                    return NULL;
                }
            }
            if (!buf_ch(&b, '}')) {
                buf_free(&b);
                return NULL;
            }
        } else {
            if (!buf_ch(&b, '[')) {
                buf_free(&b);
                return NULL;
            }
            for (int64_t c = 0; c < csv->cols; c++) {
                if (c > 0 && !buf_ch(&b, ',')) {
                    buf_free(&b);
                    return NULL;
                }
                if (!json_escape(&b, cell_at(csv, r, c))) {
                    buf_free(&b);
                    return NULL;
                }
            }
            if (!buf_ch(&b, ']')) {
                buf_free(&b);
                return NULL;
            }
        }
    }
    if (!buf_ch(&b, ']')) {
        buf_free(&b);
        return NULL;
    }
    return buf_finish(&b);
}

static int64_t write_table_enc(const char *path, const void *table, const char *encoding, char *(*render)(const void *)) {
    char *text = render(table);
    if (!text) {
        return -1;
    }
    int64_t wrote = encoding ? strand_write_text_enc(path, text, encoding) : strand_write_text(path, text);
    strand_data_free(text);
    return wrote;
}

int64_t strand_write_csv(const char *path, const void *table) {
    return write_table_enc(path, table, NULL, strand_csv_text);
}

int64_t strand_write_csv_enc(const char *path, const void *table, const char *encoding) {
    return write_table_enc(path, table, encoding, strand_csv_text);
}

int64_t strand_write_tsv(const char *path, const void *table) {
    return write_table_enc(path, table, NULL, strand_tsv_text);
}

int64_t strand_write_tsv_enc(const char *path, const void *table, const char *encoding) {
    return write_table_enc(path, table, encoding, strand_tsv_text);
}

int64_t strand_write_ini(const char *path, const void *table) {
    return write_table_enc(path, table, NULL, strand_ini_text);
}

int64_t strand_write_ini_enc(const char *path, const void *table, const char *encoding) {
    return write_table_enc(path, table, encoding, strand_ini_text);
}

int64_t strand_write_json(const char *path, const void *table) {
    return write_table_enc(path, table, NULL, strand_json_text);
}

int64_t strand_write_json_enc(const char *path, const void *table, const char *encoding) {
    return write_table_enc(path, table, encoding, strand_json_text);
}

static void *open_sep(const char *path, const char *encoding, char sep) {
    char *text = strand_open_text_enc(path, encoding);
    if (!text) {
        return NULL;
    }
    void *table = strand_table_parse(text, strand_data_len(text), sep);
    strand_data_free(text);
    return table;
}

void *strand_open_csv(const char *path) {
    int64_t t0 = strand_clock_ns();
    void *table = open_sep(path, NULL, ',');
    strand_time_add("open", strand_clock_ns() - t0);
    return table;
}

void *strand_open_csv_enc(const char *path, const char *encoding) {
    return open_sep(path, encoding, ',');
}

void *strand_open_tsv(const char *path) {
    return open_sep(path, NULL, '\t');
}

void *strand_open_tsv_enc(const char *path, const char *encoding) {
    return open_sep(path, encoding, '\t');
}

static char *trim_copy(const char *s, int64_t n) {
    while (n > 0 && (*s == ' ' || *s == '\t')) {
        s++;
        n--;
    }
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r')) {
        n--;
    }
    return text_new(s, n);
}

static void *ini_table(const char *text) {
    if (!text) {
        return NULL;
    }
    char **secs = NULL;
    char **keys = NULL;
    char **vals = NULL;
    int64_t count = 0;
    int64_t cap = 0;
    char *section = text_dup("");
    char *p = text;
    int failed = 0;
    while (!failed && *p) {
        char *line = p;
        while (*p && *p != '\n') {
            p++;
        }
        int64_t n = (int64_t)(p - line);
        if (*p == '\n') {
            p++;
        }
        char *item = trim_copy(line, n);
        if (!item) {
            failed = 1;
            break;
        }
        if (item[0] == 0 || item[0] == ';' || item[0] == '#') {
            strand_data_free(item);
            continue;
        }
        if (item[0] == '[') {
            char *end = strchr(item, ']');
            strand_data_free(section);
            section = end ? text_new(item + 1, (int64_t)(end - (item + 1))) : text_dup(item + 1);
            strand_data_free(item);
            if (!section) {
                failed = 1;
            }
            continue;
        }
        char *eq = strchr(item, '=');
        char *key = NULL;
        char *val = NULL;
        if (!eq) {
            key = text_dup(item);
            val = text_dup("");
        } else {
            key = trim_copy(item, (int64_t)(eq - item));
            val = trim_copy(eq + 1, (int64_t)strlen(eq + 1));
        }
        strand_data_free(item);
        if (count + 1 > cap) {
            int64_t next = cap ? cap * 2 : 8;
            secs = (char **)realloc(secs, (size_t)next * sizeof(char *));
            keys = (char **)realloc(keys, (size_t)next * sizeof(char *));
            vals = (char **)realloc(vals, (size_t)next * sizeof(char *));
            cap = next;
        }
        if (!secs || !keys || !vals || !key || !val || !section) {
            failed = 1;
            strand_data_free(key);
            strand_data_free(val);
            break;
        }
        secs[count] = text_dup(section);
        keys[count] = key;
        vals[count] = val;
        if (!secs[count]) {
            failed = 1;
            break;
        }
        count++;
    }
    strand_data_free(section);
    StrandCsv *csv = failed ? NULL : csv_blank(count + 1, 3);
    if (csv) {
        csv_store(csv, 0, 0, "section");
        csv_store(csv, 0, 1, "key");
        csv_store(csv, 0, 2, "value");
    }
    for (int64_t i = 0; i < count; i++) {
        if (csv) {
            csv_store(csv, i + 1, 0, secs[i]);
            csv_store(csv, i + 1, 1, keys[i]);
            csv_store(csv, i + 1, 2, vals[i]);
        }
        strand_data_free(secs[i]);
        strand_data_free(keys[i]);
        strand_data_free(vals[i]);
    }
    free(secs);
    free(keys);
    free(vals);
    return csv;
}

void *strand_open_ini_enc(const char *path, const char *encoding) {
    char *text = strand_open_text_enc(path, encoding);
    if (!text) {
        return NULL;
    }
    void *table = ini_table(text);
    strand_data_free(text);
    return table;
}

void *strand_open_ini(const char *path) {
    return strand_open_ini_enc(path, NULL);
}

typedef struct {
    const char *s;
    int64_t n;
    int64_t i;
} Js;

static void js_skip(Js *j) {
    while (j->i < j->n) {
        char c = j->s[j->i];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            j->i++;
        } else {
            break;
        }
    }
}

static char *js_raw(Js *j) {
    if (j->i >= j->n || (j->s[j->i] != '{' && j->s[j->i] != '[')) {
        return NULL;
    }
    int64_t start = j->i;
    int depth = 0;
    int in_str = 0;
    while (j->i < j->n) {
        char c = j->s[j->i++];
        if (in_str) {
            if (c == '\\' && j->i < j->n) {
                j->i++;
            } else if (c == '"') {
                in_str = 0;
            }
            continue;
        }
        if (c == '"') {
            in_str = 1;
        } else if (c == '{' || c == '[') {
            depth++;
        } else if (c == '}' || c == ']') {
            depth--;
            if (depth == 0) {
                return text_new(j->s + start, j->i - start);
            }
        }
    }
    return NULL;
}

static char *js_string(Js *j) {
    if (j->i >= j->n || j->s[j->i] != '"') {
        return NULL;
    }
    j->i++;
    Buf b = {0};
    while (j->i < j->n) {
        char c = j->s[j->i++];
        if (c == '"') {
            return buf_finish(&b);
        }
        if (c == '\\' && j->i < j->n) {
            char e = j->s[j->i++];
            if (e == 'n') c = '\n';
            else if (e == 'r') c = '\r';
            else if (e == 't') c = '\t';
            else if (e == 'u' && j->i + 4 <= j->n) {
                uint32_t cp = 0;
                for (int k = 0; k < 4; k++) {
                    char h = j->s[j->i++];
                    cp <<= 4;
                    if (h >= '0' && h <= '9') cp += (uint32_t)(h - '0');
                    else if (h >= 'a' && h <= 'f') cp += (uint32_t)(h - 'a' + 10);
                    else if (h >= 'A' && h <= 'F') cp += (uint32_t)(h - 'A' + 10);
                    else return NULL;
                }
                if (!utf8_put(&b, cp)) {
                    buf_free(&b);
                    return NULL;
                }
                continue;
            } else {
                c = e;
            }
        }
        if (!buf_ch(&b, c)) {
            buf_free(&b);
            return NULL;
        }
    }
    buf_free(&b);
    return NULL;
}

static char *js_literal(Js *j) {
    int64_t start = j->i;
    while (j->i < j->n) {
        char c = j->s[j->i];
        if (c == ',' || c == ']' || c == '}' || c == ' ' || c == '\n' || c == '\r' || c == '\t') {
            break;
        }
        j->i++;
    }
    if (j->i == start) {
        return NULL;
    }
    return text_new(j->s + start, j->i - start);
}

static char *js_value(Js *j, int *nested) {
    js_skip(j);
    if (j->i >= j->n) {
        return NULL;
    }
    char c = j->s[j->i];
    if (c == '{') {
        *nested = 1;
        return js_raw(j);
    }
    if (c == '[') {
        *nested = 1;
        return js_raw(j);
    }
    *nested = 0;
    if (c == '"') {
        return js_string(j);
    }
    return js_literal(j);
}

static void *json_array(const char *text, int64_t n) {
    if (!text) {
        return NULL;
    }
    Js j = {text, n, 0};
    js_skip(&j);
    if (j.i >= j.n || j.s[j.i] != '[') {
        return NULL;
    }
    j.i++;
    int mode = 0;
    char **keys = NULL;
    int64_t key_count = 0;
    int64_t key_cap = 0;
    char ***rows = NULL;
    int64_t row_count = 0;
    int64_t row_cap = 0;
    int failed = 0;
    js_skip(&j);
    if (j.i < j.n && j.s[j.i] == ']') {
        return csv_blank(0, 0);
    }
    while (!failed && j.i < j.n && j.s[j.i] != ']') {
        js_skip(&j);
        if (j.s[j.i] == '{') {
            if (mode == 0) {
                mode = 1;
            }
            if (mode != 1) {
                failed = 1;
                break;
            }
            j.i++;
            char **vals = (char **)calloc((size_t)(key_cap > 0 ? key_cap : 1), sizeof(char *));
            int64_t local_keys = key_count;
            while (!failed) {
                js_skip(&j);
                if (j.i < j.n && j.s[j.i] == '}') {
                    j.i++;
                    break;
                }
                char *key = js_string(&j);
                js_skip(&j);
                if (!key || j.i >= j.n || j.s[j.i] != ':') {
                    strand_data_free(key);
                    failed = 1;
                    break;
                }
                j.i++;
                int nested = 0;
                char *val = js_value(&j, &nested);
                if (!val) {
                    strand_data_free(key);
                    failed = 1;
                    break;
                }
                int64_t slot = -1;
                for (int64_t k = 0; k < local_keys; k++) {
                    if (strcmp(keys[k], key) == 0) {
                        slot = k;
                        break;
                    }
                }
                if (slot < 0) {
                    if (local_keys + 1 > key_cap) {
                        int64_t next = key_cap ? key_cap * 2 : 4;
                        keys = (char **)realloc(keys, (size_t)next * sizeof(char *));
                        vals = (char **)realloc(vals, (size_t)next * sizeof(char *));
                        if (!keys || !vals) {
                            failed = 1;
                            break;
                        }
                        for (int64_t k = key_cap; k < next; k++) {
                            vals[k] = NULL;
                        }
                        key_cap = next;
                    }
                    keys[local_keys] = key;
                    slot = local_keys++;
                } else {
                    strand_data_free(key);
                }
                vals[slot] = val;
                js_skip(&j);
                if (j.i < j.n && j.s[j.i] == ',') {
                    j.i++;
                }
            }
            key_count = local_keys;
            if (row_count + 1 > row_cap) {
                int64_t next = row_cap ? row_cap * 2 : 4;
                rows = (char ***)realloc(rows, (size_t)next * sizeof(char **));
                row_cap = next;
            }
            if (!rows) {
                failed = 1;
            } else {
                rows[row_count++] = vals;
            }
        } else if (j.s[j.i] == '[') {
            if (mode == 0) {
                mode = 2;
            }
            if (mode != 2) {
                failed = 1;
                break;
            }
            j.i++;
            char **vals = NULL;
            int64_t vn = 0;
            int64_t vc = 0;
            while (!failed) {
                js_skip(&j);
                if (j.i < j.n && j.s[j.i] == ']') {
                    j.i++;
                    break;
                }
                int nested = 0;
                char *val = js_value(&j, &nested);
                if (!val) {
                    failed = 1;
                    break;
                }
                if (vn + 1 > vc) {
                    vc = vc ? vc * 2 : 4;
                    vals = (char **)realloc(vals, (size_t)vc * sizeof(char *));
                }
                vals[vn++] = val;
                js_skip(&j);
                if (j.i < j.n && j.s[j.i] == ',') {
                    j.i++;
                }
            }
            if (vn > key_count) {
                key_count = vn;
            }
            if (row_count + 1 > row_cap) {
                row_cap = row_cap ? row_cap * 2 : 4;
                rows = (char ***)realloc(rows, (size_t)row_cap * sizeof(char **));
            }
            if (!rows) {
                failed = 1;
            } else {
                char **wide = (char **)calloc((size_t)(key_count > 0 ? key_count : 1), sizeof(char *));
                for (int64_t c = 0; c < vn; c++) {
                    wide[c] = vals[c];
                }
                free(vals);
                rows[row_count++] = wide;
            }
        } else {
            if (mode == 0) {
                mode = 3;
            }
            if (mode != 3) {
                failed = 1;
                break;
            }
            int nested = 0;
            char *val = js_value(&j, &nested);
            if (!val) {
                failed = 1;
                break;
            }
            if (row_count + 1 > row_cap) {
                row_cap = row_cap ? row_cap * 2 : 4;
                rows = (char ***)realloc(rows, (size_t)row_cap * sizeof(char **));
            }
            char **one = (char **)calloc(1, sizeof(char *));
            one[0] = val;
            rows[row_count++] = one;
            key_count = 1;
        }
        js_skip(&j);
        if (j.i < j.n && j.s[j.i] == ',') {
            j.i++;
            js_skip(&j);
        }
    }
    if (failed || j.i >= j.n || j.s[j.i] != ']') {
        failed = 1;
    }
    int64_t out_rows = mode == 1 ? row_count + 1 : row_count;
    int64_t out_cols = mode == 3 ? 1 : key_count;
    StrandCsv *csv = failed ? NULL : csv_blank(out_rows, out_cols > 0 ? out_cols : 0);
    if (csv && mode == 1) {
        for (int64_t c = 0; c < key_count; c++) {
            csv_store(csv, 0, c, keys[c]);
        }
        for (int64_t r = 0; r < row_count; r++) {
            for (int64_t c = 0; c < key_count; c++) {
                csv_store(csv, r + 1, c, rows[r] && rows[r][c] ? rows[r][c] : "");
            }
        }
    } else if (csv) {
        for (int64_t r = 0; r < row_count; r++) {
            for (int64_t c = 0; c < out_cols; c++) {
                csv_store(csv, r, c, rows[r] && rows[r][c] ? rows[r][c] : "");
            }
        }
    }
    for (int64_t c = 0; c < key_count; c++) {
        strand_data_free(keys ? keys[c] : NULL);
    }
    free(keys);
    for (int64_t r = 0; r < row_count; r++) {
        if (!rows[r]) {
            continue;
        }
        for (int64_t c = 0; c < key_count; c++) {
            strand_data_free(rows[r][c]);
        }
        free(rows[r]);
    }
    free(rows);
    return csv;
}

void *strand_open_json_enc(const char *path, const char *encoding) {
    char *text = strand_open_text_enc(path, encoding);
    if (!text) {
        return NULL;
    }
    void *table = json_array(text, strand_data_len(text));
    strand_data_free(text);
    return table;
}

void *strand_open_json(const char *path) {
    return strand_open_json_enc(path, NULL);
}

static void *json_wrapped(const char *text, int lines) {
    Buf b = {0};
    if (!buf_ch(&b, '[')) {
        buf_free(&b);
        return NULL;
    }
    if (lines) {
        int first = 1;
        const char *p = text;
        while (*p) {
            while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
                p++;
            }
            if (!*p) {
                break;
            }
            const char *end = p;
            while (*end && *end != '\n' && *end != '\r') {
                end++;
            }
            if (!first && !buf_ch(&b, ',')) {
                buf_free(&b);
                return NULL;
            }
            first = 0;
            if (!buf_add(&b, p, (size_t)(end - p))) {
                buf_free(&b);
                return NULL;
            }
            p = end;
        }
    } else if (!buf_str(&b, text)) {
        buf_free(&b);
        return NULL;
    }
    if (!buf_ch(&b, ']')) {
        buf_free(&b);
        return NULL;
    }
    char *wrapped = buf_finish(&b);
    if (!wrapped) {
        return NULL;
    }
    void *table = json_array(wrapped, strand_data_len(wrapped));
    strand_data_free(wrapped);
    return table;
}

static void *table_json(const char *text) {
    const char *s = text ? text : "";
    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') {
        s++;
    }
    if (*s == '[') {
        return json_array(s, (int64_t)strlen(s));
    }
    if (*s != '{') {
        return NULL;
    }
    const char *nl = strchr(s, '\n');
    int lines = 0;
    if (nl) {
        const char *q = nl + 1;
        while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') {
            q++;
        }
        lines = *q == '{';
    }
    return json_wrapped(s, lines);
}

static int tag_at(const char *s, const char *end, const char *name, int open_only) {
    size_t n;
    char c;
    if (s >= end || *s != '<') {
        return 0;
    }
    s++;
    if (s < end && *s == '/') {
        if (open_only) {
            return 0;
        }
        s++;
    }
    n = strlen(name);
    if ((size_t)(end - s) <= n) {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        if (tolower((unsigned char)s[i]) != name[i]) {
            return 0;
        }
    }
    c = s[n];
    return c == '>' || c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '/';
}

static const char *find_open(const char *s, const char *end, const char *name) {
    for (; s < end; s++) {
        if (tag_at(s, end, name, 1)) {
            return s;
        }
    }
    return NULL;
}

static int entity_ch(const char **pp, const char *end, char *out) {
    const char *s = *pp;
    int hex = 0;
    unsigned value = 0;
    if (s >= end || *s != '&') {
        return 0;
    }
    if ((size_t)(end - s) >= 5 && strncmp(s, "&amp;", 5) == 0) { *out = '&'; *pp = s + 5; return 1; }
    if ((size_t)(end - s) >= 4 && strncmp(s, "&lt;", 4) == 0) { *out = '<'; *pp = s + 4; return 1; }
    if ((size_t)(end - s) >= 4 && strncmp(s, "&gt;", 4) == 0) { *out = '>'; *pp = s + 4; return 1; }
    if ((size_t)(end - s) >= 6 && strncmp(s, "&quot;", 6) == 0) { *out = '"'; *pp = s + 6; return 1; }
    if ((size_t)(end - s) >= 6 && strncmp(s, "&nbsp;", 6) == 0) { *out = ' '; *pp = s + 6; return 1; }
    if ((size_t)(end - s) >= 5 && strncmp(s, "&#39;", 5) == 0) { *out = '\''; *pp = s + 5; return 1; }
    if (s + 3 >= end || s[1] != '#') {
        return 0;
    }
    s += 2;
    if (s < end && (*s == 'x' || *s == 'X')) {
        hex = 1;
        s++;
    }
    if (s >= end || *s == ';') {
        return 0;
    }
    while (s < end && *s != ';') {
        unsigned digit;
        if (*s >= '0' && *s <= '9') digit = (unsigned)(*s - '0');
        else if (hex && *s >= 'a' && *s <= 'f') digit = (unsigned)(*s - 'a' + 10);
        else if (hex && *s >= 'A' && *s <= 'F') digit = (unsigned)(*s - 'A' + 10);
        else return 0;
        value = hex ? (value << 4) + digit : value * 10 + digit;
        if (value > 0x7F) return 0;
        s++;
    }
    if (s >= end || *s != ';') {
        return 0;
    }
    *out = (char)value;
    *pp = s + 1;
    return 1;
}

static char *html_plain(const char *start, const char *end) {
    Buf b = {0};
    int space = 1;
    const char *p = start;
    while (p < end) {
        char ch;
        if (*p == '<') {
            const char *gt = memchr(p, '>', (size_t)(end - p));
            if (!gt) {
                break;
            }
            p = gt + 1;
            continue;
        }
        if (!entity_ch(&p, end, &ch)) {
            ch = *p++;
        }
        if (ch == '\n' || ch == '\r' || ch == '\t' || ch == ' ') {
            if (!space && !buf_ch(&b, ' ')) {
                buf_free(&b);
                return NULL;
            }
            space = 1;
            continue;
        }
        space = 0;
        if (!buf_ch(&b, ch)) {
            buf_free(&b);
            return NULL;
        }
    }
    if (b.len > 0 && b.data[b.len - 1] == ' ') {
        b.len--;
        b.data[b.len] = 0;
    }
    char *out = text_new(b.data ? b.data : "", (int64_t)b.len);
    buf_free(&b);
    return out;
}

void *strand_table_html(const char *text) {
    const char *table;
    const char *end;
    const char *close;
    const char *p;
    char ***rows = NULL;
    int64_t *widths = NULL;
    int64_t nrows = 0;
    int64_t rcap = 0;
    int64_t ncols = 0;
    int failed = 0;
    text = cstr(text);
    end = text + strlen(text);
    table = find_open(text, end, "table");
    if (!table) {
        return NULL;
    }
    close = end;
    for (p = table + 1; p < end; p++) {
        if (p[0] == '<' && p + 1 < end && p[1] == '/' && tag_at(p, end, "table", 0)) {
            close = p;
            break;
        }
    }
    p = table;
    while (!failed && p < close) {
        const char *tr = find_open(p, close, "tr");
        const char *tr_end;
        const char *cell_stop;
        char **cells = NULL;
        int64_t cn = 0;
        int64_t cc = 0;
        const char *c;
        if (!tr) {
            break;
        }
        tr_end = find_open(tr + 1, close, "tr");
        cell_stop = tr_end ? tr_end : close;
        for (const char *s = tr + 1; s < cell_stop; s++) {
            if (s[0] == '<' && s + 1 < cell_stop && s[1] == '/' && tag_at(s, cell_stop, "tr", 0)) {
                cell_stop = s;
                break;
            }
        }
        c = tr;
        while (c < cell_stop) {
            const char *td = NULL;
            const char *gt;
            const char *next;
            char *plain;
            for (const char *s = c; s < cell_stop; s++) {
                if (tag_at(s, cell_stop, "td", 1) || tag_at(s, cell_stop, "th", 1)) {
                    td = s;
                    break;
                }
            }
            if (!td) {
                break;
            }
            gt = memchr(td, '>', (size_t)(cell_stop - td));
            if (!gt || gt >= cell_stop) {
                break;
            }
            next = cell_stop;
            for (const char *s = gt + 1; s < cell_stop; s++) {
                if (tag_at(s, cell_stop, "td", 1) || tag_at(s, cell_stop, "th", 1)) {
                    next = s;
                    break;
                }
            }
            plain = html_plain(gt + 1, next);
            if (!plain || (cn + 1 > cc && !(cells = (char **)realloc(cells, (size_t)(cc = cc ? cc * 2 : 4) * sizeof(char *))))) {
                strand_data_free(plain);
                failed = 1;
                break;
            }
            cells[cn++] = plain;
            c = next;
        }
        if (failed) {
            for (int64_t i = 0; i < cn; i++) strand_data_free(cells[i]);
            free(cells);
            break;
        }
        if (cn > ncols) {
            ncols = cn;
        }
        if (nrows + 1 > rcap) {
            int64_t next_cap = rcap ? rcap * 2 : 4;
            rows = (char ***)realloc(rows, (size_t)next_cap * sizeof(char **));
            widths = (int64_t *)realloc(widths, (size_t)next_cap * sizeof(int64_t));
            rcap = next_cap;
        }
        if (!rows || !widths) {
            failed = 1;
            break;
        }
        rows[nrows] = cells;
        widths[nrows] = cn;
        nrows++;
        p = cell_stop;
    }
    StrandCsv *csv = failed ? NULL : csv_blank(nrows, ncols);
    for (int64_t r = 0; r < nrows; r++) {
        for (int64_t c = 0; c < widths[r]; c++) {
            if (csv) {
                csv_store(csv, r, c, rows[r][c]);
            }
            strand_data_free(rows[r][c]);
        }
        free(rows[r]);
    }
    free(rows);
    free(widths);
    return csv;
}

static void kind_copy(char *dst, const char *kind) {
    size_t i = 0;
    for (; kind[i] && i < 14; i++) {
        dst[i] = (char)tolower((unsigned char)kind[i]);
    }
    dst[i] = 0;
}

void *strand_table_from(const char *text, const char *kind) {
    char mode[16];
    int chosen = kind && kind[0];
    text = cstr(text);
    if ((unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) {
        text += 3;
    }
    while (*text == ' ' || *text == '\t' || *text == '\n' || *text == '\r') {
        text++;
    }
    if (chosen) {
        kind_copy(mode, kind);
        if (!strcmp(mode, "tab")) strcpy(mode, "tsv");
        else if (!strcmp(mode, "htm") || !strcmp(mode, "xhtml")) strcpy(mode, "html");
        else if (!strcmp(mode, "jsonl") || !strcmp(mode, "ndjson")) strcpy(mode, "json");
        else if (!strcmp(mode, "text")) strcpy(mode, "lines");
    } else if (*text == '<') {
        strcpy(mode, "html");
    } else if (*text == '{' || *text == '[') {
        const char *q = text + 1;
        while (*q == ' ' || *q == '\t' || *q == '\n' || *q == '\r') q++;
        int json = *text == '{' || *q == '{' || *q == '"' || *q == '[' || *q == ']' || *q == '-' || (*q >= '0' && *q <= '9') || *q == 't' || *q == 'f' || *q == 'n';
        strcpy(mode, json ? "json" : "ini");
    } else {
        const char *nl = text;
        int tab = 0, comma = 0, eq = 0;
        while (*nl && *nl != '\n' && *nl != '\r') nl++;
        for (const char *p = text; p < nl; p++) {
            if (*p == '\t') tab = 1;
            else if (*p == ',') comma = 1;
            else if (*p == '=') eq = 1;
        }
        strcpy(mode, tab ? "tsv" : comma ? "csv" : eq ? "ini" : "lines");
    }
    if (!strcmp(mode, "csv")) return strand_table_parse(text, (int64_t)strlen(text), ',');
    if (!strcmp(mode, "tsv")) return strand_table_parse(text, (int64_t)strlen(text), '\t');
    if (!strcmp(mode, "json")) return table_json(text);
    if (!strcmp(mode, "ini")) return ini_table(text);
    if (!strcmp(mode, "html")) {
        void *table = strand_table_html(text);
        if (table || chosen) return table;
    }
    return strand_text_lines(text);
}

void strand_csv_set(void *table, int64_t row, int64_t col, const char *text) {
    StrandCsv *csv = live(table);
    if (!csv || row < 0 || col < 0 || row >= csv->rows || col >= csv->cols) {
        return;
    }
    csv_store(csv, row, col, text ? text : "");
}

void strand_csv_set_num(void *table, int64_t row, int64_t col, double value) {
    char tmp[64];
    format_num(tmp, sizeof(tmp), value);
    strand_csv_set(table, row, col, tmp);
}

static void copy_cell(StrandCsv *csv, double *nums, int64_t *offs, int64_t cols, int64_t dst, int64_t src_row, int64_t src_col) {
    int64_t src = src_row * csv->cols + src_col;
    nums[dst] = csv->nums[src];
    offs[dst] = csv->offs[src];
}

void strand_csv_add_row(void *table) {
    StrandCsv *csv = live(table);
    if (!csv) {
        return;
    }
    int64_t cols = csv->cols == 0 ? 1 : csv->cols;
    int64_t rows = csv->rows + 1;
    double *nums = NULL;
    int64_t *offs = NULL;
    if (!grid_alloc(rows, cols, &nums, &offs)) {
        return;
    }
    for (int64_t r = 0; r < csv->rows; r++) {
        for (int64_t c = 0; c < csv->cols; c++) {
            copy_cell(csv, nums, offs, cols, r * cols + c, r, c);
        }
    }
    grid_swap(csv, nums, offs, rows, cols);
}

void strand_csv_add_col(void *table) {
    StrandCsv *csv = live(table);
    if (!csv) {
        return;
    }
    int64_t rows = csv->rows == 0 && csv->cols == 0 ? 1 : csv->rows;
    int64_t cols = csv->cols + 1;
    double *nums = NULL;
    int64_t *offs = NULL;
    if (!grid_alloc(rows, cols, &nums, &offs)) {
        return;
    }
    for (int64_t r = 0; r < csv->rows; r++) {
        for (int64_t c = 0; c < csv->cols; c++) {
            copy_cell(csv, nums, offs, cols, r * cols + c, r, c);
        }
    }
    grid_swap(csv, nums, offs, rows, cols);
}

void strand_csv_drop_row(void *table, int64_t row) {
    StrandCsv *csv = live(table);
    if (!csv || row < 0 || row >= csv->rows) {
        return;
    }
    int64_t rows = csv->rows - 1;
    double *nums = NULL;
    int64_t *offs = NULL;
    if (!grid_alloc(rows, csv->cols, &nums, &offs)) {
        return;
    }
    int64_t dst = 0;
    for (int64_t r = 0; r < csv->rows; r++) {
        if (r == row) {
            continue;
        }
        for (int64_t c = 0; c < csv->cols; c++) {
            copy_cell(csv, nums, offs, csv->cols, dst * csv->cols + c, r, c);
        }
        dst++;
    }
    grid_swap(csv, nums, offs, rows, csv->cols);
}

void strand_csv_drop_col(void *table, int64_t col) {
    StrandCsv *csv = live(table);
    if (!csv || col < 0 || col >= csv->cols) {
        return;
    }
    int64_t cols = csv->cols - 1;
    double *nums = NULL;
    int64_t *offs = NULL;
    if (!grid_alloc(csv->rows, cols, &nums, &offs)) {
        return;
    }
    for (int64_t r = 0; r < csv->rows; r++) {
        int64_t dst = 0;
        for (int64_t c = 0; c < csv->cols; c++) {
            if (c == col) {
                continue;
            }
            copy_cell(csv, nums, offs, cols, r * cols + dst, r, c);
            dst++;
        }
    }
    grid_swap(csv, nums, offs, csv->rows, cols);
}

void strand_csv_clear(void *table) {
    StrandCsv *csv = live(table);
    if (!csv) {
        return;
    }
    free(csv->nums);
    free(csv->offs);
    free(csv->blob);
    csv->nums = (double *)calloc(1, sizeof(double));
    csv->offs = (int64_t *)calloc(1, sizeof(int64_t));
    csv->blob = (char *)malloc(1);
    if (csv->blob) {
        csv->blob[0] = 0;
    }
    csv->blob_len = 1;
    csv->blob_cap = 1;
    csv->rows = 0;
    csv->cols = 0;
}

static void *rows_table(const StrandCsv *src, const int64_t *which, int64_t n, int64_t cols) {
    StrandCsv *dst = csv_blank(n, cols);
    if (!dst) {
        return NULL;
    }
    for (int64_t r = 0; r < n; r++) {
        for (int64_t c = 0; c < cols; c++) {
            int64_t src_col = c < src->cols ? c : -1;
            const char *text = src_col < 0 ? "" : cell_at(src, which[r], src_col);
            csv_store(dst, r, c, text);
        }
    }
    return dst;
}

static int key_cmp(const StrandCsv *csv, int64_t a, int64_t b, int64_t col, int numeric) {
    if (numeric) {
        double x = csv->nums[a * csv->cols + col];
        double y = csv->nums[b * csv->cols + col];
        int xf = isfinite(x);
        int yf = isfinite(y);
        if (xf && yf) {
            if (x < y) return -1;
            if (x > y) return 1;
            return 0;
        }
        if (xf != yf) return xf ? -1 : 1;
        return 0;
    }
    return strcmp(cell_at(csv, a, col), cell_at(csv, b, col));
}

static int row_less(const StrandCsv *csv, int64_t a, int64_t b, int64_t col, int64_t col2, int numeric) {
    int cmp = key_cmp(csv, a, b, col, numeric);
    if (cmp == 0 && col2 >= 0 && col2 < csv->cols) {
        cmp = key_cmp(csv, a, b, col2, numeric);
    }
    if (cmp < 0) return 1;
    if (cmp > 0) return 0;
    return a < b;
}

static void merge_rows(const StrandCsv *csv, int64_t *order, int64_t *tmp, int64_t lo, int64_t mid, int64_t hi, int64_t col, int64_t col2, int numeric) {
    int64_t i = lo;
    int64_t j = mid;
    int64_t k = lo;
    while (i < mid && j < hi) {
        if (row_less(csv, order[j], order[i], col, col2, numeric)) {
            tmp[k++] = order[j++];
        } else {
            tmp[k++] = order[i++];
        }
    }
    while (i < mid) tmp[k++] = order[i++];
    while (j < hi) tmp[k++] = order[j++];
    for (int64_t p = lo; p < hi; p++) {
        order[p] = tmp[p];
    }
}

static void *sorted_copy(const void *table, int64_t col, int64_t col2, int numeric) {
    StrandCsv *csv = live(table);
    if (!csv || col < 0 || col >= csv->cols) {
        return NULL;
    }
    int64_t n = csv->rows;
    int64_t *order = (int64_t *)malloc((size_t)(n > 0 ? n : 1) * sizeof(int64_t));
    int64_t *tmp = (int64_t *)malloc((size_t)(n > 0 ? n : 1) * sizeof(int64_t));
    if (!order || !tmp) {
        free(order);
        free(tmp);
        return NULL;
    }
    int64_t start = row0_is_header(csv) ? 1 : 0;
    for (int64_t i = 0; i < n; i++) {
        order[i] = i;
    }
    for (int64_t width = 1; width < n - start; width *= 2) {
        for (int64_t lo = start; lo < n; lo += width * 2) {
            int64_t mid = lo + width;
            int64_t hi = mid + width;
            if (mid > n) mid = n;
            if (hi > n) hi = n;
            merge_rows(csv, order, tmp, lo, mid, hi, col, col2, numeric);
        }
    }
    void *out = rows_table(csv, order, n, csv->cols);
    free(order);
    free(tmp);
    return out;
}

void *strand_csv_sort(const void *table, int64_t col) {
    return sorted_copy(table, col, -1, 0);
}

void *strand_csv_sort_num(const void *table, int64_t col) {
    return sorted_copy(table, col, -1, 1);
}

void *strand_csv_sort_by(const void *table, int64_t col, int64_t col2, int numeric) {
    return sorted_copy(table, col, col2, numeric);
}

void *strand_csv_unique(const void *table, int64_t col) {
    StrandCsv *csv = live(table);
    if (!csv || col < 0 || col >= csv->cols) {
        return NULL;
    }
    int64_t *which = (int64_t *)malloc((size_t)(csv->rows > 0 ? csv->rows : 1) * sizeof(int64_t));
    if (!which) {
        return NULL;
    }
    int64_t start = row0_is_header(csv) ? 1 : 0;
    int64_t n = 0;
    if (start == 1) {
        which[n++] = 0;
    }
    for (int64_t r = start; r < csv->rows; r++) {
        int seen = 0;
        for (int64_t k = start; k < n; k++) {
            if (strcmp(cell_at(csv, which[k], col), cell_at(csv, r, col)) == 0) {
                seen = 1;
                break;
            }
        }
        if (!seen) {
            which[n++] = r;
        }
    }
    void *out = rows_table(csv, which, n, csv->cols);
    free(which);
    return out;
}

static void *filter_rows(const StrandCsv *csv, int kind, int64_t col, const char *text, const char *op, double lo, double hi);

void *strand_csv_select_eq(const void *table, int64_t col, const char *text) {
    StrandCsv *csv = live(table);
    text = cstr(text);
    if (!csv || col < 0 || col >= csv->cols) {
        return NULL;
    }
    return filter_rows(csv, 0, col, text, NULL, 0, 0);
}

static int num_op(const char *op, double left, double right) {
    if (!isfinite(left) || !isfinite(right) || !op) {
        return 0;
    }
    if (strcmp(op, "=") == 0 || strcmp(op, "==") == 0) return left == right;
    if (strcmp(op, "<") == 0) return left < right;
    if (strcmp(op, ">") == 0) return left > right;
    if (strcmp(op, "<=") == 0) return left <= right;
    if (strcmp(op, ">=") == 0) return left >= right;
    return 0;
}

void *strand_csv_select_num(const void *table, int64_t col, const char *op, double value) {
    StrandCsv *csv = live(table);
    if (!csv || col < 0 || col >= csv->cols) {
        return NULL;
    }
    return filter_rows(csv, 2, col, NULL, op, value, 0);
}

void *strand_csv_append(const void *table, const void *other) {
    StrandCsv *a = live(table);
    StrandCsv *b = live(other);
    if (!a || !b) {
        return NULL;
    }
    int64_t cols = a->cols > b->cols ? a->cols : b->cols;
    int64_t n = a->rows + b->rows;
    int64_t *which = (int64_t *)malloc((size_t)(n > 0 ? n : 1) * sizeof(int64_t));
    if (!which) {
        return NULL;
    }
    StrandCsv *dst = csv_blank(n, cols);
    if (!dst) {
        free(which);
        return NULL;
    }
    for (int64_t r = 0; r < a->rows; r++) {
        for (int64_t c = 0; c < cols; c++) {
            csv_store(dst, r, c, c < a->cols ? cell_at(a, r, c) : "");
        }
    }
    for (int64_t r = 0; r < b->rows; r++) {
        for (int64_t c = 0; c < cols; c++) {
            csv_store(dst, a->rows + r, c, c < b->cols ? cell_at(b, r, c) : "");
        }
    }
    free(which);
    return dst;
}

void *strand_csv_hstack(const void *table, const void *other) {
    StrandCsv *a = live(table);
    StrandCsv *b = live(other);
    if (!a || !b || a->rows != b->rows) {
        return NULL;
    }
    int64_t cols = a->cols + b->cols;
    StrandCsv *dst = csv_blank(a->rows, cols);
    if (!dst) {
        return NULL;
    }
    for (int64_t r = 0; r < a->rows; r++) {
        for (int64_t c = 0; c < a->cols; c++) {
            csv_store(dst, r, c, cell_at(a, r, c));
        }
        for (int64_t c = 0; c < b->cols; c++) {
            csv_store(dst, r, a->cols + c, cell_at(b, r, c));
        }
    }
    return dst;
}

typedef struct {
    StrandCsv *csv;
    int64_t col;
    double amount;
    int add;
} ScaleJob;

static void scale_range(int64_t begin, int64_t end, void *ctx, void *acc) {
    (void)acc;
    ScaleJob *job = (ScaleJob *)ctx;
    int64_t cols = job->csv->cols;
    for (int64_t r = begin; r < end; r++) {
        double value = job->csv->nums[r * cols + job->col];
        if (!isfinite(value)) {
            continue;
        }
        job->csv->nums[r * cols + job->col] = job->add ? value + job->amount : value * job->amount;
    }
}

static void rewrite_scaled(StrandCsv *csv, int64_t col) {
    for (int64_t r = 0; r < csv->rows; r++) {
        double value = csv->nums[r * csv->cols + col];
        if (!isfinite(value)) {
            continue;
        }
        char tmp[64];
        format_num(tmp, sizeof(tmp), value);
        int64_t off = 0;
        if (blob_add(csv, tmp, &off)) {
            csv->offs[r * csv->cols + col] = off;
        }
    }
}

void strand_csv_scale_col(void *table, int64_t col, double factor) {
    StrandCsv *csv = live(table);
    if (!csv || col < 0 || col >= csv->cols) {
        return;
    }
    ScaleJob job = {csv, col, factor, 0};
    if (csv->rows < 1024 || !strand_gpu_scale(csv->nums, csv->rows, csv->cols, col, factor, 0, 0, csv->rows)) {
        strand_parallel_rows(0, csv->rows, &job, scale_range);
    }
    rewrite_scaled(csv, col);
}

void strand_csv_add_col_num(void *table, int64_t col, double amount) {
    StrandCsv *csv = live(table);
    if (!csv || col < 0 || col >= csv->cols) {
        return;
    }
    ScaleJob job = {csv, col, amount, 1};
    if (csv->rows < 1024 || !strand_gpu_scale(csv->nums, csv->rows, csv->cols, col, amount, 1, 0, csv->rows)) {
        strand_parallel_rows(0, csv->rows, &job, scale_range);
    }
    rewrite_scaled(csv, col);
}

void *strand_csv_group_sum(const void *table, int64_t key_col, int64_t num_col) {
    StrandCsv *csv = live(table);
    if (!csv || key_col < 0 || num_col < 0 || key_col >= csv->cols || num_col >= csv->cols) {
        return NULL;
    }
    int64_t *which = (int64_t *)malloc((size_t)(csv->rows > 0 ? csv->rows : 1) * sizeof(int64_t));
    double *sums = (double *)malloc((size_t)(csv->rows > 0 ? csv->rows : 1) * sizeof(double));
    int64_t n = 0;
    if (!which || !sums) {
        free(which);
        free(sums);
        return NULL;
    }
    int64_t r0 = row0_is_header(csv) ? 1 : 0;
    for (int64_t r = r0; r < csv->rows; r++) {
        const char *key = cell_at(csv, r, key_col);
        int64_t slot = -1;
        for (int64_t k = 0; k < n; k++) {
            if (strcmp(cell_at(csv, which[k], key_col), key) == 0) {
                slot = k;
                break;
            }
        }
        if (slot < 0) {
            which[n] = r;
            sums[n] = 0;
            slot = n++;
        }
        double value = csv->nums[r * csv->cols + num_col];
        if (isfinite(value)) {
            sums[slot] += value;
        }
    }
    StrandCsv *dst = csv_blank(n, 2);
    if (dst) {
        for (int64_t i = 0; i < n; i++) {
            csv_store(dst, i, 0, cell_at(csv, which[i], key_col));
            char tmp[64];
            format_num(tmp, sizeof(tmp), sums[i]);
            csv_store(dst, i, 1, tmp);
        }
    }
    free(which);
    free(sums);
    return dst;
}

int64_t strand_csv_header(const void *table, const char *name) {
    StrandCsv *csv = live(table);
    name = cstr(name);
    if (!csv || csv->rows <= 0) {
        return -1;
    }
    for (int64_t c = 0; c < csv->cols; c++) {
        if (strcmp(cell_at(csv, 0, c), name) == 0) {
            return c;
        }
    }
    return -1;
}

static int64_t data_origin(const StrandCsv *csv) {
    return row0_is_header(csv) ? 1 : 0;
}

static int cell_finite(const StrandCsv *csv, int64_t row, int64_t col, double *out) {
    if (!csv || col < 0 || col >= csv->cols || row < 0 || row >= csv->rows) {
        return 0;
    }
    double value = csv->nums[row * csv->cols + col];
    if (!isfinite(value)) {
        return 0;
    }
    if (out) {
        *out = value;
    }
    return 1;
}

static double *gather_nums(const StrandCsv *csv, int64_t col, int64_t *n_out) {
    int64_t cap = csv->rows * (col < 0 ? (csv->cols > 0 ? csv->cols : 1) : 1);
    if (cap < 1) {
        cap = 1;
    }
    double *vals = (double *)malloc((size_t)cap * sizeof(double));
    int64_t n = 0;
    if (!vals) {
        *n_out = 0;
        return NULL;
    }
    for (int64_t r = data_origin(csv); r < csv->rows; r++) {
        if (col < 0) {
            for (int64_t c = 0; c < csv->cols; c++) {
                double value;
                if (cell_finite(csv, r, c, &value)) {
                    vals[n++] = value;
                }
            }
        } else {
            double value;
            if (cell_finite(csv, r, col, &value)) {
                vals[n++] = value;
            }
        }
    }
    *n_out = n;
    return vals;
}

static int cmp_double(const void *a, const void *b) {
    double x = *(const double *)a;
    double y = *(const double *)b;
    if (x < y) return -1;
    if (x > y) return 1;
    return 0;
}

static double median_of(double *vals, int64_t n) {
    if (n <= 0) {
        return NAN;
    }
    qsort(vals, (size_t)n, sizeof(double), cmp_double);
    if (n % 2) {
        return vals[n / 2];
    }
    return (vals[n / 2 - 1] + vals[n / 2]) / 2.0;
}

static double stdev_of(const double *vals, int64_t n) {
    if (n < 2) {
        return NAN;
    }
    double mean = 0;
    for (int64_t i = 0; i < n; i++) {
        mean += vals[i];
    }
    mean /= (double)n;
    double acc = 0;
    for (int64_t i = 0; i < n; i++) {
        double d = vals[i] - mean;
        acc += d * d;
    }
    return sqrt(acc / (double)(n - 1));
}

static int col_in(const StrandCsv *csv, int64_t col) {
    return csv && (col < 0 || col < csv->cols);
}

static void store_num(StrandCsv *csv, int64_t row, int64_t col, double value) {
    char tmp[64];
    format_num(tmp, sizeof(tmp), value);
    csv_store(csv, row, col, tmp);
}

static void *copy_cols(const StrandCsv *csv, const int64_t *cols, int64_t n) {
    StrandCsv *dst = csv_blank(csv->rows, n);
    if (!dst) {
        return NULL;
    }
    for (int64_t r = 0; r < csv->rows; r++) {
        for (int64_t c = 0; c < n; c++) {
            csv_store(dst, r, c, cell_at(csv, r, cols[c]));
        }
    }
    return dst;
}

void *strand_csv_columns(const void *table, int64_t n, const int64_t *cols) {
    StrandCsv *csv = live(table);
    if (!csv || n <= 0 || !cols) {
        return NULL;
    }
    for (int64_t i = 0; i < n; i++) {
        if (cols[i] < 0 || cols[i] >= csv->cols) {
            return NULL;
        }
    }
    return copy_cols(csv, cols, n);
}

void *strand_csv_column(const void *table, const char *name) {
    int64_t col = strand_csv_header(table, name);
    return strand_csv_columns(table, 1, &col);
}

void *strand_csv_pick(const void *table, int64_t n, const char *const *names) {
    int64_t cols[64];
    if (n <= 0 || n > 64 || !names) {
        return NULL;
    }
    for (int64_t i = 0; i < n; i++) {
        cols[i] = strand_csv_header(table, names[i]);
    }
    return strand_csv_columns(table, n, cols);
}

static double *nums_for(const void *table, int64_t col, int64_t *n_out) {
    StrandCsv *csv = live(table);
    if (!col_in(csv, col) || (col >= 0 && col >= csv->cols)) {
        *n_out = 0;
        return NULL;
    }
    return gather_nums(csv, col, n_out);
}

double strand_csv_col_sum(const void *table, int64_t col) {
    int64_t t0 = strand_clock_ns();
    int64_t n = 0;
    double *vals = nums_for(table, col, &n);
    double sum = 0;
#ifdef STRAND_CUDA
    if (n >= 1024 && strand_gpu_reduce(vals, n, 0, &sum)) {
        free(vals);
        strand_time_add("sum", strand_clock_ns() - t0);
        return sum;
    }
#endif
    for (int64_t i = 0; i < n; i++) {
        sum += vals[i];
    }
    free(vals);
    strand_time_add("sum", strand_clock_ns() - t0);
    return sum;
}

double strand_csv_col_min(const void *table, int64_t col) {
    int64_t t0 = strand_clock_ns();
    int64_t n = 0;
    double *vals = nums_for(table, col, &n);
    double value = NAN;
#ifdef STRAND_CUDA
    if (n >= 1024 && strand_gpu_reduce(vals, n, 1, &value)) {
        free(vals);
        strand_time_add("min", strand_clock_ns() - t0);
        return value;
    }
#endif
    for (int64_t i = 0; i < n; i++) {
        if (!isfinite(value) || vals[i] < value) {
            value = vals[i];
        }
    }
    free(vals);
    strand_time_add("min", strand_clock_ns() - t0);
    return value;
}

double strand_csv_col_max(const void *table, int64_t col) {
    int64_t t0 = strand_clock_ns();
    int64_t n = 0;
    double *vals = nums_for(table, col, &n);
    double value = NAN;
#ifdef STRAND_CUDA
    if (n >= 1024 && strand_gpu_reduce(vals, n, 2, &value)) {
        free(vals);
        strand_time_add("max", strand_clock_ns() - t0);
        return value;
    }
#endif
    for (int64_t i = 0; i < n; i++) {
        if (!isfinite(value) || vals[i] > value) {
            value = vals[i];
        }
    }
    free(vals);
    strand_time_add("max", strand_clock_ns() - t0);
    return value;
}

double strand_csv_col_mean(const void *table, int64_t col) {
    int64_t n = 0;
    double *vals = nums_for(table, col, &n);
    double sum = 0;
    for (int64_t i = 0; i < n; i++) {
        sum += vals[i];
    }
    free(vals);
    return n == 0 ? NAN : sum / (double)n;
}

int64_t strand_csv_col_count(const void *table, int64_t col) {
    StrandCsv *csv = live(table);
    if (!csv || col < 0 || col >= csv->cols) {
        return 0;
    }
    int64_t n = 0;
    for (int64_t r = data_origin(csv); r < csv->rows; r++) {
        if (cell_at(csv, r, col)[0] != 0) {
            n++;
        }
    }
    return n;
}

double strand_csv_median(const void *table, int64_t col) {
    int64_t n = 0;
    double *vals = nums_for(table, col, &n);
    double value = median_of(vals, n);
    free(vals);
    return value;
}

double strand_csv_stdev(const void *table, int64_t col) {
    int64_t n = 0;
    double *vals = nums_for(table, col, &n);
    double value = stdev_of(vals, n);
    free(vals);
    return value;
}

double strand_csv_var(const void *table, int64_t col) {
    int64_t n = 0;
    double *vals = nums_for(table, col, &n);
    double value = stdev_of(vals, n);
    free(vals);
    return isfinite(value) ? value * value : NAN;
}

double strand_csv_quantile(const void *table, int64_t col, double q) {
    int64_t n = 0;
    double *vals = nums_for(table, col, &n);
    double value = NAN;
    if (vals && n > 0) {
        if (q < 0) q = 0;
        if (q > 1) q = 1;
        qsort(vals, (size_t)n, sizeof(double), cmp_double);
        if (n == 1) {
            value = vals[0];
        } else {
            double pos = q * (double)(n - 1);
            int64_t lo = (int64_t)pos;
            double frac = pos - (double)lo;
            if (lo >= n - 1) {
                value = vals[n - 1];
            } else {
                value = vals[lo] * (1.0 - frac) + vals[lo + 1] * frac;
            }
        }
    }
    free(vals);
    return value;
}

double strand_csv_corr(const void *table, int64_t a, int64_t b) {
    StrandCsv *csv = live(table);
    if (!csv || a < 0 || b < 0 || a >= csv->cols || b >= csv->cols) {
        return NAN;
    }
    double sx = 0, sy = 0, sxx = 0, syy = 0, sxy = 0;
    int64_t n = 0;
    for (int64_t r = data_origin(csv); r < csv->rows; r++) {
        double x, y;
        if (!cell_finite(csv, r, a, &x) || !cell_finite(csv, r, b, &y)) {
            continue;
        }
        sx += x;
        sy += y;
        sxx += x * x;
        syy += y * y;
        sxy += x * y;
        n++;
    }
    if (n < 2) {
        return NAN;
    }
    double num = (double)n * sxy - sx * sy;
    double denx = (double)n * sxx - sx * sx;
    double deny = (double)n * syy - sy * sy;
    if (denx <= 0 || deny <= 0) {
        return NAN;
    }
    return num / sqrt(denx * deny);
}

void *strand_csv_counts(const void *table, int64_t col) {
    StrandCsv *csv = live(table);
    if (!csv || col < 0 || col >= csv->cols) {
        return NULL;
    }
    int64_t *which = (int64_t *)malloc((size_t)(csv->rows > 0 ? csv->rows : 1) * sizeof(int64_t));
    int64_t *hits = (int64_t *)malloc((size_t)(csv->rows > 0 ? csv->rows : 1) * sizeof(int64_t));
    int64_t n = 0;
    if (!which || !hits) {
        free(which);
        free(hits);
        return NULL;
    }
    for (int64_t r = data_origin(csv); r < csv->rows; r++) {
        const char *text = cell_at(csv, r, col);
        int64_t slot = -1;
        for (int64_t k = 0; k < n; k++) {
            if (strcmp(cell_at(csv, which[k], col), text) == 0) {
                slot = k;
                break;
            }
        }
        if (slot < 0) {
            which[n] = r;
            hits[n] = 1;
            n++;
        } else {
            hits[slot]++;
        }
    }
    StrandCsv *dst = csv_blank(n + 1, 2);
    if (dst) {
        const char *title = data_origin(csv) == 1 ? cell_at(csv, 0, col) : "value";
        csv_store(dst, 0, 0, title);
        csv_store(dst, 0, 1, "n");
        for (int64_t i = 0; i < n; i++) {
            csv_store(dst, i + 1, 0, cell_at(csv, which[i], col));
            store_num(dst, i + 1, 1, (double)hits[i]);
        }
    }
    free(which);
    free(hits);
    return dst;
}

void *strand_csv_describe(const void *table, int64_t col) {
    int64_t n = 0;
    double *vals = nums_for(table, col, &n);
    StrandCsv *dst = csv_blank(7, 2);
    if (!dst) {
        free(vals);
        return NULL;
    }
    const char *labels[] = {"count", "min", "max", "mean", "median", "stdev"};
    csv_store(dst, 0, 0, "stat");
    csv_store(dst, 0, 1, "value");
    for (int i = 0; i < 6; i++) {
        csv_store(dst, i + 1, 0, labels[i]);
    }
    store_num(dst, 1, 1, (double)n);
    double minv = NAN, maxv = NAN, sum = 0;
    for (int64_t i = 0; i < n; i++) {
        sum += vals[i];
        if (!isfinite(minv) || vals[i] < minv) minv = vals[i];
        if (!isfinite(maxv) || vals[i] > maxv) maxv = vals[i];
    }
    store_num(dst, 2, 1, minv);
    store_num(dst, 3, 1, maxv);
    store_num(dst, 4, 1, n == 0 ? NAN : sum / (double)n);
    store_num(dst, 5, 1, median_of(vals, n));
    store_num(dst, 6, 1, stdev_of(vals, n));
    free(vals);
    return dst;
}

static void *keep_rows(const StrandCsv *csv, const int64_t *which, int64_t n) {
    return rows_table(csv, which, n, csv->cols);
}

typedef struct {
    const StrandCsv *csv;
    uint8_t *hit;
    int64_t col;
    const char *text;
    const char *op;
    double lo;
    double hi;
    int kind;
} FilterJob;

static void filter_range(int64_t begin, int64_t end, void *ctx, void *acc) {
    (void)acc;
    FilterJob *job = (FilterJob *)ctx;
    const StrandCsv *csv = job->csv;
    for (int64_t r = begin; r < end; r++) {
        int ok = 0;
        if (job->kind == 0) {
            ok = strcmp(cell_at(csv, r, job->col), job->text) == 0;
        } else if (job->kind == 1) {
            ok = strcmp(cell_at(csv, r, job->col), job->text) != 0;
        } else if (job->kind == 2) {
            ok = num_op(job->op, csv->nums[r * csv->cols + job->col], job->lo);
        } else if (job->kind == 3) {
            double value = csv->nums[r * csv->cols + job->col];
            ok = isfinite(value) && value >= job->lo && value <= job->hi;
        } else if (job->kind == 4 || job->kind == 5 || job->kind == 6) {
            const char *text = cell_at(csv, r, job->col);
            if (job->kind == 4) {
                ok = strstr(text, job->text) != NULL;
            } else if (job->kind == 5) {
                ok = strncmp(text, job->text, strlen(job->text)) == 0;
            } else {
                size_t tn = strlen(text);
                size_t nn = strlen(job->text);
                ok = tn >= nn && strcmp(text + tn - nn, job->text) == 0;
            }
        } else {
            int empty = 0;
            if (job->col < 0) {
                for (int64_t c = 0; c < csv->cols; c++) {
                    if (cell_at(csv, r, c)[0] == 0) {
                        empty = 1;
                    }
                }
            } else if (cell_at(csv, r, job->col)[0] == 0) {
                empty = 1;
            }
            ok = !empty;
        }
        job->hit[r] = (uint8_t)ok;
    }
}

static void *filter_rows(const StrandCsv *csv, int kind, int64_t col, const char *text, const char *op, double lo, double hi) {
    uint8_t *hit = (uint8_t *)calloc((size_t)(csv->rows > 0 ? csv->rows : 1), 1);
    if (!hit) {
        return NULL;
    }
    FilterJob job;
    job.csv = csv;
    job.hit = hit;
    job.col = col;
    job.text = text ? text : "";
    job.op = op;
    job.lo = lo;
    job.hi = hi;
    job.kind = kind;
    int64_t start = data_origin(csv);
    int gpu_op = -1;
    if (kind == 3) {
        gpu_op = 5;
    } else if (kind == 2 && op) {
        if (strcmp(op, "=") == 0 || strcmp(op, "==") == 0) gpu_op = 0;
        else if (strcmp(op, "<") == 0) gpu_op = 1;
        else if (strcmp(op, ">") == 0) gpu_op = 2;
        else if (strcmp(op, "<=") == 0) gpu_op = 3;
        else if (strcmp(op, ">=") == 0) gpu_op = 4;
    }
    if (csv->rows > start) {
        if (gpu_op < 0 || csv->rows - start < 1024 || !strand_gpu_filter(csv->nums, csv->rows, csv->cols, col, gpu_op, lo, hi, hit, start, csv->rows)) {
            strand_parallel_rows(start, csv->rows, &job, filter_range);
        }
    }
    int64_t *which = (int64_t *)malloc((size_t)(csv->rows > 0 ? csv->rows : 1) * sizeof(int64_t));
    if (!which) {
        free(hit);
        return NULL;
    }
    int64_t n = 0;
    if (start == 1) {
        which[n++] = 0;
    }
    for (int64_t r = start; r < csv->rows; r++) {
        if (hit[r]) {
            which[n++] = r;
        }
    }
    void *out = keep_rows(csv, which, n);
    free(which);
    free(hit);
    return out;
}

void *strand_csv_drop_na(const void *table, int64_t col) {
    StrandCsv *csv = live(table);
    if (!csv || (col >= 0 && col >= csv->cols)) {
        return NULL;
    }
    return filter_rows(csv, 7, col, NULL, NULL, 0, 0);
}

void strand_csv_fill(void *table, int64_t col, const char *text) {
    StrandCsv *csv = live(table);
    text = cstr(text);
    if (!csv || col < 0 || col >= csv->cols) {
        return;
    }
    for (int64_t r = data_origin(csv); r < csv->rows; r++) {
        if (cell_at(csv, r, col)[0] == 0) {
            csv_store(csv, r, col, text);
        }
    }
}

void strand_csv_rename(void *table, const char *old_name, const char *new_name) {
    StrandCsv *csv = live(table);
    int64_t col = strand_csv_header(table, old_name);
    if (!csv || col < 0) {
        return;
    }
    csv_store(csv, 0, col, cstr(new_name));
}

static void *slice_ends(const void *table, int64_t n, int from_end) {
    StrandCsv *csv = live(table);
    if (!csv || n < 0) {
        return NULL;
    }
    int64_t start = data_origin(csv);
    int64_t data = csv->rows - start;
    if (n > data) {
        n = data;
    }
    int64_t *which = (int64_t *)malloc((size_t)(n + start + 1) * sizeof(int64_t));
    if (!which) {
        return NULL;
    }
    int64_t count = 0;
    if (start == 1) {
        which[count++] = 0;
    }
    int64_t begin = from_end ? csv->rows - n : start;
    for (int64_t i = 0; i < n; i++) {
        which[count++] = begin + i;
    }
    void *out = keep_rows(csv, which, count);
    free(which);
    return out;
}

void *strand_csv_head(const void *table, int64_t n) {
    return slice_ends(table, n, 0);
}

void *strand_csv_tail(const void *table, int64_t n) {
    return slice_ends(table, n, 1);
}

typedef struct {
    double value;
    int64_t row;
} Ranked;

static int cmp_ranked_desc(const void *a, const void *b) {
    const Ranked *x = (const Ranked *)a;
    const Ranked *y = (const Ranked *)b;
    if (x->value > y->value) return -1;
    if (x->value < y->value) return 1;
    if (x->row < y->row) return -1;
    if (x->row > y->row) return 1;
    return 0;
}

static int cmp_ranked_asc(const void *a, const void *b) {
    return cmp_ranked_desc(b, a);
}

static void *extreme_rows(const void *table, int64_t col, int64_t n, int descending) {
    StrandCsv *csv = live(table);
    if (!csv || col < 0 || col >= csv->cols || n < 0) {
        return NULL;
    }
    Ranked *items = (Ranked *)malloc((size_t)(csv->rows > 0 ? csv->rows : 1) * sizeof(Ranked));
    if (!items) {
        return NULL;
    }
    int64_t m = 0;
    int64_t start = data_origin(csv);
    for (int64_t r = start; r < csv->rows; r++) {
        double value;
        if (cell_finite(csv, r, col, &value)) {
            items[m].value = value;
            items[m].row = r;
            m++;
        }
    }
    qsort(items, (size_t)m, sizeof(Ranked), descending ? cmp_ranked_desc : cmp_ranked_asc);
    if (n > m) {
        n = m;
    }
    int64_t *which = (int64_t *)malloc((size_t)(n + start + 1) * sizeof(int64_t));
    if (!which) {
        free(items);
        return NULL;
    }
    int64_t count = 0;
    if (start == 1) {
        which[count++] = 0;
    }
    for (int64_t i = 0; i < n; i++) {
        which[count++] = items[i].row;
    }
    void *out = keep_rows(csv, which, count);
    free(which);
    free(items);
    return out;
}

void *strand_csv_top(const void *table, int64_t col, int64_t n) {
    return extreme_rows(table, col, n, 1);
}

void *strand_csv_bottom(const void *table, int64_t col, int64_t n) {
    return extreme_rows(table, col, n, 0);
}

void *strand_csv_select_ne(const void *table, int64_t col, const char *text) {
    StrandCsv *csv = live(table);
    text = cstr(text);
    if (!csv || col < 0 || col >= csv->cols) {
        return NULL;
    }
    return filter_rows(csv, 1, col, text, NULL, 0, 0);
}

void *strand_csv_between(const void *table, int64_t col, double lo, double hi) {
    StrandCsv *csv = live(table);
    if (!csv || col < 0 || col >= csv->cols) {
        return NULL;
    }
    return filter_rows(csv, 3, col, NULL, NULL, lo, hi);
}

static void *join_impl(const void *left, const void *right, const char *key, int mode) {
    StrandCsv *a = live(left);
    StrandCsv *b = live(right);
    key = cstr(key);
    if (!a || !b) {
        return NULL;
    }
    int64_t ka = strand_csv_header(a, key);
    int64_t kb = strand_csv_header(b, key);
    if (ka < 0 || kb < 0) {
        return NULL;
    }
    int64_t a0 = data_origin(a);
    int64_t b0 = data_origin(b);
    int64_t out_cols = a->cols + b->cols - 1;
    if (out_cols < 1) {
        return NULL;
    }
    int want_match = mode != 4;
    int want_left = mode == 0 || mode == 3 || mode == 4;
    int want_right = mode == 2 || mode == 3;
    int64_t matches = 0;
    for (int64_t r = a0; r < a->rows; r++) {
        int64_t hits = 0;
        for (int64_t s = b0; s < b->rows; s++) {
            if (strcmp(cell_at(a, r, ka), cell_at(b, s, kb)) == 0) {
                hits++;
            }
        }
        if (hits == 0) {
            if (want_left) {
                matches++;
            }
        } else if (want_match) {
            matches += hits;
        }
    }
    if (want_right) {
        for (int64_t s = b0; s < b->rows; s++) {
            int hit = 0;
            for (int64_t r = a0; r < a->rows; r++) {
                if (strcmp(cell_at(a, r, ka), cell_at(b, s, kb)) == 0) {
                    hit = 1;
                    break;
                }
            }
            if (!hit) {
                matches++;
            }
        }
    }
    StrandCsv *dst = csv_blank(matches + 1, out_cols);
    if (!dst) {
        return NULL;
    }
    int64_t dc = 0;
    for (int64_t c = 0; c < a->cols; c++) {
        csv_store(dst, 0, dc++, cell_at(a, 0, c));
    }
    for (int64_t c = 0; c < b->cols; c++) {
        if (c != kb) {
            csv_store(dst, 0, dc++, cell_at(b, 0, c));
        }
    }
    int64_t row = 1;
    for (int64_t r = a0; r < a->rows; r++) {
        int64_t hits = 0;
        for (int64_t s = b0; s < b->rows; s++) {
            if (strcmp(cell_at(a, r, ka), cell_at(b, s, kb)) != 0) {
                continue;
            }
            hits++;
            if (!want_match) {
                continue;
            }
            dc = 0;
            for (int64_t c = 0; c < a->cols; c++) {
                csv_store(dst, row, dc++, cell_at(a, r, c));
            }
            for (int64_t c = 0; c < b->cols; c++) {
                if (c != kb) {
                    csv_store(dst, row, dc++, cell_at(b, s, c));
                }
            }
            row++;
        }
        if (hits == 0 && want_left) {
            dc = 0;
            for (int64_t c = 0; c < a->cols; c++) {
                csv_store(dst, row, dc++, cell_at(a, r, c));
            }
            for (int64_t c = 0; c < b->cols; c++) {
                if (c != kb) {
                    csv_store(dst, row, dc++, "");
                }
            }
            row++;
        }
    }
    if (want_right) {
        for (int64_t s = b0; s < b->rows; s++) {
            int hit = 0;
            for (int64_t r = a0; r < a->rows; r++) {
                if (strcmp(cell_at(a, r, ka), cell_at(b, s, kb)) == 0) {
                    hit = 1;
                    break;
                }
            }
            if (hit) {
                continue;
            }
            dc = 0;
            for (int64_t c = 0; c < a->cols; c++) {
                csv_store(dst, row, dc++, c == ka ? cell_at(b, s, kb) : "");
            }
            for (int64_t c = 0; c < b->cols; c++) {
                if (c != kb) {
                    csv_store(dst, row, dc++, cell_at(b, s, c));
                }
            }
            row++;
        }
    }
    return dst;
}

void *strand_csv_join(const void *left, const void *right, const char *key, int mode) {
    int64_t t0 = strand_clock_ns();
    void *out = join_impl(left, right, key, mode);
    strand_time_add("join", strand_clock_ns() - t0);
    return out;
}

static int64_t ensure_named(StrandCsv *csv, const char *name) {
    int headed = row0_is_header(csv);
    int64_t col = headed ? strand_csv_header(csv, name) : -1;
    if (col >= 0) {
        return col;
    }
    int64_t before = csv->cols;
    strand_csv_add_col(csv);
    if (csv->cols != before + 1) {
        return -1;
    }
    if (headed && csv->rows > 0) {
        csv_store(csv, 0, before, cstr(name));
    }
    return before;
}

void strand_csv_calc(void *table, int64_t left, const char *op, int64_t right, const char *into) {
    StrandCsv *csv = live(table);
    op = cstr(op);
    if (!csv || left < 0 || right < 0 || left >= csv->cols || right >= csv->cols) {
        return;
    }
    int64_t dest = ensure_named(csv, into);
    if (dest < 0) {
        return;
    }
    for (int64_t r = data_origin(csv); r < csv->rows; r++) {
        double a, b;
        if (!cell_finite(csv, r, left, &a) || !cell_finite(csv, r, right, &b)) {
            csv_store(csv, r, dest, "");
            continue;
        }
        double value = NAN;
        if (strcmp(op, "+") == 0) value = a + b;
        else if (strcmp(op, "-") == 0) value = a - b;
        else if (strcmp(op, "*") == 0) value = a * b;
        else if (strcmp(op, "/") == 0 && b != 0) value = a / b;
        store_num(csv, r, dest, value);
    }
}

void strand_csv_cumsum(void *table, int64_t col, const char *into) {
    StrandCsv *csv = live(table);
    if (!csv || col < 0 || col >= csv->cols) {
        return;
    }
    int64_t dest = ensure_named(csv, into);
    if (dest < 0) {
        return;
    }
    double run = 0;
    for (int64_t r = data_origin(csv); r < csv->rows; r++) {
        double value;
        if (!cell_finite(csv, r, col, &value)) {
            csv_store(csv, r, dest, "");
            continue;
        }
        run += value;
        store_num(csv, r, dest, run);
    }
}

void strand_csv_rank(void *table, int64_t col, const char *into) {
    StrandCsv *csv = live(table);
    if (!csv || col < 0 || col >= csv->cols) {
        return;
    }
    int64_t dest = ensure_named(csv, into);
    if (dest < 0) {
        return;
    }
    int64_t start = data_origin(csv);
    for (int64_t r = start; r < csv->rows; r++) {
        double value;
        if (!cell_finite(csv, r, col, &value)) {
            csv_store(csv, r, dest, "");
            continue;
        }
        int64_t rank = 1;
        for (int64_t k = start; k < csv->rows; k++) {
            double other;
            if (cell_finite(csv, k, col, &other) && other > value) {
                rank++;
            }
        }
        store_num(csv, r, dest, (double)rank);
    }
}

typedef struct {
    StrandCsv *csv;
    int64_t col;
    int kind;
    double extra;
    double extra2;
    double *next;
} NumJob;

static void num_map_range(int64_t begin, int64_t end, void *ctx, void *acc) {
    (void)acc;
    NumJob *job = (NumJob *)ctx;
    StrandCsv *csv = job->csv;
    for (int64_t r = begin; r < end; r++) {
        job->next[r] = NAN;
        double value;
        if (!cell_finite(csv, r, job->col, &value)) {
            continue;
        }
        double out = NAN;
        if (job->kind == 0 && value > 0) out = log(value);
        else if (job->kind == 1 && value > 0) out = log10(value);
        else if (job->kind == 2) out = exp(value);
        else if (job->kind == 3 && value >= 0) out = sqrt(value);
        else if (job->kind == 4) out = pow(value, job->extra);
        else if (job->kind == 5) {
            if (value < job->extra) value = job->extra;
            if (value > job->extra2) value = job->extra2;
            out = value;
        } else if (job->kind == 6) {
            out = round(value * job->extra) / job->extra;
        } else if (job->kind == 7) {
            out = fabs(value);
        }
        if (isfinite(out)) {
            job->next[r] = out;
        }
    }
}

static void apply_num_rows(StrandCsv *csv, int64_t col, int kind, double extra, double extra2) {
    if (!csv || col < 0 || col >= csv->cols) {
        return;
    }
    double *next = (double *)malloc((size_t)(csv->rows > 0 ? csv->rows : 1) * sizeof(double));
    if (!next) {
        return;
    }
    NumJob job = {csv, col, kind, extra, extra2, next};
    int64_t origin = data_origin(csv);
    if (csv->rows > origin) {
        for (int64_t r = 0; r < csv->rows; r++) next[r] = NAN;
        if (csv->rows - origin < 1024 || !strand_gpu_map(csv->nums, csv->rows, csv->cols, col, kind, extra, extra2, next, origin, csv->rows)) {
            strand_parallel_rows(origin, csv->rows, &job, num_map_range);
        }
    }
    for (int64_t r = origin; r < csv->rows; r++) {
        if (isfinite(next[r])) {
            store_num(csv, r, col, next[r]);
        }
    }
    free(next);
}

void strand_csv_clip(void *table, int64_t col, double lo, double hi) {
    apply_num_rows(live(table), col, 5, lo, hi);
}

void strand_csv_round_col(void *table, int64_t col, int64_t digits) {
    StrandCsv *csv = live(table);
    if (!csv || col < 0 || col >= csv->cols) {
        return;
    }
    if (digits < 0) digits = 0;
    if (digits > 8) digits = 8;
    double scale = 1;
    for (int64_t i = 0; i < digits; i++) {
        scale *= 10;
    }
    apply_num_rows(csv, col, 6, scale, 0);
}

void strand_csv_abs_col(void *table, int64_t col) {
    apply_num_rows(live(table), col, 7, 0, 0);
}

static char *dup_text(const char *text) {
    text = cstr(text);
    size_t n = strlen(text);
    char *out = (char *)malloc(n + 1);
    if (out) {
        memcpy(out, text, n + 1);
    }
    return out;
}

static int key_seen(const StrandCsv *csv, const int64_t *which, int64_t n, int64_t col, const char *text) {
    for (int64_t i = 0; i < n; i++) {
        if (strcmp(cell_at(csv, which[i], col), text) == 0) {
            return 1;
        }
    }
    return 0;
}

void *strand_csv_pivot(const void *table, int64_t row_col, int64_t col_col, int64_t val_col) {
    StrandCsv *csv = live(table);
    if (!csv || row_col < 0 || col_col < 0 || val_col < 0 || row_col >= csv->cols || col_col >= csv->cols || val_col >= csv->cols) {
        return NULL;
    }
    int64_t *rows = (int64_t *)malloc((size_t)(csv->rows > 0 ? csv->rows : 1) * sizeof(int64_t));
    int64_t *cols = (int64_t *)malloc((size_t)(csv->rows > 0 ? csv->rows : 1) * sizeof(int64_t));
    if (!rows || !cols) {
        free(rows);
        free(cols);
        return NULL;
    }
    int64_t nr = 0, nc = 0;
    int64_t start = data_origin(csv);
    for (int64_t r = start; r < csv->rows; r++) {
        if (!key_seen(csv, rows, nr, row_col, cell_at(csv, r, row_col))) {
            rows[nr++] = r;
        }
        if (nc < 64 && !key_seen(csv, cols, nc, col_col, cell_at(csv, r, col_col))) {
            cols[nc++] = r;
        }
    }
    StrandCsv *dst = csv_blank(nr + 1, nc + 1);
    if (!dst) {
        free(rows);
        free(cols);
        return NULL;
    }
    csv_store(dst, 0, 0, cell_at(csv, 0, row_col));
    for (int64_t c = 0; c < nc; c++) {
        csv_store(dst, 0, c + 1, cell_at(csv, cols[c], col_col));
    }
    for (int64_t i = 0; i < nr; i++) {
        csv_store(dst, i + 1, 0, cell_at(csv, rows[i], row_col));
        for (int64_t c = 0; c < nc; c++) {
            double sum = 0;
            int any = 0;
            const char *row_key = cell_at(csv, rows[i], row_col);
            const char *col_key = cell_at(csv, cols[c], col_col);
            for (int64_t r = start; r < csv->rows; r++) {
                double value;
                if (strcmp(cell_at(csv, r, row_col), row_key) == 0 && strcmp(cell_at(csv, r, col_col), col_key) == 0 && cell_finite(csv, r, val_col, &value)) {
                    sum += value;
                    any = 1;
                }
            }
            if (any) {
                store_num(dst, i + 1, c + 1, sum);
            }
        }
    }
    free(rows);
    free(cols);
    return dst;
}

void *strand_csv_melt(const void *table, int64_t id_col) {
    StrandCsv *csv = live(table);
    if (!csv || id_col < 0 || id_col >= csv->cols || csv->cols < 2) {
        return NULL;
    }
    int64_t start = data_origin(csv);
    int64_t wide = csv->cols - 1;
    int64_t data = csv->rows - start;
    StrandCsv *dst = csv_blank(data * wide + 1, 3);
    if (!dst) {
        return NULL;
    }
    csv_store(dst, 0, 0, cell_at(csv, 0, id_col));
    csv_store(dst, 0, 1, "variable");
    csv_store(dst, 0, 2, "value");
    int64_t row = 1;
    for (int64_t r = start; r < csv->rows; r++) {
        for (int64_t c = 0; c < csv->cols; c++) {
            if (c == id_col) {
                continue;
            }
            csv_store(dst, row, 0, cell_at(csv, r, id_col));
            csv_store(dst, row, 1, cell_at(csv, 0, c));
            csv_store(dst, row, 2, cell_at(csv, r, c));
            row++;
        }
    }
    return dst;
}

void *strand_csv_transpose(const void *table) {
    StrandCsv *csv = live(table);
    if (!csv || csv->rows <= 0 || csv->cols <= 0) {
        return NULL;
    }
    StrandCsv *dst = csv_blank(csv->cols, csv->rows);
    if (!dst) {
        return NULL;
    }
    for (int64_t r = 0; r < csv->rows; r++) {
        for (int64_t c = 0; c < csv->cols; c++) {
            csv_store(dst, c, r, cell_at(csv, r, c));
        }
    }
    return dst;
}

void *strand_csv_dummies(const void *table, int64_t col) {
    StrandCsv *csv = live(table);
    if (!csv || col < 0 || col >= csv->cols) {
        return NULL;
    }
    int64_t *which = (int64_t *)malloc((size_t)(csv->rows > 0 ? csv->rows : 1) * sizeof(int64_t));
    if (!which) {
        return NULL;
    }
    int64_t n = 0;
    int64_t start = data_origin(csv);
    for (int64_t r = start; r < csv->rows && n < 64; r++) {
        if (!key_seen(csv, which, n, col, cell_at(csv, r, col))) {
            which[n++] = r;
        }
    }
    StrandCsv *dst = csv_blank(csv->rows, csv->cols + n);
    if (!dst) {
        free(which);
        return NULL;
    }
    for (int64_t r = 0; r < csv->rows; r++) {
        for (int64_t c = 0; c < csv->cols; c++) {
            csv_store(dst, r, c, cell_at(csv, r, c));
        }
    }
    for (int64_t i = 0; i < n; i++) {
        const char *name = cell_at(csv, which[i], col);
        csv_store(dst, 0, csv->cols + i, name[0] ? name : "blank");
        for (int64_t r = start; r < csv->rows; r++) {
            store_num(dst, r, csv->cols + i, strcmp(cell_at(csv, r, col), name) == 0 ? 1 : 0);
        }
    }
    free(which);
    return dst;
}

static void write_bins(StrandCsv *csv, int64_t col, int64_t bins, const char *into, int quantiles) {
    if (!csv || col < 0 || col >= csv->cols || bins <= 0) {
        return;
    }
    if (bins > 1000) {
        bins = 1000;
    }
    int64_t n = 0;
    double *vals = gather_nums(csv, col, &n);
    int64_t dest = ensure_named(csv, into);
    if (dest < 0) {
        free(vals);
        return;
    }
    double minv = NAN, maxv = NAN;
    if (vals && n > 0) {
        qsort(vals, (size_t)n, sizeof(double), cmp_double);
        minv = vals[0];
        maxv = vals[n - 1];
    }
    int64_t start = data_origin(csv);
    for (int64_t r = start; r < csv->rows; r++) {
        double value;
        if (!cell_finite(csv, r, col, &value) || n <= 0) {
            csv_store(csv, r, dest, "");
            continue;
        }
        int64_t bin = 0;
        if (quantiles) {
            int64_t rank = 0;
            for (int64_t i = 0; i < n; i++) {
                if (vals[i] < value) {
                    rank++;
                }
            }
            bin = n == 1 ? 0 : rank * bins / n;
        } else if (maxv > minv) {
            bin = (int64_t)((value - minv) / (maxv - minv) * (double)bins);
        }
        if (bin >= bins) {
            bin = bins - 1;
        }
        if (bin < 0) {
            bin = 0;
        }
        store_num(csv, r, dest, (double)bin);
    }
    free(vals);
}

void strand_csv_bin(void *table, int64_t col, int64_t bins, const char *into) {
    write_bins(live(table), col, bins, into, 0);
}

void strand_csv_qcut(void *table, int64_t col, int64_t bins, const char *into) {
    write_bins(live(table), col, bins, into, 1);
}

void strand_csv_replace(void *table, int64_t col, const char *find, const char *repl) {
    StrandCsv *csv = live(table);
    find = cstr(find);
    repl = cstr(repl);
    if (!csv || col < 0 || col >= csv->cols) {
        return;
    }
    for (int64_t r = data_origin(csv); r < csv->rows; r++) {
        if (strcmp(cell_at(csv, r, col), find) == 0) {
            csv_store(csv, r, col, repl);
        }
    }
}

typedef struct {
    StrandCsv *csv;
    int64_t col;
    int kind;
    char **out;
} TextJob;

static void text_map_range(int64_t begin, int64_t end, void *ctx, void *acc) {
    (void)acc;
    TextJob *job = (TextJob *)ctx;
    for (int64_t r = begin; r < end; r++) {
        char *copy = dup_text(cell_at(job->csv, r, job->col));
        if (!copy) {
            job->out[r] = NULL;
            continue;
        }
        if (job->kind == 2) {
            char *s = copy;
            while (*s == ' ' || *s == '\t') {
                s++;
            }
            size_t n = strlen(s);
            while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t')) {
                s[--n] = 0;
            }
            if (s != copy) {
                memmove(copy, s, n + 1);
            }
        } else {
            for (char *s = copy; *s; s++) {
                unsigned char c = (unsigned char)*s;
                if (job->kind == 0 && c >= 'A' && c <= 'Z') {
                    *s = (char)(c + 32);
                }
                if (job->kind == 1 && c >= 'a' && c <= 'z') {
                    *s = (char)(c - 32);
                }
            }
        }
        job->out[r] = copy;
    }
}

static void map_col(StrandCsv *csv, int64_t col, int kind) {
    if (!csv || col < 0 || col >= csv->cols) {
        return;
    }
    char **out = (char **)calloc((size_t)(csv->rows > 0 ? csv->rows : 1), sizeof(char *));
    if (!out) {
        return;
    }
    TextJob job = {csv, col, kind, out};
    int64_t origin = data_origin(csv);
    if (csv->rows > origin) {
        strand_parallel_rows(origin, csv->rows, &job, text_map_range);
    }
    for (int64_t r = origin; r < csv->rows; r++) {
        if (out[r]) {
            csv_store(csv, r, col, out[r]);
            free(out[r]);
        }
    }
    free(out);
}

void strand_csv_lower_col(void *table, int64_t col) {
    map_col(live(table), col, 0);
}

void strand_csv_upper_col(void *table, int64_t col) {
    map_col(live(table), col, 1);
}

void strand_csv_trim_col(void *table, int64_t col) {
    map_col(live(table), col, 2);
}

static void *select_text(const void *table, int64_t col, const char *needle, int kind) {
    StrandCsv *csv = live(table);
    needle = cstr(needle);
    if (!csv || col < 0 || col >= csv->cols) {
        return NULL;
    }
    return filter_rows(csv, 4 + kind, col, needle, NULL, 0, 0);
}

void *strand_csv_select_has(const void *table, int64_t col, const char *needle) {
    return select_text(table, col, needle, 0);
}

void *strand_csv_select_starts(const void *table, int64_t col, const char *needle) {
    return select_text(table, col, needle, 1);
}

void *strand_csv_select_ends(const void *table, int64_t col, const char *needle) {
    return select_text(table, col, needle, 2);
}

void *strand_csv_select_in(const void *table, int64_t col, int64_t n, const char *const *names) {
    StrandCsv *csv = live(table);
    if (!csv || col < 0 || col >= csv->cols || n < 0 || !names) {
        return NULL;
    }
    int64_t *which = (int64_t *)malloc((size_t)(csv->rows > 0 ? csv->rows : 1) * sizeof(int64_t));
    if (!which) {
        return NULL;
    }
    int64_t start = data_origin(csv);
    int64_t count = 0;
    if (start == 1) {
        which[count++] = 0;
    }
    for (int64_t r = start; r < csv->rows; r++) {
        for (int64_t i = 0; i < n; i++) {
            if (strcmp(cell_at(csv, r, col), cstr(names[i])) == 0) {
                which[count++] = r;
                break;
            }
        }
    }
    void *out = keep_rows(csv, which, count);
    free(which);
    return out;
}

void strand_csv_shift(void *table, int64_t col, int64_t by, const char *into) {
    StrandCsv *csv = live(table);
    if (!csv || col < 0 || col >= csv->cols) {
        return;
    }
    char **snap = (char **)calloc((size_t)(csv->rows > 0 ? csv->rows : 1), sizeof(char *));
    if (!snap) {
        return;
    }
    for (int64_t r = 0; r < csv->rows; r++) {
        snap[r] = dup_text(cell_at(csv, r, col));
    }
    int64_t dest = ensure_named(csv, into);
    int64_t start = data_origin(csv);
    if (dest >= 0) {
        for (int64_t r = start; r < csv->rows; r++) {
            int64_t src = r - by;
            if (src < start || src >= csv->rows || !snap[src]) {
                csv_store(csv, r, dest, "");
            } else {
                csv_store(csv, r, dest, snap[src]);
            }
        }
    }
    for (int64_t r = 0; r < csv->rows; r++) {
        free(snap[r]);
    }
    free(snap);
}

void strand_csv_diff(void *table, int64_t col, const char *into) {
    StrandCsv *csv = live(table);
    if (!csv || col < 0 || col >= csv->cols) {
        return;
    }
    int64_t dest = ensure_named(csv, into);
    if (dest < 0) {
        return;
    }
    int64_t start = data_origin(csv);
    double prev = NAN;
    int have = 0;
    for (int64_t r = start; r < csv->rows; r++) {
        double value;
        if (!cell_finite(csv, r, col, &value)) {
            csv_store(csv, r, dest, "");
            continue;
        }
        if (!have) {
            csv_store(csv, r, dest, "");
        } else {
            store_num(csv, r, dest, value - prev);
        }
        prev = value;
        have = 1;
    }
}

void strand_csv_pct(void *table, int64_t col, const char *into) {
    StrandCsv *csv = live(table);
    if (!csv || col < 0 || col >= csv->cols) {
        return;
    }
    int64_t dest = ensure_named(csv, into);
    if (dest < 0) {
        return;
    }
    int64_t start = data_origin(csv);
    double prev = NAN;
    int have = 0;
    for (int64_t r = start; r < csv->rows; r++) {
        double value;
        if (!cell_finite(csv, r, col, &value)) {
            csv_store(csv, r, dest, "");
            continue;
        }
        if (!have || prev == 0) {
            csv_store(csv, r, dest, "");
        } else {
            store_num(csv, r, dest, (value - prev) / prev);
        }
        prev = value;
        have = 1;
    }
}

void strand_csv_fill_down(void *table, int64_t col) {
    StrandCsv *csv = live(table);
    if (!csv || col < 0 || col >= csv->cols) {
        return;
    }
    char *prev = NULL;
    for (int64_t r = data_origin(csv); r < csv->rows; r++) {
        if (cell_at(csv, r, col)[0] == 0) {
            if (prev) {
                csv_store(csv, r, col, prev);
            }
        } else {
            free(prev);
            prev = dup_text(cell_at(csv, r, col));
        }
    }
    free(prev);
}

void strand_csv_fill_up(void *table, int64_t col) {
    StrandCsv *csv = live(table);
    if (!csv || col < 0 || col >= csv->cols) {
        return;
    }
    char *next = NULL;
    for (int64_t r = csv->rows - 1; r >= data_origin(csv); r--) {
        if (cell_at(csv, r, col)[0] == 0) {
            if (next) {
                csv_store(csv, r, col, next);
            }
        } else {
            free(next);
            next = dup_text(cell_at(csv, r, col));
        }
    }
    free(next);
}

void strand_csv_coalesce(void *table, int64_t left, int64_t right, const char *into) {
    StrandCsv *csv = live(table);
    if (!csv || left < 0 || right < 0 || left >= csv->cols || right >= csv->cols) {
        return;
    }
    int64_t dest = ensure_named(csv, into);
    if (dest < 0) {
        return;
    }
    for (int64_t r = data_origin(csv); r < csv->rows; r++) {
        char *a = dup_text(cell_at(csv, r, left));
        char *b = dup_text(cell_at(csv, r, right));
        csv_store(csv, r, dest, a && a[0] ? a : (b ? b : ""));
        free(a);
        free(b);
    }
}

int64_t strand_csv_nunique(const void *table, int64_t col) {
    StrandCsv *csv = live(table);
    if (!csv || col < 0 || col >= csv->cols) {
        return 0;
    }
    int64_t *which = (int64_t *)malloc((size_t)(csv->rows > 0 ? csv->rows : 1) * sizeof(int64_t));
    if (!which) {
        return 0;
    }
    int64_t n = 0;
    for (int64_t r = data_origin(csv); r < csv->rows; r++) {
        if (cell_at(csv, r, col)[0] == 0) {
            continue;
        }
        if (!key_seen(csv, which, n, col, cell_at(csv, r, col))) {
            which[n++] = r;
        }
    }
    free(which);
    return n;
}

void *strand_csv_names(const void *table) {
    StrandCsv *csv = live(table);
    if (!csv) {
        return NULL;
    }
    StrandCsv *dst = csv_blank(csv->cols + 1, 1);
    if (!dst) {
        return NULL;
    }
    csv_store(dst, 0, 0, "name");
    for (int64_t c = 0; c < csv->cols; c++) {
        csv_store(dst, c + 1, 0, csv->rows > 0 ? cell_at(csv, 0, c) : "");
    }
    return dst;
}

char *strand_csv_mode(const void *table, int64_t col) {
    StrandCsv *csv = live(table);
    if (!csv || col < 0 || col >= csv->cols) {
        return text_new("", 0);
    }
    int64_t *which = (int64_t *)malloc((size_t)(csv->rows > 0 ? csv->rows : 1) * sizeof(int64_t));
    int64_t *hits = (int64_t *)malloc((size_t)(csv->rows > 0 ? csv->rows : 1) * sizeof(int64_t));
    int64_t n = 0;
    int64_t best = 0;
    if (!which || !hits) {
        free(which);
        free(hits);
        return text_new("", 0);
    }
    for (int64_t r = data_origin(csv); r < csv->rows; r++) {
        if (cell_at(csv, r, col)[0] == 0) {
            continue;
        }
        int64_t slot = -1;
        for (int64_t k = 0; k < n; k++) {
            if (strcmp(cell_at(csv, which[k], col), cell_at(csv, r, col)) == 0) {
                slot = k;
                break;
            }
        }
        if (slot < 0) {
            which[n] = r;
            hits[n] = 1;
            slot = n++;
        } else {
            hits[slot]++;
        }
        if (hits[slot] > hits[best]) {
            best = slot;
        }
    }
    const char *text = n == 0 ? "" : cell_at(csv, which[best], col);
    char *out = text_new(text, (int64_t)strlen(text));
    free(which);
    free(hits);
    return out;
}

static double moment_stat(const void *table, int64_t col, int kind) {
    int64_t n = 0;
    double *vals = nums_for(table, col, &n);
    double value = NAN;
    if (vals && n > 0) {
        if (kind == 0) {
            value = 1;
            for (int64_t i = 0; i < n; i++) {
                value *= vals[i];
            }
        } else if (kind == 1) {
            double s = stdev_of(vals, n);
            value = n == 0 || !isfinite(s) ? NAN : s / sqrt((double)n);
        } else if (kind == 2) {
            double med = median_of(vals, n);
            for (int64_t i = 0; i < n; i++) {
                vals[i] = fabs(vals[i] - med);
            }
            value = median_of(vals, n);
        } else if (n >= 3) {
            double mean = 0;
            for (int64_t i = 0; i < n; i++) {
                mean += vals[i];
            }
            mean /= (double)n;
            double s = stdev_of(vals, n);
            if (isfinite(s) && s != 0 && (kind == 3 || n >= 4)) {
                double acc = 0;
                for (int64_t i = 0; i < n; i++) {
                    double z = (vals[i] - mean) / s;
                    acc += kind == 3 ? z * z * z : z * z * z * z;
                }
                if (kind == 3) {
                    value = (double)n / ((double)(n - 1) * (double)(n - 2)) * acc;
                } else {
                    value = (double)n * (double)(n + 1) / ((double)(n - 1) * (double)(n - 2) * (double)(n - 3)) * acc
                        - 3.0 * (double)(n - 1) * (double)(n - 1) / ((double)(n - 2) * (double)(n - 3));
                }
            }
        }
    }
    free(vals);
    return value;
}

double strand_csv_prod(const void *table, int64_t col) {
    return moment_stat(table, col, 0);
}

double strand_csv_sem(const void *table, int64_t col) {
    return moment_stat(table, col, 1);
}

double strand_csv_mad(const void *table, int64_t col) {
    return moment_stat(table, col, 2);
}

double strand_csv_skew(const void *table, int64_t col) {
    return moment_stat(table, col, 3);
}

double strand_csv_kurtosis(const void *table, int64_t col) {
    return moment_stat(table, col, 4);
}

double strand_csv_cov(const void *table, int64_t a, int64_t b) {
    StrandCsv *csv = live(table);
    if (!csv || a < 0 || b < 0 || a >= csv->cols || b >= csv->cols) {
        return NAN;
    }
    double sx = 0, sy = 0;
    int64_t n = 0;
    for (int64_t r = data_origin(csv); r < csv->rows; r++) {
        double x, y;
        if (cell_finite(csv, r, a, &x) && cell_finite(csv, r, b, &y)) {
            sx += x;
            sy += y;
            n++;
        }
    }
    if (n < 2) {
        return NAN;
    }
    double mx = sx / (double)n;
    double my = sy / (double)n;
    double acc = 0;
    for (int64_t r = data_origin(csv); r < csv->rows; r++) {
        double x, y;
        if (cell_finite(csv, r, a, &x) && cell_finite(csv, r, b, &y)) {
            acc += (x - mx) * (y - my);
        }
    }
    return acc / (double)(n - 1);
}

static void map_num(StrandCsv *csv, int64_t col, int kind, double extra) {
    apply_num_rows(csv, col, kind, extra, 0);
}

void strand_csv_log_col(void *table, int64_t col) { map_num(live(table), col, 0, 0); }
void strand_csv_log10_col(void *table, int64_t col) { map_num(live(table), col, 1, 0); }
void strand_csv_exp_col(void *table, int64_t col) { map_num(live(table), col, 2, 0); }
void strand_csv_sqrt_col(void *table, int64_t col) { map_num(live(table), col, 3, 0); }
void strand_csv_pow_col(void *table, int64_t col, double expn) { map_num(live(table), col, 4, expn); }

void strand_csv_zscore(void *table, int64_t col, const char *into) {
    StrandCsv *csv = live(table);
    if (!csv || col < 0 || col >= csv->cols) {
        return;
    }
    int64_t n = 0;
    double *vals = gather_nums(csv, col, &n);
    double mean = 0;
    for (int64_t i = 0; i < n; i++) {
        mean += vals[i];
    }
    if (n > 0) {
        mean /= (double)n;
    }
    double s = stdev_of(vals, n);
    free(vals);
    int64_t dest = ensure_named(csv, into);
    if (dest < 0) {
        return;
    }
    for (int64_t r = data_origin(csv); r < csv->rows; r++) {
        double value;
        if (!cell_finite(csv, r, col, &value) || !isfinite(s) || s == 0) {
            csv_store(csv, r, dest, "");
        } else {
            store_num(csv, r, dest, (value - mean) / s);
        }
    }
}

void strand_csv_minmax(void *table, int64_t col, const char *into) {
    StrandCsv *csv = live(table);
    if (!csv || col < 0 || col >= csv->cols) {
        return;
    }
    int64_t n = 0;
    double *vals = gather_nums(csv, col, &n);
    double minv = NAN, maxv = NAN;
    for (int64_t i = 0; i < n; i++) {
        if (!isfinite(minv) || vals[i] < minv) minv = vals[i];
        if (!isfinite(maxv) || vals[i] > maxv) maxv = vals[i];
    }
    free(vals);
    int64_t dest = ensure_named(csv, into);
    if (dest < 0) {
        return;
    }
    for (int64_t r = data_origin(csv); r < csv->rows; r++) {
        double value;
        if (!cell_finite(csv, r, col, &value) || !isfinite(minv) || maxv == minv) {
            csv_store(csv, r, dest, maxv == minv && isfinite(minv) ? "0" : "");
        } else {
            store_num(csv, r, dest, (value - minv) / (maxv - minv));
        }
    }
}

static void rank_into(StrandCsv *csv, int64_t col, const char *into, int kind, int64_t tiles) {
    if (!csv || col < 0 || col >= csv->cols) {
        return;
    }
    int64_t dest = ensure_named(csv, into);
    if (dest < 0) {
        return;
    }
    int64_t start = data_origin(csv);
    int64_t n = 0;
    for (int64_t r = start; r < csv->rows; r++) {
        double value;
        if (cell_finite(csv, r, col, &value)) {
            n++;
        }
    }
    for (int64_t r = start; r < csv->rows; r++) {
        double value;
        if (!cell_finite(csv, r, col, &value) || n == 0) {
            csv_store(csv, r, dest, "");
            continue;
        }
        int64_t below = 0;
        int64_t less_or_row = 0;
        for (int64_t k = start; k < csv->rows; k++) {
            double other;
            if (!cell_finite(csv, k, col, &other)) {
                continue;
            }
            if (other < value || (other == value && k < r)) {
                less_or_row++;
            }
            if (other < value) {
                below++;
            }
        }
        if (kind == 0) {
            store_num(csv, r, dest, n < 2 ? 0 : (double)below / (double)(n - 1));
        } else if (kind == 1) {
            int64_t distinct = 0;
            for (int64_t k = start; k < csv->rows; k++) {
                double other;
                if (cell_finite(csv, k, col, &other) && other > value) {
                    int earlier = 0;
                    for (int64_t j = start; j < k; j++) {
                        double prior;
                        if (cell_finite(csv, j, col, &prior) && prior == other) {
                            earlier = 1;
                        }
                    }
                    if (!earlier) {
                        distinct++;
                    }
                }
            }
            store_num(csv, r, dest, (double)(distinct + 1));
        } else if (kind == 2) {
            store_num(csv, r, dest, (double)(less_or_row + 1));
        } else {
            int64_t groups = tiles < 1 ? 1 : tiles;
            int64_t tile = less_or_row * groups / n;
            if (tile >= groups) {
                tile = groups - 1;
            }
            store_num(csv, r, dest, (double)(tile + 1));
        }
    }
}

void strand_csv_percent_rank(void *table, int64_t col, const char *into) {
    rank_into(live(table), col, into, 0, 0);
}

void strand_csv_dense_rank(void *table, int64_t col, const char *into) {
    rank_into(live(table), col, into, 1, 0);
}

void strand_csv_row_number(void *table, int64_t col, const char *into) {
    rank_into(live(table), col, into, 2, 0);
}

void strand_csv_ntile(void *table, int64_t col, int64_t tiles, const char *into) {
    rank_into(live(table), col, into, 3, tiles);
}

static void rolling(StrandCsv *csv, int64_t col, int64_t window, const char *into, int mean) {
    if (!csv || col < 0 || col >= csv->cols || window <= 0) {
        return;
    }
    int64_t dest = ensure_named(csv, into);
    if (dest < 0) {
        return;
    }
    int64_t start = data_origin(csv);
    for (int64_t r = start; r < csv->rows; r++) {
        int64_t from = r - window + 1;
        if (from < start) {
            from = start;
        }
        double sum = 0;
        int64_t n = 0;
        for (int64_t k = from; k <= r; k++) {
            double value;
            if (cell_finite(csv, k, col, &value)) {
                sum += value;
                n++;
            }
        }
        if (n == 0) {
            csv_store(csv, r, dest, "");
        } else {
            store_num(csv, r, dest, mean ? sum / (double)n : sum);
        }
    }
}

void strand_csv_rolling_mean(void *table, int64_t col, int64_t window, const char *into) {
    rolling(live(table), col, window, into, 1);
}

void strand_csv_rolling_sum(void *table, int64_t col, int64_t window, const char *into) {
    rolling(live(table), col, window, into, 0);
}

void strand_csv_cumprod(void *table, int64_t col, const char *into) {
    StrandCsv *csv = live(table);
    if (!csv || col < 0 || col >= csv->cols) return;
    int64_t dest = ensure_named(csv, into);
    if (dest < 0) return;
    double run = 1;
    int any = 0;
    for (int64_t r = data_origin(csv); r < csv->rows; r++) {
        double value;
        if (!cell_finite(csv, r, col, &value)) {
            csv_store(csv, r, dest, "");
            continue;
        }
        run *= value;
        any = 1;
        store_num(csv, r, dest, run);
    }
    (void)any;
}

void strand_csv_cummin(void *table, int64_t col, const char *into) {
    StrandCsv *csv = live(table);
    if (!csv || col < 0 || col >= csv->cols) return;
    int64_t dest = ensure_named(csv, into);
    if (dest < 0) return;
    double run = NAN;
    for (int64_t r = data_origin(csv); r < csv->rows; r++) {
        double value;
        if (!cell_finite(csv, r, col, &value)) {
            csv_store(csv, r, dest, "");
            continue;
        }
        if (!isfinite(run) || value < run) run = value;
        store_num(csv, r, dest, run);
    }
}

void strand_csv_cummax(void *table, int64_t col, const char *into) {
    StrandCsv *csv = live(table);
    if (!csv || col < 0 || col >= csv->cols) return;
    int64_t dest = ensure_named(csv, into);
    if (dest < 0) return;
    double run = NAN;
    for (int64_t r = data_origin(csv); r < csv->rows; r++) {
        double value;
        if (!cell_finite(csv, r, col, &value)) {
            csv_store(csv, r, dest, "");
            continue;
        }
        if (!isfinite(run) || value > run) run = value;
        store_num(csv, r, dest, run);
    }
}

void *strand_csv_sample(const void *table, int64_t n, int64_t seed) {
    StrandCsv *csv = live(table);
    if (!csv || n < 0) {
        return NULL;
    }
    int64_t start = data_origin(csv);
    int64_t data = csv->rows - start;
    if (n > data) {
        n = data;
    }
    int64_t *order = (int64_t *)malloc((size_t)(data > 0 ? data : 1) * sizeof(int64_t));
    if (!order) {
        return NULL;
    }
    for (int64_t i = 0; i < data; i++) {
        order[i] = start + i;
    }
    uint64_t state = (uint64_t)seed;
    for (int64_t i = data - 1; i > 0; i--) {
        state = state * 6364136223846793005ull + 1ull;
        int64_t j = (int64_t)(state % (uint64_t)(i + 1));
        int64_t tmp = order[i];
        order[i] = order[j];
        order[j] = tmp;
    }
    for (int64_t i = 1; i < n; i++) {
        int64_t key = order[i];
        int64_t k = i;
        while (k > 0 && order[k - 1] > key) {
            order[k] = order[k - 1];
            k--;
        }
        order[k] = key;
    }
    int64_t *which = (int64_t *)malloc((size_t)(n + start + 1) * sizeof(int64_t));
    if (!which) {
        free(order);
        return NULL;
    }
    int64_t count = 0;
    if (start == 1) {
        which[count++] = 0;
    }
    for (int64_t i = 0; i < n; i++) {
        which[count++] = order[i];
    }
    void *out = keep_rows(csv, which, count);
    free(which);
    free(order);
    return out;
}

void *strand_csv_corr_matrix(const void *table) {
    StrandCsv *csv = live(table);
    if (!csv) {
        return NULL;
    }
    int64_t *cols = (int64_t *)malloc((size_t)(csv->cols > 0 ? csv->cols : 1) * sizeof(int64_t));
    if (!cols) {
        return NULL;
    }
    int64_t n = 0;
    for (int64_t c = 0; c < csv->cols; c++) {
        for (int64_t r = data_origin(csv); r < csv->rows; r++) {
            double value;
            if (cell_finite(csv, r, c, &value)) {
                cols[n++] = c;
                break;
            }
        }
    }
    StrandCsv *dst = csv_blank(n + 1, n + 1);
    if (!dst) {
        free(cols);
        return NULL;
    }
    csv_store(dst, 0, 0, "corr");
    for (int64_t i = 0; i < n; i++) {
        const char *name = csv->rows > 0 ? cell_at(csv, 0, cols[i]) : "";
        csv_store(dst, 0, i + 1, name);
        csv_store(dst, i + 1, 0, name);
        for (int64_t j = 0; j < n; j++) {
            store_num(dst, i + 1, j + 1, strand_csv_corr(csv, cols[i], cols[j]));
        }
    }
    free(cols);
    return dst;
}

void *strand_csv_outliers(const void *table, int64_t col) {
    StrandCsv *csv = live(table);
    if (!csv || col < 0 || col >= csv->cols) {
        return NULL;
    }
    int64_t n = 0;
    double *vals = gather_nums(csv, col, &n);
    double lo = NAN, hi = NAN;
    if (vals && n > 0) {
        qsort(vals, (size_t)n, sizeof(double), cmp_double);
        double q1, q3;
        if (n == 1) {
            q1 = q3 = vals[0];
        } else {
            double p1 = 0.25 * (double)(n - 1);
            double p3 = 0.75 * (double)(n - 1);
            int64_t a = (int64_t)p1;
            int64_t b = (int64_t)p3;
            q1 = vals[a] * (1 - (p1 - (double)a)) + vals[a + 1 < n ? a + 1 : a] * (p1 - (double)a);
            q3 = vals[b] * (1 - (p3 - (double)b)) + vals[b + 1 < n ? b + 1 : b] * (p3 - (double)b);
        }
        double iqr = q3 - q1;
        lo = q1 - 1.5 * iqr;
        hi = q3 + 1.5 * iqr;
    }
    free(vals);
    int64_t *which = (int64_t *)malloc((size_t)(csv->rows > 0 ? csv->rows : 1) * sizeof(int64_t));
    if (!which) {
        return NULL;
    }
    int64_t start = data_origin(csv);
    int64_t count = 0;
    if (start == 1) {
        which[count++] = 0;
    }
    for (int64_t r = start; r < csv->rows; r++) {
        double value;
        if (cell_finite(csv, r, col, &value) && isfinite(lo) && (value < lo || value > hi)) {
            which[count++] = r;
        }
    }
    void *out = keep_rows(csv, which, count);
    free(which);
    return out;
}

void *strand_csv_group_nunique(const void *table, int64_t key_col, int64_t val_col) {
    StrandCsv *csv = live(table);
    if (!csv || key_col < 0 || val_col < 0 || key_col >= csv->cols || val_col >= csv->cols) {
        return NULL;
    }
    int64_t *which = (int64_t *)malloc((size_t)(csv->rows > 0 ? csv->rows : 1) * sizeof(int64_t));
    if (!which) {
        return NULL;
    }
    int64_t n = 0;
    int64_t start = data_origin(csv);
    for (int64_t r = start; r < csv->rows; r++) {
        if (!key_seen(csv, which, n, key_col, cell_at(csv, r, key_col))) {
            which[n++] = r;
        }
    }
    StrandCsv *dst = csv_blank(n, 2);
    if (dst) {
        for (int64_t i = 0; i < n; i++) {
            csv_store(dst, i, 0, cell_at(csv, which[i], key_col));
            int64_t *seen = (int64_t *)malloc((size_t)(csv->rows > 0 ? csv->rows : 1) * sizeof(int64_t));
            int64_t sn = 0;
            if (seen) {
                for (int64_t r = start; r < csv->rows; r++) {
                    if (strcmp(cell_at(csv, r, key_col), cell_at(csv, which[i], key_col)) != 0) {
                        continue;
                    }
                    if (cell_at(csv, r, val_col)[0] == 0) {
                        continue;
                    }
                    if (!key_seen(csv, seen, sn, val_col, cell_at(csv, r, val_col))) {
                        seen[sn++] = r;
                    }
                }
            }
            store_num(dst, i, 1, (double)sn);
            free(seen);
        }
    }
    free(which);
    return dst;
}

static void *group_agg(const void *table, int64_t key_col, int64_t num_col, int kind) {
    StrandCsv *csv = live(table);
    if (!csv || key_col < 0 || key_col >= csv->cols) {
        return NULL;
    }
    if (kind != 4 && (num_col < 0 || num_col >= csv->cols)) {
        return NULL;
    }
    int64_t *which = (int64_t *)malloc((size_t)(csv->rows > 0 ? csv->rows : 1) * sizeof(int64_t));
    double *acc = (double *)malloc((size_t)(csv->rows > 0 ? csv->rows : 1) * sizeof(double));
    int64_t *cnt = (int64_t *)malloc((size_t)(csv->rows > 0 ? csv->rows : 1) * sizeof(int64_t));
    int64_t n = 0;
    if (!which || !acc || !cnt) {
        free(which);
        free(acc);
        free(cnt);
        return NULL;
    }
    for (int64_t r = data_origin(csv); r < csv->rows; r++) {
        const char *key = cell_at(csv, r, key_col);
        int64_t slot = -1;
        for (int64_t k = 0; k < n; k++) {
            if (strcmp(cell_at(csv, which[k], key_col), key) == 0) {
                slot = k;
                break;
            }
        }
        if (slot < 0) {
            which[n] = r;
            acc[n] = kind == 2 || kind == 3 ? NAN : 0;
            cnt[n] = 0;
            slot = n++;
        }
        cnt[slot]++;
        if (kind == 4) {
            continue;
        }
        double value;
        if (!cell_finite(csv, r, num_col, &value)) {
            continue;
        }
        if (kind == 0 || kind == 1) {
            acc[slot] += value;
        } else if (kind == 2) {
            if (!isfinite(acc[slot]) || value < acc[slot]) acc[slot] = value;
        } else if (kind == 3) {
            if (!isfinite(acc[slot]) || value > acc[slot]) acc[slot] = value;
        }
    }
    StrandCsv *dst = csv_blank(n, 2);
    if (dst) {
        for (int64_t i = 0; i < n; i++) {
            csv_store(dst, i, 0, cell_at(csv, which[i], key_col));
            if (kind == 4) {
                store_num(dst, i, 1, (double)cnt[i]);
            } else if (kind == 1) {
                int64_t finite = 0;
                for (int64_t r = data_origin(csv); r < csv->rows; r++) {
                    double value;
                    if (strcmp(cell_at(csv, r, key_col), cell_at(csv, which[i], key_col)) == 0 && cell_finite(csv, r, num_col, &value)) {
                        finite++;
                    }
                }
                store_num(dst, i, 1, finite == 0 ? NAN : acc[i] / (double)finite);
            } else {
                store_num(dst, i, 1, acc[i]);
            }
        }
    }
    free(which);
    free(acc);
    free(cnt);
    return dst;
}

void *strand_csv_group_mean(const void *table, int64_t key_col, int64_t num_col) {
    return group_agg(table, key_col, num_col, 1);
}

void *strand_csv_group_min(const void *table, int64_t key_col, int64_t num_col) {
    return group_agg(table, key_col, num_col, 2);
}

void *strand_csv_group_max(const void *table, int64_t key_col, int64_t num_col) {
    return group_agg(table, key_col, num_col, 3);
}

void *strand_csv_group_count(const void *table, int64_t key_col) {
    return group_agg(table, key_col, -1, 4);
}

static void count_range(int64_t begin, int64_t end, void *ctx, void *acc) {
    StrandCsv *csv = (StrandCsv *)ctx;
    int64_t part = 0;
    for (int64_t i = begin; i < end; i++) {
        int64_t row = csv->cols == 0 ? 0 : i / csv->cols;
        int64_t col = csv->cols == 0 ? 0 : i % csv->cols;
        if (cell_at(csv, row, col)[0] != 0) {
            part++;
        }
    }
    *(int64_t *)acc += part;
}

double strand_csv_min(const void *table) {
    StrandCsv *csv = live(table);
    if (!csv || csv->rows <= 0 || csv->cols <= 0) {
        return NAN;
    }
    double value = NAN;
    int64_t cells = csv->rows * csv->cols;
    for (int64_t i = 0; i < cells; i++) {
        if (isfinite(csv->nums[i]) && (!isfinite(value) || csv->nums[i] < value)) {
            value = csv->nums[i];
        }
    }
    return value;
}

double strand_csv_max(const void *table) {
    StrandCsv *csv = live(table);
    if (!csv || csv->rows <= 0 || csv->cols <= 0) {
        return NAN;
    }
    double value = NAN;
    int64_t cells = csv->rows * csv->cols;
    for (int64_t i = 0; i < cells; i++) {
        if (isfinite(csv->nums[i]) && (!isfinite(value) || csv->nums[i] > value)) {
            value = csv->nums[i];
        }
    }
    return value;
}

double strand_csv_mean(const void *table) {
    double sum = strand_csv_sum(table);
    StrandCsv *csv = live(table);
    if (!csv) {
        return NAN;
    }
    int64_t count = 0;
    int64_t cells = csv->rows * csv->cols;
    for (int64_t i = 0; i < cells; i++) {
        if (isfinite(csv->nums[i])) {
            count++;
        }
    }
    return count == 0 ? NAN : sum / (double)count;
}

int64_t strand_csv_count(const void *table) {
    StrandCsv *csv = live(table);
    if (!csv || csv->cols == 0) {
        return 0;
    }
    int64_t count = 0;
    strand_reduce_add_i64(0, csv->rows * csv->cols, csv, count_range, &count);
    return count;
}

char *strand_html_text(const char *text) {
    text = cstr(text);
    Buf b = {0};
    const char *p = text;
    int skip = 0;
    while (*p) {
        if (*p == '<') {
            const char *q = p + 1;
            int closing = *q == '/';
            if (closing) {
                q++;
            }
            char name[16];
            int ni = 0;
            while (*q && ni < 15 && ((*q >= 'A' && *q <= 'Z') || (*q >= 'a' && *q <= 'z'))) {
                name[ni++] = (char)tolower((unsigned char)*q);
                q++;
            }
            name[ni] = 0;
            int special = strcmp(name, "script") == 0 || strcmp(name, "style") == 0;
            if (special && !closing) {
                skip++;
            }
            const char *end = strchr(p, '>');
            if (!end) {
                break;
            }
            p = end + 1;
            if (special && closing && skip > 0) {
                skip--;
            }
            continue;
        }
        if (skip) {
            p++;
            continue;
        }
        if (*p == '&') {
            if (strncmp(p, "&amp;", 5) == 0) {
                buf_ch(&b, '&');
                p += 5;
            } else if (strncmp(p, "&lt;", 4) == 0) {
                buf_ch(&b, '<');
                p += 4;
            } else if (strncmp(p, "&gt;", 4) == 0) {
                buf_ch(&b, '>');
                p += 4;
            } else if (strncmp(p, "&quot;", 6) == 0) {
                buf_ch(&b, '"');
                p += 6;
            } else if (strncmp(p, "&apos;", 6) == 0) {
                buf_ch(&b, '\'');
                p += 6;
            } else if (strncmp(p, "&nbsp;", 6) == 0) {
                buf_ch(&b, ' ');
                p += 6;
            } else {
                buf_ch(&b, *p);
                p++;
            }
            continue;
        }
        buf_ch(&b, *p);
        p++;
    }
    return buf_finish(&b);
}

static int is_sep(char c) {
    return c == '/' || c == '\\';
}

static int stat_of(const char *path, struct stat *st) {
    return path && stat(path, st) == 0;
}

bool strand_file_exists(const char *path) {
    struct stat st;
    return stat_of(path, &st);
}

bool strand_is_file(const char *path) {
    struct stat st;
    return stat_of(path, &st) && S_ISREG(st.st_mode);
}

bool strand_is_dir(const char *path) {
    struct stat st;
    return stat_of(path, &st) && S_ISDIR(st.st_mode);
}

int64_t strand_file_size(const char *path) {
    struct stat st;
    if (!stat_of(path, &st) || !S_ISREG(st.st_mode)) {
        return -1;
    }
    return (int64_t)st.st_size;
}

int64_t strand_file_modified(const char *path) {
    struct stat st;
    if (!stat_of(path, &st)) {
        return -1;
    }
    return (int64_t)st.st_mtime;
}

int64_t strand_make_folder(const char *path) {
    if (!path || path[0] == 0) {
        return -1;
    }
    if (strand_is_dir(path)) {
        return 0;
    }
    if (strand_file_exists(path)) {
        return -1;
    }
#ifdef _WIN32
    return _mkdir(path) == 0 ? 0 : -1;
#else
    return mkdir(path, 0777) == 0 ? 0 : -1;
#endif
}

int64_t strand_remove_file(const char *path) {
    if (!strand_is_file(path)) {
        return -1;
    }
#ifdef _WIN32
    return DeleteFileA(path) ? 0 : -1;
#else
    return remove(path) == 0 ? 0 : -1;
#endif
}

int64_t strand_remove_folder(const char *path) {
    if (!strand_is_dir(path)) {
        return -1;
    }
#ifdef _WIN32
    return RemoveDirectoryA(path) ? 0 : -1;
#else
    return rmdir(path) == 0 ? 0 : -1;
#endif
}

int64_t strand_touch(const char *path) {
    if (!path) {
        return -1;
    }
    FILE *fp = fopen(path, "ab");
    if (!fp) {
        return -1;
    }
    fclose(fp);
    return 0;
}

int64_t strand_rename(const char *from, const char *to) {
    if (!from || !to) {
        return -1;
    }
#ifdef _WIN32
    return MoveFileExA(from, to, MOVEFILE_COPY_ALLOWED) ? 0 : -1;
#else
    return rename(from, to) == 0 ? 0 : -1;
#endif
}

int64_t strand_copy_file(const char *from, const char *to) {
    if (!strand_is_file(from) || !to) {
        return -1;
    }
#ifdef _WIN32
    return CopyFileA(from, to, FALSE) ? 0 : -1;
#else
    FILE *in = fopen(from, "rb");
    FILE *out = fopen(to, "wb");
    if (!in || !out) {
        if (in) fclose(in);
        if (out) fclose(out);
        return -1;
    }
    char buf[8192];
    size_t n = 0;
    int ok = 1;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) {
            ok = 0;
            break;
        }
    }
    fclose(in);
    fclose(out);
    return ok ? 0 : -1;
#endif
}

static int unsafe_path(const char *path) {
    return !path || path[0] == 0 || strcmp(path, ".") == 0 || strcmp(path, "..") == 0;
}

static int64_t remove_tree_at(const char *path);

static int walk_dir(const char *path, int (*each)(const char *dir, const char *name, int is_dir, void *ctx), void *ctx) {
#ifdef _WIN32
    size_t n = strlen(path);
    char *pat = (char *)malloc(n + 3);
    if (!pat) {
        return 0;
    }
    sprintf(pat, "%s\\*", path);
    WIN32_FIND_DATAA data;
    HANDLE handle = FindFirstFileA(pat, &data);
    free(pat);
    if (handle == INVALID_HANDLE_VALUE) {
        return 0;
    }
    int ok = 1;
    do {
        if (strcmp(data.cFileName, ".") == 0 || strcmp(data.cFileName, "..") == 0) {
            continue;
        }
        int is_dir = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (!each(path, data.cFileName, is_dir, ctx)) {
            ok = 0;
            break;
        }
    } while (FindNextFileA(handle, &data));
    FindClose(handle);
    return ok;
#else
    DIR *dir = opendir(path);
    if (!dir) {
        return 0;
    }
    int ok = 1;
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
            continue;
        }
        char child[4096];
        snprintf(child, sizeof(child), "%s/%s", path, ent->d_name);
        int is_dir = strand_is_dir(child);
        if (!each(path, ent->d_name, is_dir, ctx)) {
            ok = 0;
            break;
        }
    }
    closedir(dir);
    return ok;
#endif
}

static char *join_dir(const char *dir, const char *name) {
    size_t n = strlen(dir);
    int sep = n > 0 && is_sep(dir[n - 1]);
    char *out = (char *)malloc(n + strlen(name) + 2);
    if (!out) {
        return NULL;
    }
    sprintf(out, sep ? "%s%s" : "%s/%s", dir, name);
    return out;
}

static int remove_child(const char *dir, const char *name, int is_dir, void *ctx) {
    (void)ctx;
    char *child = join_dir(dir, name);
    if (!child) {
        return 0;
    }
    int64_t status = is_dir ? remove_tree_at(child) : strand_remove_file(child);
    free(child);
    return status == 0;
}

static int64_t remove_tree_at(const char *path) {
    if (strand_is_file(path)) {
        return strand_remove_file(path);
    }
    if (!strand_is_dir(path)) {
        return -1;
    }
    if (!walk_dir(path, remove_child, NULL)) {
        return -1;
    }
    return strand_remove_folder(path);
}

int64_t strand_remove_tree(const char *path) {
    if (unsafe_path(path)) {
        return -1;
    }
    return remove_tree_at(path);
}

static int copy_child(const char *dir, const char *name, int is_dir, void *ctx) {
    const char *dest = (const char *)ctx;
    char *from = join_dir(dir, name);
    char *to = join_dir(dest, name);
    if (!from || !to) {
        free(from);
        free(to);
        return 0;
    }
    int64_t status = is_dir ? strand_copy_tree(from, to) : strand_copy_file(from, to);
    free(from);
    free(to);
    return status == 0;
}

int64_t strand_copy_tree(const char *from, const char *to) {
    if (strand_is_file(from)) {
        return strand_copy_file(from, to);
    }
    if (!strand_is_dir(from) || strand_make_folder(to) != 0) {
        return -1;
    }
    return walk_dir(from, copy_child, (void *)to) ? 0 : -1;
}

typedef struct {
    char **names;
    char **kinds;
    int64_t count;
    int64_t cap;
    int files;
    int dirs;
} DirList;

static int list_child(const char *dir, const char *name, int is_dir, void *ctx) {
    (void)dir;
    DirList *list = (DirList *)ctx;
    if (is_dir && !list->dirs) {
        return 1;
    }
    if (!is_dir && !list->files) {
        return 1;
    }
    if (list->count + 1 > list->cap) {
        list->cap = list->cap ? list->cap * 2 : 8;
        list->names = (char **)realloc(list->names, (size_t)list->cap * sizeof(char *));
        list->kinds = (char **)realloc(list->kinds, (size_t)list->cap * sizeof(char *));
    }
    if (!list->names || !list->kinds) {
        return 0;
    }
    list->names[list->count] = text_dup(name);
    list->kinds[list->count] = text_dup(is_dir ? "dir" : "file");
    if (!list->names[list->count] || !list->kinds[list->count]) {
        return 0;
    }
    list->count++;
    return 1;
}

static void *list_kind(const char *path, int files, int dirs) {
    if (!strand_is_dir(path)) {
        return NULL;
    }
    DirList list = {0};
    list.files = files;
    list.dirs = dirs;
    if (!walk_dir(path, list_child, &list)) {
        for (int64_t i = 0; i < list.count; i++) {
            strand_data_free(list.names[i]);
            strand_data_free(list.kinds[i]);
        }
        free(list.names);
        free(list.kinds);
        return NULL;
    }
    StrandCsv *csv = csv_blank(list.count + 1, 2);
    if (csv) {
        csv_store(csv, 0, 0, "name");
        csv_store(csv, 0, 1, "kind");
        for (int64_t i = 0; i < list.count; i++) {
            csv_store(csv, i + 1, 0, list.names[i]);
            csv_store(csv, i + 1, 1, list.kinds[i]);
        }
    }
    for (int64_t i = 0; i < list.count; i++) {
        strand_data_free(list.names[i]);
        strand_data_free(list.kinds[i]);
    }
    free(list.names);
    free(list.kinds);
    return csv;
}

void *strand_list_folder(const char *path) {
    return list_kind(path, 1, 1);
}

void *strand_list_files(const char *path) {
    return list_kind(path, 1, 0);
}

void *strand_list_dirs(const char *path) {
    return list_kind(path, 0, 1);
}

typedef struct {
    const char *want;
    char **paths;
    int64_t count;
    int64_t cap;
} FindList;

static int find_child(const char *dir, const char *name, int is_dir, void *ctx) {
    FindList *list = (FindList *)ctx;
    char *child = join_dir(dir, name);
    if (!child) {
        return 0;
    }
    if (!is_dir && strcmp(name, list->want) == 0) {
        if (list->count + 1 > list->cap) {
            list->cap = list->cap ? list->cap * 2 : 8;
            list->paths = (char **)realloc(list->paths, (size_t)list->cap * sizeof(char *));
        }
        list->paths[list->count++] = text_dup(child);
    }
    int ok = 1;
    if (is_dir) {
        ok = walk_dir(child, find_child, list);
    }
    free(child);
    return ok;
}

void *strand_find_files(const char *folder, const char *name) {
    if (!strand_is_dir(folder) || !name) {
        return NULL;
    }
    FindList list = {0};
    list.want = name;
    if (!walk_dir(folder, find_child, &list)) {
        return NULL;
    }
    void *table = one_col("path", list.paths, list.count);
    for (int64_t i = 0; i < list.count; i++) {
        strand_data_free(list.paths[i]);
    }
    free(list.paths);
    return table;
}

static int64_t folder_bytes(const char *path) {
    if (strand_is_file(path)) {
        return strand_file_size(path);
    }
    if (!strand_is_dir(path)) {
        return -1;
    }
    int64_t total = 0;
#ifdef _WIN32
    char *pat = (char *)malloc(strlen(path) + 3);
    sprintf(pat, "%s\\*", path);
    WIN32_FIND_DATAA data;
    HANDLE handle = FindFirstFileA(pat, &data);
    free(pat);
    if (handle == INVALID_HANDLE_VALUE) {
        return -1;
    }
    do {
        if (strcmp(data.cFileName, ".") == 0 || strcmp(data.cFileName, "..") == 0) {
            continue;
        }
        char *child = join_dir(path, data.cFileName);
        int64_t part = folder_bytes(child);
        free(child);
        if (part < 0) {
            FindClose(handle);
            return -1;
        }
        total += part;
    } while (FindNextFileA(handle, &data));
    FindClose(handle);
#else
    DIR *dir = opendir(path);
    if (!dir) {
        return -1;
    }
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
            continue;
        }
        char *child = join_dir(path, ent->d_name);
        int64_t part = folder_bytes(child);
        free(child);
        if (part < 0) {
            closedir(dir);
            return -1;
        }
        total += part;
    }
    closedir(dir);
#endif
    return total;
}

int64_t strand_folder_size(const char *path) {
    return folder_bytes(path);
}

char *strand_current_folder(void) {
#ifdef _WIN32
    DWORD n = GetCurrentDirectoryA(0, NULL);
    char *buf = (char *)malloc(n + 1);
    if (!buf || GetCurrentDirectoryA(n, buf) == 0) {
        free(buf);
        return NULL;
    }
    char *text = text_dup(buf);
    free(buf);
    return text;
#else
    char *buf = getcwd(NULL, 0);
    char *text = text_dup(buf);
    free(buf);
    return text;
#endif
}

int64_t strand_set_folder(const char *path) {
    if (!path) {
        return -1;
    }
#ifdef _WIN32
    return SetCurrentDirectoryA(path) ? 0 : -1;
#else
    return chdir(path) == 0 ? 0 : -1;
#endif
}

static int absolute_path(const char *path) {
    if (!path || path[0] == 0) {
        return 0;
    }
    if (is_sep(path[0])) {
        return 1;
    }
    return path[1] == ':' && is_sep(path[2]);
}

char *strand_path_join(const char *left, const char *right) {
    left = cstr(left);
    right = cstr(right);
    if (absolute_path(right) || left[0] == 0) {
        return text_dup(right);
    }
    size_t n = strlen(left);
    Buf b = {0};
    buf_str(&b, left);
    if (n == 0 || !is_sep(left[n - 1])) {
#ifdef _WIN32
        buf_ch(&b, '\\');
#else
        buf_ch(&b, '/');
#endif
    }
    buf_str(&b, right);
    return buf_finish(&b);
}

static const char *last_sep(const char *path) {
    const char *slash = strrchr(path, '/');
    const char *back = strrchr(path, '\\');
    if (!slash) return back;
    if (!back) return slash;
    return slash > back ? slash : back;
}

char *strand_path_name(const char *path) {
    path = cstr(path);
    const char *sep = last_sep(path);
    return text_dup(sep ? sep + 1 : path);
}

char *strand_path_parent(const char *path) {
    path = cstr(path);
    size_t n = strlen(path);
    while (n > 0 && is_sep(path[n - 1])) {
        n--;
    }
    const char *s = path;
    const char *sep = NULL;
    for (size_t i = 0; i < n; i++) {
        if (is_sep(path[i])) {
            sep = path + i;
        }
    }
    if (!sep) {
        return text_dup(".");
    }
    if (sep == s) {
        return text_new(s, 1);
    }
    return text_new(s, (int64_t)(sep - s));
}

char *strand_path_ext(const char *path) {
    char *name = strand_path_name(path);
    if (!name) {
        return NULL;
    }
    char *dot = strrchr(name, '.');
    char *out = (!dot || dot == name) ? text_dup("") : text_dup(dot + 1);
    strand_data_free(name);
    return out;
}

char *strand_env(const char *name) {
    if (!name) {
        return NULL;
    }
    const char *value = getenv(name);
    return value ? text_dup(value) : NULL;
}

int64_t strand_set_env(const char *name, const char *value) {
    if (!name || !value) {
        return -1;
    }
#ifdef _WIN32
    if (!SetEnvironmentVariableA(name, value)) {
        return -1;
    }
    char *slot = (char *)malloc(strlen(name) + strlen(value) + 2);
    if (!slot) {
        return -1;
    }
    sprintf(slot, "%s=%s", name, value);
    if (_putenv(slot) != 0) {
        return -1;
    }
    return 0;
#else
    return setenv(name, value, 1) == 0 ? 0 : -1;
#endif
}

void *strand_list_env(void) {
#ifdef _WIN32
    char *block = GetEnvironmentStringsA();
    if (!block) {
        return NULL;
    }
    char **names = NULL;
    char **vals = NULL;
    int64_t count = 0;
    int64_t cap = 0;
    for (char *p = block; *p; ) {
        char *eq = strchr(p, '=');
        size_t n = strlen(p);
        if (eq && p[0] != '=') {
            if (count + 1 > cap) {
                cap = cap ? cap * 2 : 8;
                names = (char **)realloc(names, (size_t)cap * sizeof(char *));
                vals = (char **)realloc(vals, (size_t)cap * sizeof(char *));
            }
            names[count] = text_new(p, (int64_t)(eq - p));
            vals[count] = text_dup(eq + 1);
            count++;
        }
        p += n + 1;
    }
    FreeEnvironmentStringsA(block);
    StrandCsv *csv = csv_blank(count + 1, 2);
    if (csv) {
        csv_store(csv, 0, 0, "name");
        csv_store(csv, 0, 1, "value");
        for (int64_t i = 0; i < count; i++) {
            csv_store(csv, i + 1, 0, names[i]);
            csv_store(csv, i + 1, 1, vals[i]);
        }
    }
    for (int64_t i = 0; i < count; i++) {
        strand_data_free(names[i]);
        strand_data_free(vals[i]);
    }
    free(names);
    free(vals);
    return csv;
#else
    extern char **environ;
    int64_t count = 0;
    for (char **p = environ; p && *p; p++) count++;
    StrandCsv *csv = csv_blank(count + 1, 2);
    if (!csv) return NULL;
    csv_store(csv, 0, 0, "name");
    csv_store(csv, 0, 1, "value");
    int64_t row = 1;
    for (char **p = environ; p && *p; p++) {
        char *eq = strchr(*p, '=');
        if (!eq) continue;
        char *name = text_new(*p, (int64_t)(eq - *p));
        csv_store(csv, row, 0, name);
        csv_store(csv, row, 1, eq + 1);
        strand_data_free(name);
        row++;
    }
    return csv;
#endif
}

char *strand_hostname(void) {
#ifdef _WIN32
    char buf[256];
    DWORD n = 255;
    if (!GetComputerNameA(buf, &n)) {
        return text_dup("");
    }
    return text_dup(buf);
#else
    char buf[256];
    if (gethostname(buf, sizeof(buf)) != 0) {
        return text_dup("");
    }
    buf[255] = 0;
    return text_dup(buf);
#endif
}

char *strand_user_name(void) {
#ifdef _WIN32
    char buf[256];
    DWORD n = 255;
    if (GetUserNameA(buf, &n)) {
        return text_dup(buf);
    }
#endif
    const char *user = getenv("USERNAME");
    if (!user) {
        user = getenv("USER");
    }
    return text_dup(user ? user : "");
}

char *strand_os_name(void) {
#ifdef _WIN32
    return text_dup("windows");
#else
    return text_dup("posix");
#endif
}

int64_t strand_cpu_count(void) {
#ifdef _WIN32
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    return info.dwNumberOfProcessors > 0 ? (int64_t)info.dwNumberOfProcessors : 1;
#else
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n > 0 ? (int64_t)n : 1;
#endif
}

#ifndef STRAND_CUDA
int64_t strand_gpu_cores(void) {
    return 0;
}

void strand_gpu_charge(int64_t us) {
    (void)us;
}

int strand_gpu_scale(double *nums, int64_t rows, int64_t cols, int64_t col, double amount, int add, int64_t begin, int64_t end) {
    (void)nums; (void)rows; (void)cols; (void)col; (void)amount; (void)add; (void)begin; (void)end;
    return 0;
}

int strand_gpu_filter(const double *nums, int64_t rows, int64_t cols, int64_t col, int op, double lo, double hi, uint8_t *hit, int64_t begin, int64_t end) {
    (void)nums; (void)rows; (void)cols; (void)col; (void)op; (void)lo; (void)hi; (void)hit; (void)begin; (void)end;
    return 0;
}

int strand_gpu_map(const double *nums, int64_t rows, int64_t cols, int64_t col, int kind, double extra, double extra2, double *next, int64_t begin, int64_t end) {
    (void)nums; (void)rows; (void)cols; (void)col; (void)kind; (void)extra; (void)extra2; (void)next; (void)begin; (void)end;
    return 0;
}
#endif

int64_t strand_cpu_share(int64_t n) {
    if (n < 2) {
        return n;
    }
    int64_t cpus = strand_cpu_count();
    if (cpus < 1) {
        cpus = 1;
    }
    int64_t gpus = strand_gpu_cores();
    if (gpus <= 0) {
        return n;
    }
    int64_t share = (n * cpus) / (cpus + gpus);
    if (share < 1) {
        share = 1;
    }
    if (share >= n) {
        share = n - 1;
    }
    return share;
}

char *strand_run(const char *command, const char *input) {
    if (!command || command[0] == 0) {
        return NULL;
    }
#ifdef _WIN32
    SECURITY_ATTRIBUTES sa;
    memset(&sa, 0, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE in_r = NULL, in_w = NULL, out_r = NULL, out_w = NULL;
    if (!CreatePipe(&out_r, &out_w, &sa, 0) || !CreatePipe(&in_r, &in_w, &sa, 0)) {
        return NULL;
    }
    SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(in_w, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = in_r;
    si.hStdOutput = out_w;
    si.hStdError = out_w;
    char *cmd = (char *)malloc(strlen(command) + 1);
    if (!cmd) {
        return NULL;
    }
    memcpy(cmd, command, strlen(command) + 1);
    BOOL started = CreateProcessA(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    free(cmd);
    CloseHandle(in_r);
    CloseHandle(out_w);
    if (!started) {
        CloseHandle(in_w);
        CloseHandle(out_r);
        return NULL;
    }
    if (input) {
        DWORD wrote = 0;
        WriteFile(in_w, input, (DWORD)strlen(input), &wrote, NULL);
    }
    CloseHandle(in_w);
    Buf b = {0};
    int waited = 0;
    for (;;) {
        DWORD avail = 0;
        if (!PeekNamedPipe(out_r, NULL, 0, NULL, &avail, NULL)) {
            break;
        }
        if (avail == 0) {
            if (WaitForSingleObject(pi.hProcess, 50) == WAIT_OBJECT_0) {
                if (!PeekNamedPipe(out_r, NULL, 0, NULL, &avail, NULL) || avail == 0) {
                    break;
                }
            } else {
                waited += 50;
                if (waited > 30000) {
                    TerminateProcess(pi.hProcess, 1);
                    break;
                }
                continue;
            }
        }
        char tmp[4096];
        DWORD got = 0;
        DWORD take = avail > sizeof(tmp) ? (DWORD)sizeof(tmp) : avail;
        if (!ReadFile(out_r, tmp, take, &got, NULL) || got == 0) {
            break;
        }
        if (!buf_add(&b, tmp, got)) {
            break;
        }
    }
    WaitForSingleObject(pi.hProcess, 1000);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(out_r);
    return buf_finish(&b);
#else
    (void)input;
    FILE *pipe = popen(command, "r");
    if (!pipe) {
        return NULL;
    }
    Buf b = {0};
    char tmp[4096];
    size_t n = 0;
    while ((n = fread(tmp, 1, sizeof(tmp), pipe)) > 0) {
        if (!buf_add(&b, tmp, n)) {
            break;
        }
    }
    pclose(pipe);
    return buf_finish(&b);
#endif
}

static int kind_listed(const char *kind, const char *list) {
    char needle[80];
    if (!kind || !kind[0] || strlen(kind) > 64) {
        return 0;
    }
    snprintf(needle, sizeof(needle), " %s ", kind);
    return strstr(list, needle) != NULL;
}

static void kind_canon(const char *in, char *out, size_t cap) {
    size_t i = 0;
    if (!in) {
        in = "";
    }
    if (in[0] == '.') {
        in++;
    }
    for (; in[i] && i + 1 < cap; i++) {
        out[i] = (char)tolower((unsigned char)in[i]);
    }
    out[i] = 0;
    if (!strcmp(out, "txt") || !strcmp(out, "text")) {
        snprintf(out, cap, "text");
    } else if (!strcmp(out, "htm") || !strcmp(out, "xhtml")) {
        snprintf(out, cap, "html");
    } else if (!strcmp(out, "yml")) {
        snprintf(out, cap, "yaml");
    } else if (!strcmp(out, "tab")) {
        snprintf(out, cap, "tsv");
    } else if (!strcmp(out, "xlsm")) {
        snprintf(out, cap, "xlsx");
    } else if (!strcmp(out, "jpg")) {
        snprintf(out, cap, "jpeg");
    } else if (!strcmp(out, "markdown")) {
        snprintf(out, cap, "md");
    } else if (!strcmp(out, "nb") || !strcmp(out, "notebook")) {
        snprintf(out, cap, "ipynb");
    }
}

static const char *path_extension(const char *path) {
    const char *base = path ? path : "";
    const char *dot = NULL;
    const char *p;
    for (p = base; *p; p++) {
        if (*p == '/' || *p == '\\') {
            base = p + 1;
            dot = NULL;
        } else if (*p == '.') {
            dot = p;
        }
    }
    if (!dot || dot == base || dot[1] == 0) {
        return "";
    }
    return dot + 1;
}

static int looks_like_text(const uint8_t *bytes, int64_t n) {
    int64_t i;
    int64_t bad = 0;
    if (n > 8192) {
        n = 8192;
    }
    if (n <= 0) {
        return 1;
    }
    for (i = 0; i < n; i++) {
        unsigned char c = bytes[i];
        if (c == 0) {
            return 0;
        }
        if (c < 9 || (c > 13 && c < 32)) {
            bad++;
        }
    }
    return bad * 20 < n;
}

static char *open_text_bytes(const char *path, const char *extra, int binary) {
    int64_t n = 0;
    uint8_t *raw;
    int text;
    if (binary) {
        return strand_open_bytes(path);
    }
    if (extra && extra[0]) {
        return strand_open_text_enc(path, extra);
    }
    raw = strand_read_file(path, &n);
    if (!raw) {
        return NULL;
    }
    text = looks_like_text(raw, n);
    free(raw);
    if (text) {
        return strand_open_text(path);
    }
    return strand_open_bytes(path);
}

static void *open_table_kind(const char *kind, const char *path, const char *extra) {
    int enc = extra && extra[0];
    if (!strcmp(kind, "csv")) {
        return enc ? strand_open_csv_enc(path, extra) : strand_open_csv(path);
    }
    if (!strcmp(kind, "tsv")) {
        return enc ? strand_open_tsv_enc(path, extra) : strand_open_tsv(path);
    }
    if (!strcmp(kind, "ini")) {
        return enc ? strand_open_ini_enc(path, extra) : strand_open_ini(path);
    }
    if (!strcmp(kind, "json")) {
        return enc ? strand_open_json_enc(path, extra) : strand_open_json(path);
    }
    if (!strcmp(kind, "xlsx")) {
        return strand_open_xlsx(path, enc ? extra : NULL);
    }
    return strand_list_zip(path);
}

static char *table_as_text(const char *kind, void *table) {
    char *text;
    if (!table) {
        return NULL;
    }
    if (!strcmp(kind, "ini")) {
        text = strand_ini_text(table);
    } else if (!strcmp(kind, "json")) {
        text = strand_json_text(table);
    } else if (!strcmp(kind, "tsv")) {
        text = strand_tsv_text(table);
    } else {
        text = strand_csv_text(table);
    }
    strand_csv_free(table);
    return text;
}

static int buf_utf8(Buf *b, unsigned cp) {
    unsigned char tmp[3];
    if (cp < 0x80) {
        return buf_ch(b, (char)cp);
    }
    if (cp < 0x800) {
        tmp[0] = (unsigned char)(0xC0 | (cp >> 6));
        tmp[1] = (unsigned char)(0x80 | (cp & 0x3F));
        return buf_add(b, tmp, 2);
    }
    tmp[0] = (unsigned char)(0xE0 | (cp >> 12));
    tmp[1] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
    tmp[2] = (unsigned char)(0x80 | (cp & 0x3F));
    return buf_add(b, tmp, 3);
}

static const char *skip_ws(const char *s) {
    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') {
        s++;
    }
    return s;
}

static int take_json_string(const char **pp, Buf *out) {
    const char *s = *pp;
    if (*s != '"') {
        return 0;
    }
    s++;
    while (*s && *s != '"') {
        unsigned char c = (unsigned char)*s++;
        if (c == '\\') {
            if (!*s) {
                return 0;
            }
            c = (unsigned char)*s++;
            if (c == 'n') {
                c = '\n';
            } else if (c == 't') {
                c = '\t';
            } else if (c == 'r') {
                c = '\r';
            } else if (c == 'b') {
                c = '\b';
            } else if (c == 'f') {
                c = '\f';
            } else if (c == 'u') {
                unsigned cp = 0;
                int i;
                for (i = 0; i < 4; i++) {
                    char h;
                    if (!*s) {
                        return 0;
                    }
                    h = *s++;
                    cp <<= 4;
                    if (h >= '0' && h <= '9') {
                        cp += (unsigned)(h - '0');
                    } else if (h >= 'a' && h <= 'f') {
                        cp += (unsigned)(h - 'a' + 10);
                    } else if (h >= 'A' && h <= 'F') {
                        cp += (unsigned)(h - 'A' + 10);
                    } else {
                        return 0;
                    }
                }
                if (!buf_utf8(out, cp)) {
                    return 0;
                }
                continue;
            }
        }
        if (!buf_ch(out, (char)c)) {
            return 0;
        }
    }
    if (*s != '"') {
        return 0;
    }
    *pp = s + 1;
    return 1;
}

static int take_json_text(const char **pp, Buf *out) {
    const char *s = skip_ws(*pp);
    if (*s == '"') {
        *pp = s;
        return take_json_string(pp, out);
    }
    if (*s != '[') {
        return 0;
    }
    s++;
    for (;;) {
        int any = out->len > 0;
        s = skip_ws(s);
        if (*s == ']') {
            *pp = s + 1;
            return 1;
        }
        if (any) {
            if (*s != ',') {
                return 0;
            }
            s = skip_ws(s + 1);
        }
        *pp = s;
        if (!take_json_string(pp, out)) {
            return 0;
        }
        s = *pp;
    }
}

static char *notebook_code(const char *path) {
    int64_t n = 0;
    uint8_t *raw = strand_read_file(path, &n);
    char *json;
    const char *p;
    Buf out = {0};
    int saw_cell = 0;
    if (!raw) {
        return NULL;
    }
    json = text_new((const char *)raw, n);
    free(raw);
    if (!json) {
        return NULL;
    }
    p = json;
    while ((p = strstr(p, "\"cell_type\"")) != NULL) {
        Buf kind = {0};
        Buf cell = {0};
        const char *s = skip_ws(p + 11);
        const char *src;
        const char *next;
        int is_code;
        if (*s != ':') {
            p += 11;
            continue;
        }
        s = skip_ws(s + 1);
        if (!take_json_string(&s, &kind)) {
            p += 11;
            buf_free(&kind);
            continue;
        }
        saw_cell = 1;
        is_code = kind.data && kind.len == 4 && memcmp(kind.data, "code", 4) == 0;
        buf_free(&kind);
        p = s;
        if (!is_code) {
            continue;
        }
        next = strstr(p, "\"cell_type\"");
        src = strstr(p, "\"source\"");
        if (!src || (next && src > next)) {
            continue;
        }
        s = skip_ws(src + 8);
        if (*s != ':') {
            p = src + 8;
            continue;
        }
        s = skip_ws(s + 1);
        if (!take_json_text(&s, &cell)) {
            buf_free(&cell);
            p = src + 8;
            continue;
        }
        if (cell.data && cell.len) {
            if (out.len && out.data[out.len - 1] != '\n' && !buf_ch(&out, '\n')) {
                buf_free(&cell);
                break;
            }
            if (!buf_add(&out, cell.data, cell.len)) {
                buf_free(&cell);
                break;
            }
        }
        buf_free(&cell);
        p = s;
    }
    if (!saw_cell) {
        buf_free(&out);
        return json;
    }
    strand_data_free(json);
    if (!out.data) {
        return text_new("", 0);
    }
    return buf_finish(&out);
}

void *strand_open_type(const char *kind, const char *path, const char *extra, int as_text) {
    char name[64];
    static const char *tables = " csv tsv ini json xlsx zip jar war ear apk cbz ";
    static const char *textual =
        " text html md yaml xml svg jsonl ndjson cfg conf env properties "
        " log rst adoc asciidoc tex latex bib srt vtt ics vcf diff patch "
        " sql graphql proto css scss less "
        " c h hh hpp hxx cpp cc cxx rs py pyw pyi js mjs cjs ts tsx jsx "
        " java kt kts scala go rb php pl pm lua r jl sh bash zsh fish ps1 "
        " bat cmd vue svelte toml makefile cmake dockerfile gitignore "
        " mts cts psm1 sc swift dart ex exs hs lhs ml fs fsx cr nim zig "
        " d v odin f f90 f95 for awk tcl lisp lsp scm raku groovy erl ";
    static const char *binary =
        " png jpeg gif bmp webp ico tif tiff heic heif avif psd "
        " mp3 wav flac aac ogg m4a wma aiff opus "
        " mp4 mov avi mkv webm wmv flv mpeg mpg m4v "
        " 7z rar gz gzip bz2 xz tar tgz "
        " exe dll so dylib bin o obj class wasm pyc "
        " ttf otf woff woff2 sqlite db dbf mdb iso img dmg "
        " doc xls ppt pptx swf blend ";
    if (!kind || !kind[0]) {
        kind = path_extension(path);
    }
    kind_canon(kind, name, sizeof(name));
    if (kind_listed(name, tables)) {
        void *table = open_table_kind(name, path, extra);
        if (as_text) {
            return table_as_text(name, table);
        }
        return table;
    }
    if (!strcmp(name, "docx")) {
        return strand_open_docx(path);
    }
    if (!strcmp(name, "pdf")) {
        return strand_open_pdf(path);
    }
    if (!strcmp(name, "ipynb")) {
        return notebook_code(path);
    }
    if (kind_listed(name, textual)) {
        return extra && extra[0] ? strand_open_text_enc(path, extra) : strand_open_text(path);
    }
    return open_text_bytes(path, extra, kind_listed(name, binary));
}

static int regular_file(const char *path) {
    struct stat st;
    return stat_of(path, &st) && (st.st_mode & S_IFMT) == S_IFREG;
}

static int copy_path(char *out, size_t cap, const char *path) {
    size_t n = strlen(path);
    if (n + 1 > cap) {
        return 0;
    }
    memcpy(out, path, n + 1);
    return 1;
}

static int path_exists(const char *path) {
#ifdef _WIN32
    DWORD attr = GetFileAttributesA(path);
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
#else
    return regular_file(path);
#endif
}

static void path_dir(const char *path, char *out, size_t cap) {
    const char *slash = NULL;
    const char *p;
    size_t n;
    for (p = path; *p; p++) {
        if (is_sep(*p)) {
            slash = p;
        }
    }
    if (!slash) {
        snprintf(out, cap, ".");
        return;
    }
    n = (size_t)(slash - path);
    if (n + 1 > cap) {
        n = cap - 1;
    }
    memcpy(out, path, n);
    out[n] = 0;
    if (!out[0]) {
        snprintf(out, cap, ".");
    }
}

static void path_stem(const char *path, char *out, size_t cap) {
    const char *base = path;
    const char *dot = NULL;
    const char *p;
    size_t n;
    for (p = path; *p; p++) {
        if (is_sep(*p)) {
            base = p + 1;
            dot = NULL;
        } else if (*p == '.') {
            dot = p;
        }
    }
    if (!dot || dot == base) {
        dot = p;
    }
    n = (size_t)(dot - base);
    if (n + 1 > cap) {
        n = cap - 1;
    }
    memcpy(out, base, n);
    out[n] = 0;
}

static int beside(const char *full, const char *filename, char *out, size_t cap) {
    size_t n = strlen(full);
    size_t dir = n;
    size_t name = strlen(filename);
    while (dir > 0 && !is_sep(full[dir - 1])) {
        dir--;
    }
    if (dir + name + 1 > cap) {
        return 0;
    }
    memcpy(out, full, dir);
    memcpy(out + dir, filename, name + 1);
    return path_exists(out);
}

#ifdef _WIN32
static int find_named(const char *root, const char *rel, char *out, size_t cap) {
    char pattern[1024];
    WIN32_FIND_DATAA fd;
    HANDLE h;
    snprintf(pattern, sizeof(pattern), "%s\\*", root);
    h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        return 0;
    }
    do {
        char candidate[1024];
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 || fd.cFileName[0] == '.') {
            continue;
        }
        snprintf(candidate, sizeof(candidate), "%s\\%s\\%s", root, fd.cFileName, rel);
        if (path_exists(candidate) && copy_path(out, cap, candidate)) {
            FindClose(h);
            return 1;
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return 0;
}

static int find_gcc_exe(char *out, size_t cap) {
    char local[MAX_PATH];
    char root[MAX_PATH];
    DWORD n = GetEnvironmentVariableA("LOCALAPPDATA", local, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        snprintf(root, sizeof(root), "%s\\Microsoft\\WinGet\\Packages", local);
        if (find_named(root, "mingw64\\bin\\gcc.exe", out, cap)) {
            return 1;
        }
    }
    return find_named("C:\\Program Files\\WinLibs", "mingw64\\bin\\gcc.exe", out, cap);
}
#endif

static int find_tool(const char *name, char *out, size_t cap) {
#ifdef _WIN32
    DWORD n;
    char gcc[1024];
    char home[MAX_PATH];
    char candidate[MAX_PATH];
    if (!name || !name[0]) {
        return 0;
    }
    n = SearchPathA(NULL, name, ".exe", (DWORD)cap, out, NULL);
    if (n > 0 && n < cap) {
        return 1;
    }
    if (!strcmp(name, "gcc") || !strcmp(name, "g++") || !strcmp(name, "gfortran")) {
        if (!find_gcc_exe(gcc, sizeof(gcc))) {
            return 0;
        }
        if (!strcmp(name, "gcc")) {
            return copy_path(out, cap, gcc);
        }
        snprintf(candidate, sizeof(candidate), "%s.exe", name);
        return beside(gcc, candidate, out, cap);
    }
    if (!strcmp(name, "rustc") && GetEnvironmentVariableA("USERPROFILE", home, MAX_PATH) > 0) {
        snprintf(candidate, sizeof(candidate), "%s\\.cargo\\bin\\rustc.exe", home);
        if (path_exists(candidate)) {
            return copy_path(out, cap, candidate);
        }
    }
    if (!strcmp(name, "bash") && path_exists("C:\\Program Files\\Git\\bin\\bash.exe")) {
        return copy_path(out, cap, "C:\\Program Files\\Git\\bin\\bash.exe");
    }
    return 0;
#else
    (void)path_exists;
    return name && name[0] && copy_path(out, cap, name);
#endif
}

static int append_arg(Buf *b, const char *s) {
    const char *p;
    int quote = 0;
    if (!s) {
        s = "";
    }
    if (b->len && !buf_ch(b, ' ')) {
        return 0;
    }
    for (p = s; *p; p++) {
        if (*p == ' ' || *p == '\t' || *p == '"' || *p == '&' || *p == '|' || *p == '<' || *p == '>') {
            quote = 1;
            break;
        }
    }
    if (!quote) {
        return buf_str(b, s);
    }
    if (!buf_ch(b, '"')) {
        return 0;
    }
    for (p = s; *p; p++) {
        if (*p == '"') {
            if (!buf_str(b, "\\\"")) {
                return 0;
            }
        } else if (!buf_ch(b, *p)) {
            return 0;
        }
    }
    return buf_ch(b, '"');
}

static char *run_fail(const char *path, const char *why) {
    Buf b = {0};
    const char *base = path ? path : "";
    const char *name = base;
    const char *p;
    for (p = base; *p; p++) {
        if (is_sep(*p)) {
            name = p + 1;
        }
    }
    buf_str(&b, "could not run ");
    buf_str(&b, name[0] ? name : path);
    buf_str(&b, ": ");
    buf_str(&b, why);
    buf_ch(&b, '\n');
    return buf_finish(&b);
}

static char *missing_tool(const char *path, const char *tool) {
    char why[160];
    snprintf(why, sizeof(why), "%s was not found", tool ? tool : "the tool");
    return run_fail(path, why);
}

static int make_temp(const char *suffix, char *out, size_t cap) {
    static int seq = 0;
    seq++;
#ifdef _WIN32
    char dir[MAX_PATH];
    if (!GetTempPathA(MAX_PATH, dir)) {
        return 0;
    }
    snprintf(out, cap, "%sstrandrun_%lu_%d%s", dir, (unsigned long)GetCurrentProcessId(), seq, suffix);
    return 1;
#else
    snprintf(out, cap, "/tmp/strandrun_%d_%d%s", (int)getpid(), seq, suffix);
    return 1;
#endif
}

static void remove_path(const char *path) {
    if (!path || !path[0]) {
        return;
    }
#ifdef _WIN32
    DeleteFileA(path);
#else
    unlink(path);
#endif
}

static int write_temp(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    if (!f) {
        return 0;
    }
    if (text) {
        fputs(text, f);
    }
    fclose(f);
    return 1;
}

static char *call_run(const char *cmd, const char *toolpath, int with_gcc, const char *input) {
#ifdef _WIN32
    char dir[1024];
    char gcc[1024];
    char gccdir[1024];
    char *old = NULL;
    char *neu = NULL;
    char *out;
    DWORD need;
    dir[0] = 0;
    gccdir[0] = 0;
    if (toolpath && strchr(toolpath, '\\')) {
        path_dir(toolpath, dir, sizeof(dir));
    }
    if (with_gcc && find_tool("gcc", gcc, sizeof(gcc))) {
        path_dir(gcc, gccdir, sizeof(gccdir));
    }
    need = GetEnvironmentVariableA("PATH", NULL, 0);
    if (need > 0 && need < 1000000) {
        old = (char *)malloc(need);
        if (old && GetEnvironmentVariableA("PATH", old, need) == 0) {
            old[0] = 0;
        }
    }
    if (dir[0] || gccdir[0]) {
        size_t bytes = strlen(dir) + strlen(gccdir) + (old ? strlen(old) : 0) + 8;
        neu = (char *)malloc(bytes);
        if (neu) {
            snprintf(neu, bytes, "%s%s%s%s%s", dir, dir[0] ? ";" : "", gccdir, (dir[0] || gccdir[0]) && old && old[0] ? ";" : "", old ? old : "");
            SetEnvironmentVariableA("PATH", neu);
        }
    }
    out = strand_run(cmd, input);
    if (old) {
        SetEnvironmentVariableA("PATH", old);
        free(old);
    }
    free(neu);
    return out;
#else
    (void)toolpath;
    (void)with_gcc;
    return strand_run(cmd, input);
#endif
}

static char *finish_cmd(Buf *b, const char *toolpath, const char *path, const char *why, int with_gcc) {
    char *out;
    if (!b->data) {
        return run_fail(path, why);
    }
    out = call_run(b->data, toolpath, with_gcc, NULL);
    buf_free(b);
    if (!out) {
        return run_fail(path, why);
    }
    return out;
}

static char *run_tool(const char *tool, const char *flags, const char *path, const char *extra) {
    char toolpath[1024];
    Buf b = {0};
    if (!find_tool(tool, toolpath, sizeof(toolpath))) {
        return missing_tool(path, tool);
    }
    if (!append_arg(&b, toolpath) || (flags && flags[0] && (!buf_ch(&b, ' ') || !buf_str(&b, flags))) || !append_arg(&b, path)) {
        buf_free(&b);
        return run_fail(path, "could not build the command");
    }
    if (extra && extra[0] && (!buf_ch(&b, ' ') || !buf_str(&b, extra))) {
        buf_free(&b);
        return run_fail(path, "could not build the command");
    }
    return finish_cmd(&b, toolpath, path, "the program did not start", !strcmp(tool, "rustc"));
}

static char *compile_run(const char *tool, const char *flags, const char *path, const char *extra) {
    char toolpath[1024];
    char exe[1024];
    Buf b = {0};
    char *log;
    char *out;
    const char *used = tool;
    if (!find_tool(tool, toolpath, sizeof(toolpath))) {
        if (!strcmp(tool, "gcc") && find_tool("clang", toolpath, sizeof(toolpath))) {
            used = "clang";
        } else if (!strcmp(tool, "g++") && find_tool("clang++", toolpath, sizeof(toolpath))) {
            used = "clang++";
        } else {
            return missing_tool(path, tool);
        }
    }
    if (!make_temp(".exe", exe, sizeof(exe))) {
        return run_fail(path, "could not create a temporary program");
    }
    if (!append_arg(&b, toolpath) || (flags && flags[0] && (!buf_ch(&b, ' ') || !buf_str(&b, flags))) || !buf_str(&b, " -o ") || !append_arg(&b, exe) || !append_arg(&b, path)) {
        buf_free(&b);
        remove_path(exe);
        return run_fail(path, "could not build the command");
    }
    log = call_run(b.data, toolpath, 1, NULL);
    buf_free(&b);
    if (!regular_file(exe)) {
        remove_path(exe);
        if (log && log[0]) {
            return log;
        }
        strand_data_free(log);
        return run_fail(path, "the compile failed");
    }
    strand_data_free(log);
    if (!append_arg(&b, exe) || (extra && extra[0] && (!buf_ch(&b, ' ') || !buf_str(&b, extra)))) {
        buf_free(&b);
        remove_path(exe);
        return run_fail(path, "could not build the command");
    }
    out = call_run(b.data, exe, 0, NULL);
    buf_free(&b);
    remove_path(exe);
    (void)used;
    if (!out) {
        return run_fail(path, "the program did not start");
    }
    return out;
}

static char *run_java(const char *path, const char *extra) {
    char javac[1024];
    char java[1024];
    char dir[1024];
    char stem[256];
    char classfile[1200];
    Buf b = {0};
    char *log;
    char *out;
    if (!find_tool("javac", javac, sizeof(javac))) {
        return missing_tool(path, "javac");
    }
    if (!find_tool("java", java, sizeof(java))) {
        return missing_tool(path, "java");
    }
    path_dir(path, dir, sizeof(dir));
    path_stem(path, stem, sizeof(stem));
    if (!strcmp(dir, ".")) {
        snprintf(classfile, sizeof(classfile), "%s.class", stem);
    } else {
#ifdef _WIN32
        snprintf(classfile, sizeof(classfile), "%s\\%s.class", dir, stem);
#else
        snprintf(classfile, sizeof(classfile), "%s/%s.class", dir, stem);
#endif
    }
    if (!append_arg(&b, javac) || !append_arg(&b, path)) {
        buf_free(&b);
        return run_fail(path, "could not build the command");
    }
    log = call_run(b.data, javac, 0, NULL);
    buf_free(&b);
    if (!regular_file(classfile)) {
        if (log && log[0]) {
            return log;
        }
        strand_data_free(log);
        return run_fail(path, "the compile failed");
    }
    strand_data_free(log);
    if (!append_arg(&b, java) || !buf_str(&b, " -cp ") || !append_arg(&b, dir) || !append_arg(&b, stem) || (extra && extra[0] && (!buf_ch(&b, ' ') || !buf_str(&b, extra)))) {
        buf_free(&b);
        remove_path(classfile);
        return run_fail(path, "could not build the command");
    }
    out = call_run(b.data, java, 0, NULL);
    buf_free(&b);
    remove_path(classfile);
    if (!out) {
        return run_fail(path, "the program did not start");
    }
    return out;
}

static const char *NOTEBOOK_PY =
    "import json, sys\n"
    "path = sys.argv[1]\n"
    "with open(path, encoding='utf-8') as handle:\n"
    "    nb = json.load(handle)\n"
    "scope = {'__name__': '__main__'}\n"
    "for cell in nb.get('cells', []):\n"
    "    if cell.get('cell_type') != 'code':\n"
    "        continue\n"
    "    src = cell.get('source', '')\n"
    "    if isinstance(src, list):\n"
    "        src = ''.join(src)\n"
    "    kept = []\n"
    "    for line in src.splitlines(True):\n"
    "        stripped = line.lstrip()\n"
    "        if stripped.startswith('%') or stripped.startswith('!'):\n"
    "            continue\n"
    "        kept.append(line)\n"
    "    body = ''.join(kept)\n"
    "    if body.strip():\n"
    "        exec(body, scope)\n";

static char *run_notebook(const char *path, const char *extra) {
    char python[1024];
    char script[1024];
    Buf b = {0};
    char *out;
    if (!find_tool("python", python, sizeof(python))) {
        return missing_tool(path, "python");
    }
    if (!make_temp(".py", script, sizeof(script)) || !write_temp(script, NOTEBOOK_PY)) {
        remove_path(script);
        return run_fail(path, "could not create a temporary script");
    }
    if (!append_arg(&b, python) || !append_arg(&b, script) || !append_arg(&b, path) || (extra && extra[0] && (!buf_ch(&b, ' ') || !buf_str(&b, extra)))) {
        buf_free(&b);
        remove_path(script);
        return run_fail(path, "could not build the command");
    }
    out = call_run(b.data, python, 0, NULL);
    buf_free(&b);
    remove_path(script);
    if (!out) {
        return run_fail(path, "the notebook did not start");
    }
    return out;
}

static char *run_script(const char *tool, const char *flags, const char *path, const char *extra) {
    return run_tool(tool, flags, path, extra);
}

static int shebang_tool(const char *path, char *tool, size_t cap) {
    FILE *f = fopen(path, "rb");
    char line[512];
    char *p;
    char *end;
    char *name;
    if (!f) {
        return 0;
    }
    if (!fgets(line, sizeof(line), f)) {
        fclose(f);
        return 0;
    }
    fclose(f);
    if (line[0] != '#' || line[1] != '!') {
        return 0;
    }
    p = line + 2;
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    end = p;
    while (*end && *end != ' ' && *end != '\t' && *end != '\r' && *end != '\n') {
        end++;
    }
    *end = 0;
    name = p;
    for (p = name; *p; p++) {
        if (is_sep(*p)) {
            name = p + 1;
        }
    }
    if (!strcmp(name, "env")) {
        if (end >= line + sizeof(line) - 1) {
            return 0;
        }
        p = end + 1;
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        name = p;
        while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
            p++;
        }
        *p = 0;
    }
    if (!name[0]) {
        return 0;
    }
    if (!strncmp(name, "python", 6)) {
        return copy_path(tool, cap, "python");
    }
    return copy_path(tool, cap, name);
}

static const char *run_alias(const char *kind) {
    if (!strcmp(kind, "python") || !strcmp(kind, "pyw") || !strcmp(kind, "pyi")) {
        return "py";
    }
    if (!strcmp(kind, "notebook") || !strcmp(kind, "nb")) {
        return "ipynb";
    }
    if (!strcmp(kind, "rust")) {
        return "rs";
    }
    if (!strcmp(kind, "javascript") || !strcmp(kind, "mjs") || !strcmp(kind, "cjs")) {
        return "js";
    }
    if (!strcmp(kind, "typescript") || !strcmp(kind, "tsx") || !strcmp(kind, "jsx") || !strcmp(kind, "mts") || !strcmp(kind, "cts")) {
        return "ts";
    }
    if (!strcmp(kind, "ruby")) {
        return "rb";
    }
    if (!strcmp(kind, "perl") || !strcmp(kind, "pm")) {
        return "pl";
    }
    if (!strcmp(kind, "golang")) {
        return "go";
    }
    if (!strcmp(kind, "cplusplus") || !strcmp(kind, "cc") || !strcmp(kind, "cxx") || !strcmp(kind, "hpp") || !strcmp(kind, "hxx")) {
        return "cpp";
    }
    if (!strcmp(kind, "hh")) {
        return "c";
    }
    return kind;
}

typedef struct {
    const char *kind;
    int act;
    const char *tool;
    const char *flags;
} RunRow;

enum { ACT_TOOL = 1, ACT_COMPILE, ACT_JAVA, ACT_NOTEBOOK, ACT_PS, ACT_CMD };

static const RunRow *run_row(const char *kind) {
    static const RunRow rows[] = {
        {"py", ACT_TOOL, "python", ""},
        {"ipynb", ACT_NOTEBOOK, "python", ""},
        {"js", ACT_TOOL, "node", ""},
        {"ts", ACT_TOOL, "node", "--experimental-strip-types"},
        {"rs", ACT_COMPILE, "rustc", "-O"},
        {"c", ACT_COMPILE, "gcc", "-std=c11 -O2"},
        {"h", ACT_COMPILE, "gcc", "-std=c11 -O2"},
        {"cpp", ACT_COMPILE, "g++", "-std=c++17 -O2"},
        {"java", ACT_JAVA, "javac", ""},
        {"go", ACT_TOOL, "go", "run"},
        {"rb", ACT_TOOL, "ruby", ""},
        {"php", ACT_TOOL, "php", ""},
        {"pl", ACT_TOOL, "perl", ""},
        {"lua", ACT_TOOL, "lua", ""},
        {"r", ACT_TOOL, "Rscript", ""},
        {"jl", ACT_TOOL, "julia", ""},
        {"sh", ACT_TOOL, "bash", ""},
        {"bash", ACT_TOOL, "bash", ""},
        {"zsh", ACT_TOOL, "zsh", ""},
        {"fish", ACT_TOOL, "fish", ""},
        {"ps1", ACT_PS, "powershell", ""},
        {"psm1", ACT_PS, "powershell", ""},
        {"bat", ACT_CMD, "cmd", ""},
        {"cmd", ACT_CMD, "cmd", ""},
        {"kt", ACT_TOOL, "kotlinc", "-script"},
        {"kts", ACT_TOOL, "kotlinc", "-script"},
        {"scala", ACT_TOOL, "scala", ""},
        {"sc", ACT_TOOL, "scala", ""},
        {"swift", ACT_TOOL, "swift", ""},
        {"dart", ACT_TOOL, "dart", ""},
        {"ex", ACT_TOOL, "elixir", ""},
        {"exs", ACT_TOOL, "elixir", ""},
        {"hs", ACT_TOOL, "runghc", ""},
        {"lhs", ACT_TOOL, "runghc", ""},
        {"ml", ACT_TOOL, "ocaml", ""},
        {"fsx", ACT_TOOL, "dotnet", "fsi"},
        {"fs", ACT_TOOL, "dotnet", "fsi"},
        {"cr", ACT_TOOL, "crystal", "run"},
        {"nim", ACT_TOOL, "nim", "c -r"},
        {"zig", ACT_TOOL, "zig", "run"},
        {"d", ACT_TOOL, "dmd", "-run"},
        {"v", ACT_TOOL, "v", "run"},
        {"odin", ACT_TOOL, "odin", "run"},
        {"f", ACT_COMPILE, "gfortran", "-O2"},
        {"f90", ACT_COMPILE, "gfortran", "-O2"},
        {"f95", ACT_COMPILE, "gfortran", "-O2"},
        {"for", ACT_COMPILE, "gfortran", "-O2"},
        {"awk", ACT_TOOL, "awk", "-f"},
        {"tcl", ACT_TOOL, "tclsh", ""},
        {"wasm", ACT_TOOL, "wasmtime", ""},
        {"sql", ACT_TOOL, "sqlite3", ""},
        {"lisp", ACT_TOOL, "sbcl", "--script"},
        {"lsp", ACT_TOOL, "sbcl", "--script"},
        {"scm", ACT_TOOL, "guile", ""},
        {"raku", ACT_TOOL, "raku", ""},
        {"groovy", ACT_TOOL, "groovy", ""},
        {"erl", ACT_TOOL, "escript", ""},
    };
    size_t i;
    for (i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
        if (!strcmp(rows[i].kind, kind)) {
            return &rows[i];
        }
    }
    return NULL;
}

static char *run_powershell(const char *path, const char *extra) {
    char toolpath[1024];
    Buf b = {0};
    if (!find_tool("powershell", toolpath, sizeof(toolpath))) {
        return missing_tool(path, "powershell");
    }
    if (!append_arg(&b, toolpath) || !buf_str(&b, " -NoProfile -ExecutionPolicy Bypass -File ") || !append_arg(&b, path) || (extra && extra[0] && (!buf_ch(&b, ' ') || !buf_str(&b, extra)))) {
        buf_free(&b);
        return run_fail(path, "could not build the command");
    }
    return finish_cmd(&b, toolpath, path, "the program did not start", 0);
}

static char *run_batch(const char *path, const char *extra) {
    char toolpath[1024];
    Buf b = {0};
    if (!find_tool("cmd", toolpath, sizeof(toolpath))) {
        return missing_tool(path, "cmd");
    }
    if (!append_arg(&b, toolpath) || !buf_str(&b, " /c ") || !append_arg(&b, path) || (extra && extra[0] && (!buf_ch(&b, ' ') || !buf_str(&b, extra)))) {
        buf_free(&b);
        return run_fail(path, "could not build the command");
    }
    return finish_cmd(&b, toolpath, path, "the program did not start", 0);
}

static char *run_typescript(const char *path, const char *extra) {
    char toolpath[1024];
    if (find_tool("deno", toolpath, sizeof(toolpath))) {
        return run_tool("deno", "run --quiet", path, extra);
    }
    if (find_tool("bun", toolpath, sizeof(toolpath))) {
        return run_tool("bun", "", path, extra);
    }
    return run_tool("node", "--experimental-strip-types", path, extra);
}

char *strand_run_type(const char *kind, const char *path, const char *extra) {
    char name[64];
    char tool[64];
    const char *use;
    const RunRow *row;
    if (!path || !path[0]) {
        return NULL;
    }
    if (!regular_file(path)) {
        return run_fail(path, "the file is missing");
    }
    if (!kind || !kind[0]) {
        kind = path_extension(path);
    }
    kind_canon(kind, name, sizeof(name));
    use = run_alias(name);
    if (!strcmp(use, "ts")) {
        return run_typescript(path, extra);
    }
    row = run_row(use);
    if (!row) {
        if (shebang_tool(path, tool, sizeof(tool))) {
            return run_script(tool, "", path, extra);
        }
        return run_fail(path, "this file type has no runner");
    }
    if (row->act == ACT_COMPILE) {
        return compile_run(row->tool, row->flags, path, extra);
    }
    if (row->act == ACT_JAVA) {
        return run_java(path, extra);
    }
    if (row->act == ACT_NOTEBOOK) {
        return run_notebook(path, extra);
    }
    if (row->act == ACT_PS) {
        return run_powershell(path, extra);
    }
    if (row->act == ACT_CMD) {
        return run_batch(path, extra);
    }
    return run_script(row->tool, row->flags, path, extra);
}

static void *query_error(const char *msg) {
    Buf b = {0};
    const char *p;
    buf_str(&b, "error\n\"");
    for (p = msg && msg[0] ? msg : "query failed"; *p; p++) {
        if (*p == '"') {
            buf_str(&b, "\"\"");
        } else if (*p == '\n' || *p == '\r') {
            buf_ch(&b, ' ');
        } else {
            buf_ch(&b, *p);
        }
    }
    buf_str(&b, "\"\n");
    {
        void *table = strand_table_parse(b.data ? b.data : "", (int64_t)b.len, ',');
        buf_free(&b);
        return table;
    }
}

static const char *QUERY_PY =
    "import csv, io, json, os, sqlite3, subprocess, sys, tempfile\n"
    "from shutil import which\n"
    "from urllib.request import Request, urlopen\n"
    "from urllib.error import URLError, HTTPError\n"
    "kind = sys.argv[1].lower()\n"
    "target = sys.argv[2] if len(sys.argv) > 2 else \"\"\n"
    "sql = sys.stdin.read()\n"
    "flags = 0x08000000 if os.name == \"nt\" else 0\n"
    "def emit_rows(headers, rows):\n"
    "    w = csv.writer(sys.stdout, lineterminator=\"\\n\")\n"
    "    if headers:\n"
    "        w.writerow(headers)\n"
    "    for row in rows:\n"
    "        w.writerow([\"\" if v is None else v for v in row])\n"
    "def emit_error(msg):\n"
    "    text = (msg or \"query failed\").strip() or \"query failed\"\n"
    "    emit_rows([\"error\"], [[text]])\n"
    "def parts(n):\n"
    "    got = target.split(\";\")\n"
    "    while len(got) < n:\n"
    "        got.append(\"\")\n"
    "    return got\n"
    "def run(args, data=None):\n"
    "    try:\n"
    "        result = subprocess.run(args, input=data, capture_output=True, text=True, creationflags=flags)\n"
    "    except FileNotFoundError:\n"
    "        emit_error(args[0] + \" was not found\")\n"
    "        return None\n"
    "    if result.returncode != 0 and not (result.stdout or \"\").strip():\n"
    "        emit_error(result.stderr or \"query failed\")\n"
    "        return None\n"
    "    return result.stdout or \"\"\n"
    "def emit_text(text):\n"
    "    sys.stdout.write(text)\n"
    "    if text and not text.endswith(\"\\n\"):\n"
    "        sys.stdout.write(\"\\n\")\n"
    "def emit_tsv(text):\n"
    "    rows = []\n"
    "    for line in text.splitlines():\n"
    "        row = line.split(\"\\t\")\n"
    "        if row and all(cell and set(cell) <= set(\"-\") for cell in row):\n"
    "            continue\n"
    "        rows.append(row)\n"
    "    buf = io.StringIO()\n"
    "    csv.writer(buf, lineterminator=\"\\n\").writerows(rows)\n"
    "    sys.stdout.write(buf.getvalue())\n"
    "def run_file(args):\n"
    "    fd, path = tempfile.mkstemp(suffix=\".sql\")\n"
    "    os.write(fd, sql.encode())\n"
    "    os.close(fd)\n"
    "    try:\n"
    "        return run(list(args) + [path], None)\n"
    "    finally:\n"
    "        os.remove(path)\n"
    "try:\n"
    "    if kind in (\"sqlite\", \"sqlite3\"):\n"
    "        con = sqlite3.connect(target)\n"
    "        cur = con.cursor()\n"
    "        cur.execute(sql)\n"
    "        if cur.description:\n"
    "            headers = [d[0] for d in cur.description]\n"
    "            rows = cur.fetchall()\n"
    "            con.commit()\n"
    "            emit_rows(headers, rows)\n"
    "        else:\n"
    "            con.commit()\n"
    "            emit_rows([\"ok\"], [[\"1\"]])\n"
    "    elif kind == \"duckdb\":\n"
    "        text = None if not which(\"duckdb\") else run([\"duckdb\", \"-csv\", \"-bail\", target], sql)\n"
    "        emit_error(\"duckdb was not found\") if text is None and not which(\"duckdb\") else emit_text(text or \"\")\n"
    "    elif kind in (\"postgres\", \"postgresql\", \"pg\", \"redshift\"):\n"
    "        if not which(\"psql\"):\n"
    "            emit_error(\"psql was not found\")\n"
    "        else:\n"
    "            text = run_file([\"psql\", target, \"--csv\", \"-v\", \"ON_ERROR_STOP=1\", \"-q\", \"-f\"])\n"
    "            if text is not None:\n"
    "                emit_text(text)\n"
    "    elif kind in (\"mysql\", \"mariadb\"):\n"
    "        if not which(\"mysql\"):\n"
    "            emit_error(\"mysql was not found\")\n"
    "        else:\n"
    "            host, user, password, database = parts(4)\n"
    "            text = run([\"mysql\", \"--host=\" + host, \"--user=\" + user, \"--password=\" + password, \"--database=\" + database, \"--batch\", \"--raw\"], sql)\n"
    "            if text is not None:\n"
    "                emit_tsv(text)\n"
    "    elif kind in (\"sqlserver\", \"mssql\", \"mssqlserver\"):\n"
    "        if not which(\"sqlcmd\"):\n"
    "            emit_error(\"sqlcmd was not found\")\n"
    "        else:\n"
    "            server, database, user, password = parts(4)\n"
    "            args = [\"sqlcmd\", \"-S\", server, \"-d\", database, \"-s\", \"\\t\", \"-W\", \"-w\", \"65535\"]\n"
    "            args.extend([\"-U\", user, \"-P\", password] if user else [\"-E\"])\n"
    "            text = run_file(args + [\"-i\"])\n"
    "            if text is not None:\n"
    "                emit_tsv(text)\n"
    "    elif kind == \"snowflake\":\n"
    "        if not which(\"snowsql\"):\n"
    "            emit_error(\"snowsql was not found\")\n"
    "        else:\n"
    "            account, user, password, database, warehouse, schema = parts(6)\n"
    "            args = [\"snowsql\", \"-a\", account, \"-u\", user, \"-d\", database, \"-w\", warehouse, \"-o\", \"output_format=csv\", \"-o\", \"header=true\", \"-o\", \"timing=false\", \"-o\", \"friendly=false\", \"-o\", \"exit_on_error=true\"]\n"
    "            if password:\n"
    "                args.extend([\"-p\", password])\n"
    "            if schema:\n"
    "                args.extend([\"-s\", schema])\n"
    "            args.append(\"-f\")\n"
    "            text = run_file(args)\n"
    "            if text is not None:\n"
    "                emit_text(text)\n"
    "    elif kind in (\"bigquery\", \"bq\"):\n"
    "        if not which(\"bq\"):\n"
    "            emit_error(\"bq was not found\")\n"
    "        else:\n"
    "            args = [\"bq\"]\n"
    "            if target:\n"
    "                args.append(\"--project_id=\" + target)\n"
    "            args.extend([\"query\", \"--format=csv\", \"--use_legacy_sql=false\", \"--quiet\", sql])\n"
    "            text = run(args, None)\n"
    "            if text is not None:\n"
    "                emit_text(text)\n"
    "    elif kind == \"databricks\":\n"
    "        host, token, warehouse = parts(3)\n"
    "        if not host or not token or not warehouse:\n"
    "            emit_error(\"databricks target is host;token;warehouse_id\")\n"
    "        else:\n"
    "            if not host.startswith(\"http\"):\n"
    "                host = \"https://\" + host\n"
    "            url = host.rstrip(\"/\") + \"/api/2.0/sql/statements\"\n"
    "            payload = json.dumps({\"warehouse_id\": warehouse, \"statement\": sql, \"wait_timeout\": \"50s\", \"disposition\": \"INLINE\", \"format\": \"JSON_ARRAY\"}).encode()\n"
    "            req = Request(url, data=payload, method=\"POST\")\n"
    "            req.add_header(\"Authorization\", \"Bearer \" + token)\n"
    "            req.add_header(\"Content-Type\", \"application/json\")\n"
    "            with urlopen(req, timeout=60) as resp:\n"
    "                data = json.loads(resp.read().decode())\n"
    "            state = data.get(\"status\", {}).get(\"state\", \"\")\n"
    "            if state not in (\"SUCCEEDED\", \"\"):\n"
    "                emit_error(data.get(\"status\", {}).get(\"error\", {}).get(\"message\", state or \"query failed\"))\n"
    "            else:\n"
    "                cols = [c.get(\"name\", \"\") for c in data.get(\"manifest\", {}).get(\"schema\", {}).get(\"columns\", [])]\n"
    "                emit_rows(cols, data.get(\"result\", {}).get(\"data_array\", []))\n"
    "    elif kind == \"clickhouse\":\n"
    "        url = target if target.startswith(\"http\") else \"http://\" + target + \":8123/\"\n"
    "        query = sql if \"FORMAT\" in sql.upper() else sql.rstrip().rstrip(\";\") + \"\\nFORMAT CSVWithNames\"\n"
    "        req = Request(url, data=query.encode(), method=\"POST\")\n"
    "        with urlopen(req, timeout=60) as resp:\n"
    "            emit_text(resp.read().decode())\n"
    "    elif kind == \"oracle\":\n"
    "        if not which(\"sqlplus\"):\n"
    "            emit_error(\"sqlplus was not found\")\n"
    "        else:\n"
    "            sql = \"SET MARKUP CSV ON\\nSET FEEDBACK OFF\\nSET PAGESIZE 0\\n\" + sql + \"\\n\"\n"
    "            text = run_file([\"sqlplus\", \"-S\", target, \"@\"])\n"
    "            if text is not None:\n"
    "                emit_text(text)\n"
    "    else:\n"
    "        emit_error(\"this database has no driver\")\n"
    "except HTTPError as exc:\n"
    "    emit_error(exc.read().decode(errors=\"replace\"))\n"
    "except URLError as exc:\n"
    "    emit_error(str(exc.reason))\n"
    "except Exception as exc:\n"
    "    emit_error(str(exc))\n";

void *strand_query(const char *kind, const char *target, const char *sql) {
    char python[1024];
    char script[1024];
    char canon[64];
    Buf b = {0};
    char *out;
    void *table;
    if (!kind || !kind[0] || !target) {
        return query_error("a query needs a database and a statement");
    }
    if (!sql) {
        sql = "";
    }
    kind_canon(kind, canon, sizeof(canon));
    if (!find_tool("python", python, sizeof(python))) {
        return query_error("python was not found");
    }
    if (!make_temp(".py", script, sizeof(script)) || !write_temp(script, QUERY_PY)) {
        remove_path(script);
        return query_error("could not create a temporary script");
    }
    if (!append_arg(&b, python) || !append_arg(&b, script) || !append_arg(&b, canon) || !append_arg(&b, target)) {
        buf_free(&b);
        remove_path(script);
        return query_error("could not build the command");
    }
    out = call_run(b.data, python, 0, sql);
    buf_free(&b);
    remove_path(script);
    if (!out || !out[0]) {
        strand_data_free(out);
        return query_error("the query returned nothing");
    }
    table = strand_table_parse(out, (int64_t)strlen(out), ',');
    strand_data_free(out);
    if (!table) {
        return query_error("the result was not a table");
    }
    return table;
}

#ifdef _WIN32
static wchar_t *widen(const char *text) {
    int n;
    wchar_t *wide;
    if (!text) {
        text = "";
    }
    n = MultiByteToWideChar(CP_UTF8, 0, text, -1, NULL, 0);
    if (n <= 0) {
        return NULL;
    }
    wide = (wchar_t *)malloc((size_t)n * sizeof(wchar_t));
    if (!wide) {
        return NULL;
    }
    if (MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, n) <= 0) {
        free(wide);
        return NULL;
    }
    return wide;
}

static char *http_fail(const char *msg) {
    Buf b = {0};
    buf_str(&b, msg ? msg : "the request failed");
    buf_ch(&b, '\n');
    return buf_finish(&b);
}

static void add_http_headers(HINTERNET request, const char *headers) {
    const char *cursor = headers;
    if (!cursor) {
        return;
    }
    while (*cursor) {
        const char *end = cursor;
        char line[4096];
        size_t n;
        wchar_t *wide;
        while (*end && *end != '\n' && *end != '\r') {
            end++;
        }
        n = (size_t)(end - cursor);
        if (n > 0 && n < sizeof(line)) {
            memcpy(line, cursor, n);
            line[n] = 0;
            wide = widen(line);
            if (wide) {
                WinHttpAddRequestHeaders(request, wide, (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
                free(wide);
            }
        }
        while (*end == '\n' || *end == '\r') {
            end++;
        }
        cursor = end;
    }
}
#endif

char *strand_http(const char *method, const char *url, const char *body, const char *headers) {
#ifdef _WIN32
    wchar_t *wide_url = NULL;
    wchar_t *wide_method = NULL;
    wchar_t host[512];
    wchar_t path[8192];
    wchar_t extra[8192];
    wchar_t fullpath[16384];
    URL_COMPONENTS parts;
    HINTERNET session = NULL;
    HINTERNET connect = NULL;
    HINTERNET request = NULL;
    Buf b = {0};
    char *out = NULL;
    DWORD flags;
    int secure;
    if (!method || !method[0]) {
        method = "GET";
    }
    if (!url || !url[0]) {
        return http_fail("http needs a url");
    }
    wide_url = widen(url);
    wide_method = widen(method);
    if (!wide_url || !wide_method) {
        free(wide_url);
        free(wide_method);
        return http_fail("the url could not be read");
    }
    memset(&parts, 0, sizeof(parts));
    parts.dwStructSize = sizeof(parts);
    parts.lpszHostName = host;
    parts.dwHostNameLength = 512;
    parts.lpszUrlPath = path;
    parts.dwUrlPathLength = 8192;
    parts.lpszExtraInfo = extra;
    parts.dwExtraInfoLength = 8192;
    if (!WinHttpCrackUrl(wide_url, 0, 0, &parts)) {
        free(wide_url);
        free(wide_method);
        return http_fail("the url needs http or https");
    }
    swprintf(fullpath, sizeof(fullpath) / sizeof(fullpath[0]), L"%s%s", path, extra);
    if (!fullpath[0]) {
        wcscpy(fullpath, L"/");
    }
    secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
    session = WinHttpOpen(L"Strand", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        free(wide_url);
        free(wide_method);
        return http_fail("the request could not start");
    }
    WinHttpSetTimeouts(session, 10000, 10000, 30000, 30000);
    connect = WinHttpConnect(session, host, parts.nPort, 0);
    flags = secure ? WINHTTP_FLAG_SECURE : 0;
    if (connect) {
        request = WinHttpOpenRequest(connect, wide_method, fullpath, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    }
    if (request) {
        DWORD length = body ? (DWORD)strlen(body) : 0;
        add_http_headers(request, headers);
        if (!WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, body && length ? (LPVOID)body : WINHTTP_NO_REQUEST_DATA, length, length, 0) || !WinHttpReceiveResponse(request, NULL)) {
            out = http_fail("the request failed");
        } else {
            for (;;) {
                DWORD avail = 0;
                char tmp[4096];
                DWORD got = 0;
                if (!WinHttpQueryDataAvailable(request, &avail) || avail == 0) {
                    break;
                }
                if (avail > sizeof(tmp)) {
                    avail = sizeof(tmp);
                }
                if (!WinHttpReadData(request, tmp, avail, &got) || got == 0) {
                    break;
                }
                if (!buf_add(&b, tmp, got)) {
                    break;
                }
            }
            out = buf_finish(&b);
        }
    } else {
        out = http_fail("the request could not start");
    }
    if (request) {
        WinHttpCloseHandle(request);
    }
    if (connect) {
        WinHttpCloseHandle(connect);
    }
    if (session) {
        WinHttpCloseHandle(session);
    }
    free(wide_url);
    free(wide_method);
    return out;
#else
    (void)method;
    (void)url;
    (void)body;
    (void)headers;
    {
        Buf b = {0};
        buf_str(&b, "http calls need Windows\n");
        return buf_finish(&b);
    }
#endif
}

static char *cloud_note(const char *msg) {
    Buf b = {0};
    buf_str(&b, msg ? msg : "the cloud call failed");
    buf_ch(&b, '\n');
    return buf_finish(&b);
}

static int cloud_target(char *out, size_t cap, const char *prefix, const char *bucket, const char *name) {
    int n;
    if (!bucket || !bucket[0]) {
        return 0;
    }
    if (name && name[0]) {
        n = snprintf(out, cap, "%s%s/%s", prefix, bucket, name);
    } else {
        n = snprintf(out, cap, "%s%s", prefix, bucket);
    }
    return n > 0 && (size_t)n < cap;
}

char *strand_cloud(const char *service, const char *action, const char *bucket, const char *name, const char *body) {
    char tool[1024];
    char uri[2048];
    char file[1024];
    Buf b = {0};
    char *out;
    const char *svc = service ? service : "";
    const char *act = action ? action : "";
    int put = !strcmp(act, "put");
    int get = !strcmp(act, "get");
    int list = !strcmp(act, "list");
    int del = !strcmp(act, "delete");
    if (!list && !get && !put && !del) {
        return cloud_note("the action is list, get, put, or delete");
    }
    if (!strcmp(svc, "s3")) {
        if (!find_tool("aws", tool, sizeof(tool))) {
            return cloud_note("aws was not found");
        }
        if (!cloud_target(uri, sizeof(uri), "s3://", bucket, list ? name : name)) {
            return cloud_note("s3 needs a bucket");
        }
        if ((get || put || del) && (!name || !name[0])) {
            return cloud_note("s3 needs a key");
        }
        if (!append_arg(&b, tool) || !buf_str(&b, " s3 ")) {
            buf_free(&b);
            return cloud_note("could not build the command");
        }
        if (list) {
            buf_str(&b, "ls ");
            append_arg(&b, uri);
        } else if (get) {
            buf_str(&b, "cp ");
            append_arg(&b, uri);
            buf_str(&b, " -");
        } else if (put) {
            buf_str(&b, "cp - ");
            append_arg(&b, uri);
        } else {
            buf_str(&b, "rm ");
            append_arg(&b, uri);
        }
        out = call_run(b.data, tool, 0, put ? (body ? body : "") : NULL);
        buf_free(&b);
        return out ? out : cloud_note("the cloud call failed");
    }
    if (!strcmp(svc, "gcs")) {
        if (!find_tool("gcloud", tool, sizeof(tool))) {
            return cloud_note("gcloud was not found");
        }
        if (!cloud_target(uri, sizeof(uri), "gs://", bucket, name)) {
            return cloud_note("gcs needs a bucket");
        }
        if ((get || put || del) && (!name || !name[0])) {
            return cloud_note("gcs needs an object name");
        }
        if (!append_arg(&b, tool) || !buf_str(&b, " storage ")) {
            buf_free(&b);
            return cloud_note("could not build the command");
        }
        if (list) {
            buf_str(&b, "ls ");
            append_arg(&b, uri);
            out = call_run(b.data, tool, 0, NULL);
        } else if (get) {
            buf_str(&b, "cat ");
            append_arg(&b, uri);
            out = call_run(b.data, tool, 0, NULL);
        } else if (del) {
            buf_str(&b, "rm ");
            append_arg(&b, uri);
            out = call_run(b.data, tool, 0, NULL);
        } else {
            if (!make_temp(".txt", file, sizeof(file)) || !write_temp(file, body ? body : "")) {
                buf_free(&b);
                return cloud_note("could not create a temporary file");
            }
            buf_str(&b, "cp ");
            append_arg(&b, file);
            append_arg(&b, uri);
            out = call_run(b.data, tool, 0, NULL);
            remove_path(file);
        }
        buf_free(&b);
        return out ? out : cloud_note("the cloud call failed");
    }
    if (!strcmp(svc, "azure")) {
        char container[512];
        char blob[1024];
        const char *slash;
        if (!find_tool("az", tool, sizeof(tool))) {
            return cloud_note("az was not found");
        }
        if (!bucket || !bucket[0] || !name || !name[0]) {
            return cloud_note("azure needs an account and a container");
        }
        slash = strchr(name, '/');
        if (!slash) {
            snprintf(container, sizeof(container), "%s", name);
            blob[0] = 0;
        } else {
            size_t n = (size_t)(slash - name);
            if (n >= sizeof(container)) {
                n = sizeof(container) - 1;
            }
            memcpy(container, name, n);
            container[n] = 0;
            snprintf(blob, sizeof(blob), "%s", slash + 1);
        }
        if ((get || put || del) && !blob[0]) {
            return cloud_note("azure object names are container/blob");
        }
        if (!append_arg(&b, tool) || !buf_str(&b, " storage blob ")) {
            buf_free(&b);
            return cloud_note("could not build the command");
        }
        if (list) {
            buf_str(&b, "list --auth-mode login -o tsv --query [].name --account-name ");
            append_arg(&b, bucket);
            buf_str(&b, " --container-name ");
            append_arg(&b, container);
            out = call_run(b.data, tool, 0, NULL);
        } else if (get) {
            if (!make_temp(".blob", file, sizeof(file))) {
                buf_free(&b);
                return cloud_note("could not create a temporary file");
            }
            buf_str(&b, "download --auth-mode login --account-name ");
            append_arg(&b, bucket);
            buf_str(&b, " --container-name ");
            append_arg(&b, container);
            buf_str(&b, " --name ");
            append_arg(&b, blob);
            buf_str(&b, " --file ");
            append_arg(&b, file);
            out = call_run(b.data, tool, 0, NULL);
            buf_free(&b);
            if (out && regular_file(file)) {
                char *text = strand_open_text(file);
                strand_data_free(out);
                remove_path(file);
                return text ? text : cloud_note("the object was empty");
            }
            remove_path(file);
            return out ? out : cloud_note("the cloud call failed");
        } else if (put) {
            if (!make_temp(".blob", file, sizeof(file)) || !write_temp(file, body ? body : "")) {
                buf_free(&b);
                return cloud_note("could not create a temporary file");
            }
            buf_str(&b, "upload --auth-mode login --overwrite --account-name ");
            append_arg(&b, bucket);
            buf_str(&b, " --container-name ");
            append_arg(&b, container);
            buf_str(&b, " --name ");
            append_arg(&b, blob);
            buf_str(&b, " --file ");
            append_arg(&b, file);
            out = call_run(b.data, tool, 0, NULL);
            remove_path(file);
        } else {
            buf_str(&b, "delete --auth-mode login --account-name ");
            append_arg(&b, bucket);
            buf_str(&b, " --container-name ");
            append_arg(&b, container);
            buf_str(&b, " --name ");
            append_arg(&b, blob);
            out = call_run(b.data, tool, 0, NULL);
        }
        buf_free(&b);
        return out ? out : cloud_note("the cloud call failed");
    }
    return cloud_note("the cloud service is s3, gcs, or azure");
}
