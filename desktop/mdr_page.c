/* MDR Resynth's plugin window without a window system: see mdr_page.h. */
#include "mdr_page.h"
#include "../src/mdr_ui.h"
#include "../src/mdr_overlay.h"
#include "mdr_desktop.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* src/mdr_vst.c */
void mdr_inst_fill(void *p, mdr_ui_t *u, mdr_t *view, unsigned *pk_gen);
void mdr_inst_load(void *p, const char *path);
void mdr_inst_browse_from(void *p, char *path, int n);
unsigned long mdr_inst_blocks(void *p);
const ov_hooks_t *mdr_inst_presets(void *p);   /* the preset calls act on this instance from here on */
void mdr_ui_value_name(mdr_ui_t *u, int p, float v, char *out, int n);

static const char *const TABS[UI_PAGES] = { "SOURCE", "OP 1 / 2", "OP 3 / 4", "LFOS", "MATRIX A", "MATRIX B", "PRESETS" };
#define TAB_X 8
#define TAB_W 160
#define TAB_GAP 6
#define SIZE_W 86
#define SIZE_X (PG_W - 8 - SIZE_W)
#define SLOP 4            /* a press that moves less is a click */

enum { G_NONE, G_CARD, G_BROWSE, G_PRESETS, G_MENU };
enum { M_CLOSED = -1, M_SIZE = -2 };   /* else the parameter whose options are listed */
static const int SIZES[] = { 50, 75, 100, 125, 150, 200 };
#define NSIZES 6
#define M_ROW 30

struct page {
    void *eng; pg_host_t h;
    uint32_t *px, *prev;
    mdr_ui_t u; mdr_t *view; unsigned pk_gen;
    int tab, sel;
    br_t br; int br_open;
    pp_t pp;
    int grab, gx, gy, moved, clicks, scroll0;      /* the mouse button is down */
    int gp, editing, last_y; double acc;           /* a card being dragged: its parameter and value, in steps */
    int wp; double wv, wrest, wt;                  /* the wheel: parameter, value in steps, when */
    unsigned long blocks; double blocks_t;
    int menu, mx, my, mw, mrows, mcols, mhot, mn, percent;   /* the open menu */
};

static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

/* ---- values, in steps: an option's index, a whole number from its minimum, or hundredths for a continuous one ---- */
static int is_src(int p) { return !strcmp(MP[p].key, "src"); }
static int stepped(int p) { return MP[p].nopts > 1 || MP[p].is_int; }
static double top(const page_t *g, int p) {
    if (MP[p].nopts > 1) return MP[p].nopts - 1;
    if (is_src(p)) return g->u.nfiles > 1 ? g->u.nfiles - 1 : 0;
    return MP[p].is_int ? MP[p].max - MP[p].min : 100;
}
static double to_steps(int p, double v) { return MP[p].nopts > 1 ? v : MP[p].is_int ? v - MP[p].min : (v - MP[p].min) / (MP[p].max - MP[p].min) * 100; }
static double to_norm(int p, double s) {
    if (stepped(p)) s = floor(s + 0.5);
    double full = MP[p].nopts > 1 ? MP[p].nopts - 1 : MP[p].is_int ? MP[p].max - MP[p].min : 100;
    double n = full > 0 ? s / full : 0;
    return n < 0 ? 0 : n > 1 ? 1 : n;
}
static double clampd(double v, double hi) { return v < 0 ? 0 : v > hi ? hi : v; }
static void edit(page_t *g, int p, double norm, int phase) { if (g->h.edit) g->h.edit(g->h.ctx, p, norm, phase); }
static void set_once(page_t *g, int p, double norm) { edit(g, p, norm, PG_BEGIN); edit(g, p, norm, PG_VALUE); edit(g, p, norm, PG_END); }

/* ---- life ---- */
page_t *pg_create(void *engine, const pg_host_t *h) {
    page_t *g = calloc(1, sizeof *g);
    if (!g) return NULL;
    g->eng = engine; g->h = *h; g->sel = g->gp = g->wp = -1; g->pk_gen = ~0u; g->menu = M_CLOSED; g->percent = 100;
    g->pp.sel = g->pp.kb_hot = -1;
    g->px = calloc(PG_W * PG_H, 4); g->prev = calloc(PG_W * PG_H, 4); g->view = calloc(1, mdr_sizeof());
    if (!g->px || !g->prev || !g->view) { pg_destroy(g); return NULL; }
    mdr_desktop_make_folders();
    mdr_inst_fill(g->eng, &g->u, g->view, &g->pk_gen);   /* the values, before the first event */
    return g;
}
static void finish_edit(page_t *g) { if (g->editing) { edit(g, g->gp, to_norm(g->gp, g->acc), PG_END); g->editing = 0; } }
void pg_destroy(page_t *g) {
    if (!g) return;
    finish_edit(g); br_free(&g->br);
    free(g->px); free(g->prev); free(g->view); free(g);
}
int pg_tab(const page_t *g) { return g->tab; }
void pg_set_percent(page_t *g, int p) { g->percent = p; }
static void draw_menu(page_t *g, g_canvas_t *c);

/* ---- drawing ---- */
static void draw_tabs(page_t *g, g_canvas_t *c) {
    const uint32_t bg = G_RGB(0x040804), line = G_RGB(0x15331d), dim = G_RGB(0x3f9a55), on = G_RGB(0x39ff6a), ink = G_RGB(0x031006);
    g_fill(c, 0, 0, PG_W, PG_TAB_H, bg);
    for (int i = 0; i < UI_PAGES; i++) {
        int x = TAB_X + i * (TAB_W + TAB_GAP), cur = i == g->tab;
        g_fill(c, x, 8, TAB_W, PG_TAB_H - 10, cur ? on : line);
        if (!cur) g_fill(c, x + 1, 9, TAB_W - 2, PG_TAB_H - 12, G_RGB(0x08110a));
        g_text(c, &F_SMALL, x + TAB_W / 2, 32, TABS[i], cur ? ink : dim, G_CENTER, TAB_W - 12);
    }
    g_text(c, &F_SMALL, SIZE_X + SIZE_W / 2, 32, "SIZE", dim, G_CENTER, SIZE_W);
}
const uint32_t *pg_render(page_t *g, int *changed) {
    mdr_inst_fill(g->eng, &g->u, g->view, &g->pk_gen);
    unsigned long b = mdr_inst_blocks(g->eng);
    if (b != g->blocks) { g->blocks = b; g->blocks_t = now_s(); }
    g->u.sel = g->sel;   /* what the user last touched here, not what automation moves */
    g_canvas_t all = { g->px, PG_W, PG_H, PG_W }, c = { g->px + PG_TAB_H * PG_W, UI_W, UI_H, PG_W };
    mdr_ui_draw(&c, &g->u, g->tab);
    if (g->tab == UI_PAGE_PRESETS) mdr_ui_draw_presets(&c, &g->pp);
    if (g->br_open) mdr_ui_draw_browser(&c, &g->br, g->u.path);
    draw_tabs(g, &all);
    if (g->menu != M_CLOSED) draw_menu(g, &all);
    mdr_ui_finish(&all);
    int ch = memcmp(g->px, g->prev, PG_W * PG_H * 4) != 0;
    if (ch) memcpy(g->prev, g->px, PG_W * PG_H * 4);
    if (changed) *changed = ch;
    return g->px;
}
int pg_audio_running(const page_t *g) { return g->blocks_t > 0 && now_s() - g->blocks_t < 0.3; }

/* ---- options ---- */
static void option_text(page_t *g, int p, int i, char *b, int n);
int pg_options(page_t *g, int p, int *now) {
    if (p < 0 || p >= MP_N || MP[p].nopts < 2) return 0;
    if (now) *now = (int)lroundf(g->u.val[p]);
    return MP[p].nopts;
}
static void option_text(page_t *g, int p, int i, char *b, int n) {   /* in the screen font's characters */
    int bars = !strcmp(MP[p].key, "src_bars"), buf = !strcmp(MP[p].key, "buf");   /* their cards show the length now, not v's */
    if (bars || buf) snprintf(b, (size_t)n, i == 0 ? (buf ? "SAME AS LOOP" : "AUTO") : i == 1 ? "1 BAR" : "%d BARS", 1 << (i - 1 > 0 ? i - 1 : 0));
    else mdr_ui_value_name(&g->u, p, (float)i, b, n);
}
void pg_option_name(page_t *g, int p, int i, char *out, int n) {
    char b[64]; option_text(g, p, i, b, sizeof b);
    int o = 0;   /* the screen font's own characters: times, middle dot */
    for (const char *s = b; *s && o < n - 3; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == 0x80) { out[o++] = (char)0xC3; out[o++] = (char)0x97; }
        else if (ch == 0x81) { out[o++] = (char)0xC2; out[o++] = (char)0xB7; }
        else if (ch < 0x80) out[o++] = (char)ch;
    }
    out[o] = 0;
}
void pg_pick(page_t *g, int p, int i) {
    if (p < 0 || p >= MP_N || i < 0 || i >= MP[p].nopts) return;
    g->sel = p; set_once(g, p, to_norm(p, i));
}

/* ---- menus: drawn here, so they look and work the same on every system ---- */
static void menu_text(page_t *g, int i, char *b, int n) { if (g->menu == M_SIZE) snprintf(b, (size_t)n, "%d%%", SIZES[i]); else option_text(g, g->menu, i, b, n); }
static void open_menu(page_t *g, int what, int x, int y) {
    g->menu = what; g->mn = what == M_SIZE ? NSIZES : MP[what].nopts;
    int now = -1, w = 0; char b[64];
    if (what == M_SIZE) { for (int i = 0; i < NSIZES; i++) if (SIZES[i] == g->percent) now = i; }
    else now = (int)lroundf(g->u.val[what]);
    for (int i = 0; i < g->mn; i++) { menu_text(g, i, b, sizeof b); int k = g_text_w(&F_SMALL, b); if (k > w) w = k; }
    g->mw = w + 48; if (g->mw < 110) g->mw = 110;
    g->mcols = g->mn > 16 ? 2 : 1; g->mrows = (g->mn + g->mcols - 1) / g->mcols; g->mhot = now;
    int W = g->mw * g->mcols + 8, H = g->mrows * M_ROW + 8;
    g->mx = x + W > PG_W - 4 ? PG_W - 4 - W : x; g->my = y + H > PG_H - 4 ? PG_H - 4 - H : y;
    if (g->my < 4) g->my = 4;
}
static int menu_at(const page_t *g, int x, int y) {
    x -= g->mx + 4; y -= g->my + 4;
    if (x < 0 || y < 0 || x >= g->mw * g->mcols || y >= g->mrows * M_ROW) return -1;
    int i = x / g->mw * g->mrows + y / M_ROW;
    return i < g->mn ? i : -1;
}
int pg_menu_item(const page_t *g, int i, int *x, int *y) {
    if (g->menu == M_CLOSED || i < 0 || i >= g->mn) return 0;
    *x = g->mx + 4 + i / g->mrows * g->mw + g->mw / 2; *y = g->my + 4 + i % g->mrows * M_ROW + M_ROW / 2;
    return 1;
}
static void draw_menu(page_t *g, g_canvas_t *c) {
    int W = g->mw * g->mcols + 8, H = g->mrows * M_ROW + 8, now = -1; char b[64];
    g_fill(c, g->mx - 1, g->my - 1, W + 2, H + 2, G_RGB(0x39ff6a)); g_fill(c, g->mx, g->my, W, H, G_RGB(0x061009));
    if (g->menu == M_SIZE) { for (int i = 0; i < NSIZES; i++) if (SIZES[i] == g->percent) now = i; } else now = (int)lroundf(g->u.val[g->menu]);
    for (int i = 0; i < g->mn; i++) {
        int x = g->mx + 4 + i / g->mrows * g->mw, y = g->my + 4 + i % g->mrows * M_ROW, hot = i == g->mhot;
        if (hot) g_fill(c, x, y, g->mw, M_ROW, G_RGB(0x39ff6a));
        uint32_t ink = hot ? G_RGB(0x031006) : i == now ? G_RGB(0xc2ffcf) : G_RGB(0x59e07a);
        if (i == now) g_fill(c, x + 10, y + M_ROW / 2 - 4, 8, 8, ink);
        menu_text(g, i, b, sizeof b); g_text(c, &F_SMALL, x + 28, y + 21, b, ink, G_LEFT, 0);
    }
}
static void menu_pick(page_t *g, int i) {
    int what = g->menu; g->menu = M_CLOSED;
    if (i < 0) return;
    if (what != M_SIZE) pg_pick(g, what, i); else if (g->h.size) g->h.size(g->h.ctx, SIZES[i]);
}

/* ---- mouse ---- */
static void show_tab(page_t *g, int t) {
    if (t == g->tab) return;
    g->tab = t; g->br_open = 0;
    if (t == UI_PAGE_PRESETS) {
        g->pp.confirm = PP_CONFIRM_NONE; g->pp.kb = PP_KB_CLOSED; g->pp.kb_hot = -1; g->pp.msg[0] = 0;
        ov_preset_open(&g->pp, mdr_inst_presets(g->eng));
    }
}
static void open_browser(page_t *g) {
    char from[1100]; mdr_inst_browse_from(g->eng, from, sizeof from);
    br_open_at(&g->br, from, BR_ROWS); g->br_open = 1;
}
static double px_per_step(const page_t *g, int p) {
    double t = top(g, p), k = t > 0 ? 300 / t : 24;
    if (is_src(p)) return 24;
    return stepped(p) ? (k < 2 ? 2 : k > 24 ? 24 : k) : 3;
}
static void reset(page_t *g, int p) { set_once(g, p, to_norm(p, to_steps(p, MP[p].def))); }

void pg_down(page_t *g, int x, int y, int clicks, int mods) {
    finish_edit(g);
    g->grab = G_NONE; g->moved = 0; g->clicks = clicks; g->gx = x; g->wp = -1;
    if (g->menu != M_CLOSED) { g->mhot = menu_at(g, x, y); if (g->mhot < 0) g->menu = M_CLOSED; else g->grab = G_MENU; return; }   /* a click elsewhere only closes it */
    if (y < PG_TAB_H) {
        if (x >= SIZE_X) { if (g->h.size) open_menu(g, M_SIZE, SIZE_X, PG_TAB_H); return; }
        int t = x < TAB_X ? -1 : (x - TAB_X) / (TAB_W + TAB_GAP);
        if (t >= 0 && t < UI_PAGES) show_tab(g, t);
        return;
    }
    y -= PG_TAB_H; g->gy = g->last_y = y;
    if (g->br_open) { g->grab = G_BROWSE; g->scroll0 = g->br.scroll; return; }
    if (g->tab == UI_PAGE_PRESETS) { g->grab = G_PRESETS; g->scroll0 = g->pp.scroll; ov_preset_down(&g->pp, x, y); return; }
    int p = mdr_ui_hit(g->tab, x, y);
    if (p < 0) return;
    g->sel = p;
    if (!MP[p].momentary && !is_src(p) && ((mods & PG_RESET) || (clicks == 2 && MP[p].nopts < 2))) { reset(g, p); return; }
    g->grab = G_CARD; g->gp = p; g->acc = clampd(to_steps(p, g->u.val[p]), top(g, p));
}
void pg_move(page_t *g, int x, int y) { if (g->menu != M_CLOSED) g->mhot = menu_at(g, x, y); }
void pg_drag(page_t *g, int x, int y, int mods) {
    if (g->grab == G_MENU) { pg_move(g, x, y); return; }
    y -= PG_TAB_H;
    if (g->grab == G_NONE) return;
    if (!g->moved) { if (abs(x - g->gx) < SLOP && abs(y - g->gy) < SLOP) return; g->moved = 1; g->last_y = y; g->pp.kb_hot = -1; return; }
    if (g->grab == G_BROWSE) {
        br_layout_t L; mdr_ui_br_layout(&L);
        if (g->gx >= L.lx && g->gx < L.lx + L.lw && g->gy >= L.ly) g->br.scroll = (int)clampd(g->scroll0 - (y - g->gy), br_max_scroll(&g->br, L.rows));
    } else if (g->grab == G_PRESETS) {
        if (!g->pp.kb && !g->pp.confirm && mdr_ui_pp_in_list(g->gx, g->gy)) g->pp.scroll = mdr_ui_pp_drag(&g->pp, g->scroll0, y - g->gy);
    } else {
        int p = g->gp;
        if (MP[p].momentary) return;
        double was = to_norm(p, g->acc);
        g->acc = clampd(g->acc + (g->last_y - y) / (px_per_step(g, p) * (mods & PG_FINE ? 5 : 1)), top(g, p));
        g->last_y = y;
        double n = to_norm(p, g->acc);
        if (n == was) return;
        if (!g->editing) { g->editing = 1; edit(g, p, was, PG_BEGIN); }
        edit(g, p, n, PG_VALUE);
    }
}
static void browse_click(page_t *g) {
    br_layout_t L; mdr_ui_br_layout(&L);
    int idx, ms = br_max_scroll(&g->br, L.rows), page = (L.rows - 1) * BR_ROW_H;
    switch (mdr_ui_br_hit(&g->br, g->gx, g->gy, &idx)) {
    case BR_HIT_OUTSIDE: case BR_HIT_CLOSE: g->br_open = 0; break;
    case BR_HIT_UP: br_up(&g->br); break;
    case BR_HIT_PGUP: g->br.scroll = (int)clampd(g->br.scroll - page, ms); break;
    case BR_HIT_PGDN: g->br.scroll = (int)clampd(g->br.scroll + page, ms); break;
    case BR_HIT_ROW: {
        const br_entry_t *e = &g->br.e[idx];
        if (e->dir) { char d[2048]; snprintf(d, sizeof d, "%s", e->path); br_open(&g->br, d); }
        else mdr_inst_load(g->eng, e->path);
    } break;
    }
}
void pg_up(page_t *g, int x, int y) {
    int grab = g->grab; g->grab = G_NONE;
    if (grab == G_MENU) { menu_pick(g, menu_at(g, x, y)); return; }
    finish_edit(g);
    if (g->moved || grab == G_NONE) { g->pp.kb_hot = -1; return; }
    if (grab == G_BROWSE) browse_click(g);
    else if (grab == G_PRESETS) {
        const ov_hooks_t *h = mdr_inst_presets(g->eng); int arg;
        int row = !g->pp.kb && !g->pp.confirm && mdr_ui_pp_hit(&g->pp, g->gx, g->gy, &arg) == PP_HIT_ROW;
        ov_preset_tap(&g->pp, g->gx, g->gy, h);
        if (row && g->clicks == 2) ov_preset_load(&g->pp, g->pp.sel, h);
    } else {
        int p = g->gp;
        if (is_src(p)) open_browser(g);
        else if (MP[p].momentary) set_once(g, p, 1);
        else if (MP[p].nopts == 2) set_once(g, p, g->u.val[p] > 0.5f ? 0 : 1);
        else if (MP[p].nopts > 2) open_menu(g, p, g->gx, g->gy + PG_TAB_H);
    }
}
void pg_wheel(page_t *g, int x, int y, double lines, int mods) {
    y -= PG_TAB_H;
    if (y < 0 || g->grab != G_NONE || g->menu != M_CLOSED) return;
    if (g->br_open) { br_layout_t L; mdr_ui_br_layout(&L); g->br.scroll = (int)clampd(g->br.scroll - lines * BR_ROW_H, br_max_scroll(&g->br, L.rows)); return; }
    double t = now_s(); int fresh = t - g->wt > 0.5;
    g->wt = t;
    if (g->tab == UI_PAGE_PRESETS) {
        if (g->pp.kb || g->pp.confirm) return;
        if (fresh) g->wrest = 0;
        g->wrest += lines;
        int k = (int)g->wrest; g->wrest -= k;
        int ms = g->pp.list.n > PP_ROWS ? g->pp.list.n - PP_ROWS : 0;
        g->pp.scroll = (int)clampd(g->pp.scroll - k, ms);
        return;
    }
    int p = mdr_ui_hit(g->tab, x, y);
    if (p < 0 || MP[p].momentary) return;
    /* the value turned to here, not the one shown: the host gives an edit back a block later */
    if (p != g->wp || fresh) { g->wp = p; g->wv = clampd(to_steps(p, g->u.val[p]), top(g, p)); }
    double was = to_norm(p, g->wv);
    g->wv = clampd(g->wv + lines * (!stepped(p) && (mods & PG_FINE) ? 0.2 : 1), top(g, p));
    double n = to_norm(p, g->wv);
    g->sel = p;
    if (n != was) set_once(g, p, n);
}

/* ---- keys and files ---- */
int pg_wants_keys(const page_t *g) { return g->br_open || (g->tab == UI_PAGE_PRESETS && (g->pp.kb || g->pp.confirm)); }
int pg_key(page_t *g, int key) {
    if (g->br_open) { if (key == PG_KEY_ESC) { g->br_open = 0; return 1; } return 0; }
    if (g->tab != UI_PAGE_PRESETS) return 0;
    if (!g->pp.kb) { if (g->pp.confirm && key == PG_KEY_ESC) { g->pp.confirm = PP_CONFIRM_NONE; return 1; } return 0; }
    int want = key == PG_KEY_DEL ? PP_KEY_DEL : key == PG_KEY_OK ? PP_KEY_OK : key == PG_KEY_ESC ? PP_KEY_CANCEL : key == ' ' ? PP_KEY_SPACE
             : key > 32 && key < 127 ? toupper(key) : 0;
    int x, y, w, h, code;
    for (int k = 0; want && mdr_ui_pp_key(k, &x, &y, &w, &h, &code); k++)   /* press the key on the screen's keyboard */
        if (code == want) { ov_preset_tap(&g->pp, x + w / 2, y + h / 2, mdr_inst_presets(g->eng)); break; }
    return 1;   /* while a name is typed no key goes to the host */
}
int pg_can_drop(const char *path) { return path && br_is_audio(path); }
void pg_drop(page_t *g, const char *path) {
#ifdef _WIN32
    char w[1100]; mdr_win_path(path, w, sizeof w); path = w;
#endif
    if (pg_can_drop(path)) mdr_inst_load(g->eng, path);
}
