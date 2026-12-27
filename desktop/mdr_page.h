/* MDR Resynth's plugin window, without any window system: the MPC pages (src/mdr_ui.c) with a tab strip above them, driven
 * by a mouse. The view of each system (mdr_view_mac.m, _win.c, _x11.c) shows its pixels and feeds it events; tests/test_desktop_page.c does so without a
 * window. One thread (the host's UI thread) uses it. Positions are page pixels, PG_W x PG_H. */
#pragma once
#include <stdint.h>

#define PG_W 1280
#define PG_TAB_H 44
#define PG_H (PG_TAB_H + 628)

enum { PG_BEGIN, PG_VALUE, PG_END };
enum { PG_FINE = 1, PG_RESET = 2 };   /* shift: fine steps; option or ctrl: back to the default */
enum { PG_KEY_DEL = 8, PG_KEY_OK = 13, PG_KEY_ESC = 27 };

typedef struct {
    void *ctx;
    void (*edit)(void *ctx, int param, double norm, int phase);   /* a user edit, for the host */
    void (*size)(void *ctx, int percent);                         /* the SIZE menu */
} pg_host_t;

typedef struct page page_t;
page_t *pg_create(void *engine, const pg_host_t *h);
void pg_destroy(page_t *p);
const uint32_t *pg_render(page_t *p, int *changed);   /* 0xFFRRGGBB, PG_W pixels a row */
void pg_down(page_t *p, int x, int y, int clicks, int mods);
void pg_drag(page_t *p, int x, int y, int mods);
void pg_up(page_t *p, int x, int y);
void pg_move(page_t *p, int x, int y);   /* the mouse moves with no button down: menus light the row under it */
void pg_wheel(page_t *p, int x, int y, double lines, int mods);   /* > 0 = up; trackpads send fractions */
int pg_wants_keys(const page_t *p);      /* a name is being typed, or a box can be closed with ESC */
int pg_key(page_t *p, int key);          /* a character or PG_KEY_*; 1 = used */
int pg_can_drop(const char *path);       /* a loop file MDR reads */
void pg_drop(page_t *p, const char *path);
int pg_options(page_t *p, int param, int *now);                  /* how many options, and the current one */
void pg_option_name(page_t *p, int param, int i, char *out, int n);   /* UTF-8 */
void pg_pick(page_t *p, int param, int i);
int pg_audio_running(const page_t *p);   /* the host has called process() lately */
int pg_tab(const page_t *p);
void pg_set_percent(page_t *p, int percent);   /* the window's size now, marked in the SIZE menu */
int pg_menu_item(const page_t *p, int i, int *x, int *y);   /* the open menu's row i: its middle; 0 = no menu, or no such row (tests) */
