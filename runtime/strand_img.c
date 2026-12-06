/* Pure-C11 Native Image Operations & PNG/BMP/PPM Codec for Strand */
#include "strand_dl_int.h"
#include "strand_viz_int.h"

#define STRAND_IMG_MAGIC 0x53494D47 /* 'SIMG' */

typedef struct {
    uint32_t magic;
    int32_t width;
    int32_t height;
    uint8_t *rgba; /* width * height * 4 */
} StrandImage;

static inline StrandImage *img_check(const void *p) {
    if (!p) return NULL;
    const StrandImage *im = (const StrandImage *)p;
    if (im->magic != STRAND_IMG_MAGIC) return NULL;
    return (StrandImage *)im;
}

static inline uint8_t clamp_u8(double v) {
    if (v <= 0.0) return 0;
    if (v >= 255.0) return 255;
    return (uint8_t)(v + 0.5);
}

static StrandImage *img_alloc(int32_t w, int32_t h) {
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    StrandImage *im = (StrandImage *)calloc(1, sizeof(StrandImage));
    if (!im) return NULL;
    im->magic = STRAND_IMG_MAGIC;
    im->width = w;
    im->height = h;
    im->rgba = (uint8_t *)calloc((size_t)w * (size_t)h * 4, 1);
    return im;
}

void *strand_img_new(int64_t w, int64_t h, int64_t r, int64_t g, int64_t b, int64_t a) {
    StrandImage *im = img_alloc((int32_t)w, (int32_t)h);
    if (!im) return NULL;
    uint8_t cr = clamp_u8((double)r), cg = clamp_u8((double)g), cb = clamp_u8((double)b), ca = clamp_u8((double)a);
    size_t n = (size_t)im->width * (size_t)im->height;
    for (size_t i = 0; i < n; i++) {
        im->rgba[i * 4 + 0] = cr;
        im->rgba[i * 4 + 1] = cg;
        im->rgba[i * 4 + 2] = cb;
        im->rgba[i * 4 + 3] = ca;
    }
    return im;
}

void strand_img_free(void *p) {
    StrandImage *im = img_check(p);
    if (!im) return;
    free(im->rgba);
    im->magic = 0;
    free(im);
}

/* ============================================================================
 * Pure-C11 RFC 1951 DEFLATE Inflater + PNG / BMP / PPM Decoder
 * ============================================================================ */

typedef struct {
    const uint8_t *src;
    size_t len;
    size_t pos;
    uint32_t bitbuf;
    int bitcnt;
} BitStream;

static uint32_t bs_read_bits(BitStream *bs, int n) {
    while (bs->bitcnt < n) {
        if (bs->pos >= bs->len) return 0;
        bs->bitbuf |= ((uint32_t)bs->src[bs->pos++]) << bs->bitcnt;
        bs->bitcnt += 8;
    }
    uint32_t v = bs->bitbuf & ((1U << n) - 1U);
    bs->bitbuf >>= n;
    bs->bitcnt -= n;
    return v;
}

static void bs_align(BitStream *bs) {
    bs->bitbuf = 0;
    bs->bitcnt = 0;
}

typedef struct {
    int count[16];
    int sym[320];
} HuffTable;

static void huff_build(HuffTable *t, const uint8_t *lens, int n) {
    memset(t->count, 0, sizeof(t->count));
    for (int i = 0; i < n; i++) if (lens[i] < 16) t->count[lens[i]]++;
    t->count[0] = 0;
    int offs[16];
    offs[0] = 0;
    for (int i = 1; i < 16; i++) offs[i] = offs[i - 1] + t->count[i - 1];
    for (int i = 0; i < n; i++) {
        if (lens[i] > 0 && lens[i] < 16) t->sym[offs[lens[i]]++] = i;
    }
}

static int huff_decode(BitStream *bs, const HuffTable *t) {
    int code = 0, first = 0, idx = 0;
    for (int len = 1; len < 16; len++) {
        code |= (int)bs_read_bits(bs, 1);
        int cnt = t->count[len];
        if (code - cnt < first) return t->sym[idx + (code - first)];
        idx += cnt;
        first = (first + cnt) << 1;
        code <<= 1;
    }
    return -1;
}

static uint8_t *zlib_inflate(const uint8_t *data, size_t len, size_t *out_len) {
    if (len < 6) return NULL;
    uint8_t cmf = data[0], flg = data[1];
    if ((cmf & 0x0F) != 8 || (((uint32_t)cmf * 256U + flg) % 31U) != 0) return NULL;
    size_t hdr = (flg & 0x20) ? 6 : 2;
    if (hdr >= len) return NULL;

    BitStream bs = { data + hdr, len - hdr, 0, 0, 0 };
    size_t cap = 4096, olen = 0;
    uint8_t *out = (uint8_t *)malloc(cap);
    if (!out) return NULL;

    static const int len_base[29] = {
        3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258
    };
    static const int len_ext[29] = {
        0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0
    };
    static const int dist_base[30] = {
        1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,
        1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
    };
    static const int dist_ext[30] = {
        0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13
    };
    static const int cl_order[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};

    int bfinal = 0;
    while (!bfinal) {
        bfinal = (int)bs_read_bits(&bs, 1);
        int btype = (int)bs_read_bits(&bs, 2);
        if (btype == 0) {
            bs_align(&bs);
            if (bs.pos + 4 > bs.len) { free(out); return NULL; }
            uint16_t blen = (uint16_t)(bs.src[bs.pos] | (bs.src[bs.pos + 1] << 8));
            bs.pos += 4;
            if (bs.pos + blen > bs.len) { free(out); return NULL; }
            if (olen + blen > cap) { cap = (olen + blen) * 2; out = (uint8_t *)realloc(out, cap); }
            memcpy(out + olen, bs.src + bs.pos, blen);
            olen += blen;
            bs.pos += blen;
        } else if (btype == 1 || btype == 2) {
            HuffTable lit_t, dist_t;
            uint8_t llens[288], dlens[32];
            if (btype == 1) {
                for (int i = 0; i <= 143; i++) llens[i] = 8;
                for (int i = 144; i <= 255; i++) llens[i] = 9;
                for (int i = 256; i <= 279; i++) llens[i] = 7;
                for (int i = 280; i <= 287; i++) llens[i] = 8;
                for (int i = 0; i < 32; i++) dlens[i] = 5;
                huff_build(&lit_t, llens, 288);
                huff_build(&dist_t, dlens, 32);
            } else {
                int hlit = (int)bs_read_bits(&bs, 5) + 257;
                int hdist = (int)bs_read_bits(&bs, 5) + 1;
                int hclen = (int)bs_read_bits(&bs, 4) + 4;
                uint8_t clens[19];
                memset(clens, 0, sizeof(clens));
                for (int i = 0; i < hclen; i++) clens[cl_order[i]] = (uint8_t)bs_read_bits(&bs, 3);
                HuffTable cl_t;
                huff_build(&cl_t, clens, 19);
                uint8_t all[320];
                memset(all, 0, sizeof(all));
                int tot = hlit + hdist, idx = 0;
                while (idx < tot) {
                    int s = huff_decode(&bs, &cl_t);
                    if (s < 0) { free(out); return NULL; }
                    if (s < 16) {
                        all[idx++] = (uint8_t)s;
                    } else if (s == 16) {
                        int rep = (int)bs_read_bits(&bs, 2) + 3;
                        uint8_t prev = idx > 0 ? all[idx - 1] : 0;
                        while (rep-- > 0 && idx < tot) all[idx++] = prev;
                    } else if (s == 17) {
                        int rep = (int)bs_read_bits(&bs, 3) + 3;
                        while (rep-- > 0 && idx < tot) all[idx++] = 0;
                    } else {
                        int rep = (int)bs_read_bits(&bs, 7) + 11;
                        while (rep-- > 0 && idx < tot) all[idx++] = 0;
                    }
                }
                huff_build(&lit_t, all, hlit);
                huff_build(&dist_t, all + hlit, hdist);
            }
            for (;;) {
                int sym = huff_decode(&bs, &lit_t);
                if (sym < 0) { free(out); return NULL; }
                if (sym < 256) {
                    if (olen + 1 > cap) { cap *= 2; out = (uint8_t *)realloc(out, cap); }
                    out[olen++] = (uint8_t)sym;
                } else if (sym == 256) {
                    break;
                } else {
                    int li = sym - 257;
                    if (li >= 29) { free(out); return NULL; }
                    int ml = len_base[li] + (int)bs_read_bits(&bs, len_ext[li]);
                    int di = huff_decode(&bs, &dist_t);
                    if (di < 0 || di >= 30) { free(out); return NULL; }
                    int dist = dist_base[di] + (int)bs_read_bits(&bs, dist_ext[di]);
                    if ((size_t)dist > olen) { free(out); return NULL; }
                    if (olen + (size_t)ml > cap) { cap = (olen + (size_t)ml) * 2; out = (uint8_t *)realloc(out, cap); }
                    for (int k = 0; k < ml; k++) {
                        out[olen] = out[olen - (size_t)dist];
                        olen++;
                    }
                }
            }
        } else {
            free(out);
            return NULL;
        }
    }
    *out_len = olen;
    return out;
}

static uint32_t read_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint8_t paeth_pred(uint8_t a, uint8_t b, uint8_t c) {
    int p = (int)a + (int)b - (int)c;
    int pa = abs(p - (int)a), pb = abs(p - (int)b), pc = abs(p - (int)c);
    if (pa <= pb && pa <= pc) return a;
    return (pb <= pc) ? b : c;
}

static StrandImage *decode_png(const uint8_t *buf, size_t len) {
    static const uint8_t sig[8] = {137,80,78,71,13,10,26,10};
    if (len < 33 || memcmp(buf, sig, 8) != 0) return NULL;
    size_t pos = 8;
    int w = 0, h = 0, bitdepth = 0, ctype = 0;
    uint8_t *idat = NULL;
    size_t idat_len = 0, idat_cap = 0;
    while (pos + 12 <= len) {
        uint32_t clen = read_be32(buf + pos);
        const uint8_t *tag = buf + pos + 4;
        const uint8_t *cdata = buf + pos + 8;
        if (pos + 12 + clen > len) break;
        if (memcmp(tag, "IHDR", 4) == 0 && clen >= 13) {
            w = (int)read_be32(cdata);
            h = (int)read_be32(cdata + 4);
            bitdepth = cdata[8];
            ctype = cdata[9];
        } else if (memcmp(tag, "IDAT", 4) == 0) {
            if (idat_len + clen > idat_cap) {
                idat_cap = (idat_len + clen) * 2 + 256;
                idat = (uint8_t *)realloc(idat, idat_cap);
            }
            memcpy(idat + idat_len, cdata, clen);
            idat_len += clen;
        } else if (memcmp(tag, "IEND", 4) == 0) {
            break;
        }
        pos += 12 + clen;
    }
    if (w <= 0 || h <= 0 || bitdepth != 8 || !idat) { free(idat); return NULL; }
    int bpp = (ctype == 6) ? 4 : (ctype == 2) ? 3 : (ctype == 4) ? 2 : (ctype == 0) ? 1 : 0;
    if (bpp == 0) { free(idat); return NULL; }

    size_t raw_len = 0;
    uint8_t *raw = zlib_inflate(idat, idat_len, &raw_len);
    free(idat);
    size_t stride = (size_t)w * (size_t)bpp;
    if (!raw || raw_len < (size_t)h * (stride + 1)) { free(raw); return NULL; }

    uint8_t *recon = (uint8_t *)calloc((size_t)h * stride, 1);
    for (int y = 0; y < h; y++) {
        uint8_t filt = raw[(size_t)y * (stride + 1)];
        const uint8_t *src = raw + (size_t)y * (stride + 1) + 1;
        uint8_t *dst = recon + (size_t)y * stride;
        const uint8_t *prev = y > 0 ? (recon + (size_t)(y - 1) * stride) : NULL;
        for (size_t x = 0; x < stride; x++) {
            uint8_t a = (x >= (size_t)bpp) ? dst[x - bpp] : 0;
            uint8_t b = prev ? prev[x] : 0;
            uint8_t c = (prev && x >= (size_t)bpp) ? prev[x - bpp] : 0;
            uint8_t v = src[x];
            if (filt == 1) v = (uint8_t)(v + a);
            else if (filt == 2) v = (uint8_t)(v + b);
            else if (filt == 3) v = (uint8_t)(v + ((a + b) >> 1));
            else if (filt == 4) v = (uint8_t)(v + paeth_pred(a, b, c));
            dst[x] = v;
        }
    }
    free(raw);

    StrandImage *im = img_alloc(w, h);
    for (int y = 0; y < h; y++) {
        const uint8_t *row = recon + (size_t)y * stride;
        uint8_t *out = im->rgba + (size_t)y * (size_t)w * 4;
        for (int x = 0; x < w; x++) {
            if (ctype == 6) { memcpy(out + x * 4, row + x * 4, 4); }
            else if (ctype == 2) { out[x*4]=row[x*3]; out[x*4+1]=row[x*3+1]; out[x*4+2]=row[x*3+2]; out[x*4+3]=255; }
            else if (ctype == 4) { out[x*4]=out[x*4+1]=out[x*4+2]=row[x*2]; out[x*4+3]=row[x*2+1]; }
            else { out[x*4]=out[x*4+1]=out[x*4+2]=row[x]; out[x*4+3]=255; }
        }
    }
    free(recon);
    return im;
}

static StrandImage *decode_ppm_pgm(const uint8_t *buf, size_t len) {
    if (len < 10 || buf[0] != 'P' || (buf[1] != '5' && buf[1] != '6')) return NULL;
    bool is_rgb = (buf[1] == '6');
    size_t pos = 2;
    int vals[3] = {0, 0, 0};
    for (int k = 0; k < 3; k++) {
        while (pos < len && (isspace(buf[pos]) || buf[pos] == '#')) {
            if (buf[pos] == '#') { while (pos < len && buf[pos] != '\n') pos++; }
            else pos++;
        }
        int v = 0;
        while (pos < len && isdigit(buf[pos])) { v = v * 10 + (buf[pos] - '0'); pos++; }
        vals[k] = v;
    }
    if (pos < len && isspace(buf[pos])) pos++;
    int w = vals[0], h = vals[1];
    size_t need = (size_t)w * (size_t)h * (is_rgb ? 3 : 1);
    if (w <= 0 || h <= 0 || pos + need > len) return NULL;
    StrandImage *im = img_alloc(w, h);
    const uint8_t *src = buf + pos;
    for (int i = 0; i < w * h; i++) {
        if (is_rgb) {
            im->rgba[i*4+0] = src[i*3+0];
            im->rgba[i*4+1] = src[i*3+1];
            im->rgba[i*4+2] = src[i*3+2];
            im->rgba[i*4+3] = 255;
        } else {
            im->rgba[i*4+0] = im->rgba[i*4+1] = im->rgba[i*4+2] = src[i];
            im->rgba[i*4+3] = 255;
        }
    }
    return im;
}

static StrandImage *decode_bmp(const uint8_t *buf, size_t len) {
    if (len < 54 || buf[0] != 'B' || buf[1] != 'M') return NULL;
    uint32_t off = buf[10] | ((uint32_t)buf[11]<<8) | ((uint32_t)buf[12]<<16) | ((uint32_t)buf[13]<<24);
    int32_t w = (int32_t)(buf[18] | ((uint32_t)buf[19]<<8) | ((uint32_t)buf[20]<<16) | ((uint32_t)buf[21]<<24));
    int32_t h_raw = (int32_t)(buf[22] | ((uint32_t)buf[23]<<8) | ((uint32_t)buf[24]<<16) | ((uint32_t)buf[25]<<24));
    uint16_t bpp = (uint16_t)(buf[28] | (buf[29]<<8));
    bool top_down = h_raw < 0;
    int h = top_down ? -h_raw : h_raw;
    if (w <= 0 || h <= 0 || (bpp != 24 && bpp != 32)) return NULL;
    int bytes_pp = bpp / 8;
    size_t row_stride = ((size_t)w * (size_t)bytes_pp + 3) & ~(size_t)3;
    if (off + row_stride * (size_t)h > len) return NULL;
    StrandImage *im = img_alloc(w, h);
    for (int y = 0; y < h; y++) {
        int sy = top_down ? y : (h - 1 - y);
        const uint8_t *src = buf + off + (size_t)sy * row_stride;
        uint8_t *dst = im->rgba + (size_t)y * (size_t)w * 4;
        for (int x = 0; x < w; x++) {
            dst[x*4+0] = src[x*bytes_pp+2];
            dst[x*4+1] = src[x*bytes_pp+1];
            dst[x*4+2] = src[x*bytes_pp+0];
            dst[x*4+3] = bytes_pp == 4 ? src[x*bytes_pp+3] : 255;
        }
    }
    return im;
}

void *strand_img_load(const char *path) {
    if (!path || !*path) return NULL;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long fsz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (fsz <= 0) { fclose(f); return NULL; }
    uint8_t *buf = (uint8_t *)malloc((size_t)fsz);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)fsz, f);
    fclose(f);
    StrandImage *im = decode_png(buf, got);
    if (!im) im = decode_bmp(buf, got);
    if (!im) im = decode_ppm_pgm(buf, got);
    free(buf);
    return im;
}

bool strand_img_save_png(const void *p, const char *path) {
    const StrandImage *im = img_check(p);
    if (!im || !path || !*path) return false;
    VizCanvas cv;
    cv.width = im->width;
    cv.height = im->height;
    cv.rgba = im->rgba;
    return viz_save_png_file(&cv, path);
}

bool strand_img_save_ppm(const void *p, const char *path) {
    const StrandImage *im = img_check(p);
    if (!im || !path || !*path) return false;
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    fprintf(f, "P6\n%d %d\n255\n", im->width, im->height);
    size_t n = (size_t)im->width * (size_t)im->height;
    uint8_t *rgb = (uint8_t *)malloc(n * 3);
    for (size_t i = 0; i < n; i++) {
        rgb[i*3+0] = im->rgba[i*4+0];
        rgb[i*3+1] = im->rgba[i*4+1];
        rgb[i*3+2] = im->rgba[i*4+2];
    }
    bool ok = (fwrite(rgb, 1, n * 3, f) == n * 3);
    free(rgb);
    fclose(f);
    return ok;
}

/* ============================================================================
 * Inspection, Drawing, Conversions (ndarray & NCHW Tensor)
 * ============================================================================ */

int64_t strand_img_width(const void *p) { const StrandImage *im = img_check(p); return im ? im->width : 0; }
int64_t strand_img_height(const void *p) { const StrandImage *im = img_check(p); return im ? im->height : 0; }

void *strand_img_get_pixel(const void *p, int64_t x, int64_t y) {
    const StrandImage *im = img_check(p);
    void *lst = strand_list_new();
    if (!im || x < 0 || y < 0 || x >= im->width || y >= im->height) return lst;
    const uint8_t *px = im->rgba + ((size_t)y * (size_t)im->width + (size_t)x) * 4;
    for (int c = 0; c < 4; c++) strand_list_push_i64(lst, px[c]);
    return lst;
}

void strand_img_set_pixel(void *p, int64_t x, int64_t y, int64_t r, int64_t g, int64_t b, int64_t a) {
    StrandImage *im = img_check(p);
    if (!im || x < 0 || y < 0 || x >= im->width || y >= im->height) return;
    uint8_t *px = im->rgba + ((size_t)y * (size_t)im->width + (size_t)x) * 4;
    px[0] = clamp_u8((double)r);
    px[1] = clamp_u8((double)g);
    px[2] = clamp_u8((double)b);
    px[3] = clamp_u8((double)a);
}

void strand_img_fill_rect(void *p, int64_t x, int64_t y, int64_t w, int64_t h, int64_t r, int64_t g, int64_t b, int64_t a) {
    StrandImage *im = img_check(p);
    if (!im) return;
    for (int64_t j = y; j < y + h; j++) {
        if (j < 0 || j >= im->height) continue;
        for (int64_t i = x; i < x + w; i++) {
            if (i < 0 || i >= im->width) continue;
            strand_img_set_pixel(im, i, j, r, g, b, a);
        }
    }
}

void strand_img_draw_circle(void *p, int64_t cx, int64_t cy, int64_t rad, int64_t r, int64_t g, int64_t b, int64_t a) {
    StrandImage *im = img_check(p);
    if (!im || rad <= 0) return;
    int64_t r2 = rad * rad;
    for (int64_t j = cy - rad; j <= cy + rad; j++) {
        if (j < 0 || j >= im->height) continue;
        for (int64_t i = cx - rad; i <= cx + rad; i++) {
            if (i < 0 || i >= im->width) continue;
            int64_t dx = i - cx, dy = j - cy;
            if (dx * dx + dy * dy <= r2) strand_img_set_pixel(im, i, j, r, g, b, a);
        }
    }
}

void *strand_img_from_ndarray(const void *pa) {
    const StrandArray *a = nd_check(pa);
    if (!a || a->ndim < 2) return img_alloc(1, 1);
    double mx = 0.0;
    for (int64_t i = 0; i < a->size; i++) if (a->data[i] > mx) mx = a->data[i];
    double scale = (mx <= 1.0001) ? 255.0 : 1.0;

    if (a->ndim == 2) {
        int h = (int)a->shape[0], w = (int)a->shape[1];
        StrandImage *im = img_alloc(w, h);
        for (int i = 0; i < w * h; i++) {
            uint8_t v = clamp_u8(a->data[i] * scale);
            im->rgba[i*4+0] = im->rgba[i*4+1] = im->rgba[i*4+2] = v;
            im->rgba[i*4+3] = 255;
        }
        return im;
    }
    if (a->ndim == 3) {
        /* Support (H, W, C) where C is 1, 3, or 4 */
        int h = (int)a->shape[0], w = (int)a->shape[1], c = (int)a->shape[2];
        if (c == 1 || c == 3 || c == 4) {
            StrandImage *im = img_alloc(w, h);
            for (int y = 0; y < h; y++) {
                for (int x = 0; x < w; x++) {
                    const double *src = a->data + ((int64_t)y * w + x) * c;
                    uint8_t *dst = im->rgba + ((size_t)y * (size_t)w + (size_t)x) * 4;
                    if (c == 1) { dst[0] = dst[1] = dst[2] = clamp_u8(src[0]*scale); dst[3] = 255; }
                    else {
                        dst[0] = clamp_u8(src[0]*scale);
                        dst[1] = clamp_u8(src[1]*scale);
                        dst[2] = clamp_u8(src[2]*scale);
                        dst[3] = (c == 4) ? clamp_u8(src[3]*scale) : 255;
                    }
                }
            }
            return im;
        }
    }
    return img_alloc(1, 1);
}

void *strand_img_to_ndarray(const void *p) {
    const StrandImage *im = img_check(p);
    if (!im) return nd_alloc_1d(0);
    int64_t sh[3] = { im->height, im->width, 3 };
    StrandArray *a = nd_alloc(3, sh);
    for (int y = 0; y < im->height; y++) {
        for (int x = 0; x < im->width; x++) {
            const uint8_t *px = im->rgba + ((size_t)y * (size_t)im->width + (size_t)x) * 4;
            double *dst = a->data + ((int64_t)y * im->width + x) * 3;
            dst[0] = px[0] / 255.0;
            dst[1] = px[1] / 255.0;
            dst[2] = px[2] / 255.0;
        }
    }
    return a;
}

void *strand_img_to_tensor(const void *p) {
    const StrandImage *im = img_check(p);
    if (!im) return dl_tensor_alloc_4d(1, 3, 1, 1, false, true);
    StrandTensor *t = dl_tensor_alloc_4d(1, 3, im->height, im->width, false, true);
    int HW = im->height * im->width;
    for (int y = 0; y < im->height; y++) {
        for (int x = 0; x < im->width; x++) {
            const uint8_t *px = im->rgba + ((size_t)y * (size_t)im->width + (size_t)x) * 4;
            int idx = y * im->width + x;
            t->data[0 * HW + idx] = px[0] / 255.0;
            t->data[1 * HW + idx] = px[1] / 255.0;
            t->data[2 * HW + idx] = px[2] / 255.0;
        }
    }
    return t;
}

void *strand_img_to_gray_tensor(const void *p) {
    const StrandImage *im = img_check(p);
    if (!im) return dl_tensor_alloc_4d(1, 1, 1, 1, false, true);
    StrandTensor *t = dl_tensor_alloc_4d(1, 1, im->height, im->width, false, true);
    for (int y = 0; y < im->height; y++) {
        for (int x = 0; x < im->width; x++) {
            const uint8_t *px = im->rgba + ((size_t)y * (size_t)im->width + (size_t)x) * 4;
            double lum = (0.2126 * px[0] + 0.7152 * px[1] + 0.0722 * px[2]) / 255.0;
            t->data[y * im->width + x] = lum;
        }
    }
    return t;
}

/* ============================================================================
 * Image Transformations & Spatial Filters
 * ============================================================================ */

void *strand_img_resize(const void *p, int64_t nw, int64_t nh) {
    const StrandImage *im = img_check(p);
    if (!im || nw < 1 || nh < 1) return img_alloc(1, 1);
    StrandImage *out = img_alloc((int32_t)nw, (int32_t)nh);
    double sx = (double)im->width / (double)nw;
    double sy = (double)im->height / (double)nh;
    for (int y = 0; y < (int)nh; y++) {
        double fy = (y + 0.5) * sy - 0.5;
        if (fy < 0.0) fy = 0.0;
        if (fy > im->height - 1) fy = (double)(im->height - 1);
        int y0 = (int)fy, y1 = (y0 + 1 < im->height) ? y0 + 1 : y0;
        double wy = fy - y0;
        for (int x = 0; x < (int)nw; x++) {
            double fx = (x + 0.5) * sx - 0.5;
            if (fx < 0.0) fx = 0.0;
            if (fx > im->width - 1) fx = (double)(im->width - 1);
            int x0 = (int)fx, x1 = (x0 + 1 < im->width) ? x0 + 1 : x0;
            double wx = fx - x0;
            const uint8_t *p00 = im->rgba + ((size_t)y0 * (size_t)im->width + (size_t)x0) * 4;
            const uint8_t *p10 = im->rgba + ((size_t)y0 * (size_t)im->width + (size_t)x1) * 4;
            const uint8_t *p01 = im->rgba + ((size_t)y1 * (size_t)im->width + (size_t)x0) * 4;
            const uint8_t *p11 = im->rgba + ((size_t)y1 * (size_t)im->width + (size_t)x1) * 4;
            uint8_t *dst = out->rgba + ((size_t)y * (size_t)nw + (size_t)x) * 4;
            for (int c = 0; c < 4; c++) {
                double top = p00[c] * (1.0 - wx) + p10[c] * wx;
                double bot = p01[c] * (1.0 - wx) + p11[c] * wx;
                dst[c] = clamp_u8(top * (1.0 - wy) + bot * wy);
            }
        }
    }
    return out;
}

void *strand_img_crop(const void *p, int64_t x, int64_t y, int64_t w, int64_t h) {
    const StrandImage *im = img_check(p);
    if (!im || w < 1 || h < 1) return img_alloc(1, 1);
    StrandImage *out = img_alloc((int32_t)w, (int32_t)h);
    for (int64_t j = 0; j < h; j++) {
        int64_t sy = y + j;
        if (sy < 0 || sy >= im->height) continue;
        for (int64_t i = 0; i < w; i++) {
            int64_t sx = x + i;
            if (sx < 0 || sx >= im->width) continue;
            memcpy(out->rgba + ((size_t)j * (size_t)w + (size_t)i) * 4,
                   im->rgba + ((size_t)sy * (size_t)im->width + (size_t)sx) * 4, 4);
        }
    }
    return out;
}

void *strand_img_flip_h(const void *p) {
    const StrandImage *im = img_check(p);
    if (!im) return img_alloc(1, 1);
    StrandImage *out = img_alloc(im->width, im->height);
    for (int y = 0; y < im->height; y++)
        for (int x = 0; x < im->width; x++)
            memcpy(out->rgba + ((size_t)y * (size_t)im->width + (size_t)(im->width - 1 - x)) * 4,
                   im->rgba + ((size_t)y * (size_t)im->width + (size_t)x) * 4, 4);
    return out;
}

void *strand_img_flip_v(const void *p) {
    const StrandImage *im = img_check(p);
    if (!im) return img_alloc(1, 1);
    StrandImage *out = img_alloc(im->width, im->height);
    for (int y = 0; y < im->height; y++)
        memcpy(out->rgba + (size_t)(im->height - 1 - y) * (size_t)im->width * 4,
               im->rgba + (size_t)y * (size_t)im->width * 4, (size_t)im->width * 4);
    return out;
}

void *strand_img_rotate90(const void *p) {
    const StrandImage *im = img_check(p);
    if (!im) return img_alloc(1, 1);
    StrandImage *out = img_alloc(im->height, im->width);
    for (int y = 0; y < im->height; y++)
        for (int x = 0; x < im->width; x++)
            memcpy(out->rgba + ((size_t)x * (size_t)out->width + (size_t)(im->height - 1 - y)) * 4,
                   im->rgba + ((size_t)y * (size_t)im->width + (size_t)x) * 4, 4);
    return out;
}

void *strand_img_grayscale(const void *p) {
    const StrandImage *im = img_check(p);
    if (!im) return img_alloc(1, 1);
    StrandImage *out = img_alloc(im->width, im->height);
    size_t n = (size_t)im->width * (size_t)im->height;
    for (size_t i = 0; i < n; i++) {
        uint8_t l = clamp_u8(0.2126 * im->rgba[i*4] + 0.7152 * im->rgba[i*4+1] + 0.0722 * im->rgba[i*4+2]);
        out->rgba[i*4] = out->rgba[i*4+1] = out->rgba[i*4+2] = l;
        out->rgba[i*4+3] = im->rgba[i*4+3];
    }
    return out;
}

void *strand_img_invert(const void *p) {
    const StrandImage *im = img_check(p);
    if (!im) return img_alloc(1, 1);
    StrandImage *out = img_alloc(im->width, im->height);
    size_t n = (size_t)im->width * (size_t)im->height;
    for (size_t i = 0; i < n; i++) {
        out->rgba[i*4+0] = (uint8_t)(255 - im->rgba[i*4+0]);
        out->rgba[i*4+1] = (uint8_t)(255 - im->rgba[i*4+1]);
        out->rgba[i*4+2] = (uint8_t)(255 - im->rgba[i*4+2]);
        out->rgba[i*4+3] = im->rgba[i*4+3];
    }
    return out;
}

void *strand_img_brightness(const void *p, double factor) {
    const StrandImage *im = img_check(p);
    if (!im) return img_alloc(1, 1);
    StrandImage *out = img_alloc(im->width, im->height);
    size_t n = (size_t)im->width * (size_t)im->height;
    for (size_t i = 0; i < n; i++) {
        for (int c = 0; c < 3; c++) out->rgba[i*4+c] = clamp_u8(im->rgba[i*4+c] * factor);
        out->rgba[i*4+3] = im->rgba[i*4+3];
    }
    return out;
}

void *strand_img_contrast(const void *p, double factor) {
    const StrandImage *im = img_check(p);
    if (!im) return img_alloc(1, 1);
    StrandImage *out = img_alloc(im->width, im->height);
    size_t n = (size_t)im->width * (size_t)im->height;
    for (size_t i = 0; i < n; i++) {
        for (int c = 0; c < 3; c++) out->rgba[i*4+c] = clamp_u8((im->rgba[i*4+c] - 128.0) * factor + 128.0);
        out->rgba[i*4+3] = im->rgba[i*4+3];
    }
    return out;
}

void *strand_img_threshold(const void *p, int64_t thresh) {
    const StrandImage *im = img_check(p);
    if (!im) return img_alloc(1, 1);
    StrandImage *out = img_alloc(im->width, im->height);
    size_t n = (size_t)im->width * (size_t)im->height;
    for (size_t i = 0; i < n; i++) {
        double lum = 0.2126 * im->rgba[i*4] + 0.7152 * im->rgba[i*4+1] + 0.0722 * im->rgba[i*4+2];
        uint8_t v = (lum >= (double)thresh) ? 255 : 0;
        out->rgba[i*4] = out->rgba[i*4+1] = out->rgba[i*4+2] = v;
        out->rgba[i*4+3] = im->rgba[i*4+3];
    }
    return out;
}

static void *img_convolve_raw(const StrandImage *im, const double *ker, int kh, int kw) {
    StrandImage *out = img_alloc(im->width, im->height);
    int ry = kh / 2, rx = kw / 2;
    for (int y = 0; y < im->height; y++) {
        for (int x = 0; x < im->width; x++) {
            double acc[3] = {0.0, 0.0, 0.0};
            for (int ky = 0; ky < kh; ky++) {
                int sy = y + ky - ry;
                if (sy < 0) sy = 0;
                if (sy >= im->height) sy = im->height - 1;
                for (int kx = 0; kx < kw; kx++) {
                    int sx = x + kx - rx;
                    if (sx < 0) sx = 0;
                    if (sx >= im->width) sx = im->width - 1;
                    double w = ker[ky * kw + kx];
                    const uint8_t *px = im->rgba + ((size_t)sy * (size_t)im->width + (size_t)sx) * 4;
                    acc[0] += w * px[0]; acc[1] += w * px[1]; acc[2] += w * px[2];
                }
            }
            uint8_t *dst = out->rgba + ((size_t)y * (size_t)im->width + (size_t)x) * 4;
            dst[0] = clamp_u8(acc[0]); dst[1] = clamp_u8(acc[1]); dst[2] = clamp_u8(acc[2]);
            dst[3] = im->rgba[((size_t)y * (size_t)im->width + (size_t)x) * 4 + 3];
        }
    }
    return out;
}

void *strand_img_convolve(const void *p, const void *pker) {
    const StrandImage *im = img_check(p);
    const StrandArray *ker = nd_check(pker);
    if (!im || !ker || ker->ndim != 2) return img_alloc(1, 1);
    return img_convolve_raw(im, ker->data, (int)ker->shape[0], (int)ker->shape[1]);
}

void *strand_img_blur(const void *p, int64_t radius) {
    const StrandImage *im = img_check(p);
    if (!im) return img_alloc(1, 1);
    int r = (int)(radius < 1 ? 1 : (radius > 12 ? 12 : radius));
    int k = 2 * r + 1;
    double sigma = (double)r * 0.5 + 0.5;
    double *ker = (double *)malloc((size_t)k * (size_t)k * sizeof(double));
    double sum = 0.0;
    for (int y = -r; y <= r; y++) {
        for (int x = -r; x <= r; x++) {
            double v = exp(-(double)(x * x + y * y) / (2.0 * sigma * sigma));
            ker[(y + r) * k + (x + r)] = v;
            sum += v;
        }
    }
    for (int i = 0; i < k * k; i++) ker[i] /= sum;
    void *out = img_convolve_raw(im, ker, k, k);
    free(ker);
    return out;
}

void *strand_img_sharpen(const void *p) {
    const StrandImage *im = img_check(p);
    if (!im) return img_alloc(1, 1);
    const double ker[9] = { 0, -1, 0, -1, 5, -1, 0, -1, 0 };
    return img_convolve_raw(im, ker, 3, 3);
}

void *strand_img_edges(const void *p) {
    const StrandImage *im = img_check(p);
    if (!im) return img_alloc(1, 1);
    StrandImage *out = img_alloc(im->width, im->height);
    const int gx[9] = {-1, 0, 1, -2, 0, 2, -1, 0, 1};
    const int gy[9] = {-1, -2, -1, 0, 0, 0, 1, 2, 1};
    for (int y = 0; y < im->height; y++) {
        for (int x = 0; x < im->width; x++) {
            double sx = 0.0, sy = 0.0;
            for (int ky = -1; ky <= 1; ky++) {
                int py = y + ky; if (py < 0) py = 0; if (py >= im->height) py = im->height - 1;
                for (int kx = -1; kx <= 1; kx++) {
                    int px = x + kx; if (px < 0) px = 0; if (px >= im->width) px = im->width - 1;
                    const uint8_t *c = im->rgba + ((size_t)py * (size_t)im->width + (size_t)px) * 4;
                    double lum = 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2];
                    int ki = (ky + 1) * 3 + (kx + 1);
                    sx += gx[ki] * lum;
                    sy += gy[ki] * lum;
                }
            }
            uint8_t mag = clamp_u8(sqrt(sx * sx + sy * sy));
            uint8_t *dst = out->rgba + ((size_t)y * (size_t)im->width + (size_t)x) * 4;
            dst[0] = dst[1] = dst[2] = mag; dst[3] = 255;
        }
    }
    return out;
}

void *strand_img_histogram(const void *p) {
    const StrandImage *im = img_check(p);
    StrandArray *hist = nd_alloc_1d(256);
    if (!im) return hist;
    size_t n = (size_t)im->width * (size_t)im->height;
    for (size_t i = 0; i < n; i++) {
        uint8_t l = clamp_u8(0.2126 * im->rgba[i*4] + 0.7152 * im->rgba[i*4+1] + 0.0722 * im->rgba[i*4+2]);
        hist->data[l] += 1.0;
    }
    return hist;
}

char *strand_img_summary(const void *p) {
    const StrandImage *im = img_check(p);
    char buf[128];
    if (im) snprintf(buf, sizeof(buf), "Image(%dx%d, RGBA)", im->width, im->height);
    else snprintf(buf, sizeof(buf), "Image(<null>)");
    size_t len = strlen(buf);
    char *out = (char *)strand_data_new((int64_t)(len + 1), 1);
    if (out) { memcpy(out, buf, len + 1); strand_data_set_len(out, (int64_t)len); }
    return out;
}

void strand_img_print(const void *p) {
    char *s = strand_img_summary(p);
    if (s) { printf("%s\n", s); strand_data_free(s); }
}
