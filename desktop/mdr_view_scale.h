/* The page's pixels at the window's size, and the window's saved size, for the views that have neither (Windows, X11). */
#pragma once
#include "mdr_page.h"
#include "mdr_desktop.h"
#include <math.h>
#include <stdint.h>

/* whole multiples keep pixels sharp; other sizes are blended between the four nearest */
static void scale_page(const uint32_t *s, uint32_t *d, int w, int h, int pitch) {
    if (w % PG_W == 0 && h % PG_H == 0) {
        int k = w / PG_W;
        for (int y = 0; y < h; y++) {
            const uint32_t *a = s + (size_t)(y / k) * PG_W; uint32_t *o = d + (size_t)y * pitch;
            if (k == 1) memcpy(o, a, PG_W * 4); else for (int x = 0; x < w; x++) o[x] = a[x / k];
        }
        return;
    }
    for (int y = 0; y < h; y++) {
        int64_t fy = ((int64_t)(2 * y + 1) * PG_H * 128) / h - 128; if (fy < 0) fy = 0;
        int y0 = (int)(fy >> 8), v = (int)(fy & 255), y1 = y0 + 1 < PG_H ? y0 + 1 : y0;
        const uint32_t *a = s + (size_t)y0 * PG_W, *b = s + (size_t)y1 * PG_W; uint32_t *o = d + (size_t)y * pitch;
        for (int x = 0; x < w; x++) {
            int64_t fx = ((int64_t)(2 * x + 1) * PG_W * 128) / w - 128; if (fx < 0) fx = 0;
            int x0 = (int)(fx >> 8), u = (int)(fx & 255), x1 = x0 + 1 < PG_W ? x0 + 1 : x0;
            uint32_t p = (uint32_t)((256 - u) * (256 - v)) >> 8, q = (uint32_t)(u * (256 - v)) >> 8, r = (uint32_t)((256 - u) * v) >> 8, t = 256 - p - q - r;
            uint32_t rb = ((a[x0] & 0xFF00FF) * p + (a[x1] & 0xFF00FF) * q + (b[x0] & 0xFF00FF) * r + (b[x1] & 0xFF00FF) * t) >> 8 & 0xFF00FF;
            uint32_t g = ((a[x0] >> 8 & 255) * p + (a[x1] >> 8 & 255) * q + (b[x0] >> 8 & 255) * r + (b[x1] >> 8 & 255) * t) & 0xFF00;
            o[x] = 0xFF000000u | rb | g;
        }
    }
}
static int saved_width(int full, int screen) {
    char p[600]; int w = 0; mdr_desktop_folder("window.txt", p, sizeof p);
    FILE *f = fopen(p, "r");
    if (f) { if (fscanf(f, "width=%d", &w) != 1) w = 0; fclose(f); }
    if (w >= PG_W / 2 && w <= full * 2) return w;
    return screen > 0 && screen < full * 9 / 8 ? full * 3 / 4 : full;
}
static void save_width(int w) {
    char p[600]; mdr_desktop_make_folders(); mdr_desktop_folder("window.txt", p, sizeof p);
    FILE *f = fopen(p, "w"); if (f) { fprintf(f, "width=%d\n", w); fclose(f); }
}
