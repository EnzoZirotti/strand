#ifndef STRAND_VIZ_INT_H
#define STRAND_VIZ_INT_H

#include "strand_rt.h"

#include <ctype.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    int width;
    int height;
    uint8_t *rgba; /* width * height * 4 */
} VizCanvas;

typedef struct {
    uint8_t r, g, b, a;
} VizColor;

VizCanvas *viz_canvas_new(int w, int h, VizColor bg);
void viz_canvas_free(VizCanvas *c);
VizColor viz_hex_color(const char *hex, uint8_t alpha);
void viz_blend_px(VizCanvas *c, int x, int y, VizColor col);
void viz_fill_rect(VizCanvas *c, int x, int y, int w, int h, VizColor col);
void viz_stroke_rect(VizCanvas *c, int x, int y, int w, int h, int thick, VizColor col);
void viz_draw_line(VizCanvas *c, double x0, double y0, double x1, double y1, double thick, VizColor col);
void viz_fill_circle(VizCanvas *c, double cx, double cy, double r, VizColor col);
void viz_fill_poly(VizCanvas *c, const double *xs, const double *ys, int n, VizColor col);
void viz_draw_text(VizCanvas *c, int x, int y, const char *text, int scale, VizColor col);
int viz_text_width(const char *text, int scale);

/* Pure-C11 PNG encoder: returns malloc'd PNG byte buffer and sets *out_len */
uint8_t *viz_encode_png(const VizCanvas *c, size_t *out_len);
bool viz_save_png_file(const VizCanvas *c, const char *path);

#endif
