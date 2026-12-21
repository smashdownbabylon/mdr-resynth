/* MDR Resynth: a small software rasterizer for the plugin's own screen (written for this project).
 * Canvas pixels are 0xAARRGGBB; every colour argument carries its own alpha (0xFF.. = opaque). Drawing is clipped. */
#pragma once
#include <stdint.h>
#include "mdr_font.h"

typedef struct { uint32_t *px; int w, h, stride; } g_canvas_t;

#define G_RGB(c) (0xFF000000u | (uint32_t)(c))
uint32_t g_alpha(uint32_t c, float a);                  /* scale a colour's alpha */
uint32_t g_mix(uint32_t a, uint32_t b, float t);        /* blend two colours (alpha too) */

void g_clear(g_canvas_t *c, uint32_t col);
void g_fill(g_canvas_t *c, int x, int y, int w, int h, uint32_t col);
void g_rrect(g_canvas_t *c, float x, float y, float w, float h, float r, uint32_t col);
void g_rrect_stroke(g_canvas_t *c, float x, float y, float w, float h, float r, float t, uint32_t col);
void g_line(g_canvas_t *c, float x0, float y0, float x1, float y1, float width, uint32_t col);
void g_circle(g_canvas_t *c, float cx, float cy, float r, uint32_t col);
void g_tri(g_canvas_t *c, float x0, float y0, float x1, float y1, float x2, float y2, uint32_t col);

enum { G_LEFT, G_CENTER, G_RIGHT };
int g_text_w(const mdr_font_t *f, const char *s);
/* baseline at y; returns the drawn width. max_w > 0 shortens the text with ".." to fit */
int g_text(g_canvas_t *c, const mdr_font_t *f, int x, int y, const char *s, uint32_t col, int align, int max_w);
