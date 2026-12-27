/* The Linux view: see mdr_view.h. A child window on its own X connection, drawn with plain Xlib. The host's run loop calls
 * mv_events and mv_tick. */
#define _GNU_SOURCE
#include "mdr_view.h"
#include "mdr_view_scale.h"
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>

typedef struct {
    Display *d; Window win, parent; GC gc; XImage *im; uint32_t *px; Visual *vis; int depth;
    page_t *page; mv_host_t host; int w, h, down, keys, fresh, gone, visible; Time last; int lx, ly;
} view_t;

static void at(view_t *v, int x, int y, int *px, int *py) { *px = (int)floor((double)x * PG_W / v->w); *py = (int)floor((double)y * PG_H / v->h); }
static int mods(unsigned s) { return (s & ShiftMask ? PG_FINE : 0) | (s & (ControlMask | Mod1Mask) ? PG_RESET : 0); }
static void put(view_t *v) { if (v->im && !v->gone) { XPutImage(v->d, v->win, v->gc, v->im, 0, 0, 0, 0, (unsigned)v->w, (unsigned)v->h); XFlush(v->d); } }
void mv_tick(void *view) {
    view_t *v = view; int ch;
    if (v->gone || !v->visible) return;
    pg_set_percent(v->page, (int)lround(v->w * 100.0 / PG_W));
    const uint32_t *p = pg_render(v->page, &ch);
    if (v->px && (ch || v->fresh)) { v->fresh = 0; scale_page(p, v->px, v->w, v->h, v->w); put(v); }
    int k = pg_wants_keys(v->page);   /* the keyboard only while a name is typed or a box is open; else it stays the host's */
    if (k != v->keys) {
        XWindowAttributes a;
        if (XGetWindowAttributes(v->d, v->win, &a) && a.map_state == IsViewable) { XSetInputFocus(v->d, k ? v->win : v->parent, RevertToParent, CurrentTime); XFlush(v->d); }
        v->keys = k;
    }
}
void mv_events(void *view) {
    view_t *v = view; int x, y;
    while (!v->gone && XPending(v->d)) {
        XEvent e; XNextEvent(v->d, &e);
        switch (e.type) {
        case MapNotify: v->visible = 1; v->fresh = 1; break;
        case UnmapNotify: v->visible = 0; break;
        case DestroyNotify: v->gone = 1; break;   /* the host destroyed its window first */
        case Expose: if (!e.xexpose.count) { v->visible = 1; put(v); } break;
        case ButtonPress:
            at(v, e.xbutton.x, e.xbutton.y, &x, &y);
            if (e.xbutton.button == 1) {
                int twice = e.xbutton.time - v->last < 400 && abs(e.xbutton.x - v->lx) < 5 && abs(e.xbutton.y - v->ly) < 5;
                v->last = twice ? 0 : e.xbutton.time; v->lx = e.xbutton.x; v->ly = e.xbutton.y; v->down = 1;
                pg_down(v->page, x, y, twice ? 2 : 1, mods(e.xbutton.state));
            } else if (e.xbutton.button == 4 || e.xbutton.button == 5) pg_wheel(v->page, x, y, e.xbutton.button == 4 ? 1 : -1, mods(e.xbutton.state));
            break;
        case MotionNotify: at(v, e.xmotion.x, e.xmotion.y, &x, &y); if (v->down) pg_drag(v->page, x, y, mods(e.xmotion.state)); else pg_move(v->page, x, y); break;
        case ButtonRelease: if (e.xbutton.button == 1 && v->down) { v->down = 0; at(v, e.xbutton.x, e.xbutton.y, &x, &y); pg_up(v->page, x, y); } break;
        case KeyPress: {
            char b[16]; KeySym s = 0; int n = XLookupString(&e.xkey, b, sizeof b, &s, NULL);
            int k = s == XK_BackSpace || s == XK_Delete ? PG_KEY_DEL : s == XK_Return || s == XK_KP_Enter ? PG_KEY_OK : s == XK_Escape ? PG_KEY_ESC : n == 1 ? (unsigned char)b[0] : 0;
            if (k > 0 && k < 128) pg_key(v->page, k);
        } break;
        }
    }
}

static void cb_edit(void *c, int p, double n, int phase) { view_t *v = c; v->host.edit(v->host.ctx, p, n, phase); }
static void cb_size(void *c, int pc) { view_t *v = c; v->host.resize(v->host.ctx, PG_W * pc / 100, PG_H * pc / 100); }

void *mv_create(void *parent, void *engine, int w, int h, const mv_host_t *host) {
    XInitThreads();
    view_t *v = calloc(1, sizeof *v);
    if (!v) return NULL;
    v->host = *host; v->parent = (Window)(uintptr_t)parent; v->visible = 1;
    if (!(v->d = XOpenDisplay(NULL))) { free(v); return NULL; }
    v->win = XCreateSimpleWindow(v->d, v->parent, 0, 0, (unsigned)w, (unsigned)h, 0, 0, 0);
    XWindowAttributes a;
    pg_host_t ph = { v, cb_edit, cb_size };
    if (!XGetWindowAttributes(v->d, v->win, &a) || a.depth < 24 || !(v->page = pg_create(engine, &ph))) { XCloseDisplay(v->d); free(v); return NULL; }
    v->vis = a.visual; v->depth = a.depth; v->gc = XCreateGC(v->d, v->win, 0, NULL);
    XSelectInput(v->d, v->win, ExposureMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask | StructureNotifyMask | KeyPressMask);
    mv_set_size(v, w, h);
    XMapWindow(v->d, v->win); XFlush(v->d);
    return v;
}
static void drop_image(view_t *v) { if (v->im) { v->im->data = NULL; XDestroyImage(v->im); v->im = NULL; } free(v->px); v->px = NULL; }
void mv_destroy(void *view) {
    view_t *v = view;
    pg_destroy(v->page); drop_image(v);
    XFreeGC(v->d, v->gc); XCloseDisplay(v->d);   /* takes the window with it, or finds it already gone */
    free(v);
}
void mv_set_size(void *view, int w, int h) {
    view_t *v = view;
    drop_image(v);
    v->px = calloc((size_t)w * h, 4);
    if (v->px) v->im = XCreateImage(v->d, v->vis, (unsigned)v->depth, ZPixmap, 0, (char *)v->px, (unsigned)w, (unsigned)h, 32, w * 4);
    v->w = w; v->h = h; v->fresh = 1;
    XResizeWindow(v->d, v->win, (unsigned)w, (unsigned)h); XFlush(v->d);
}
page_t *mv_page(void *view) { return ((view_t *)view)->page; }
int mv_fd(void *view) { return ConnectionNumber(((view_t *)view)->d); }
int mv_full_width(void) { return PG_W; }
int mv_saved_width(void) {
    Display *d = XOpenDisplay(NULL); int s = 0;
    if (d) { s = DisplayWidth(d, DefaultScreen(d)); XCloseDisplay(d); }
    return saved_width(PG_W, s);
}
void mv_save_width(int w) { save_width(w); }
