#include "strand_viz_int.h"

/* ============================================================================
 * 2D RGBA Canvas Primitives
 * ============================================================================ */

VizCanvas *viz_canvas_new(int w, int h, VizColor bg) {
    if (w < 16) w = 16;
    if (h < 16) h = 16;
    if (w > 4096) w = 4096;
    if (h > 4096) h = 4096;
    VizCanvas *c = (VizCanvas *)calloc(1, sizeof(VizCanvas));
    if (!c) return NULL;
    c->width = w;
    c->height = h;
    size_t n = (size_t)w * (size_t)h * 4;
    c->rgba = (uint8_t *)malloc(n);
    if (!c->rgba) { free(c); return NULL; }
    for (int i = 0; i < w * h; i++) {
        c->rgba[i * 4 + 0] = bg.r;
        c->rgba[i * 4 + 1] = bg.g;
        c->rgba[i * 4 + 2] = bg.b;
        c->rgba[i * 4 + 3] = bg.a;
    }
    return c;
}

void viz_canvas_free(VizCanvas *c) {
    if (!c) return;
    free(c->rgba);
    free(c);
}

static int hex_nibble(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return 0;
}

VizColor viz_hex_color(const char *hex, uint8_t alpha) {
    VizColor out = { 30, 41, 59, alpha };
    if (!hex) return out;
    if (*hex == '#') hex++;
    size_t len = strlen(hex);
    if (len >= 6) {
        out.r = (uint8_t)((hex_nibble(hex[0]) << 4) | hex_nibble(hex[1]));
        out.g = (uint8_t)((hex_nibble(hex[2]) << 4) | hex_nibble(hex[3]));
        out.b = (uint8_t)((hex_nibble(hex[4]) << 4) | hex_nibble(hex[5]));
    } else if (len >= 3) {
        out.r = (uint8_t)(hex_nibble(hex[0]) * 17);
        out.g = (uint8_t)(hex_nibble(hex[1]) * 17);
        out.b = (uint8_t)(hex_nibble(hex[2]) * 17);
    }
    return out;
}

void viz_blend_px(VizCanvas *c, int x, int y, VizColor col) {
    if (!c || x < 0 || y < 0 || x >= c->width || y >= c->height || col.a == 0) return;
    uint8_t *dst = c->rgba + ((size_t)y * (size_t)c->width + (size_t)x) * 4;
    if (col.a == 255) {
        dst[0] = col.r; dst[1] = col.g; dst[2] = col.b; dst[3] = 255;
        return;
    }
    uint32_t a = col.a;
    uint32_t inv = 255u - a;
    dst[0] = (uint8_t)((col.r * a + dst[0] * inv + 127u) / 255u);
    dst[1] = (uint8_t)((col.g * a + dst[1] * inv + 127u) / 255u);
    dst[2] = (uint8_t)((col.b * a + dst[2] * inv + 127u) / 255u);
    dst[3] = 255;
}

void viz_fill_rect(VizCanvas *c, int x, int y, int w, int h, VizColor col) {
    if (!c || w <= 0 || h <= 0) return;
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > c->width ? c->width : x + w;
    int y1 = y + h > c->height ? c->height : y + h;
    for (int py = y0; py < y1; py++) {
        for (int px = x0; px < x1; px++) {
            viz_blend_px(c, px, py, col);
        }
    }
}

void viz_stroke_rect(VizCanvas *c, int x, int y, int w, int h, int thick, VizColor col) {
    if (!c || w <= 0 || h <= 0) return;
    if (thick < 1) thick = 1;
    viz_fill_rect(c, x, y, w, thick, col);
    viz_fill_rect(c, x, y + h - thick, w, thick, col);
    viz_fill_rect(c, x, y, thick, h, col);
    viz_fill_rect(c, x + w - thick, y, thick, h, col);
}

void viz_fill_circle(VizCanvas *c, double cx, double cy, double r, VizColor col) {
    if (!c || r <= 0.0) return;
    int x0 = (int)floor(cx - r - 1.0);
    int y0 = (int)floor(cy - r - 1.0);
    int x1 = (int)ceil(cx + r + 1.0);
    int y1 = (int)ceil(cy + r + 1.0);
    for (int py = y0; py <= y1; py++) {
        for (int px = x0; px <= x1; px++) {
            double dx = (px + 0.5) - cx;
            double dy = (py + 0.5) - cy;
            double d = sqrt(dx * dx + dy * dy);
            if (d <= r - 0.5) {
                viz_blend_px(c, px, py, col);
            } else if (d < r + 0.5) {
                double cov = (r + 0.5) - d;
                VizColor ac = col;
                ac.a = (uint8_t)(col.a * cov);
                viz_blend_px(c, px, py, ac);
            }
        }
    }
}

void viz_draw_line(VizCanvas *c, double x0, double y0, double x1, double y1, double thick, VizColor col) {
    if (!c) return;
    if (thick < 1.0) thick = 1.0;
    double dx = x1 - x0;
    double dy = y1 - y0;
    double len2 = dx * dx + dy * dy;
    double hr = thick * 0.5;
    if (len2 < 1e-9) {
        viz_fill_circle(c, x0, y0, hr, col);
        return;
    }
    int minx = (int)floor((x0 < x1 ? x0 : x1) - hr - 1.5);
    int maxx = (int)ceil((x0 > x1 ? x0 : x1) + hr + 1.5);
    int miny = (int)floor((y0 < y1 ? y0 : y1) - hr - 1.5);
    int maxy = (int)ceil((y0 > y1 ? y0 : y1) + hr + 1.5);
    if (minx < 0) minx = 0;
    if (miny < 0) miny = 0;
    if (maxx >= c->width) maxx = c->width - 1;
    if (maxy >= c->height) maxy = c->height - 1;

    for (int py = miny; py <= maxy; py++) {
        for (int px = minx; px <= maxx; px++) {
            double ppx = px + 0.5;
            double ppy = py + 0.5;
            double t = ((ppx - x0) * dx + (ppy - y0) * dy) / len2;
            if (t < 0.0) t = 0.0;
            else if (t > 1.0) t = 1.0;
            double nx = x0 + t * dx;
            double ny = y0 + t * dy;
            double dist = hypot(ppx - nx, ppy - ny);
            if (dist <= hr - 0.5) {
                viz_blend_px(c, px, py, col);
            } else if (dist < hr + 0.5) {
                double cov = (hr + 0.5) - dist;
                VizColor ac = col;
                ac.a = (uint8_t)(col.a * cov);
                viz_blend_px(c, px, py, ac);
            }
        }
    }
}

void viz_fill_poly(VizCanvas *c, const double *xs, const double *ys, int n, VizColor col) {
    if (!c || !xs || !ys || n < 3) return;
    double miny = ys[0], maxy = ys[0];
    for (int i = 1; i < n; i++) {
        if (ys[i] < miny) miny = ys[i];
        if (ys[i] > maxy) maxy = ys[i];
    }
    int iy0 = (int)floor(miny);
    int iy1 = (int)ceil(maxy);
    if (iy0 < 0) iy0 = 0;
    if (iy1 >= c->height) iy1 = c->height - 1;

    double *nodes = (double *)malloc((size_t)(n + 2) * sizeof(double));
    if (!nodes) return;

    for (int py = iy0; py <= iy1; py++) {
        double sy = py + 0.5;
        int nn = 0;
        for (int i = 0, j = n - 1; i < n; j = i++) {
            double yi = ys[i], yj = ys[j];
            if ((yi < sy && yj >= sy) || (yj < sy && yi >= sy)) {
                nodes[nn++] = xs[i] + (sy - yi) / (yj - yi) * (xs[j] - xs[i]);
            }
        }
        /* Insertion sort intersections */
        for (int i = 1; i < nn; i++) {
            double v = nodes[i];
            int k = i - 1;
            while (k >= 0 && nodes[k] > v) { nodes[k + 1] = nodes[k]; k--; }
            nodes[k + 1] = v;
        }
        for (int i = 0; i + 1 < nn; i += 2) {
            int ix0 = (int)ceil(nodes[i] - 0.5);
            int ix1 = (int)floor(nodes[i + 1] - 0.5);
            if (ix0 < 0) ix0 = 0;
            if (ix1 >= c->width) ix1 = c->width - 1;
            for (int px = ix0; px <= ix1; px++) {
                viz_blend_px(c, px, py, col);
            }
        }
    }
    free(nodes);
}

/* ============================================================================
 * Crisp 5x7 ASCII Bitmap Font (printable ASCII 32..126)
 * Each character is 7 rows of 5-bit masks (MSB = leftmost pixel of 5).
 * ============================================================================ */

static const uint8_t *font_glyph_5x7(char ch) {
    static const uint8_t space[7] = {0,0,0,0,0,0,0};
    static const uint8_t digits[10][7] = {
        {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, /* 0 */
        {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}, /* 1 */
        {0x0E,0x11,0x01,0x06,0x08,0x10,0x1F}, /* 2 */
        {0x1F,0x02,0x04,0x06,0x01,0x11,0x0E}, /* 3 */
        {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, /* 4 */
        {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}, /* 5 */
        {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, /* 6 */
        {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}, /* 7 */
        {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, /* 8 */
        {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}, /* 9 */
    };
    static const uint8_t upper[26][7] = {
        {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}, /* A */
        {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}, /* B */
        {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, /* C */
        {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C}, /* D */
        {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, /* E */
        {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}, /* F */
        {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}, /* G */
        {0x11,0x11,0x11,0x1F,0x11,0x11,0x11}, /* H */
        {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}, /* I */
        {0x07,0x02,0x02,0x02,0x02,0x12,0x0C}, /* J */
        {0x11,0x12,0x14,0x18,0x14,0x12,0x11}, /* K */
        {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}, /* L */
        {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}, /* M */
        {0x11,0x19,0x15,0x13,0x11,0x11,0x11}, /* N */
        {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}, /* O */
        {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}, /* P */
        {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}, /* Q */
        {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}, /* R */
        {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}, /* S */
        {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}, /* T */
        {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}, /* U */
        {0x11,0x11,0x11,0x11,0x11,0x0A,0x04}, /* V */
        {0x11,0x11,0x11,0x15,0x15,0x1B,0x11}, /* W */
        {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}, /* X */
        {0x11,0x11,0x0A,0x04,0x04,0x04,0x04}, /* Y */
        {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}, /* Z */
    };
    static const uint8_t lower[26][7] = {
        {0x00,0x00,0x0E,0x01,0x0F,0x11,0x0F}, /* a */
        {0x10,0x10,0x1E,0x11,0x11,0x11,0x1E}, /* b */
        {0x00,0x00,0x0E,0x10,0x10,0x11,0x0E}, /* c */
        {0x01,0x01,0x0F,0x11,0x11,0x11,0x0F}, /* d */
        {0x00,0x00,0x0E,0x11,0x1F,0x10,0x0E}, /* e */
        {0x06,0x08,0x1C,0x08,0x08,0x08,0x08}, /* f */
        {0x00,0x0F,0x11,0x11,0x0F,0x01,0x0E}, /* g */
        {0x10,0x10,0x1E,0x11,0x11,0x11,0x11}, /* h */
        {0x04,0x00,0x0C,0x04,0x04,0x04,0x0E}, /* i */
        {0x02,0x00,0x06,0x02,0x02,0x12,0x0C}, /* j */
        {0x10,0x10,0x12,0x14,0x18,0x14,0x12}, /* k */
        {0x0C,0x04,0x04,0x04,0x04,0x04,0x0E}, /* l */
        {0x00,0x00,0x1A,0x15,0x15,0x11,0x11}, /* m */
        {0x00,0x00,0x1E,0x11,0x11,0x11,0x11}, /* n */
        {0x00,0x00,0x0E,0x11,0x11,0x11,0x0E}, /* o */
        {0x00,0x1E,0x11,0x11,0x1E,0x10,0x10}, /* p */
        {0x00,0x0F,0x11,0x11,0x0F,0x01,0x01}, /* q */
        {0x00,0x00,0x16,0x19,0x10,0x10,0x10}, /* r */
        {0x00,0x00,0x0F,0x10,0x0E,0x01,0x1E}, /* s */
        {0x08,0x08,0x1C,0x08,0x08,0x09,0x06}, /* t */
        {0x00,0x00,0x11,0x11,0x11,0x13,0x0D}, /* u */
        {0x00,0x00,0x11,0x11,0x11,0x0A,0x04}, /* v */
        {0x00,0x00,0x11,0x11,0x15,0x15,0x0A}, /* w */
        {0x00,0x00,0x11,0x0A,0x04,0x0A,0x11}, /* x */
        {0x00,0x11,0x11,0x0F,0x01,0x02,0x0C}, /* y */
        {0x00,0x00,0x1F,0x02,0x04,0x08,0x1F}, /* z */
    };
    static const uint8_t g_dot[7]   = {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C};
    static const uint8_t g_comma[7] = {0x00,0x00,0x00,0x00,0x04,0x04,0x08};
    static const uint8_t g_minus[7] = {0x00,0x00,0x00,0x1F,0x00,0x00,0x00};
    static const uint8_t g_plus[7]  = {0x00,0x04,0x04,0x1F,0x04,0x04,0x00};
    static const uint8_t g_slash[7] = {0x01,0x02,0x02,0x04,0x08,0x08,0x10};
    static const uint8_t g_colon[7] = {0x00,0x0C,0x0C,0x00,0x0C,0x0C,0x00};
    static const uint8_t g_pct[7]   = {0x19,0x1A,0x02,0x04,0x08,0x0B,0x13};
    static const uint8_t g_dlr[7]   = {0x04,0x0F,0x14,0x0E,0x05,0x1E,0x04};
    static const uint8_t g_lp[7]    = {0x02,0x04,0x08,0x08,0x08,0x04,0x02};
    static const uint8_t g_rp[7]    = {0x08,0x04,0x02,0x02,0x02,0x04,0x08};
    static const uint8_t g_und[7]   = {0x00,0x00,0x00,0x00,0x00,0x00,0x1F};
    static const uint8_t g_eq[7]    = {0x00,0x00,0x1F,0x00,0x1F,0x00,0x00};
    static const uint8_t g_amp[7]   = {0x0C,0x12,0x14,0x08,0x15,0x12,0x0D};

    if (ch >= '0' && ch <= '9') return digits[ch - '0'];
    if (ch >= 'A' && ch <= 'Z') return upper[ch - 'A'];
    if (ch >= 'a' && ch <= 'z') return lower[ch - 'a'];
    switch (ch) {
        case '.': return g_dot;
        case ',': return g_comma;
        case '-': return g_minus;
        case '+': return g_plus;
        case '/': return g_slash;
        case ':': return g_colon;
        case '%': return g_pct;
        case '$': return g_dlr;
        case '(': return g_lp;
        case ')': return g_rp;
        case '_': return g_und;
        case '=': return g_eq;
        case '&': return g_amp;
        default:  return space;
    }
}

int viz_text_width(const char *text, int scale) {
    if (!text) return 0;
    if (scale < 1) scale = 1;
    int len = (int)strlen(text);
    return len > 0 ? len * 6 * scale - scale : 0;
}

void viz_draw_text(VizCanvas *c, int x, int y, const char *text, int scale, VizColor col) {
    if (!c || !text) return;
    if (scale < 1) scale = 1;
    int cx = x;
    for (const char *p = text; *p; p++) {
        const uint8_t *g = font_glyph_5x7(*p);
        int dy = (*p == 'g' || *p == 'p' || *p == 'q' || *p == 'y') ? scale : 0;
        for (int row = 0; row < 7; row++) {
            uint8_t bits = g[row];
            for (int bit = 0; bit < 5; bit++) {
                if (bits & (1u << (4 - bit))) {
                    viz_fill_rect(c, cx + bit * scale, y + dy + row * scale, scale, scale, col);
                }
            }
        }
        cx += 6 * scale;
    }
}

/* ============================================================================
 * Pure-C11 PNG Encoder (RFC 2083 + RFC 1950/1951 Stored Zlib Blocks)
 * ============================================================================ */

static uint32_t png_crc32(const uint8_t *buf, size_t len) {
    static uint32_t table[256];
    static int inited = 0;
    if (!inited) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            table[i] = c;
        }
        inited = 1;
    }
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) c = table[(c ^ buf[i]) & 0xFFu] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

static uint32_t png_adler32(const uint8_t *buf, size_t len) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < len; i++) {
        a = (a + buf[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

static void put_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)(v);
}

typedef struct {
    uint8_t *data;
    size_t len;
    size_t cap;
} ByteVec;

static bool bv_push(ByteVec *v, const uint8_t *src, size_t n) {
    if (v->len + n > v->cap) {
        size_t cap = v->cap ? v->cap * 2 : 4096;
        while (cap < v->len + n) cap *= 2;
        uint8_t *p = (uint8_t *)realloc(v->data, cap);
        if (!p) return false;
        v->data = p;
        v->cap = cap;
    }
    if (n > 0 && src) memcpy(v->data + v->len, src, n);
    v->len += n;
    return true;
}

static void png_append_chunk(ByteVec *out, const char type[4], const uint8_t *payload, size_t len) {
    uint8_t hdr[8];
    put_be32(hdr, (uint32_t)len);
    memcpy(hdr + 4, type, 4);
    bv_push(out, hdr, 8);
    if (len > 0 && payload) bv_push(out, payload, len);
    /* CRC covers type (4 bytes) + payload (len bytes) */
    uint8_t *crc_buf = (uint8_t *)malloc(4 + len);
    uint32_t crc = 0;
    if (crc_buf) {
        memcpy(crc_buf, type, 4);
        if (len > 0 && payload) memcpy(crc_buf + 4, payload, len);
        crc = png_crc32(crc_buf, 4 + len);
        free(crc_buf);
    }
    uint8_t cb[4];
    put_be32(cb, crc);
    bv_push(out, cb, 4);
}

uint8_t *viz_encode_png(const VizCanvas *c, size_t *out_len) {
    if (out_len) *out_len = 0;
    if (!c || !c->rgba || c->width <= 0 || c->height <= 0) return NULL;

    size_t row_bytes = (size_t)c->width * 4;
    size_t raw_len = (size_t)c->height * (row_bytes + 1);
    uint8_t *raw = (uint8_t *)malloc(raw_len);
    if (!raw) return NULL;
    for (int y = 0; y < c->height; y++) {
        uint8_t *dst = raw + (size_t)y * (row_bytes + 1);
        dst[0] = 0; /* Filter type 0: None */
        memcpy(dst + 1, c->rgba + (size_t)y * row_bytes, row_bytes);
    }

    /* Build RFC 1950 zlib stream with RFC 1951 uncompressed stored blocks */
    ByteVec zlib = {0};
    uint8_t zhdr[2] = { 0x78, 0x01 }; /* CMF=deflate 32K, FLG=fastest */
    bv_push(&zlib, zhdr, 2);

    size_t pos = 0;
    while (pos < raw_len) {
        size_t chunk = raw_len - pos;
        if (chunk > 65535u) chunk = 65535u;
        bool last = (pos + chunk >= raw_len);
        uint8_t bhdr[5];
        bhdr[0] = last ? 0x01u : 0x00u;
        uint16_t l16 = (uint16_t)chunk;
        uint16_t nl16 = (uint16_t)(~l16);
        bhdr[1] = (uint8_t)(l16 & 0xFFu);
        bhdr[2] = (uint8_t)(l16 >> 8);
        bhdr[3] = (uint8_t)(nl16 & 0xFFu);
        bhdr[4] = (uint8_t)(nl16 >> 8);
        bv_push(&zlib, bhdr, 5);
        bv_push(&zlib, raw + pos, chunk);
        pos += chunk;
    }

    uint32_t adler = png_adler32(raw, raw_len);
    free(raw);
    uint8_t ab[4];
    put_be32(ab, adler);
    bv_push(&zlib, ab, 4);

    /* Assemble PNG file */
    ByteVec png = {0};
    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    bv_push(&png, sig, 8);

    uint8_t ihdr[13];
    put_be32(ihdr, (uint32_t)c->width);
    put_be32(ihdr + 4, (uint32_t)c->height);
    ihdr[8] = 8;  /* bit depth */
    ihdr[9] = 6;  /* RGBA */
    ihdr[10] = 0; /* deflate */
    ihdr[11] = 0; /* adaptive filtering */
    ihdr[12] = 0; /* no interlace */
    png_append_chunk(&png, "IHDR", ihdr, 13);
    png_append_chunk(&png, "IDAT", zlib.data, zlib.len);
    png_append_chunk(&png, "IEND", NULL, 0);

    free(zlib.data);
    if (out_len) *out_len = png.len;
    return png.data;
}

bool viz_save_png_file(const VizCanvas *c, const char *path) {
    if (!c || !path || !path[0]) return false;
    size_t len = 0;
    uint8_t *bytes = viz_encode_png(c, &len);
    if (!bytes || len == 0) { free(bytes); return false; }
    FILE *f = fopen(path, "wb");
    if (!f) { free(bytes); return false; }
    size_t w = fwrite(bytes, 1, len, f);
    fclose(f);
    free(bytes);
    return w == len;
}
