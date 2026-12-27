/* The view that shows a page_t (mdr_page.h) inside the host's window: mdr_view_mac.m, mdr_view_win.c or mdr_view_x11.c.
 * UI thread only. Sizes are what the host counts in: points on a Mac, pixels elsewhere. */
#pragma once
#include "mdr_page.h"
typedef struct {
    void *ctx;
    void (*edit)(void *ctx, int param, double norm, int phase);
    void (*resize)(void *ctx, int w, int h);   /* the SIZE menu: ask the host for this size */
} mv_host_t;
void *mv_create(void *parent, void *engine, int w, int h, const mv_host_t *host);
void mv_destroy(void *view);
void mv_set_size(void *view, int w, int h);
page_t *mv_page(void *view);
int mv_saved_width(void);        /* the width last used, or one that suits the screen */
void mv_save_width(int w);
int mv_full_width(void);         /* 100%: PG_W, times the screen's scaling on Windows */
#if defined(__linux__)
int mv_fd(void *view);           /* the X connection, for the host's run loop */
void mv_events(void *view);      /* handle what has arrived */
void mv_tick(void *view);        /* 30 times a second: draw */
#endif
