#include "strand_rt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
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

static int buf_str(Buf *b, const char *s) {
    return buf_add(b, s ? s : "", s ? strlen(s) : 0);
}

static int buf_ch(Buf *b, char c) {
    return buf_add(b, &c, 1);
}

static void buf_free(Buf *b) {
    free(b->data);
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

static char *text_new(const void *s, int64_t n) {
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
    return s ? text_new(s, (int64_t)strlen(s)) : NULL;
}

static uint16_t ru16(const uint8_t *p) {
    return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t ru32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void wu16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void wu32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

typedef struct {
    const uint8_t *p;
    const uint8_t *end;
    uint32_t acc;
    int bits;
} Bits;

static int getbits(Bits *b, int n) {
    while (b->bits < n) {
        if (b->p >= b->end) {
            return -1;
        }
        b->acc |= (uint32_t)(*b->p++) << b->bits;
        b->bits += 8;
    }
    int value = (int)(b->acc & ((1u << n) - 1));
    b->acc >>= n;
    b->bits -= n;
    return value;
}

typedef struct {
    uint16_t *sym;
    uint8_t *len;
} Huff;

static Huff *huff_new(void) {
    Huff *h = (Huff *)calloc(1, sizeof(Huff));
    if (!h) {
        return NULL;
    }
    h->sym = (uint16_t *)calloc(32768, sizeof(uint16_t));
    h->len = (uint8_t *)calloc(32768, 1);
    if (!h->sym || !h->len) {
        free(h->sym);
        free(h->len);
        free(h);
        return NULL;
    }
    return h;
}

static void huff_free(Huff *h) {
    if (!h) {
        return;
    }
    free(h->sym);
    free(h->len);
    free(h);
}

static int huff_build(Huff *h, const uint8_t *lengths, int n) {
    memset(h->len, 0, 32768);
    int count[16] = {0};
    for (int i = 0; i < n; i++) {
        if (lengths[i] > 15) {
            return 0;
        }
        count[lengths[i]]++;
    }
    count[0] = 0;
    int next[16];
    int code = 0;
    for (int bits = 1; bits <= 15; bits++) {
        code = (code + count[bits - 1]) << 1;
        next[bits] = code;
    }
    for (int i = 0; i < n; i++) {
        int bits = lengths[i];
        if (!bits) {
            continue;
        }
        int c = next[bits]++;
        int rev = 0;
        for (int b = 0; b < bits; b++) {
            rev = (rev << 1) | ((c >> b) & 1);
        }
        int step = 1 << bits;
        for (int fill = rev; fill < 32768; fill += step) {
            h->sym[fill] = (uint16_t)i;
            h->len[fill] = (uint8_t)bits;
        }
    }
    return 1;
}

static int huff_dec(Bits *b, Huff *h) {
    while (b->bits < 15 && b->p < b->end) {
        b->acc |= (uint32_t)(*b->p++) << b->bits;
        b->bits += 8;
    }
    if (b->bits <= 0) {
        return -1;
    }
    int peek = (int)(b->acc & 32767);
    int bits = h->len[peek];
    if (bits == 0 || bits > b->bits) {
        return -1;
    }
    int sym = h->sym[peek];
    b->acc >>= bits;
    b->bits -= bits;
    return sym;
}

static const int LEN_BASE[29] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
};
static const int LEN_EXTRA[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
};
static const int DIST_BASE[30] = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
};
static const int DIST_EXTRA[30] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
};
static const int CL_ORDER[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

static int out_byte(Buf *b, uint8_t c) {
    if (b->len > 32 * 1024 * 1024) {
        return 0;
    }
    return buf_add(b, &c, 1);
}

static int out_copy(Buf *b, int dist, int length) {
    if (dist <= 0 || (size_t)dist > b->len) {
        return 0;
    }
    for (int i = 0; i < length; i++) {
        uint8_t c = (uint8_t)b->data[b->len - (size_t)dist];
        if (!out_byte(b, c)) {
            return 0;
        }
    }
    return 1;
}

static int inflate_block(Bits *b, Buf *out, Huff *lit, Huff *dist) {
    for (;;) {
        int sym = huff_dec(b, lit);
        if (sym < 0) {
            return 0;
        }
        if (sym < 256) {
            if (!out_byte(out, (uint8_t)sym)) {
                return 0;
            }
        } else if (sym == 256) {
            return 1;
        } else if (sym <= 285) {
            int index = sym - 257;
            int extra = getbits(b, LEN_EXTRA[index]);
            if (extra < 0) {
                return 0;
            }
            int length = LEN_BASE[index] + extra;
            int dsym = huff_dec(b, dist);
            if (dsym < 0 || dsym > 29) {
                return 0;
            }
            int dextra = getbits(b, DIST_EXTRA[dsym]);
            if (dextra < 0 || !out_copy(out, DIST_BASE[dsym] + dextra, length)) {
                return 0;
            }
        } else {
            return 0;
        }
    }
}

static uint8_t *inflate_raw(const uint8_t *data, int64_t n, int64_t *out_n) {
    Bits b = {data, data + n, 0, 0};
    Buf out = {0};
    Huff *fixed_lit = NULL;
    Huff *fixed_dist = NULL;
    int bfinal = 0;
    do {
        int header = getbits(&b, 3);
        if (header < 0) {
            buf_free(&out);
            huff_free(fixed_lit);
            huff_free(fixed_dist);
            return NULL;
        }
        bfinal = header & 1;
        int btype = header >> 1;
        if (btype == 0) {
            b.acc = 0;
            b.bits = 0;
            if (b.p + 4 > b.end) {
                buf_free(&out);
                return NULL;
            }
            uint16_t len = ru16(b.p);
            uint16_t nlen = ru16(b.p + 2);
            b.p += 4;
            if ((uint16_t)(len ^ 0xFFFF) != nlen || b.p + len > b.end) {
                buf_free(&out);
                return NULL;
            }
            if (!buf_add(&out, b.p, len)) {
                buf_free(&out);
                return NULL;
            }
            b.p += len;
        } else if (btype == 1 || btype == 2) {
            Huff *lit = NULL;
            Huff *dist = NULL;
            uint8_t dyn_lit[288];
            uint8_t dyn_dist[32];
            if (btype == 1) {
                if (!fixed_lit) {
                    uint8_t lens[288];
                    uint8_t dlens[32];
                    for (int i = 0; i < 144; i++) lens[i] = 8;
                    for (int i = 144; i < 256; i++) lens[i] = 9;
                    for (int i = 256; i < 280; i++) lens[i] = 7;
                    for (int i = 280; i < 288; i++) lens[i] = 8;
                    for (int i = 0; i < 32; i++) dlens[i] = 5;
                    fixed_lit = huff_new();
                    fixed_dist = huff_new();
                    if (!fixed_lit || !fixed_dist || !huff_build(fixed_lit, lens, 288) || !huff_build(fixed_dist, dlens, 32)) {
                        buf_free(&out);
                        huff_free(fixed_lit);
                        huff_free(fixed_dist);
                        return NULL;
                    }
                }
                lit = fixed_lit;
                dist = fixed_dist;
            } else {
                int hlit = getbits(&b, 5);
                int hdist = getbits(&b, 5);
                int hclen = getbits(&b, 4);
                if (hlit < 0 || hdist < 0 || hclen < 0) {
                    buf_free(&out);
                    return NULL;
                }
                hlit += 257;
                hdist += 1;
                hclen += 4;
                uint8_t cl_len[19] = {0};
                for (int i = 0; i < hclen; i++) {
                    int v = getbits(&b, 3);
                    if (v < 0) {
                        buf_free(&out);
                        return NULL;
                    }
                    cl_len[CL_ORDER[i]] = (uint8_t)v;
                }
                Huff *cl = huff_new();
                if (!cl || !huff_build(cl, cl_len, 19)) {
                    huff_free(cl);
                    buf_free(&out);
                    return NULL;
                }
                uint8_t lengths[320];
                int total = hlit + hdist;
                int filled = 0;
                int prev = 0;
                while (filled < total) {
                    int sym = huff_dec(&b, cl);
                    if (sym < 0) {
                        huff_free(cl);
                        buf_free(&out);
                        return NULL;
                    }
                    if (sym < 16) {
                        lengths[filled++] = (uint8_t)sym;
                        prev = sym;
                    } else {
                        int repeat = 0;
                        int value = 0;
                        if (sym == 16) {
                            int extra = getbits(&b, 2);
                            if (extra < 0 || filled == 0) {
                                huff_free(cl);
                                buf_free(&out);
                                return NULL;
                            }
                            repeat = 3 + extra;
                            value = prev;
                        } else if (sym == 17) {
                            int extra = getbits(&b, 3);
                            if (extra < 0) {
                                huff_free(cl);
                                buf_free(&out);
                                return NULL;
                            }
                            repeat = 3 + extra;
                        } else {
                            int extra = getbits(&b, 7);
                            if (extra < 0) {
                                huff_free(cl);
                                buf_free(&out);
                                return NULL;
                            }
                            repeat = 11 + extra;
                        }
                        if (filled + repeat > total) {
                            huff_free(cl);
                            buf_free(&out);
                            return NULL;
                        }
                        for (int r = 0; r < repeat; r++) {
                            lengths[filled++] = (uint8_t)value;
                        }
                    }
                }
                huff_free(cl);
                if (hlit > 288 || hdist > 32) {
                    buf_free(&out);
                    return NULL;
                }
                memcpy(dyn_lit, lengths, (size_t)hlit);
                memcpy(dyn_dist, lengths + hlit, (size_t)hdist);
                lit = huff_new();
                dist = huff_new();
                if (!lit || !dist || !huff_build(lit, dyn_lit, hlit) || !huff_build(dist, dyn_dist, hdist)) {
                    if (lit != fixed_lit) huff_free(lit);
                    if (dist != fixed_dist) huff_free(dist);
                    buf_free(&out);
                    huff_free(fixed_lit);
                    huff_free(fixed_dist);
                    return NULL;
                }
            }
            int ok = inflate_block(&b, &out, lit, dist);
            if (btype == 2) {
                huff_free(lit);
                huff_free(dist);
            }
            if (!ok) {
                buf_free(&out);
                huff_free(fixed_lit);
                huff_free(fixed_dist);
                return NULL;
            }
        } else {
            buf_free(&out);
            huff_free(fixed_lit);
            huff_free(fixed_dist);
            return NULL;
        }
    } while (!bfinal);
    huff_free(fixed_lit);
    huff_free(fixed_dist);
    uint8_t *bytes = (uint8_t *)malloc(out.len + 1);
    if (!bytes) {
        buf_free(&out);
        return NULL;
    }
    if (out.len > 0) {
        memcpy(bytes, out.data, out.len);
    }
    bytes[out.len] = 0;
    *out_n = (int64_t)out.len;
    buf_free(&out);
    return bytes;
}

static uint8_t *inflate_auto(const uint8_t *data, int64_t n, int64_t *out_n) {
    if (n >= 6 && (data[0] & 0x0F) == 8) {
        int check = ((int)data[0] << 8) + data[1];
        if (check % 31 == 0) {
            uint8_t *got = inflate_raw(data + 2, n - 6, out_n);
            if (got) {
                return got;
            }
        }
    }
    return inflate_raw(data, n, out_n);
}

typedef struct {
    char *name;
    uint8_t *data;
    int64_t len;
} ZipItem;

typedef struct {
    ZipItem *items;
    int64_t count;
} Zip;

static void zip_free(Zip *zip) {
    if (!zip) {
        return;
    }
    for (int64_t i = 0; i < zip->count; i++) {
        free(zip->items[i].name);
        free(zip->items[i].data);
    }
    free(zip->items);
    free(zip);
}

static int unsafe_name(const char *name) {
    if (!name || name[0] == 0 || name[0] == '/' || name[0] == '\\') {
        return 1;
    }
    if (((name[0] >= 'A' && name[0] <= 'Z') || (name[0] >= 'a' && name[0] <= 'z')) && name[1] == ':') {
        return 1;
    }
    const char *p = name;
    while (*p) {
        if (p[0] == '.' && p[1] == '.' && (p[2] == 0 || p[2] == '/' || p[2] == '\\')) {
            return 1;
        }
        while (*p && *p != '/' && *p != '\\') {
            p++;
        }
        if (*p) {
            p++;
        }
    }
    return 0;
}

static Zip *zip_read(const char *path) {
    int64_t n = 0;
    uint8_t *raw = strand_read_file(path, &n);
    if (!raw) {
        return NULL;
    }
    int64_t start = n > 66000 ? n - 66000 : 0;
    const uint8_t *eocd = NULL;
    for (int64_t i = n - 22; i >= start; i--) {
        if (raw[i] == 0x50 && raw[i + 1] == 0x4B && raw[i + 2] == 0x05 && raw[i + 3] == 0x06) {
            eocd = raw + i;
            break;
        }
    }
    if (!eocd) {
        free(raw);
        return NULL;
    }
    int entries = ru16(eocd + 10);
    uint32_t cd = ru32(eocd + 16);
    Zip *zip = (Zip *)calloc(1, sizeof(Zip));
    if (!zip) {
        free(raw);
        return NULL;
    }
    const uint8_t *p = raw + cd;
    for (int i = 0; i < entries; i++) {
        if (p + 46 > raw + n || ru32(p) != 0x02014B50) {
            zip_free(zip);
            free(raw);
            return NULL;
        }
        int method = ru16(p + 10);
        uint32_t comp = ru32(p + 20);
        uint32_t uncomp = ru32(p + 24);
        int name_n = ru16(p + 28);
        int extra_n = ru16(p + 30);
        int comment_n = ru16(p + 32);
        uint32_t local = ru32(p + 42);
        if (p + 46 + name_n > raw + n || local + 30 > (uint32_t)n) {
            zip_free(zip);
            free(raw);
            return NULL;
        }
        char *name = (char *)malloc((size_t)name_n + 1);
        if (!name) {
            zip_free(zip);
            free(raw);
            return NULL;
        }
        memcpy(name, p + 46, (size_t)name_n);
        name[name_n] = 0;
        const uint8_t *lh = raw + local;
        int ln = ru16(lh + 26);
        int le = ru16(lh + 28);
        const uint8_t *payload = lh + 30 + ln + le;
        if (payload + comp > raw + n) {
            free(name);
            zip_free(zip);
            free(raw);
            return NULL;
        }
        uint8_t *data = NULL;
        int64_t len = 0;
        if (method == 0) {
            data = (uint8_t *)malloc((size_t)comp + 1);
            if (data) {
                memcpy(data, payload, comp);
                data[comp] = 0;
                len = (int64_t)comp;
            }
        } else if (method == 8) {
            data = inflate_raw(payload, (int64_t)comp, &len);
            if (data && uncomp > 0 && len > (int64_t)uncomp + 64) {
                free(data);
                data = NULL;
            }
        }
        if (!data && method != 0) {
            free(name);
            p += 46 + name_n + extra_n + comment_n;
            continue;
        }
        if (!data) {
            free(name);
            zip_free(zip);
            free(raw);
            return NULL;
        }
        ZipItem *grown = (ZipItem *)realloc(zip->items, (size_t)(zip->count + 1) * sizeof(ZipItem));
        if (!grown) {
            free(name);
            free(data);
            zip_free(zip);
            free(raw);
            return NULL;
        }
        zip->items = grown;
        zip->items[zip->count].name = name;
        zip->items[zip->count].data = data;
        zip->items[zip->count].len = len;
        zip->count++;
        p += 46 + name_n + extra_n + comment_n;
    }
    free(raw);
    return zip;
}

static uint32_t crc32_of(const uint8_t *data, int64_t n) {
    uint32_t crc = 0xFFFFFFFF;
    for (int64_t i = 0; i < n; i++) {
        crc ^= data ? data[i] : 0;
        for (int b = 0; b < 8; b++) {
            uint32_t mask = -(crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

static uint8_t *zip_store(ZipItem *items, int64_t count, int64_t *out_n) {
    Buf b = {0};
    uint32_t *offsets = (uint32_t *)calloc((size_t)(count > 0 ? count : 1), sizeof(uint32_t));
    if (!offsets) {
        return NULL;
    }
    for (int64_t i = 0; i < count; i++) {
        offsets[i] = (uint32_t)b.len;
        size_t name_n = strlen(items[i].name);
        uint8_t head[30];
        memset(head, 0, sizeof(head));
        wu32(head, 0x04034B50);
        wu16(head + 4, 20);
        wu16(head + 6, 1 << 11);
        wu32(head + 14, crc32_of(items[i].data, items[i].len));
        wu32(head + 18, (uint32_t)items[i].len);
        wu32(head + 22, (uint32_t)items[i].len);
        wu16(head + 26, (uint16_t)name_n);
        if (!buf_add(&b, head, 30) || !buf_add(&b, items[i].name, name_n) || !buf_add(&b, items[i].data, (size_t)items[i].len)) {
            free(offsets);
            buf_free(&b);
            return NULL;
        }
    }
    uint32_t cd = (uint32_t)b.len;
    for (int64_t i = 0; i < count; i++) {
        size_t name_n = strlen(items[i].name);
        uint8_t head[46];
        memset(head, 0, sizeof(head));
        wu32(head, 0x02014B50);
        wu16(head + 4, 20);
        wu16(head + 6, 20);
        wu16(head + 8, 1 << 11);
        wu32(head + 16, crc32_of(items[i].data, items[i].len));
        wu32(head + 20, (uint32_t)items[i].len);
        wu32(head + 24, (uint32_t)items[i].len);
        wu16(head + 28, (uint16_t)name_n);
        wu32(head + 42, offsets[i]);
        if (!buf_add(&b, head, 46) || !buf_add(&b, items[i].name, name_n)) {
            free(offsets);
            buf_free(&b);
            return NULL;
        }
    }
    uint32_t cd_size = (uint32_t)b.len - cd;
    uint8_t end[22];
    memset(end, 0, sizeof(end));
    wu32(end, 0x06054B50);
    wu16(end + 8, (uint16_t)count);
    wu16(end + 10, (uint16_t)count);
    wu32(end + 12, cd_size);
    wu32(end + 16, cd);
    if (!buf_add(&b, end, 22)) {
        free(offsets);
        buf_free(&b);
        return NULL;
    }
    free(offsets);
    uint8_t *out = (uint8_t *)malloc(b.len + 1);
    if (!out) {
        buf_free(&b);
        return NULL;
    }
    memcpy(out, b.data, b.len);
    out[b.len] = 0;
    *out_n = (int64_t)b.len;
    buf_free(&b);
    return out;
}

static ZipItem *zip_find(Zip *zip, const char *name) {
    for (int64_t i = 0; i < zip->count; i++) {
        if (strcmp(zip->items[i].name, name) == 0) {
            return &zip->items[i];
        }
    }
    return NULL;
}

static char *zip_text(Zip *zip, const char *name) {
    ZipItem *item = zip_find(zip, name);
    if (!item) {
        return NULL;
    }
    return text_new(item->data, item->len);
}

static int xml_escape(Buf *b, const char *text) {
    for (const unsigned char *p = (const unsigned char *)(text ? text : ""); *p; p++) {
        const char *rep = NULL;
        if (*p == '&') rep = "&amp;";
        else if (*p == '<') rep = "&lt;";
        else if (*p == '>') rep = "&gt;";
        else if (*p == '"') rep = "&quot;";
        if (rep) {
            if (!buf_str(b, rep)) return 0;
        } else if (!buf_ch(b, (char)*p)) {
            return 0;
        }
    }
    return 1;
}

static void xml_decode(const char *s, int64_t n, Buf *b) {
    for (int64_t i = 0; i < n; i++) {
        if (s[i] == '&') {
            if (i + 5 <= n && strncmp(s + i, "&amp;", 5) == 0) {
                buf_ch(b, '&');
                i += 4;
            } else if (i + 4 <= n && strncmp(s + i, "&lt;", 4) == 0) {
                buf_ch(b, '<');
                i += 3;
            } else if (i + 4 <= n && strncmp(s + i, "&gt;", 4) == 0) {
                buf_ch(b, '>');
                i += 3;
            } else if (i + 6 <= n && strncmp(s + i, "&quot;", 6) == 0) {
                buf_ch(b, '"');
                i += 5;
            } else if (i + 6 <= n && strncmp(s + i, "&apos;", 6) == 0) {
                buf_ch(b, '\'');
                i += 5;
            } else {
                buf_ch(b, s[i]);
            }
        } else {
            buf_ch(b, s[i]);
        }
    }
}

static char *attr_get(const char *tag, const char *key) {
    char pattern[64];
    snprintf(pattern, sizeof(pattern), "%s=\"", key);
    const char *p = strstr(tag, pattern);
    if (!p) {
        return NULL;
    }
    p += strlen(pattern);
    const char *end = strchr(p, '"');
    if (!end) {
        return NULL;
    }
    return text_new(p, (int64_t)(end - p));
}

static int64_t col_index(const char *ref, int64_t *row) {
    int64_t col = 0;
    int i = 0;
    while (ref[i] && ((ref[i] >= 'A' && ref[i] <= 'Z') || (ref[i] >= 'a' && ref[i] <= 'z'))) {
        char c = ref[i] >= 'a' ? (char)(ref[i] - 32) : ref[i];
        col = col * 26 + (c - 'A' + 1);
        i++;
    }
    *row = atoll(ref + i) - 1;
    return col - 1;
}

static char **shared_strings(const char *xml, int64_t *count) {
    *count = 0;
    if (!xml) {
        return NULL;
    }
    char **out = NULL;
    const char *p = xml;
    while ((p = strstr(p, "<si")) != NULL) {
        const char *end = strstr(p, "</si>");
        if (!end) {
            break;
        }
        Buf b = {0};
        const char *q = p;
        while ((q = strstr(q, "<t")) != NULL && q < end) {
            const char *gt = strchr(q, '>');
            if (!gt || gt > end) {
                break;
            }
            const char *close = strstr(gt, "</t>");
            if (!close || close > end) {
                break;
            }
            xml_decode(gt + 1, (int64_t)(close - (gt + 1)), &b);
            q = close + 4;
        }
        out = (char **)realloc(out, (size_t)(*count + 1) * sizeof(char *));
        out[*count] = text_new(b.data ? b.data : "", (int64_t)b.len);
        buf_free(&b);
        (*count)++;
        p = end + 5;
    }
    return out;
}

static void *sheet_table(const char *xml, char **shared, int64_t shared_n) {
    typedef struct {
        int64_t row;
        int64_t col;
        char *text;
    } Cell;
    Cell *cells = NULL;
    int64_t count = 0;
    int64_t cap = 0;
    int64_t max_r = -1;
    int64_t max_c = -1;
    const char *p = xml ? xml : "";
    while ((p = strstr(p, "<c")) != NULL) {
        if (p[2] != ' ' && p[2] != '>') {
            p += 2;
            continue;
        }
        const char *gt = strchr(p, '>');
        const char *close = strstr(p, "</c>");
        if (!gt || !close) {
            break;
        }
        char *tag = text_new(p, (int64_t)(gt - p));
        char *ref = tag ? attr_get(tag, "r") : NULL;
        char *kind = tag ? attr_get(tag, "t") : NULL;
        int64_t row = 0;
        int64_t col = ref ? col_index(ref, &row) : 0;
        Buf text = {0};
        if (kind && strcmp(kind, "inlineStr") == 0) {
            const char *t = strstr(gt, "<t");
            if (t && t < close) {
                const char *tg = strchr(t, '>');
                const char *te = tg ? strstr(tg, "</t>") : NULL;
                if (tg && te && te < close) {
                    xml_decode(tg + 1, (int64_t)(te - (tg + 1)), &text);
                }
            }
        } else {
            const char *v = strstr(gt, "<v>");
            const char *ve = v ? strstr(v, "</v>") : NULL;
            if (v && ve && ve < close) {
                if (kind && strcmp(kind, "s") == 0) {
                    int64_t index = atoll(v + 3);
                    if (index >= 0 && index < shared_n && shared[index]) {
                        buf_str(&text, shared[index]);
                    }
                } else {
                    xml_decode(v + 3, (int64_t)(ve - (v + 3)), &text);
                }
            }
        }
        if (count + 1 > cap) {
            cap = cap ? cap * 2 : 8;
            cells = (Cell *)realloc(cells, (size_t)cap * sizeof(Cell));
        }
        cells[count].row = row;
        cells[count].col = col;
        cells[count].text = text_new(text.data ? text.data : "", (int64_t)text.len);
        if (row > max_r) max_r = row;
        if (col > max_c) max_c = col;
        count++;
        buf_free(&text);
        strand_data_free(tag);
        strand_data_free(ref);
        strand_data_free(kind);
        p = close + 4;
    }
    if (max_r < 0 || max_c < 0) {
        for (int64_t i = 0; i < count; i++) strand_data_free(cells[i].text);
        free(cells);
        return strand_table_parse("", 0, ',');
    }
    int64_t rows = max_r + 1;
    int64_t cols = max_c + 1;
    char **grid = NULL;
    if (rows <= INT64_MAX / cols) {
        grid = (char **)calloc((size_t)(rows * cols), sizeof(char *));
    }
    if (!grid) {
        for (int64_t i = 0; i < count; i++) strand_data_free(cells[i].text);
        free(cells);
        return NULL;
    }
    for (int64_t i = 0; i < count; i++) {
        int64_t slot = cells[i].row * cols + cells[i].col;
        if (cells[i].text) {
            strand_data_free(grid[slot]);
            grid[slot] = cells[i].text;
            cells[i].text = NULL;
        }
    }
    free(cells);
    return strand_csv_from_grid(grid, rows, cols);
}

static int sheet_name_eq(const char *name, const char *wanted) {
    if (!name || !wanted) {
        return 0;
    }
    while (*name && *wanted) {
        unsigned char a = (unsigned char)*name++;
        unsigned char b = (unsigned char)*wanted++;
        if (a >= 'A' && a <= 'Z') a = (unsigned char)(a + 32);
        if (b >= 'A' && b <= 'Z') b = (unsigned char)(b + 32);
        if (a != b) {
            return 0;
        }
    }
    return *name == 0 && *wanted == 0;
}

typedef struct {
    char *path;
    int64_t mtime;
    char **names;
    char **csv;
    int64_t n;
} XlsxCache;

static XlsxCache xlsx_cache;

static void xlsx_cache_clear(void) {
    free(xlsx_cache.path);
    for (int64_t i = 0; i < xlsx_cache.n; i++) {
        strand_data_free(xlsx_cache.names[i]);
        strand_data_free(xlsx_cache.csv[i]);
    }
    free(xlsx_cache.names);
    free(xlsx_cache.csv);
    memset(&xlsx_cache, 0, sizeof(xlsx_cache));
}

static void *xlsx_from_cache(const char *path, const char *sheet) {
    if (!path || !xlsx_cache.path || strcmp(xlsx_cache.path, path) != 0 || xlsx_cache.n <= 0) {
        return NULL;
    }
    int64_t mtime = strand_file_modified(path);
    if (mtime >= 0 && mtime != xlsx_cache.mtime) {
        return NULL;
    }
    int64_t pick = 0;
    if (sheet && sheet[0]) {
        for (int64_t i = 0; i < xlsx_cache.n; i++) {
            if (sheet_name_eq(xlsx_cache.names[i], sheet)) {
                pick = i;
                break;
            }
        }
    }
    const char *text = xlsx_cache.csv[pick] ? xlsx_cache.csv[pick] : "";
    return strand_table_parse(text, (int64_t)strlen(text), ',');
}

void *strand_open_xlsx(const char *path, const char *sheet) {
    void *cached = xlsx_from_cache(path, sheet);
    if (cached) {
        return cached;
    }
    Zip *zip = zip_read(path);
    if (!zip) {
        return NULL;
    }
    char *book = zip_text(zip, "xl/workbook.xml");
    char *rels = zip_text(zip, "xl/_rels/workbook.xml.rels");
    if (!book || !rels) {
        strand_data_free(book);
        strand_data_free(rels);
        zip_free(zip);
        return NULL;
    }
    enum { MAX_SHEETS = 16 };
    char *names[MAX_SHEETS];
    char *rids[MAX_SHEETS];
    int64_t nsheets = 0;
    const char *p = book;
    while ((p = strstr(p, "<sheet ")) != NULL && nsheets < MAX_SHEETS) {
        const char *end = strchr(p, '>');
        if (!end) {
            break;
        }
        char *tag = text_new(p, (int64_t)(end - p));
        char *name = attr_get(tag, "name");
        char *id = attr_get(tag, "r:id");
        if (id) {
            names[nsheets] = name ? text_new(name, (int64_t)strlen(name)) : text_new("", 0);
            rids[nsheets] = text_new(id, (int64_t)strlen(id));
            nsheets++;
        }
        strand_data_free(tag);
        strand_data_free(name);
        strand_data_free(id);
        p = end;
    }
    char *shared_xml = zip_text(zip, "xl/sharedStrings.xml");
    int64_t shared_n = 0;
    char **shared = shared_strings(shared_xml, &shared_n);
    xlsx_cache_clear();
    xlsx_cache.path = (char *)malloc(strlen(path) + 1);
    if (xlsx_cache.path) {
        memcpy(xlsx_cache.path, path, strlen(path) + 1);
    }
    xlsx_cache.mtime = strand_file_modified(path);
    xlsx_cache.n = nsheets;
    xlsx_cache.names = nsheets ? (char **)calloc((size_t)nsheets, sizeof(char *)) : NULL;
    xlsx_cache.csv = nsheets ? (char **)calloc((size_t)nsheets, sizeof(char *)) : NULL;
    for (int64_t i = 0; i < nsheets; i++) {
        char pattern[64];
        char target_path[256];
        target_path[0] = 0;
        snprintf(pattern, sizeof(pattern), "Id=\"%s\"", rids[i] ? rids[i] : "");
        const char *rel = strstr(rels, pattern);
        char *target = NULL;
        if (rel) {
            const char *tag = rel;
            while (tag > rels && *tag != '<') tag--;
            const char *tag_end = strchr(rel, '>');
            if (tag_end) {
                char *whole = text_new(tag, (int64_t)(tag_end - tag));
                target = whole ? attr_get(whole, "Target") : NULL;
                strand_data_free(whole);
            }
        }
        if (target) {
            if (strncmp(target, "/xl/", 4) == 0) snprintf(target_path, sizeof(target_path), "%s", target + 1);
            else if (strncmp(target, "xl/", 3) == 0) snprintf(target_path, sizeof(target_path), "%s", target);
            else snprintf(target_path, sizeof(target_path), "xl/%s", target);
        }
        char *xml = target_path[0] ? zip_text(zip, target_path) : NULL;
        void *built = xml ? sheet_table(xml, shared, shared_n) : NULL;
        if (xlsx_cache.names) xlsx_cache.names[i] = names[i];
        else strand_data_free(names[i]);
        names[i] = NULL;
        if (xlsx_cache.csv) xlsx_cache.csv[i] = built ? strand_csv_text(built) : text_new("", 0);
        strand_csv_free(built);
        strand_data_free(xml);
        strand_data_free(target);
        strand_data_free(rids[i]);
    }
    for (int64_t i = 0; i < shared_n; i++) strand_data_free(shared[i]);
    free(shared);
    strand_data_free(shared_xml);
    strand_data_free(book);
    strand_data_free(rels);
    zip_free(zip);
    return xlsx_from_cache(path, sheet);
}

static void col_name(int64_t col, char *out) {
    char tmp[8];
    int n = 0;
    col++;
    while (col > 0 && n < 7) {
        col--;
        tmp[n++] = (char)('A' + (col % 26));
        col /= 26;
    }
    for (int i = 0; i < n; i++) {
        out[i] = tmp[n - 1 - i];
    }
    out[n] = 0;
}

static int zip_add_item(Zip *zip, const char *name, const char *text) {
    ZipItem *grown = (ZipItem *)realloc(zip->items, (size_t)(zip->count + 1) * sizeof(ZipItem));
    if (!grown) {
        return 0;
    }
    zip->items = grown;
    zip->items[zip->count].name = (char *)malloc(strlen(name) + 1);
    if (zip->items[zip->count].name) {
        memcpy(zip->items[zip->count].name, name, strlen(name) + 1);
    }
    zip->items[zip->count].len = text ? (int64_t)strlen(text) : 0;
    zip->items[zip->count].data = (uint8_t *)malloc((size_t)zip->items[zip->count].len + 1);
    if (!zip->items[zip->count].name || !zip->items[zip->count].data) {
        return 0;
    }
    if (text && zip->items[zip->count].len > 0) {
        memcpy(zip->items[zip->count].data, text, (size_t)zip->items[zip->count].len);
    }
    zip->items[zip->count].data[zip->items[zip->count].len] = 0;
    zip->count++;
    return 1;
}

static int zip_write(const char *path, Zip *zip) {
    int64_t n = 0;
    uint8_t *bytes = zip_store(zip->items, zip->count, &n);
    if (!bytes) {
        return 0;
    }
    int64_t wrote = 0;
    FILE *fp = fopen(path, "wb");
    if (!fp || (n > 0 && fwrite(bytes, 1, (size_t)n, fp) != (size_t)n)) {
        if (fp) fclose(fp);
        free(bytes);
        return 0;
    }
    fclose(fp);
    free(bytes);
    (void)wrote;
    return 1;
}

static char *sheet_xml(const void *table) {
    Buf sheet = {0};
    int64_t rows = table ? strand_csv_rows(table) : 0;
    int64_t cols = table ? strand_csv_cols(table) : 0;
    buf_str(&sheet, "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>");
    buf_str(&sheet, "<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\"><sheetData>");
    for (int64_t r = 0; r < rows; r++) {
        char line[64];
        snprintf(line, sizeof(line), "<row r=\"%lld\">", (long long)(r + 1));
        buf_str(&sheet, line);
        for (int64_t c = 0; c < cols; c++) {
            char col[8];
            col_name(c, col);
            snprintf(line, sizeof(line), "<c r=\"%s%lld\" t=\"inlineStr\"><is><t>", col, (long long)(r + 1));
            buf_str(&sheet, line);
            xml_escape(&sheet, strand_csv_at(table, r, c));
            buf_str(&sheet, "</t></is></c>");
        }
        buf_str(&sheet, "</row>");
    }
    buf_str(&sheet, "</sheetData></worksheet>");
    char *owned = sheet.data;
    sheet.data = NULL;
    sheet.len = 0;
    sheet.cap = 0;
    return owned;
}

int64_t strand_write_xlsx(const char *path, const void *table) {
    if (!path || !table) {
        return -1;
    }
    char *sheet = sheet_xml(table);
    Zip zip = {0};
    const char *types = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
                        "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
                        "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
                        "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
                        "<Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/>"
                        "<Override PartName=\"/xl/worksheets/sheet1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/>"
                        "</Types>";
    const char *root = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
                       "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
                       "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"xl/workbook.xml\"/>"
                       "</Relationships>";
    const char *book = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
                       "<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
                       "<sheets><sheet name=\"Sheet1\" sheetId=\"1\" r:id=\"rId1\"/></sheets></workbook>";
    const char *wrel = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
                       "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
                       "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet1.xml\"/>"
                       "</Relationships>";
    int ok = zip_add_item(&zip, "[Content_Types].xml", types) && zip_add_item(&zip, "_rels/.rels", root) &&
             zip_add_item(&zip, "xl/workbook.xml", book) && zip_add_item(&zip, "xl/_rels/workbook.xml.rels", wrel) &&
             zip_add_item(&zip, "xl/worksheets/sheet1.xml", sheet);
    free(sheet);
    int64_t status = ok && zip_write(path, &zip) ? 0 : -1;
    for (int64_t i = 0; i < zip.count; i++) {
        free(zip.items[i].name);
        free(zip.items[i].data);
    }
    free(zip.items);
    return status;
}

int64_t strand_write_xlsx_pair(const char *path, const void *left, const char *left_name, const void *right, const char *right_name) {
    if (!path || !left || !right) {
        return -1;
    }
    if (!left_name || !left_name[0]) left_name = "Sheet1";
    if (!right_name || !right_name[0]) right_name = "Sheet2";
    char *first = sheet_xml(left);
    char *second = sheet_xml(right);
    char book[1024];
    char rels[1024];
    char types[1024];
    snprintf(types, sizeof(types),
             "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
             "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
             "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
             "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
             "<Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/>"
             "<Override PartName=\"/xl/worksheets/sheet1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/>"
             "<Override PartName=\"/xl/worksheets/sheet2.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/>"
             "</Types>");
    snprintf(book, sizeof(book),
             "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
             "<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
             "<sheets><sheet name=\"%s\" sheetId=\"1\" r:id=\"rId1\"/><sheet name=\"%s\" sheetId=\"2\" r:id=\"rId2\"/></sheets></workbook>",
             left_name, right_name);
    snprintf(rels, sizeof(rels),
             "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
             "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
             "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet1.xml\"/>"
             "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet2.xml\"/>"
             "</Relationships>");
    const char *root = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
                       "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
                       "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"xl/workbook.xml\"/>"
                       "</Relationships>";
    Zip zip = {0};
    int ok = first && second && zip_add_item(&zip, "[Content_Types].xml", types) && zip_add_item(&zip, "_rels/.rels", root) &&
             zip_add_item(&zip, "xl/workbook.xml", book) && zip_add_item(&zip, "xl/_rels/workbook.xml.rels", rels) &&
             zip_add_item(&zip, "xl/worksheets/sheet1.xml", first) && zip_add_item(&zip, "xl/worksheets/sheet2.xml", second);
    free(first);
    free(second);
    int64_t status = ok && zip_write(path, &zip) ? 0 : -1;
    for (int64_t i = 0; i < zip.count; i++) {
        free(zip.items[i].name);
        free(zip.items[i].data);
    }
    free(zip.items);
    return status;
}

char *strand_open_docx(const char *path) {
    Zip *zip = zip_read(path);
    if (!zip) {
        return NULL;
    }
    char *xml = zip_text(zip, "word/document.xml");
    zip_free(zip);
    if (!xml) {
        return NULL;
    }
    Buf b = {0};
    const char *p = xml;
    int para = 0;
    while (*p) {
        if (strncmp(p, "<w:p", 4) == 0 && (p[4] == ' ' || p[4] == '>')) {
            if (para && (b.len == 0 || b.data[b.len - 1] != '\n')) {
                buf_ch(&b, '\n');
            }
            para = 1;
        }
        if (strncmp(p, "<w:t", 4) == 0) {
            const char *gt = strchr(p, '>');
            const char *end = gt ? strstr(gt, "</w:t>") : NULL;
            if (gt && end) {
                xml_decode(gt + 1, (int64_t)(end - (gt + 1)), &b);
                p = end + 6;
                continue;
            }
        }
        p++;
    }
    strand_data_free(xml);
    while (b.len > 0 && b.data[b.len - 1] == '\n') {
        b.len--;
        b.data[b.len] = 0;
    }
    char *out = text_new(b.data ? b.data : "", (int64_t)b.len);
    buf_free(&b);
    return out;
}

int64_t strand_write_docx(const char *path, const char *text) {
    if (!path || !text) {
        return -1;
    }
    Buf body = {0};
    buf_str(&body, "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>");
    buf_str(&body, "<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\"><w:body>");
    const char *p = text;
    while (*p) {
        const char *nl = strchr(p, '\n');
        int64_t n = nl ? (int64_t)(nl - p) : (int64_t)strlen(p);
        char *line = text_new(p, n);
        buf_str(&body, "<w:p><w:r><w:t>");
        xml_escape(&body, line);
        buf_str(&body, "</w:t></w:r></w:p>");
        strand_data_free(line);
        if (!nl) {
            break;
        }
        p = nl + 1;
        if (*p == 0) {
            break;
        }
    }
    buf_str(&body, "</w:body></w:document>");
    const char *types = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
                        "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
                        "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
                        "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
                        "<Override PartName=\"/word/document.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml\"/>"
                        "</Types>";
    const char *root = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
                       "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
                       "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"word/document.xml\"/>"
                       "</Relationships>";
    Zip zip = {0};
    int ok = zip_add_item(&zip, "[Content_Types].xml", types) && zip_add_item(&zip, "_rels/.rels", root) &&
             zip_add_item(&zip, "word/document.xml", body.data);
    buf_free(&body);
    int64_t status = ok && zip_write(path, &zip) ? 0 : -1;
    for (int64_t i = 0; i < zip.count; i++) {
        free(zip.items[i].name);
        free(zip.items[i].data);
    }
    free(zip.items);
    return status;
}

static void pdf_scan(const uint8_t *data, int64_t n, Buf *out) {
    for (int64_t i = 0; i < n; i++) {
        if (data[i] != '(') {
            continue;
        }
        Buf text = {0};
        int64_t j = i + 1;
        int ok = 0;
        while (j < n) {
            if (data[j] == '\\' && j + 1 < n) {
                char c = (char)data[++j];
                if (c == 'n') buf_ch(&text, '\n');
                else if (c == 'r') buf_ch(&text, '\r');
                else if (c == 't') buf_ch(&text, '\t');
                else buf_ch(&text, c);
                j++;
                continue;
            }
            if (data[j] == ')') {
                ok = 1;
                j++;
                break;
            }
            buf_ch(&text, (char)data[j]);
            j++;
        }
        while (j < n && (data[j] == ' ' || data[j] == '\n' || data[j] == '\r')) j++;
        int keep = ok && j + 1 < n && data[j] == 'T' && data[j + 1] == 'j';
        if (!keep && ok && j < n && data[j] == ']') {
            while (j < n && data[j] != 'T' && j < i + 16) j++;
            keep = j + 1 < n && data[j] == 'T' && data[j + 1] == 'J';
        }
        if (keep && text.len > 0) {
            if (out->len > 0) buf_ch(out, '\n');
            buf_add(out, text.data, text.len);
        }
        buf_free(&text);
        if (ok) {
            i = j;
        }
    }
}

char *strand_open_pdf(const char *path) {
    int64_t n = 0;
    uint8_t *raw = strand_read_file(path, &n);
    if (!raw || n < 5 || memcmp(raw, "%PDF-", 5) != 0) {
        free(raw);
        return NULL;
    }
    Buf out = {0};
    const uint8_t *p = raw;
    const uint8_t *end = raw + n;
    while (p + 6 < end) {
        const uint8_t *stream = NULL;
        for (const uint8_t *q = p; q + 6 < end; q++) {
            if (memcmp(q, "stream", 6) == 0) {
                stream = q;
                break;
            }
        }
        if (!stream) {
            break;
        }
        const uint8_t *data = stream + 6;
        if (data < end && *data == '\r') data++;
        if (data < end && *data == '\n') data++;
        const uint8_t *stop = NULL;
        for (const uint8_t *q = data; q + 9 < end; q++) {
            if (memcmp(q, "endstream", 9) == 0) {
                stop = q;
                break;
            }
        }
        if (!stop) {
            break;
        }
        int flate = 0;
        const uint8_t *dict = stream > raw + 200 ? stream - 200 : raw;
        for (const uint8_t *q = dict; q + 11 < stream; q++) {
            if (memcmp(q, "FlateDecode", 11) == 0) {
                flate = 1;
                break;
            }
        }
        if (flate) {
            int64_t got_n = 0;
            uint8_t *got = inflate_auto(data, (int64_t)(stop - data), &got_n);
            if (got) {
                pdf_scan(got, got_n, &out);
                free(got);
            }
        } else {
            pdf_scan(data, (int64_t)(stop - data), &out);
        }
        p = stop + 9;
    }
    if (out.len == 0) {
        pdf_scan(raw, n, &out);
    }
    free(raw);
    char *text = text_new(out.data ? out.data : "", (int64_t)out.len);
    buf_free(&out);
    return text;
}

static int pdf_escape(Buf *b, const char *text) {
    for (const unsigned char *p = (const unsigned char *)(text ? text : ""); *p; p++) {
        if (*p == '(' || *p == ')' || *p == '\\') {
            if (!buf_ch(b, '\\') || !buf_ch(b, (char)*p)) return 0;
        } else if (*p == '\n') {
            return 1;
        } else if (!buf_ch(b, (char)*p)) {
            return 0;
        }
    }
    return 1;
}

int64_t strand_write_pdf(const char *path, const char *text) {
    if (!path || !text) {
        return -1;
    }
    Buf content = {0};
    buf_str(&content, "BT /F1 12 Tf 72 740 Td\n");
    const char *p = text;
    int first = 1;
    while (*p) {
        const char *nl = strchr(p, '\n');
        int64_t n = nl ? (int64_t)(nl - p) : (int64_t)strlen(p);
        char *line = text_new(p, n);
        if (!first) {
            buf_str(&content, "T*\n");
        }
        first = 0;
        buf_ch(&content, '(');
        pdf_escape(&content, line);
        buf_str(&content, ") Tj\n");
        strand_data_free(line);
        if (!nl) break;
        p = nl + 1;
        if (*p == 0) break;
    }
    buf_str(&content, "ET\n");
    Buf file = {0};
    buf_str(&file, "%PDF-1.4\n");
    long off[6] = {0};
    off[1] = (long)file.len;
    buf_str(&file, "1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n");
    off[2] = (long)file.len;
    buf_str(&file, "2 0 obj\n<< /Type /Pages /Kids [3 0 R] /Count 1 >>\nendobj\n");
    off[3] = (long)file.len;
    buf_str(&file, "3 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 4 0 R /Resources << /Font << /F1 5 0 R >> >> >>\nendobj\n");
    off[4] = (long)file.len;
    char header[80];
    snprintf(header, sizeof(header), "4 0 obj\n<< /Length %lld >>\nstream\n", (long long)content.len);
    buf_str(&file, header);
    buf_add(&file, content.data, content.len);
    buf_str(&file, "endstream\nendobj\n");
    off[5] = (long)file.len;
    buf_str(&file, "5 0 obj\n<< /Type /Font /Subtype /Type1 /BaseFont /Courier >>\nendobj\n");
    long xref = (long)file.len;
    buf_str(&file, "xref\n0 6\n0000000000 65535 f \n");
    for (int i = 1; i <= 5; i++) {
        char line[32];
        snprintf(line, sizeof(line), "%010ld 00000 n \n", off[i]);
        buf_str(&file, line);
    }
    char trailer[128];
    snprintf(trailer, sizeof(trailer), "trailer\n<< /Size 6 /Root 1 0 R >>\nstartxref\n%ld\n%%%%EOF\n", xref);
    buf_str(&file, trailer);
    FILE *fp = fopen(path, "wb");
    int64_t bytes = (int64_t)file.len;
    int ok = fp && file.data && fwrite(file.data, 1, file.len, fp) == file.len;
    if (fp) fclose(fp);
    buf_free(&content);
    buf_free(&file);
    return ok ? bytes : -1;
}

void *strand_list_zip(const char *path) {
    Zip *zip = zip_read(path);
    if (!zip) {
        return NULL;
    }
    Buf csv = {0};
    buf_str(&csv, "name,size\n");
    for (int64_t i = 0; i < zip->count; i++) {
        size_t n = strlen(zip->items[i].name);
        if (n > 0 && zip->items[i].name[n - 1] == '/') {
            continue;
        }
        buf_ch(&csv, '"');
        for (char *s = zip->items[i].name; *s; s++) {
            if (*s == '"') buf_ch(&csv, '"');
            buf_ch(&csv, *s);
        }
        char num[32];
        snprintf(num, sizeof(num), "\",\"%lld\"\n", (long long)zip->items[i].len);
        buf_str(&csv, num);
    }
    void *table = strand_table_parse(csv.data ? csv.data : "", (int64_t)csv.len, ',');
    buf_free(&csv);
    zip_free(zip);
    return table;
}

char *strand_open_zip_text(const char *path, const char *name) {
    if (!name) {
        return NULL;
    }
    Zip *zip = zip_read(path);
    if (!zip) {
        return NULL;
    }
    char *text = zip_text(zip, name);
    zip_free(zip);
    return text;
}

static int ensure_parent(const char *path) {
    char *copy = text_dup(path);
    if (!copy) {
        return 0;
    }
    for (char *p = copy + 1; *p; p++) {
        if (*p == '/' || *p == '\\') {
            char saved = *p;
            *p = 0;
#ifdef _WIN32
            _mkdir(copy);
#else
            mkdir(copy, 0777);
#endif
            *p = saved;
        }
    }
    strand_data_free(copy);
    return 1;
}

int64_t strand_extract_zip(const char *path, const char *folder) {
    if (!folder || strand_make_folder(folder) != 0 && !strand_is_dir(folder)) {
        return -1;
    }
    Zip *zip = zip_read(path);
    if (!zip) {
        return -1;
    }
    for (int64_t i = 0; i < zip->count; i++) {
        if (unsafe_name(zip->items[i].name)) {
            continue;
        }
        char *dest = (char *)malloc(strlen(folder) + strlen(zip->items[i].name) + 2);
        if (!dest) {
            zip_free(zip);
            return -1;
        }
        sprintf(dest, "%s/%s", folder, zip->items[i].name);
        size_t n = strlen(zip->items[i].name);
        if (n > 0 && zip->items[i].name[n - 1] == '/') {
            strand_make_folder(dest);
            free(dest);
            continue;
        }
        ensure_parent(dest);
        FILE *fp = fopen(dest, "wb");
        if (!fp || (zip->items[i].len > 0 && fwrite(zip->items[i].data, 1, (size_t)zip->items[i].len, fp) != (size_t)zip->items[i].len)) {
            if (fp) fclose(fp);
            free(dest);
            zip_free(zip);
            return -1;
        }
        fclose(fp);
        free(dest);
    }
    zip_free(zip);
    return 0;
}

int64_t strand_add_zip(const char *path, const char *name, const char *text) {
    if (!path || !name || !text || unsafe_name(name)) {
        return -1;
    }
    Zip *zip = zip_read(path);
    if (!zip) {
        if (strand_file_exists(path)) {
            return -1;
        }
        zip = (Zip *)calloc(1, sizeof(Zip));
        if (!zip) {
            return -1;
        }
    }
    int replaced = 0;
    for (int64_t i = 0; i < zip->count; i++) {
        if (strcmp(zip->items[i].name, name) == 0) {
            free(zip->items[i].data);
            zip->items[i].len = (int64_t)strlen(text);
            zip->items[i].data = (uint8_t *)malloc((size_t)zip->items[i].len + 1);
            memcpy(zip->items[i].data, text, (size_t)zip->items[i].len + 1);
            replaced = 1;
            break;
        }
    }
    if (!replaced && !zip_add_item(zip, name, text)) {
        zip_free(zip);
        return -1;
    }
    int ok = zip_write(path, zip);
    zip_free(zip);
    return ok ? 0 : -1;
}
