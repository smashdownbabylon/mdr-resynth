/* MDR Resynth software rasterizer: see mdr_gfx.h. Coverage-based anti-aliasing from signed distances. */
#include "mdr_gfx.h"
#include <math.h>
#include <string.h>

static inline float clamp01(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }

uint32_t g_alpha(uint32_t c, float a) {
    uint32_t al = (uint32_t)lrintf((c >> 24) * clamp01(a));
    return (al << 24) | (c & 0xFFFFFF);
}
uint32_t g_mix(uint32_t a, uint32_t b, float t) {
    t = clamp01(t); uint32_t o = 0;
    for (int s = 0; s < 32; s += 8) {
        float x = ((a >> s) & 255) * (1 - t) + ((b >> s) & 255) * t;
        o |= (uint32_t)lrintf(x) << s;
    }
    return o;
}

/* source-over of colour col at coverage cov onto one pixel; an opaque destination (the normal case: pages are cleared
 * opaque) takes an integer path */
static inline void blend(uint32_t *d, uint32_t col, float cov) {
    uint32_t dst = *d;
    if ((dst >> 24) == 255) {
        uint32_t a = (uint32_t)((col >> 24) * cov + 0.5f);
        if (a == 0) return;
        if (a >= 255) { *d = col | 0xFF000000u; return; }
        uint32_t ia = 255 - a;
        uint32_t rb = ((col & 0xFF00FF) * a + (dst & 0xFF00FF) * ia + 0x800080) >> 8 & 0xFF00FF;
        uint32_t g = ((col & 0x00FF00) * a + (dst & 0x00FF00) * ia + 0x008000) >> 8 & 0x00FF00;
        *d = 0xFF000000u | rb | g;
        return;
    }
    float a = ((col >> 24) / 255.0f) * cov;
    if (a <= 0.002f) return;
    float da = (dst >> 24) / 255.0f, oa = a + da * (1 - a);
    if (oa <= 0) { *d = 0; return; }
    uint32_t o = (uint32_t)lrintf(oa * 255) << 24;
    for (int s = 0; s < 24; s += 8) {
        float sc = (col >> s) & 255, dc = (dst >> s) & 255;
        o |= (uint32_t)lrintf((sc * a + dc * da * (1 - a)) / oa) << s;
    }
    *d = o;
}
static inline void put(g_canvas_t *c, int x, int y, uint32_t col, float cov) {
    if ((unsigned)x < (unsigned)c->w && (unsigned)y < (unsigned)c->h) blend(&c->px[y * c->stride + x], col, cov);
}

void g_clear(g_canvas_t *c, uint32_t col) {
    for (int y = 0; y < c->h; y++) { uint32_t *r = c->px + y * c->stride; for (int x = 0; x < c->w; x++) r[x] = col; }
}
void g_fill(g_canvas_t *c, int x, int y, int w, int h, uint32_t col) {
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y, x1 = x + w > c->w ? c->w : x + w, y1 = y + h > c->h ? c->h : y + h;
    if ((col >> 24) == 255) { for (int j = y0; j < y1; j++) { uint32_t *r = c->px + j * c->stride; for (int i = x0; i < x1; i++) r[i] = col; } return; }
    for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++) blend(&c->px[j * c->stride + i], col, 1);
}

/* signed distance to a rounded box centred at (cx,cy) with half sizes hx,hy */
static float sd_rbox(float px, float py, float cx, float cy, float hx, float hy, float r) {
    float qx = fabsf(px - cx) - hx + r, qy = fabsf(py - cy) - hy + r;
    float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
    return sqrtf(ox * ox + oy * oy) + fminf(fmaxf(qx, qy), 0) - r;
}
static void rbox(g_canvas_t *c, float x, float y, float w, float h, float r, float t, uint32_t col) {
    if (w <= 0 || h <= 0) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    float cx = x + w / 2, cy = y + h / 2;
    int x0 = (int)floorf(x) - 1, y0 = (int)floorf(y) - 1, x1 = (int)ceilf(x + w) + 1, y1 = (int)ceilf(y + h) + 1;
    const float hx = w / 2, hy = h / 2;
    for (int j = y0; j < y1; j++) {
        if (j < 0 || j >= c->h) continue;
        /* the row's run of pixels whose coverage is exactly 1 (fill) or 0 (inside a stroke): done without the distance */
        float dy = fabsf(j + 0.5f - cy);
        int in0 = 1, in1 = 0;
        if (t <= 0) {
            float m = dy <= hy - r ? hx - 0.5f : (dy <= hy - 0.5f ? hx - r : -1);
            if (m > 0) { in0 = (int)ceilf(cx - m - 0.5f); in1 = (int)floorf(cx + m - 0.5f); }
        } else {
            float k = r > t ? r : t, m = dy <= hy - k - t - 1 ? hx - k - t - 1 : -1;
            if (m > 0) { in0 = (int)ceilf(cx - m - 0.5f); in1 = (int)floorf(cx + m - 0.5f); }
        }
        for (int i = x0; i < x1; i++) {
            if (i >= in0 && i <= in1) {
                if (t <= 0) { int a = i < 0 ? 0 : i, b = in1 < c->w ? in1 : c->w - 1; for (int q = a; q <= b; q++) blend(&c->px[j * c->stride + q], col, 1); }
                i = in1; continue;
            }
            float d = sd_rbox(i + 0.5f, j + 0.5f, cx, cy, hx, hy, r);
            float cov = clamp01(0.5f - d);
            if (t > 0) cov = fminf(cov, clamp01(d + t + 0.5f));
            if (cov > 0) put(c, i, j, col, cov);
        }
    }
}
void g_rrect(g_canvas_t *c, float x, float y, float w, float h, float r, uint32_t col) { rbox(c, x, y, w, h, r, 0, col); }
void g_rrect_stroke(g_canvas_t *c, float x, float y, float w, float h, float r, float t, uint32_t col) { rbox(c, x, y, w, h, r, t, col); }

void g_line(g_canvas_t *c, float x0, float y0, float x1, float y1, float width, uint32_t col) {
    float hw = width / 2, dx = x1 - x0, dy = y1 - y0, l2 = dx * dx + dy * dy;
    int bx0 = (int)floorf(fminf(x0, x1) - hw - 1), bx1 = (int)ceilf(fmaxf(x0, x1) + hw + 1);
    int by0 = (int)floorf(fminf(y0, y1) - hw - 1), by1 = (int)ceilf(fmaxf(y0, y1) + hw + 1);
    for (int j = by0; j < by1; j++) {
        if (j < 0 || j >= c->h) continue;
        for (int i = bx0; i < bx1; i++) {
            float px = i + 0.5f - x0, py = j + 0.5f - y0;
            float t = l2 > 0 ? clamp01((px * dx + py * dy) / l2) : 0;
            float ex = px - t * dx, ey = py - t * dy;
            float cov = clamp01(hw + 0.5f - sqrtf(ex * ex + ey * ey));
            if (cov > 0) put(c, i, j, col, cov);
        }
    }
}
void g_circle(g_canvas_t *c, float cx, float cy, float r, uint32_t col) { rbox(c, cx - r, cy - r, 2 * r, 2 * r, r, 0, col); }

void g_tri(g_canvas_t *c, float x0, float y0, float x1, float y1, float x2, float y2, uint32_t col) {
    float area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
    if (fabsf(area) < 1e-3f) return;
    if (area < 0) { float t = x1; x1 = x2; x2 = t; t = y1; y1 = y2; y2 = t; }
    int bx0 = (int)floorf(fminf(x0, fminf(x1, x2))), bx1 = (int)ceilf(fmaxf(x0, fmaxf(x1, x2)));
    int by0 = (int)floorf(fminf(y0, fminf(y1, y2))), by1 = (int)ceilf(fmaxf(y0, fmaxf(y1, y2)));
    float ex[3] = { x1 - x0, x2 - x1, x0 - x2 }, ey[3] = { y1 - y0, y2 - y1, y0 - y2 }, ox[3] = { x0, x1, x2 }, oy[3] = { y0, y1, y2 };
    for (int j = by0; j <= by1; j++)
        for (int i = bx0; i <= bx1; i++) {
            float px = i + 0.5f, py = j + 0.5f, cov = 1;
            for (int k = 0; k < 3; k++) {
                float len = sqrtf(ex[k] * ex[k] + ey[k] * ey[k]);
                float d = (ex[k] * (py - oy[k]) - ey[k] * (px - ox[k])) / len;   /* inside > 0 */
                cov = fminf(cov, clamp01(d + 0.5f));
            }
            if (cov > 0) put(c, i, j, col, cov);
        }
}

static int gidx(unsigned char ch) {
    if (ch >= 32 && ch < 127) return ch - 32;
    if (ch == 0x80) return 95;   /* multiplication sign */
    if (ch == 0x81) return 96;   /* middle dot */
    if (ch == 0x82) return 97;   /* degree sign */
    return '?' - 32;
}
int g_text_w(const mdr_font_t *f, const char *s) {
    int w = 0;
    for (; *s; s++) w += f->g[gidx((unsigned char)*s)].adv;
    return w;
}
static int draw_run(g_canvas_t *c, const mdr_font_t *f, int x, int y, const char *s, int n, uint32_t col) {
    int pen = x;
    for (int k = 0; k < n; k++) {
        const mdr_glyph_t *g = &f->g[gidx((unsigned char)s[k])];
        const uint8_t *p = f->px + g->off;
        for (int j = 0; j < g->h; j++)
            for (int i = 0; i < g->w; i++) {
                uint8_t a = p[j * g->w + i];
                if (a) put(c, pen + g->x + i, y + g->y + j, col, a / 255.0f);
            }
        pen += g->adv;
    }
    return pen - x;
}
int g_text(g_canvas_t *c, const mdr_font_t *f, int x, int y, const char *s, uint32_t col, int align, int max_w) {
    int n = (int)strlen(s), w = g_text_w(f, s);
    char buf[256];
    if (max_w > 0 && w > max_w && n < (int)sizeof buf - 3) {   /* shorten with ".." */
        int dots = g_text_w(f, "..");
        memcpy(buf, s, (size_t)n);
        while (n > 0) {
            buf[n] = 0;
            if (g_text_w(f, buf) + dots <= max_w) break;
            n--;
        }
        memcpy(buf + n, "..", 3); s = buf; n += 2; w = g_text_w(f, buf);
    }
    if (align == G_CENTER) x -= w / 2; else if (align == G_RIGHT) x -= w;
    return draw_run(c, f, x, y, s, n, col);
}
