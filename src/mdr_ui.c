/* MDR Resynth screen: page layouts, per-parameter cards with their own pictures, and the live buffer strip.
 * Written for this project (no third-party UI code). See mdr_ui.h. */
#include "mdr_ui.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

/* ---- palette ---- */
/* the look: colours and card shape. */
typedef struct {
    const char *name;
    uint32_t bg, card, card_hi, text, value, dim, faint, track, accent, on_accent, prot, wave;
    uint32_t strip_bg, wave_bg, grid, grid_major, folder, held, border;
    uint32_t op[4];
    float radius, sel_w;
    const mdr_font_t *fs, *fl, *fm, *fv, *fb;   /* NULL: the shipped Titillium sizes */
    float scan;                                 /* CRT scanlines: how much every other row darkens */
    int inv;                                    /* selected card: label inverted, terminal style */
    uint32_t mark;                              /* light marks (knobs, thumbs, playhead); 0: the text colour */
} ui_theme_t;
static const ui_theme_t THEMES[] = {
    /* 0, shipped from 0.5.0: green phosphor CRT. VT323, green on black, scanlines (mdr_ui_finish), inverted label on
     * the selected card; operators in terminal ANSI colours */
    { .name = "phosphor", .bg = G_RGB(0x040804), .card = G_RGB(0x08110a), .card_hi = G_RGB(0x0e1f12), .text = G_RGB(0x8dffa4),
      .value = G_RGB(0xc2ffcf), .dim = G_RGB(0x3f9a55), .faint = G_RGB(0x1f4a2a), .track = G_RGB(0x0f2416), .accent = G_RGB(0x39ff6a),
      .on_accent = G_RGB(0x031006), .prot = G_RGB(0x3fb8a0), .wave = G_RGB(0x59e07a), .strip_bg = G_RGB(0x020502),
      .wave_bg = G_RGB(0x061009), .grid = G_RGB(0x0f2416), .grid_major = G_RGB(0x1d4026), .folder = G_RGB(0x39ff6a),
      .held = G_RGB(0xeaffee), .border = G_RGB(0x15331d),
      .op = { G_RGB(0xff6b4a), G_RGB(0x3fe0ff), G_RGB(0xff5ee0), G_RGB(0xf2e85a) }, .radius = 0, .sel_w = 2, .scan = 0.28f, .inv = 1 },
};
static const ui_theme_t *TH = &THEMES[0];
void mdr_ui_set_theme(int i) { TH = &THEMES[i >= 0 && i < (int)(sizeof THEMES / sizeof *THEMES) ? i : 0]; }
#define C_BG      (TH->bg)
#define C_CARD    (TH->card)
#define C_CARD_HI (TH->card_hi)
#define C_TEXT    (TH->text)
#define C_DIM     (TH->dim)
#define C_FAINT   (TH->faint)
#define C_TRACK   (TH->track)
#define C_ACCENT  (TH->accent)
#define C_PROT    (TH->prot)
#define C_WAVE    (TH->wave)
#define C_MARK    (TH->mark ? TH->mark : TH->text)
#define RR(r) (TH->radius < 4 ? 0.0f : (float)(r))   /* small corner radii: square in the terminal looks */
#define FSM  (TH->fs ? TH->fs : &F_SMALL)
#define FLB  (TH->fl ? TH->fl : &F_LABEL)
#define FMD  (TH->fm ? TH->fm : &F_MID)
#define FVL  (TH->fv ? TH->fv : &F_VALUE)
#define FBG  (TH->fb ? TH->fb : &F_BIG)
/* CRT scanlines over the finished frame (no-op in the shipped look) */
void mdr_ui_finish(g_canvas_t *c) {
    if (TH->scan <= 0) return;
    int k = (int)(256 * (1 - TH->scan));
    for (int y = 1; y < c->h; y += 2) {
        uint32_t *row = c->px + (size_t)y * c->stride;
        for (int x = 0; x < c->w; x++) {
            uint32_t v = row[x];
            row[x] = (v & 0xff000000u) | ((((v >> 16) & 255) * k >> 8) << 16) | ((((v >> 8) & 255) * k >> 8) << 8) | ((v & 255) * k >> 8);
        }
    }
}
/* a card's label; a selected card's is inverted on the signal colour where the look asks for it */
static void card_label(g_canvas_t *c, const mdr_font_t *f, int x, int y, const char *s, uint32_t col, int sel, int maxw) {
    if (sel && TH->inv) {
        int w = g_text_w(f, s); if (w > maxw) w = maxw;
        g_fill(c, x - 4, y - f->ascent + 2, w + 8, f->ascent + f->descent - 2, C_ACCENT);
        col = TH->on_accent;
    }
    g_text(c, f, x, y, s, col, G_LEFT, maxw);
}
#define OPC (TH->op)

static const char *OPN[] = { "OFF", "RATCHET", "REPEAT", "SHUFFLE", "REVERSE", "JUMP" };
/* short: the wave card is narrow (MPC's own list has the long names, tools/gen_params.py WAVES) */
static const char *WAVEN[] = { "SINE", "TRI", "RAMP", "SAW", "SQUARE", "S&H",
                                "DRIFT", "PULSE", "EXP UP", "EXP DN", "STEPS", "ARCH", "RND 16" };
#define NWAVES 13
static const char *LFOB[] = { "1 BEAT", "2 BEATS", "1 BAR", "2 BARS", "3 BARS", "4 BARS", "5 BARS", "6 BARS", "7 BARS",
                              "8 BARS", "12 BARS", "16 BARS", "24 BARS", "32 BARS", "64 BARS" };
static const char *PROTN[] = { "OFF", "DOWNBEATS", "BEATS 1 + 3", "ALL BEATS", "PHRASE START",
                                "BACKBEATS", "OFF-BEATS", "1 + BACKBEATS", "ODD BARS", "BARS 1-3 OF 4", "BARS 1-7 OF 8", "BEATS 3 + 4" };
#define NPROT 12
static const char *RESN[] = { "1/32", "1/16", "1/8", "1/4", "1/2", "1 BAR", "2 BARS", "4 BARS" };
/* what an operator parameter means for the operator's type */
static const char *op_pname(int type, int p) {
    if (p == 0) return "CHANCE";
    if (p == 1) return type == 1 ? "HITS" : type == 2 ? "REPEAT LEN" : type == 3 ? "SWAP DIST" : type == 5 ? "JUMP RANGE" : "AMOUNT";
    return type == 1 ? "HIT FADE" : type == 2 ? "REPEATS" : "SHAPE";
}

/* ---- helpers ---- */
static int pidx(const char *key) { for (int i = 0; i < MP_N; i++) if (!strcmp(MP[i].key, key)) return i; return -1; }
static float uv(const mdr_ui_t *u, const char *key) { int i = pidx(key); return i < 0 ? 0 : u->val[i]; }
static int ui_(const mdr_ui_t *u, const char *key) { return (int)lroundf(uv(u, key)); }
static float okey(const mdr_ui_t *u, int op, const char *suf) { char k[16]; snprintf(k, sizeof k, "o%d_%s", op + 1, suf); return uv(u, k); }
/* a route target (tools/gen_params.py DESTS, src/mdr_vst.c apply_route): kind and which operator / LFO */
enum { DK_OPP, DK_ZMOVE, DK_LEVEL, DK_SLICE, DK_LDEPTH, DK_ZEVERY, DK_LOOP, DK_VAR };
static int dst_kind(int d, int *idx, int *pp) {
    if (d < 12) { *idx = d / 3; *pp = d % 3; return DK_OPP; }
    *pp = 0;
    if (d < 16) { *idx = d - 12; return DK_ZMOVE; }
    if (d >= 22 && d < 26) { *idx = d - 22; return DK_ZEVERY; }
    *idx = d >= 18 && d < 22 ? d - 18 : 0;
    return d == 16 ? DK_LEVEL : d == 17 ? DK_SLICE : d == 26 ? DK_LOOP : d >= 27 ? DK_VAR : DK_LDEPTH;
}
static void dst_name(const mdr_ui_t *u, int d, char *b, int n) {
    int i, pp, k = dst_kind(d, &i, &pp);
    if (k == DK_OPP) snprintf(b, n, "OP%d %s", i + 1, op_pname((int)lroundf(okey(u, i, "type")), pp));
    else if (k == DK_ZMOVE) snprintf(b, n, "OP%d ZONE MOVE", i + 1);
    else if (k == DK_LEVEL) snprintf(b, n, "LEVEL");
    else if (k == DK_SLICE) snprintf(b, n, "SLICE SHIFT");
    else if (k == DK_ZEVERY) snprintf(b, n, "OP%d ZONE EVERY", i + 1);
    else if (k == DK_LOOP) snprintf(b, n, "LOOP LENGTH");
    else if (k == DK_VAR) snprintf(b, n, "VARIATION");
    else snprintf(b, n, "LFO%d DEPTH", i + 1);
}
static int q(float v, int lo, int hi) { int x = lo + (int)floor(v * (hi - lo) + 0.5f); return x < lo ? lo : x > hi ? hi : x; }
static float clamp01(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }

/* which operator / LFO / route a key belongs to (-1 none) */
static int key_op(const char *k) { return (k[0] == 'o' && k[1] >= '1' && k[1] <= '4' && k[2] == '_') ? k[1] - '1' : -1; }
static int key_lfo(const char *k) { return (k[0] == 'l' && k[1] >= '1' && k[1] <= '4' && k[2] == '_') ? k[1] - '1' : -1; }
static int key_route(const char *k) { return (k[0] == 'r' && k[1] >= '1' && k[1] <= '8' && k[2] == '_') ? k[1] - '1' : -1; }

static int cur_page;   /* the page mdr_ui_draw is drawing (one drawing thread) */

/* ---- layout ---- */
#define TOP 8
#define ROW_H 196
#define GAP 8
#define X0 8
#define XW 1264

static int row(ui_card_t *o, int n, int y, int h, const char *const *keys, const int *widths, int count) {
    int x = X0, fixed = 0, flex = 0;
    for (int i = 0; i < count; i++) { if (widths[i] > 0) fixed += widths[i]; else flex++; }
    int fw = flex ? (XW - fixed - GAP * (count - 1)) / flex : 0;
    for (int i = 0; i < count; i++) {
        int w = widths[i] > 0 ? widths[i] : fw;
        if (i == count - 1) w = X0 + XW - x;
        o[n++] = (ui_card_t){ keys[i] ? pidx(keys[i]) : -1, x, y, w, h };
        x += w + GAP;
    }
    return n;
}

int mdr_ui_cards(int page, ui_card_t *o, int max) {
    (void)max;
    int n = 0;
    char k[8][16]; const char *ks[8];
    if (page == 0) {
        const char *r1[] = { "src", "src_bars", "res", "slicing", "buf", "level" }; const int w1[] = { 440, 0, 0, 0, 0, 0 };
        n = row(o, n, TOP, ROW_H, r1, w1, 6);
        const char *r2[] = { "prot", "seed", "xfade", "aud", "pads", "restore" }; const int w2[] = { 330, 0, 0, 0, 0, 0 };
        n = row(o, n, TOP + ROW_H + GAP, ROW_H, r2, w2, 6);
    } else if (page == 1 || page == 2) {
        static const char *suf[] = { "type", "prob", "amt", "shp", "zs", "zl", "ze" };
        const int w[] = { 0, 0, 0, 0, 0, 0, 0 };
        for (int r = 0; r < 2; r++) {
            int op = (page - 1) * 2 + r + 1;
            for (int i = 0; i < 7; i++) { snprintf(k[i], sizeof k[i], "o%d_%s", op, suf[i]); ks[i] = k[i]; }
            n = row(o, n, TOP + r * (ROW_H + GAP), ROW_H, ks, w, 7);
        }
    } else if (page == 3) {
        static const char *suf[] = { "wave", "bars", "depth", "phase" };
        const int w[] = { 520, 0, 0, 0, 0 };
        for (int r = 0; r < 4; r++) {
            ks[0] = NULL;
            for (int i = 0; i < 4; i++) { snprintf(k[i], sizeof k[i], "l%d_%s", r + 1, suf[i]); ks[i + 1] = k[i]; }
            n = row(o, n, TOP + r * 100, 92, ks, w, 5);
        }
    } else if (page == 4 || page == 5) {
        static const char *suf[] = { "src", "dst", "amt" };
        const int w[] = { 200, 300, 230, 0 };
        for (int r = 0; r < 4; r++) {
            int rt = (page - 4) * 4 + r + 1;
            for (int i = 0; i < 3; i++) { snprintf(k[i], sizeof k[i], "r%d_%s", rt, suf[i]); ks[i] = k[i]; }
            ks[3] = NULL;
            n = row(o, n, TOP + r * 100, 92, ks, w, 4);
            o[n - 1].param = -(100 + rt - 1);   /* the live view of route rt-1 (not a parameter) */
        }
    }
    return n;
}

int mdr_ui_hit(int page, int x, int y) {
    ui_card_t c[48]; int n = mdr_ui_cards(page, c, 48);
    for (int i = 0; i < n; i++)
        if (c[i].param >= 0 && x >= c[i].x && x < c[i].x + c[i].w && y >= c[i].y && y < c[i].y + c[i].h) return c[i].param;
    return -1;
}
int mdr_ui_qlink(int page, int param) {
    ui_card_t c[48]; int n = mdr_ui_cards(page, c, 48), q = 0;
    for (int i = 0; i < n; i++) if (c[i].param >= 0) { q++; if (c[i].param == param) return q <= 16 ? q : 0; }
    return 0;
}

/* ---- small pictures ---- */

static void hbar(g_canvas_t *c, int x, int y, int w, int h, float v, uint32_t col) {
    g_rrect(c, x, y, w, h, RR(h / 2.0f), C_TRACK);
    if (v > 0) g_rrect(c, x, y, fmaxf(h, w * clamp01(v)), h, RR(h / 2.0f), col);
}
/* a bar with the knob value and a live marker (modulated value) */
static void modbar(g_canvas_t *c, int x, int y, int w, float knob, float live, uint32_t col, int show_live) {
    hbar(c, x, y, w, 12, knob, g_alpha(col, 0.55f));
    if (show_live) {
        float lx = x + w * clamp01(live);
        g_rrect(c, lx - 3, y - 7, 6, 26, 3, C_MARK);
    }
}

static void icon_op(g_canvas_t *c, int type, float x, float y, float s, uint32_t col) {
    switch (type) {
    case 1:   /* ratchet: decaying hits */
        for (int i = 0; i < 4; i++) { float h = s * (1 - i * 0.2f); g_rrect(c, x + i * s * 0.28f, y + s - h, s * 0.16f, h, 2, col); }
        break;
    case 2:   /* repeat: a block and its copies */
        g_rrect(c, x, y + s * 0.2f, s * 0.3f, s * 0.6f, 3, col);
        g_rrect_stroke(c, x + s * 0.36f, y + s * 0.2f, s * 0.3f, s * 0.6f, 3, 2, col);
        g_rrect_stroke(c, x + s * 0.72f, y + s * 0.2f, s * 0.3f, s * 0.6f, 3, 2, col);
        break;
    case 3:   /* shuffle: crossing */
        g_line(c, x, y + s * 0.2f, x + s, y + s * 0.8f, 3, col); g_line(c, x, y + s * 0.8f, x + s, y + s * 0.2f, 3, col);
        g_tri(c, x + s, y + s * 0.8f, x + s * 0.72f, y + s * 0.8f, x + s * 0.9f, y + s * 0.55f, col);
        g_tri(c, x + s, y + s * 0.2f, x + s * 0.9f, y + s * 0.45f, x + s * 0.72f, y + s * 0.2f, col);
        break;
    case 4:   /* reverse */
        g_tri(c, x + s, y, x + s, y + s, x + s * 0.15f, y + s * 0.5f, col);
        g_rrect(c, x, y, s * 0.12f, s, 2, col);
        break;
    case 5:   /* jump: arc */
        for (int i = 0; i < 12; i++) {
            float a0 = (float)M_PI * i / 12, a1 = (float)M_PI * (i + 1) / 12;
            g_line(c, x + s * 0.5f - cosf(a0) * s * 0.45f, y + s * 0.8f - sinf(a0) * s * 0.6f,
                      x + s * 0.5f - cosf(a1) * s * 0.45f, y + s * 0.8f - sinf(a1) * s * 0.6f, 3, col);
        }
        g_tri(c, x + s * 0.95f, y + s * 0.8f, x + s * 0.75f, y + s * 0.62f, x + s * 1.0f, y + s * 0.55f, col);
        break;
    default: g_rrect(c, x, y + s * 0.45f, s, s * 0.1f, 2, col);
    }
}

/* the buffer as a row of steps with op o's zone (and protection) marked */
static void zone_line(g_canvas_t *c, const mdr_ui_t *u, int op, int x, int y, int w, int h, uint32_t col) {
    int S = u->steps; if (S < 1) return;
    float sw = (float)w / S;
    g_rrect(c, x, y, w, h, 3, C_TRACK);
    for (int n = 0; n < S; n++) {
        float a = x + n * sw;
        if (u->prot[n]) g_fill(c, (int)a, y, (int)ceilf(sw), h, g_alpha(C_PROT, 0.6f));
        else if (u->zone[op][n]) g_fill(c, (int)a, y, (int)ceilf(sw), h, col);
    }
    int bars = (int)lround(S * u->sb / 4);
    for (int b = 1; b < bars; b++) g_fill(c, x + (int)(w * (float)b / bars), y - 3, 2, h + 6, C_BG);
}

static void lfo_plot(g_canvas_t *c, const mdr_ui_t *u, int i, int x, int y, int w, int h, uint32_t col, int big) {
    /* one cycle of the LFO, the current point marked */
    int nb = (int)(sizeof MP_LFO_BARS / sizeof *MP_LFO_BARS), bi;
    char k[16]; snprintf(k, sizeof k, "l%d_bars", i + 1); bi = ui_(u, k);
    double cyc = MP_LFO_BARS[bi < 0 ? 0 : bi >= nb ? nb - 1 : bi] * 4.0;
    double start = floor(u->pos / cyc) * cyc;
    g_fill(c, x, y + h / 2, w, 1, C_FAINT);
    float px = 0, py = 0;
    for (int s = 0; s <= w; s += 2) {
        double beat = start + cyc * s / w;
        float v = u->m ? mdr_lfo_value(u->m, i, beat) : 0;
        float yy = y + h / 2 - v * (h / 2 - 4);
        if (s) g_line(c, x + px, py, x + s, yy, big ? 3 : 2, beat <= u->pos ? col : g_alpha(col, 0.45f));
        px = (float)s; py = yy;
    }
    float f = (float)((u->pos - start) / cyc);
    float v = u->lfo[i];
    float dx = x + f * w, dy = y + h / 2 - v * (h / 2 - 4);
    g_fill(c, (int)dx, y, 1, h, g_alpha(C_MARK, 0.35f));
    g_circle(c, dx, dy, big ? 8 : 5, C_MARK);
}

/* ---- card text ---- */

static void fmt_len(int v, char *b, int n) {
    if (v % 16 == 0) snprintf(b, n, "%d BAR%s", v / 16, v == 16 ? "" : "S");
    else if (v % 4 == 0) snprintf(b, n, "%d BEAT%s", v / 4, v == 4 ? "" : "S");
    else snprintf(b, n, "%d/16", v);
}
static void fmt_beats(double beats, char *b, int n) {   /* a note length in beats */
    if (beats >= 4 && fmod(beats, 4) == 0) snprintf(b, n, "%g BAR%s", beats / 4, beats == 4 ? "" : "S");
    else if (beats >= 1) snprintf(b, n, "%g BEAT%s", beats, beats == 1 ? "" : "S");
    else snprintf(b, n, "1/%d", (int)lround(4 / beats));
}

typedef struct { char label[48], value[64], note[64]; uint32_t lcol; int dim; } card_text_t;

static int op_acts(const mdr_ui_t *u, int op) {
    int n = 0;
    for (int s = 0; s < u->steps; s++) n += (u->plan[s].ops >> op) & 1;
    return n;
}

static void card_text(const mdr_ui_t *u, int p, card_text_t *t) {
    memset(t, 0, sizeof *t);
    t->lcol = C_DIM;
    if (p < 0) return;
    const char *k = MP[p].key;
    float v = u->val[p];
    int op = key_op(k), lf = key_lfo(k), rt = key_route(k);
    if (op >= 0) {
        int type = (int)lroundf(okey(u, op, "type"));
        const char *s = k + 3;
        float e;
        if (type == 0 && strcmp(s, "type")) t->dim = 1;
        if (!strcmp(s, "type")) {
            snprintf(t->label, sizeof t->label, "OP %d", op + 1); t->lcol = OPC[op];
            snprintf(t->value, sizeof t->value, "%s", OPN[type < 0 || type > 5 ? 0 : type]);
            if (type) { int a = op_acts(u, op); snprintf(t->note, sizeof t->note, a ? "%d STEP%s NOW" : "WAITING", a, a == 1 ? "" : "S"); }
            else snprintf(t->note, sizeof t->note, "BYPASSED");
        } else if (!strcmp(s, "prob")) {
            snprintf(t->label, sizeof t->label, "CHANCE");
            snprintf(t->value, sizeof t->value, "%d%%", (int)lroundf(v * 100));
            e = u->eff[op][MDR_P_PROB];
            if (fabsf(e - v) > 0.005f) snprintf(t->note, sizeof t->note, "NOW %d%%", (int)lroundf(e * 100));
            else snprintf(t->note, sizeof t->note, "PER STEP");
        } else if (!strcmp(s, "amt")) {
            e = u->eff[op][MDR_P_AMOUNT];
            switch (type) {
            case 1: snprintf(t->label, sizeof t->label, "HITS"); snprintf(t->value, sizeof t->value, "\x80%d", q(v, 2, 8));
                    if (q(e, 2, 8) != q(v, 2, 8)) snprintf(t->note, sizeof t->note, "NOW \x80%d", q(e, 2, 8)); else snprintf(t->note, sizeof t->note, "PER STEP"); break;
            case 2: { static const int L[4] = { 1, 2, 4, 8 }; char a[24], b2[24];
                    snprintf(t->label, sizeof t->label, "LENGTH");
                    fmt_beats(L[q(v, 0, 3)] * u->sb, a, sizeof a); snprintf(t->value, sizeof t->value, "%s", a);
                    fmt_beats(L[q(e, 0, 3)] * u->sb, b2, sizeof b2);
                    if (strcmp(a, b2)) snprintf(t->note, sizeof t->note, "NOW %s", b2); else snprintf(t->note, sizeof t->note, "%d STEP%s", L[q(v, 0, 3)], L[q(v, 0, 3)] == 1 ? "" : "S"); break; }
            case 3: snprintf(t->label, sizeof t->label, "SWAP"); snprintf(t->value, sizeof t->value, "%d STEP%s", q(v, 1, 8), q(v, 1, 8) == 1 ? "" : "S");
                    if (q(e, 1, 8) != q(v, 1, 8)) snprintf(t->note, sizeof t->note, "NOW %d", q(e, 1, 8)); else snprintf(t->note, sizeof t->note, "EITHER WAY"); break;
            case 5: { int r = u->nsrc > 1 ? q(v, 1, u->nsrc - 1) : 0;
                    snprintf(t->label, sizeof t->label, "JUMP RANGE"); snprintf(t->value, sizeof t->value, "%d SLICE%s", r, r == 1 ? "" : "S");
                    snprintf(t->note, sizeof t->note, "OF %d", u->nsrc); break; }
            default: snprintf(t->label, sizeof t->label, "AMOUNT"); snprintf(t->value, sizeof t->value, "-");
                    snprintf(t->note, sizeof t->note, "NOT USED"); t->dim = 1;
            }
        } else if (!strcmp(s, "shp")) {
            e = u->eff[op][MDR_P_SHAPE];
            if (type == 1) { snprintf(t->label, sizeof t->label, "HIT FADE"); snprintf(t->value, sizeof t->value, "%d%%", (int)lroundf(v * 90));
                             snprintf(t->note, sizeof t->note, "FADE PER HIT"); }
            else if (type == 2) { snprintf(t->label, sizeof t->label, "REPEATS"); snprintf(t->value, sizeof t->value, "\x80%d", q(v, 1, 4));
                             if (q(e, 1, 4) != q(v, 1, 4)) snprintf(t->note, sizeof t->note, "NOW \x80%d", q(e, 1, 4)); else snprintf(t->note, sizeof t->note, "COPIES"); }
            else { snprintf(t->label, sizeof t->label, "SHAPE"); snprintf(t->value, sizeof t->value, "-");
                   snprintf(t->note, sizeof t->note, "NOT USED"); t->dim = 1; }
        } else if (!strcmp(s, "zs")) {
            snprintf(t->label, sizeof t->label, "ZONE START");
            { int z = (int)lroundf(v), s16 = (z - 1) % 4;
              snprintf(t->value, sizeof t->value, "BAR %d", (z - 1) / 16 + 1);
              if (s16) snprintf(t->note, sizeof t->note, "BEAT %d +%d/16", ((z - 1) % 16) / 4 + 1, s16);
              else snprintf(t->note, sizeof t->note, "BEAT %d", ((z - 1) % 16) / 4 + 1); }
        } else if (!strcmp(s, "zl")) {
            snprintf(t->label, sizeof t->label, "ZONE SIZE"); fmt_len((int)lroundf(v), t->value, sizeof t->value);
        } else if (!strcmp(s, "ze")) {
            static const char *E[] = { "ONCE", "1 BAR", "2 BARS", "4 BARS", "8 BARS" };
            int i = (int)lroundf(v);
            snprintf(t->label, sizeof t->label, "ZONE EVERY"); snprintf(t->value, sizeof t->value, "%s", E[i < 0 || i > 4 ? 0 : i]);
        }
        if (!t->note[0] && (!strcmp(s, "zs") || !strcmp(s, "zl") || !strcmp(s, "ze"))) snprintf(t->note, sizeof t->note, " ");
        return;
    }
    if (lf >= 0) {
        const char *s = k + 3; int i = (int)lroundf(v);
        if (!strcmp(s, "wave")) { snprintf(t->label, sizeof t->label, "WAVE"); snprintf(t->value, sizeof t->value, "%s", WAVEN[i < 0 || i >= NWAVES ? 0 : i]); }
        else if (!strcmp(s, "bars")) { snprintf(t->label, sizeof t->label, "CYCLE"); snprintf(t->value, sizeof t->value, "%s", LFOB[i < 0 || i > 14 ? 0 : i]); }
        else if (!strcmp(s, "depth")) { snprintf(t->label, sizeof t->label, "DEPTH"); snprintf(t->value, sizeof t->value, "%d%%", (int)lroundf(v * 100)); }
        else if (!strcmp(s, "phase")) { snprintf(t->label, sizeof t->label, "START POINT"); snprintf(t->value, sizeof t->value, "%d\x82", (int)lroundf(v * 360)); }
        return;
    }
    if (rt >= 0) {
        const char *s = k + 3; int i = (int)lroundf(v);
        char sk[16]; snprintf(sk, sizeof sk, "r%d_src", rt + 1); int on = ui_(u, sk) > 0;
        if (!on && strcmp(s, "src")) t->dim = 1;
        if (!strcmp(s, "src")) { snprintf(t->label, sizeof t->label, "ROUTE %d FROM", rt + 1);
            if (i > 0) snprintf(t->value, sizeof t->value, "LFO %d", i); else { snprintf(t->value, sizeof t->value, "OFF"); t->dim = 1; } }
        else if (!strcmp(s, "dst")) {
            int o, pp, kd = dst_kind(i, &o, &pp);
            snprintf(t->label, sizeof t->label, "TO");
            t->lcol = kd == DK_OPP || kd == DK_ZMOVE || kd == DK_ZEVERY || kd == DK_LDEPTH ? OPC[o & 3] : C_ACCENT;
            dst_name(u, i, t->value, sizeof t->value);
            if (kd == DK_OPP || kd == DK_ZMOVE || kd == DK_ZEVERY) { int type = (int)lroundf(okey(u, o, "type")); snprintf(t->note, sizeof t->note, "%s", OPN[type < 0 || type > 5 ? 0 : type]); }
            else snprintf(t->note, sizeof t->note, "%s", kd == DK_LDEPTH ? "LFO" : kd == DK_LEVEL ? "OUTPUT" : kd == DK_LOOP ? "PER CYCLE" : kd == DK_VAR ? "PER CYCLE" : "PATTERN");
        } else if (!strcmp(s, "amt")) { snprintf(t->label, sizeof t->label, "AMOUNT"); snprintf(t->value, sizeof t->value, "%+d%%", (int)lroundf(v)); }
        return;
    }
    if (!strcmp(k, "level")) { snprintf(t->label, sizeof t->label, "LEVEL");
        if (v <= -60) snprintf(t->value, sizeof t->value, "-INF"); else snprintf(t->value, sizeof t->value, "%d dB", (int)lroundf(v)); }
    else if (!strcmp(k, "src")) {
        if (u->nfiles) snprintf(t->label, sizeof t->label, "LOOP %d / %d \x81 %.30s", u->file_idx, u->nfiles, u->folder);
        else snprintf(t->label, sizeof t->label, "LOOP");
        snprintf(t->value, sizeof t->value, "%s", u->file);
    }
    else if (!strcmp(k, "src_bars")) { snprintf(t->label, sizeof t->label, "LOOP LENGTH");
        snprintf(t->value, sizeof t->value, "%g BAR%s", u->src_bars, u->src_bars == 1 ? "" : "S");
        snprintf(t->note, sizeof t->note, u->src_bars_auto ? "AUTO" : "SET BY HAND"); }
    else if (!strcmp(k, "res")) { int i = (int)lroundf(v); snprintf(t->label, sizeof t->label, "SLICE SIZE"); snprintf(t->value, sizeof t->value, "%s", RESN[i < 0 || i > 7 ? 1 : i]);
        snprintf(t->note, sizeof t->note, "%d SLICES", u->nsrc); }
    else if (!strcmp(k, "buf")) { snprintf(t->label, sizeof t->label, "BUFFER"); int bars = (int)lround(u->steps * u->sb / 4);
        snprintf(t->value, sizeof t->value, "%d BAR%s", bars, bars == 1 ? "" : "S"); snprintf(t->note, sizeof t->note, (int)lroundf(v) == 0 ? "SAME AS LOOP" : "%d STEPS", u->steps); }
    else if (!strcmp(k, "slicing")) { int tr = v >= 0.5f, sn = 0; for (int i = 0; i < u->nss; i++) sn += u->ssnap[i];
        snprintf(t->label, sizeof t->label, "SLICING"); snprintf(t->value, sizeof t->value, tr ? "HITS" : "GRID");
        if (tr && u->nss) snprintf(t->note, sizeof t->note, "%d ON HITS", sn); else snprintf(t->note, sizeof t->note, tr ? "TRANSIENT" : "TIME"); }
    else if (!strcmp(k, "xfade")) { int ms = (int)lroundf(v); snprintf(t->label, sizeof t->label, "XFADE");
        if (ms) snprintf(t->value, sizeof t->value, "%d MS", ms); else snprintf(t->value, sizeof t->value, "OFF");
        snprintf(t->note, sizeof t->note, ms ? "BETWEEN SLICES" : "1 MS CUT"); }
    else if (!strcmp(k, "seed")) { snprintf(t->label, sizeof t->label, "VARIATION"); snprintf(t->value, sizeof t->value, "%d", (int)lroundf(v)); snprintf(t->note, sizeof t->note, "SEED"); }
    else if (!strcmp(k, "aud")) { snprintf(t->label, sizeof t->label, "FREE RUN"); snprintf(t->value, sizeof t->value, v >= 0.5f ? "ON" : "OFF"); snprintf(t->note, sizeof t->note, "WHEN STOPPED"); }
    else if (!strcmp(k, "pads")) { snprintf(t->label, sizeof t->label, "PADS"); snprintf(t->value, sizeof t->value, v >= 0.5f ? "INSTANT" : "ON GRID"); snprintf(t->note, sizeof t->note, "C1 = SLICE 1"); }
    else if (!strcmp(k, "prot")) { int i = (int)lroundf(v); snprintf(t->label, sizeof t->label, "PROTECT"); snprintf(t->value, sizeof t->value, "%s", PROTN[i < 0 || i >= NPROT ? 0 : i]); t->lcol = C_PROT; }
    else if (!strcmp(k, "restore")) { snprintf(t->label, sizeof t->label, "RESTORE"); snprintf(t->value, sizeof t->value, "RESET"); snprintf(t->note, sizeof t->note, "ORIGINAL ORDER"); }
}

/* ---- cards ---- */

#ifdef MPC_DESKTOP
/* the text p's card would show at value v (the desktop's option menus) */
void mdr_ui_value_name(mdr_ui_t *u, int p, float v, char *out, int n) {
    card_text_t t; float keep = u->val[p];
    u->val[p] = v; card_text(u, p, &t); u->val[p] = keep;
    snprintf(out, (size_t)n, "%s", t.value);
}
#endif
static void card_bg(g_canvas_t *c, const ui_card_t *r, int sel) {
    g_rrect(c, r->x, r->y, r->w, r->h, TH->radius, sel ? C_CARD_HI : C_CARD);
    if (TH->border && !sel) g_rrect_stroke(c, r->x, r->y, r->w, r->h, TH->radius, 1, TH->border);
    if (sel) g_rrect_stroke(c, r->x, r->y, r->w, r->h, TH->radius, TH->sel_w, C_ACCENT);
}

static void card_picture(g_canvas_t *c, const mdr_ui_t *u, const ui_card_t *r, int p, uint32_t col) {
    const char *k = MP[p].key;
    int op = key_op(k), lf = key_lfo(k), rt = key_route(k);
    int px = r->x + 16, pw = r->w - 32, py = r->y + r->h - 34;
    float v = u->val[p];
    if (op >= 0) {
        int type = (int)lroundf(okey(u, op, "type"));
        const char *s = k + 3;
        if (!strcmp(s, "type")) { icon_op(c, type, px, r->y + r->h - 58, 40, type ? OPC[op] : C_FAINT); }
        else if (!strcmp(s, "prob")) modbar(c, px, py, pw, v, u->eff[op][0], col, 1);
        else if (!strcmp(s, "amt") && type == 1) {   /* the hits, sized by the fade */
            int n = q(u->eff[op][1], 2, 8); float d = u->eff[op][2] * 0.9f, g = 1, bw = (float)pw / 8;
            for (int i = 0; i < n; i++, g *= 1 - d) g_rrect(c, px + i * bw, py + 18 - 46 * g, bw * 0.6f, 46 * g, 3, col);
        } else if (!strcmp(s, "shp") && type == 1) {
            int n = q(u->eff[op][1], 2, 8); float d = v * 0.9f, g = 1, bw = (float)pw / 8;
            for (int i = 0; i < n; i++, g *= 1 - d) g_rrect(c, px + i * bw, py + 18 - 46 * g, bw * 0.6f, 46 * g, 3, g_alpha(col, 0.4f + 0.6f * g));
        } else if ((!strcmp(s, "amt") || !strcmp(s, "shp")) && type == 2) {   /* the block, then its copies */
            static const int L[4] = { 1, 2, 4, 8 };
            int len = L[q(u->eff[op][1], 0, 3)], hold = q(u->eff[op][2], 1, 4), tot = len * (hold + 1);
            float bw = (float)pw / (tot > 16 ? tot : 16);
            for (int i = 0; i < tot && i * bw < pw; i++) {
                if (i < len) g_rrect(c, px + i * bw, py - 18, bw - 2, 30, 3, col);
                else g_rrect_stroke(c, px + i * bw, py - 18, bw - 2, 30, 3, 2, g_alpha(col, 0.8f));
            }
        } else if (!strcmp(s, "amt") && type == 3) {
            int d = q(u->eff[op][1], 1, 8); float bw = (float)pw / 10;
            for (int i = 0; i < 10; i++) g_rrect(c, px + i * bw, py - 6, bw - 3, 18, 2, (i == 0 || i == d) ? col : C_TRACK);
            g_line(c, px + bw * 0.4f, py - 10, px + d * bw + bw * 0.4f, py - 10, 2, col);
        } else if (!strcmp(s, "amt") && type == 5) hbar(c, px, py, pw, 12, u->nsrc > 1 ? (q(v, 1, u->nsrc - 1)) / (float)(u->nsrc - 1) : 0, col);
        else if (s[0] == 'z') zone_line(c, u, op, px, py - 6, pw, 22, col);
        return;
    }
    if (lf >= 0) {
        const char *s = k + 3;
        if (!strcmp(s, "depth")) hbar(c, px, r->y + r->h - 20, pw, 8, v, col);
        else if (!strcmp(s, "phase")) { hbar(c, px, r->y + r->h - 20, pw, 8, 0, col); g_circle(c, px + pw * v, r->y + r->h - 16, 7, col); }
        return;
    }
    if (rt >= 0 && !strcmp(k + 3, "amt")) {   /* bipolar */
        int y = r->y + r->h - 20, mid = px + pw / 2;
        g_rrect(c, px, y, pw, 8, 4, C_TRACK);
        float a = v / 100 * pw / 2;
        if (a > 0) g_rrect(c, mid, y, a, 8, 4, col); else if (a < 0) g_rrect(c, mid + a, y, -a, 8, 4, col);
        g_fill(c, mid - 1, y - 4, 2, 16, C_DIM);
        return;
    }
    if (!strcmp(k, "level")) hbar(c, px, py, pw, 12, (v + 60) / 60, col);
    else if (!strcmp(k, "src_bars") || !strcmp(k, "buf")) {
        int bars = !strcmp(k, "buf") ? (int)lround(u->steps * u->sb / 4) : (int)lround(u->src_bars);
        int nb = bars < 1 ? 1 : bars > 16 ? 16 : bars; float bw = (float)pw / 16;
        for (int i = 0; i < 16; i++) g_rrect(c, px + i * bw, py - 6, bw - 3, 18, 2, i < nb ? col : C_TRACK);
    } else if (!strcmp(k, "res")) {
        int n = u->nsrc > 64 ? 64 : u->nsrc;
        for (int i = 0; i <= n; i++) { float x = px + pw * (float)i / n; g_fill(c, (int)x, py - 8, 2, i % 4 ? 16 : 26, i % 4 ? C_DIM : col); }
    } else if (!strcmp(k, "slicing")) {   /* the slice starts across the loop: on a hit bright and tall, on the grid dim */
        int n = u->nss ? u->nss : 1;
        for (int i = 0; i < u->nss; i++) {
            int x = px + (int)(pw * u->ss[i]), hit = v >= 0.5f && u->ssnap[i];
            g_fill(c, x, py - (hit ? 12 : 6), 2, hit ? 30 : 18, hit ? col : C_DIM);
        }
        if (!u->nss) for (int i = 0; i <= 16; i++) g_fill(c, px + pw * i / 16, py - 6, 2, 18, C_DIM);
        (void)n;
    } else if (!strcmp(k, "xfade")) {   /* two slices overlapping by the fade: the wider the X, the longer */
        float f = v / 50.0f; int w2 = (int)(pw * (0.08f + 0.42f * f)), cx = px + pw / 2;
        g_fill(c, px, py - 8, cx - px - w2 / 2, 3, C_DIM);
        g_fill(c, cx + w2 / 2, py + 12, px + pw - cx - w2 / 2, 3, C_DIM);
        if (v > 0) { g_line(c, cx - w2 / 2, py - 7, cx + w2 / 2, py + 13, 3, col); g_line(c, cx - w2 / 2, py + 13, cx + w2 / 2, py - 7, 3, col); }
        else g_fill(c, cx - 1, py - 8, 3, 23, col);
    } else if (!strcmp(k, "aud") || !strcmp(k, "pads")) {
        int on = v >= 0.5f;
        g_rrect(c, px, py - 10, 76, 34, RR(17), on ? col : C_TRACK);
        if (RR(17) > 0) g_circle(c, on ? px + 76 - 17 : px + 17, py + 7, 13, C_MARK);
        else g_fill(c, on ? px + 76 - 30 : px + 4, py - 6, 26, 26, C_MARK);
    } else if (!strcmp(k, "prot")) {
        int S = u->steps; float sw = (float)pw / (S > 0 ? S : 1);
        for (int n = 0; n < S; n++) if (u->prot[n]) g_fill(c, px + (int)(n * sw), py - 22, (int)ceilf(sw), 34, C_PROT);
        g_rrect_stroke(c, px - 2, py - 24, pw + 4, 38, 4, 2, C_FAINT);
        int bars = (int)lround(S * u->sb / 4);
        for (int b = 0; b <= bars; b++) g_fill(c, px + (int)(pw * (float)b / (bars ? bars : 1)), py - 24, 1, 38, C_DIM);
    } else if (!strcmp(k, "src")) {   /* the whole loop with its slice grid */
        int y0 = r->y + r->h - 70, h = 56, mid = y0 + h / 2;
        g_rrect(c, px - 6, y0 - 4, pw + 12, h + 8, RR(6), TH->wave_bg);
        for (int x = 0; x < pw; x++) {
            int b = u->npeaks ? x * u->npeaks / pw : 0;
            float lo = u->npeaks ? u->pk_mn[b] / u->pk_norm : 0, hi = u->npeaks ? u->pk_mx[b] / u->pk_norm : 0;
            g_fill(c, px + x, mid - (int)(hi * h / 2), 1, (int)((hi - lo) * h / 2) + 1, g_alpha(C_WAVE, 0.8f));
        }
        int n = u->nsrc;
        for (int i = 1; i < n; i++) g_fill(c, px + pw * i / n, y0, 1, h, i % 4 ? g_alpha(C_BG, 0.5f) : TH->grid);
        if (ui_(u, "slicing") == 1)   /* TRANSIENT: where the slices really start */
            for (int i = 0; i < u->nss; i++) if (u->ssnap[i]) g_fill(c, px + (int)(pw * u->ss[i]), y0 - 4, 2, 10, col);
    }
}

static void draw_card(g_canvas_t *c, const mdr_ui_t *u, const ui_card_t *r) {
    int p = r->param, sel = p >= 0 && p == u->sel;
    card_text_t t; card_text(u, p, &t);
    card_bg(c, r, sel);
    const char *k = MP[p].key;
    int op = key_op(k), lf = key_lfo(k), rt = key_route(k);
    uint32_t col = op >= 0 ? OPC[op] : lf >= 0 ? OPC[lf] : rt >= 0 ? C_ACCENT : C_ACCENT;
    if (!strcmp(k, "prot")) col = C_PROT;
    if (rt >= 0 && !strcmp(k + 3, "dst")) { int o, pp, kd = dst_kind((int)lroundf(u->val[p]), &o, &pp); col = kd == DK_LEVEL || kd == DK_SLICE || kd == DK_LOOP || kd == DK_VAR ? C_ACCENT : OPC[o & 3]; }
    uint32_t tv = t.dim ? C_FAINT : TH->value, tl = sel ? C_ACCENT : t.lcol;
    int compact = r->h < 120;
    int tw = r->w - 28 - (!strcmp(k, "src") ? 110 : 0);   /* the LOOP card has its BROWSE tag top right */
    /* which Q-Link turns it: a small tag in the bottom-right corner; the card's picture keeps clear of it */
#ifdef MPC_DESKTOP
    int ql = 0, qw = 0;   /* no Q-Links on a computer */
#else
    int ql = mdr_ui_qlink(cur_page, p), qw = 0;
#endif
    if (ql) {
        char b[8]; snprintf(b, sizeof b, "Q%d", ql);
        qw = g_text_w(FSM, b) + 12;
        int x = r->x + r->w - qw - 8, y = r->y + r->h - 32;
        g_rrect(c, x, y, qw, 24, RR(6), sel ? C_ACCENT : C_TRACK);
        g_text(c, FSM, x + qw / 2, y + 18, b, sel ? TH->on_accent : C_DIM, G_CENTER, 0);
        qw += 8;
    }
    if (compact) {
        card_label(c, FSM, r->x + 14, r->y + 26, t.label, tl, sel, tw);
        {   /* the value: big if it clears the Q tag, else the middle size, cut only if even that does not fit */
            const mdr_font_t *vf = g_text_w(FVL, t.value) > tw - qw ? FMD : FVL;
            g_text(c, vf, r->x + 14, r->y + 64, t.value, tv, G_LEFT, vf == FMD && g_text_w(FMD, t.value) > tw - qw ? tw - qw : tw);
        }
        if (t.note[0]) g_text(c, FSM, r->x + r->w - 14, r->y + 26, t.note, C_DIM, G_RIGHT, r->w / 2);
    } else {
        card_label(c, FLB, r->x + 16, r->y + 34, t.label, tl, sel, tw);
        int ny = r->y + 114, vw = r->w - 32;
        if (g_text_w(FMD, t.value) > vw && strchr(t.value, ' ')) {   /* a long name (a folder): two lines, broken at a space */
            char a[64]; snprintf(a, sizeof a, "%s", t.value);
            char *sp = NULL;
            for (char *q = strchr(a, ' '); q; q = strchr(q + 1, ' ')) { *q = 0; int fits = g_text_w(FMD, a) <= vw; *q = ' '; if (fits) sp = q; else break; }
            if (!sp) sp = strchr(a, ' ');
            *sp = 0;
            g_text(c, FMD, r->x + 16, r->y + 74, a, tv, G_LEFT, vw);
            g_text(c, FMD, r->x + 16, r->y + 104, sp + 1, tv, G_LEFT, vw);
            ny = r->y + 136;
        } else g_text(c, g_text_w(FVL, t.value) > vw ? FMD : FVL, r->x + 16, r->y + 82, t.value, tv, G_LEFT, vw);
        if (t.note[0]) g_text(c, FSM, r->x + 16, ny, t.note, (strncmp(t.note, "NOW", 3) ? C_DIM : C_TEXT), G_LEFT, vw);
    }
    if (!t.dim) { ui_card_t pr = *r; pr.w -= qw; card_picture(c, u, &pr, p, col); }
    if (!strcmp(k, "src")) {   /* a tap opens the loop browser (mdr_overlay.c): say so */
        int bw = g_text_w(FSM, "BROWSE") + 24, bx = r->x + r->w - bw - 12, by = r->y + 12;
        g_rrect(c, bx, by, bw, 30, RR(8), C_ACCENT);
        g_text(c, FSM, bx + bw / 2, by + 21, "BROWSE", TH->on_accent, G_CENTER, 0);
    }
    if (!strcmp(k, "src")) {   /* loop facts */
        char b[96];
        double rate = u->src_bpm > 0 ? u->host_bpm / u->src_bpm : 1;
        snprintf(b, sizeof b, "%.0f BPM \x81 %.1f s \x81 PLAYS AT %.0f BPM (\x80%.2f)", u->src_bpm, u->src_secs, u->host_bpm, rate);
        g_text(c, FSM, r->x + 16, r->y + 114, b, C_DIM, G_LEFT, r->w - 32);
    }
}

/* LFO row: the big plot card */
static void draw_lfo_plot(g_canvas_t *c, const mdr_ui_t *u, const ui_card_t *r, int i) {
    char k[16]; snprintf(k, sizeof k, "l%d_", i + 1);
    int sel = u->sel >= 0 && !strncmp(MP[u->sel].key, k, 3);
    card_bg(c, r, 0);
    (void)sel;
    char b[64]; snprintf(b, sizeof b, "LFO %d", i + 1);
    g_text(c, FVL, r->x + 14, r->y + 40, b, OPC[i], G_LEFT, 0);
    snprintf(b, sizeof b, "%+.2f", u->lfo[i]);
    g_text(c, FLB, r->x + 14, r->y + 76, b, C_TEXT, G_LEFT, 0);
    /* where it goes */
    char to[96] = ""; int o = 0;
    for (int rt = 0; rt < MP_NROUTE; rt++) {
        char sk[16]; snprintf(sk, sizeof sk, "r%d_src", rt + 1);
        if (ui_(u, sk) != i + 1) continue;
        snprintf(sk, sizeof sk, "r%d_dst", rt + 1); char dn[40]; dst_name(u, ui_(u, sk), dn, sizeof dn);
        o += snprintf(to + o, sizeof to - o, "%s%s", o ? ", " : "TO ", dn);
        if (o >= (int)sizeof to) break;
    }
    lfo_plot(c, u, i, r->x + 150, r->y + 12, r->w - 166, r->h - 36, OPC[i], 1);
    g_text(c, FSM, r->x + 150, r->y + r->h - 4, to[0] ? to : "NOT ROUTED", to[0] ? C_DIM : C_FAINT, G_LEFT, r->w - 170);
}

/* MATRIX row: the live view of a route */
static void draw_route_live(g_canvas_t *c, const mdr_ui_t *u, const ui_card_t *r, int rt) {
    char k[16];
    snprintf(k, sizeof k, "r%d_src", rt + 1); int src = ui_(u, k);
    snprintf(k, sizeof k, "r%d_dst", rt + 1); int dst = ui_(u, k);
    snprintf(k, sizeof k, "r%d_amt", rt + 1); float amt = uv(u, k) / 100;
    card_bg(c, r, 0);
    if (src <= 0) { g_text(c, FLB, r->x + 16, r->y + 56, "NO ROUTE", C_FAINT, G_LEFT, 0); return; }
    int o, pp, kd = dst_kind(dst, &o, &pp);
    /* on a 0..1 bar: the knob, the live value, the reach; and the two as text */
    float knob, live, lo, hi; char kt[32], lt[32];
    uint32_t col = kd == DK_LEVEL || kd == DK_SLICE || kd == DK_LOOP || kd == DK_VAR ? C_ACCENT : OPC[o & 3];
    if (kd == DK_OPP) {
        static const char *suf[] = { "prob", "amt", "shp" };
        knob = okey(u, o, suf[pp]); live = u->eff[o][pp]; lo = clamp01(knob - fabsf(amt)); hi = clamp01(knob + fabsf(amt));
        snprintf(kt, sizeof kt, "%d%%", (int)lroundf(knob * 100)); snprintf(lt, sizeof lt, "%d%%", (int)lroundf(live * 100));
    } else if (kd == DK_ZMOVE || kd == DK_SLICE) {   /* bipolar, from 0 */
        float v = kd == DK_ZMOVE ? u->zmove[o] : u->gslice;
        knob = 0.5f; live = 0.5f + v / 2; lo = 0.5f - fabsf(amt) / 2; hi = 0.5f + fabsf(amt) / 2;
        if (kd == DK_ZMOVE) { snprintf(kt, sizeof kt, "0"); snprintf(lt, sizeof lt, "%+d/16", (int)lround(v * 16)); }
        else { snprintf(kt, sizeof kt, "+0"); snprintf(lt, sizeof lt, "%+d SLICES", (int)lround(v * (u->nsrc / 2))); }
    } else if (kd == DK_ZEVERY) {   /* steps on ONCE / 1 / 2 / 4 / 8 bars */
        static const char *E[] = { "ONCE", "1 BAR", "2 BARS", "4 BARS", "8 BARS" };
        int b0 = (int)lroundf(okey(u, o, "ze")); b0 = b0 < 0 ? 0 : b0 > 4 ? 4 : b0;
        int k = b0 + (int)lroundf(u->zevery[o] * 4); k = k < 0 ? 0 : k > 4 ? 4 : k;
        knob = b0 / 4.0f; live = k / 4.0f; lo = clamp01(knob - fabsf(amt)); hi = clamp01(knob + fabsf(amt));
        snprintf(kt, sizeof kt, "%s", E[b0]); snprintf(lt, sizeof lt, "%s", E[k]);
    } else if (kd == DK_LOOP) {   /* x 1/4 .. x4 */
        int e = (int)lroundf(u->gloop * 2);
        knob = 0.5f; live = 0.5f + e / 4.0f; lo = 0.5f - fabsf(amt) / 2; hi = 0.5f + fabsf(amt) / 2;
        static const char *X[] = { "x1/4", "x1/2", "x1", "x2", "x4" };
        snprintf(kt, sizeof kt, "x1"); snprintf(lt, sizeof lt, "%s", X[e + 2 < 0 ? 0 : e + 2 > 4 ? 4 : e + 2]);
    } else if (kd == DK_VAR) {   /* the seed +-16 */
        int sd = (int)lroundf(uv(u, "seed")), d = (int)lroundf(u->gvar * 16);
        knob = 0.5f; live = 0.5f + d / 32.0f; lo = 0.5f - fabsf(amt) / 2; hi = 0.5f + fabsf(amt) / 2;
        snprintf(kt, sizeof kt, "%d", sd); if (d) snprintf(lt, sizeof lt, "%d%+d", sd, d); else snprintf(lt, sizeof lt, "%d", sd);
    } else if (kd == DK_LEVEL) {
        knob = 1; live = clamp01(1 + u->glevel); lo = clamp01(1 - fabsf(amt)); hi = 1;
        snprintf(kt, sizeof kt, "100%%"); snprintf(lt, sizeof lt, "%d%%", (int)lroundf(live * 100));
    } else {
        char lk[16]; snprintf(lk, sizeof lk, "l%d_depth", o + 1);
        knob = uv(u, lk); live = u->ldepth[o]; lo = clamp01(knob - fabsf(amt)); hi = clamp01(knob + fabsf(amt));
        snprintf(kt, sizeof kt, "%d%%", (int)lroundf(knob * 100)); snprintf(lt, sizeof lt, "%d%%", (int)lroundf(live * 100));
    }
    char b[96], dn[40]; dst_name(u, dst, dn, sizeof dn);
    snprintf(b, sizeof b, "LFO %d  >  %s   (KNOB  >  NOW)", src, dn);
    g_text(c, FSM, r->x + 16, r->y + 26, b, C_DIM, G_LEFT, r->w - 32);
    snprintf(b, sizeof b, "%s  >  %s", kt, lt);
    g_text(c, g_text_w(FVL, b) > 230 ? FMD : FVL, r->x + 16, r->y + 66, b, C_TEXT, G_LEFT, 0);
    int bx = r->x + 250, bw = r->w - 270, by = r->y + 52;
    g_rrect(c, bx, by, bw, 12, RR(6), C_TRACK);
    g_rrect(c, bx + bw * lo, by, fmaxf(12, bw * (hi - lo)), 12, RR(6), g_alpha(col, 0.35f));
    g_fill(c, bx + (int)(bw * knob) - 1, by - 6, 2, 24, C_DIM);
    g_rrect(c, bx + bw * live - 3, by - 8, 6, 28, 3, C_MARK);
    (void)lfo_plot;
}

/* ---- the live buffer strip ---- */

/* steps n0 .. n1-1 as they play now: the loop's outline in slice order, coloured by the operator that acted, with the
 * protected steps, the beat lines and the playhead */
static void draw_wave(g_canvas_t *c, const mdr_ui_t *u, int x0, int w, int wy, int wh, int n0, int n1) {
    const float sw = (float)w / (n1 - n0);
    const int mid = wy + wh / 2;
    const double b0 = n0 * u->sb, beats = (n1 - n0) * u->sb, all = u->steps * u->sb;
    double inbuf = fmod(u->pos, all); if (inbuf < 0) inbuf += all;
    const int cur = (int)floor(inbuf / u->sb + 1e-9);
    g_fill(c, x0, wy, w, wh, TH->wave_bg);
    float spb = u->npeaks && u->nsrc ? (float)u->npeaks / u->nsrc : 0;   /* peak bins per slice */
    for (int n = n0; n < n1; n++) {
        const mdr_step_t *st = &u->plan[n];
        int a = x0 + (int)floorf((n - n0) * sw), z = x0 + (int)floorf((n + 1 - n0) * sw);
        int is_cur = u->running && n == cur;
        if (st->prot) g_fill(c, a, wy, z - a, wh, g_alpha(C_PROT, 0.18f));
        if (is_cur) g_fill(c, a, wy, z - a, wh, g_alpha(C_MARK, 0.12f));
        int hi_op = -1;
        for (int i = MP_NOPS - 1; i >= 0; i--) if ((st->ops >> i) & 1) { hi_op = i; break; }
        uint32_t col = hi_op >= 0 ? OPC[hi_op] : C_WAVE;
        if (u->held_slice >= 0 && is_cur) col = TH->held;
        float alpha = !u->running ? 0.75f : n < cur ? 0.9f : n == cur ? 1.0f : 0.5f;
        if (hi_op < 0) alpha *= 0.8f;
        uint32_t cc = g_alpha(col, alpha);
        int cnt = st->count < 1 ? 1 : st->count;
        for (int x = a; x < z; x++) {
            float f = (x - a + 0.5f) / (float)(z - a);
            int sub = (int)(f * cnt); float ff = f * cnt - sub;
            float g = powf(1 - st->decay, (float)sub) * st->gain;
            float pos = ff / cnt; if (st->rev) pos = 1 - pos;
            float lo = 0, hi = 0;
            if (spb > 0) {
                int bi = (int)((st->slice + pos) * spb); if (bi >= u->npeaks) bi = u->npeaks - 1; if (bi < 0) bi = 0;
                lo = u->pk_mn[bi] / u->pk_norm * g; hi = u->pk_mx[bi] / u->pk_norm * g;
            }
            int y0 = mid - (int)(hi * (wh / 2 - 4)), y1 = mid - (int)(lo * (wh / 2 - 4));
            g_fill(c, x, y0, 1, y1 - y0 + 1, cc);
        }
        /* marks on top of the step */
        if (hi_op >= 0) {
            if (cnt > 1) for (int j = 0; j < cnt; j++) g_fill(c, a + (int)((z - a) * (float)j / cnt), wy + 2, 2, 10, OPC[hi_op]);
            if (st->rev) g_tri(c, z - 2, wy + 2, z - 2, wy + 12, a + 2, wy + 7, OPC[hi_op]);
        }
        if (st->prot) g_fill(c, a, wy + wh - 4, z - a, 4, C_PROT);
    }
    for (int k = 1; k < beats; k++) {   /* beat and bar lines */
        int x = x0 + (int)(w * k / beats);
        g_fill(c, x, wy, 1, wh, k % 4 ? g_alpha(C_BG, 0.35f) : TH->grid_major);
    }
    if (u->running && inbuf >= b0 && inbuf < b0 + beats) {   /* playhead */
        float px = x0 + (float)(w * (inbuf - b0) / beats);
        g_rrect(c, px - 1.5f, wy - 4, 3, wh + 8, 1.5f, C_MARK);
    }
}

#define S_Y 420
static void draw_strip(g_canvas_t *c, const mdr_ui_t *u) {
    int S = u->steps; if (S < 1) return;
    const int x0 = X0, w = XW;
    const float sw = (float)w / S;
    const double buf_beats = S * u->sb;
    double inbuf = fmod(u->pos, buf_beats); if (inbuf < 0) inbuf += buf_beats;
    int bars = (int)lround(buf_beats / 4);
    char b[128];

    g_fill(c, 0, S_Y - 4, UI_W, UI_H - S_Y + 4, TH->strip_bg);
    /* header */
    int bar = (int)(inbuf / 4) + 1, beat = (int)fmod(inbuf, 4) + 1;
    snprintf(b, sizeof b, "%s \x81 BAR %d BEAT %d \x81 CYCLE %lld", u->running ? (u->playing ? "PLAYING" : "FREE RUN") : "STOPPED", bar, beat, (long long)u->cycle + 1);
    g_circle(c, x0 + 8, S_Y + 14, 6, u->running ? C_ACCENT : C_FAINT);
    g_text(c, FSM, x0 + 22, S_Y + 21, b, C_TEXT, G_LEFT, 0);
    snprintf(b, sizeof b, "%d STEPS OF %s \x81 %d SLICES", S, RESN[(int)lroundf(uv(u, "res")) & 7], u->nsrc);
    int lx = x0 + w;
    for (int i = MP_NOPS - 1; i >= 0; i--) {   /* operator legend, right aligned */
        int type = (int)lroundf(okey(u, i, "type"));
        char l[24]; snprintf(l, sizeof l, "%d %s", i + 1, OPN[type < 0 || type > 5 ? 0 : type]);
        int tw = g_text_w(FSM, l);
        lx -= tw;
        g_text(c, FSM, lx, S_Y + 21, l, type ? OPC[i] : C_FAINT, G_LEFT, 0);
        lx -= 22;
    }
    g_text(c, FSM, lx - 10, S_Y + 21, b, C_DIM, G_RIGHT, 0);

    /* zone lanes */
    int ly = S_Y + 32;
    for (int i = 0; i < MP_NOPS; i++) {
        int type = (int)lroundf(okey(u, i, "type"));
        for (int n = 0; n < S; n++) {
            if (!u->zone[i][n] || !type) continue;
            int acted = (u->plan[n].ops >> i) & 1;
            g_fill(c, x0 + (int)(n * sw), ly + i * 6, (int)ceilf(sw), 4, acted ? OPC[i] : g_alpha(OPC[i], 0.3f));
        }
    }

    /* waveform */
    const int wy = S_Y + 60, wh = 118;
    draw_wave(c, u, x0, w, wy, wh, 0, S);
    /* ruler */
    for (int bb = 0; bb < bars; bb++) {
        snprintf(b, sizeof b, "%d", bb + 1);
        int x = x0 + (int)(w * bb * 4 / buf_beats);
        g_text(c, FSM, x + 6, UI_H - 8, b, bb == (int)(inbuf / 4) && u->running ? C_TEXT : C_DIM, G_LEFT, 0);
    }
}

void mdr_ui_draw(g_canvas_t *c, const mdr_ui_t *u, int page) {
    cur_page = page;
    g_clear(c, C_BG);
    ui_card_t cards[48];
    int n = mdr_ui_cards(page, cards, 48);
    for (int i = 0; i < n; i++) {
        const ui_card_t *r = &cards[i];
        if (r->param >= 0) draw_card(c, u, r);
        else if (page == 3) draw_lfo_plot(c, u, r, i / 5);
        else if (r->param <= -100) draw_route_live(c, u, r, -r->param - 100);
    }
    draw_strip(c, u);
}

/* ---- the loop browser (a pop-up over the page; listing in mdr_browse.c, touch in mdr_overlay.c) ---- */

void mdr_ui_br_layout(br_layout_t *l) {
    l->px = 12; l->py = 10; l->pw = UI_W - 24; l->ph = UI_H - 20;
    l->hx = 28; l->hy = 22; l->hh = 56;                       /* header row: UP, path, CLOSE */
    l->up_w = 132; l->close_w = 150;
    l->lx = 28; l->ly = 94; l->lw = UI_W - 28 - 180; l->rows = BR_ROWS;   /* the list */
    l->bx = UI_W - 166; l->bw = 138;                          /* page up / down column */
}

int mdr_ui_br_hit(const br_t *b, int x, int y, int *idx) {
    br_layout_t L; mdr_ui_br_layout(&L);
    *idx = -1;
    if (x < L.px || x >= L.px + L.pw || y < L.py || y >= L.py + L.ph) return BR_HIT_OUTSIDE;
    if (y >= L.hy && y < L.hy + L.hh) {
        if (x >= L.hx && x < L.hx + L.up_w) return !br_at_top(b) ? BR_HIT_UP : BR_HIT_NONE;
        if (x >= UI_W - 28 - L.close_w && x < UI_W - 28) return BR_HIT_CLOSE;
        return BR_HIT_NONE;
    }
    int lh = L.rows * BR_ROW_H;
    if (x >= L.bx && x < L.bx + L.bw && y >= L.ly && y < L.ly + lh) return y < L.ly + lh / 2 ? BR_HIT_PGUP : BR_HIT_PGDN;
    if (x >= L.lx && x < L.lx + L.lw && y >= L.ly && y < L.ly + lh) {
        int i = (y - L.ly + b->scroll) / BR_ROW_H;
        if (i >= 0 && i < b->n) { *idx = i; return BR_HIT_ROW; }
    }
    return BR_HIT_NONE;
}

static void folder_glyph(g_canvas_t *c, int x, int y, uint32_t col) {
    g_rrect(c, x, y + 4, 14, 8, 3, col);
    g_rrect(c, x, y + 8, 32, 22, 4, col);
}
static void wave_glyph(g_canvas_t *c, int x, int y, uint32_t col) {
    static const int H[] = { 8, 18, 26, 14, 22, 10, 6 };
    for (int i = 0; i < 7; i++) g_rrect(c, x + i * 5, y + 15 - H[i] / 2, 3, H[i], 1.5f, col);
}
static void button(g_canvas_t *c, int x, int y, int w, int h, const char *t, int on) {
    g_rrect(c, x, y, w, h, RR(10), on ? C_CARD_HI : C_TRACK);
    g_text(c, FLB, x + w / 2, y + h / 2 + 9, t, on ? C_TEXT : C_FAINT, G_CENTER, w - 12);
}

void mdr_ui_draw_browser(g_canvas_t *c, const br_t *b, const char *playing) {
    br_layout_t L; mdr_ui_br_layout(&L);
    const int lh = L.rows * BR_ROW_H;
    /* the page underneath, dimmed */
    for (int y = 0; y < UI_H; y++) for (int x = 0; x < UI_W; x++) {
        uint32_t *p = &c->px[y * c->stride + x];
        *p = g_mix(*p, G_RGB(0x000000), 0.7f);
    }
    g_rrect(c, L.px, L.py, L.pw, L.ph, RR(18), C_CARD);
    /* rows (drawn first: the header and the bottom edge are drawn over any row that scrolls under them) */
    for (int i = b->scroll / BR_ROW_H; i < b->n; i++) {
        int y = L.ly + i * BR_ROW_H - b->scroll;
        if (y >= L.ly + lh) break;
        const br_entry_t *e = &b->e[i];
        int play = !e->dir && playing && !strcmp(e->path, playing);
        g_rrect(c, L.lx, y + 3, L.lw, BR_ROW_H - 6, RR(10), play ? g_alpha(C_ACCENT, 0.18f) : C_TRACK);
        if (play) g_rrect_stroke(c, L.lx, y + 3, L.lw, BR_ROW_H - 6, RR(10), 2, C_ACCENT);
        int gx = L.lx + 16, gy = y + 11;
        if (e->dir) folder_glyph(c, gx, gy, TH->folder);
        else wave_glyph(c, gx, gy, play ? C_ACCENT : C_WAVE);
        int tw = L.lw - 80 - (play ? 120 : 40);
        char nm[256]; snprintf(nm, sizeof nm, "%s", e->name);
        if (!e->dir) { char *dot = strrchr(nm, '.'); if (dot) *dot = 0; }
        g_text(c, FLB, L.lx + 64, y + BR_ROW_H / 2 + 9, nm, C_TEXT, G_LEFT, tw);
        if (play) g_text(c, FSM, L.lx + L.lw - 18, y + BR_ROW_H / 2 + 7, "PLAYING", C_ACCENT, G_RIGHT, 0);
        else if (e->dir) g_text(c, FLB, L.lx + L.lw - 22, y + BR_ROW_H / 2 + 9, ">", C_DIM, G_RIGHT, 0);
    }
    if (!b->n) g_text(c, FLB, L.lx + 24, L.ly + 48, "NO FOLDERS OR LOOPS HERE", C_FAINT, G_LEFT, 0);
    /* cover what scrolled out: above the list and below it */
    g_fill(c, L.lx, L.py + 18, L.lw, L.ly - L.py - 18, C_CARD);
    g_fill(c, L.lx, L.ly + lh, L.lw, L.py + L.ph - 18 - (L.ly + lh), C_CARD);
    /* header */
    button(c, L.hx, L.hy, L.up_w, L.hh, "< UP", !br_at_top(b));
    button(c, UI_W - 28 - L.close_w, L.hy, L.close_w, L.hh, "CLOSE", 1);
    char path[1200];
    snprintf(path, sizeof path, "%s", b->dir);
    int pw = UI_W - 28 - L.close_w - 24 - (L.hx + L.up_w + 24);
#ifdef _WIN32
    if (path[0] == '/' && path[1] && path[2] == ':') memmove(path, path + 1, strlen(path));   /* "/C:/..." inside MDR (desktop/win_compat.h) */
    else if (!strcmp(path, "/")) snprintf(path, sizeof path, "THIS PC");
#endif
    const char *pp = path;   /* too long: keep the end, it is the part that matters */
    while (g_text_w(FLB, pp) > pw && strchr(pp + 1, '/')) pp = strchr(pp + 1, '/');
    char shown[1210]; snprintf(shown, sizeof shown, "%s%s", pp == path ? "" : "...", pp);
    g_text(c, FLB, L.hx + L.up_w + 24, L.hy + L.hh / 2 + 9, shown, C_TEXT, G_LEFT, pw);
    /* page buttons, with where the list is */
    int canup = b->scroll > 0, candn = b->scroll < br_max_scroll(b, L.rows);
    int h2 = lh / 2 - 6, cx = L.bx + L.bw / 2;
    g_rrect(c, L.bx, L.ly, L.bw, h2, RR(12), canup ? C_CARD_HI : C_TRACK);
    g_tri(c, cx - 22, L.ly + h2 / 2 + 10, cx + 22, L.ly + h2 / 2 + 10, cx, L.ly + h2 / 2 - 14, canup ? C_MARK : C_FAINT);
    int dy = L.ly + lh - h2;
    g_rrect(c, L.bx, dy, L.bw, h2, RR(12), candn ? C_CARD_HI : C_TRACK);
    g_tri(c, cx - 22, dy + h2 / 2 - 10, cx + 22, dy + h2 / 2 - 10, cx, dy + h2 / 2 + 14, candn ? C_MARK : C_FAINT);
    if (b->n > L.rows) {
        char pos[48]; int first = b->scroll / BR_ROW_H + 1, last = first + L.rows - 1;
        snprintf(pos, sizeof pos, "%d-%d / %d%s", first, last > b->n ? b->n : last, b->n, b->truncated ? "+" : "");
        g_text(c, FSM, cx, L.ly + lh / 2 + 6, pos, C_DIM, G_CENTER, L.bw);
    }
}

/* ---- the PRESETS page (list and buttons above the strip; the confirm box and the keyboard over the whole page) ---- */

#define PP_LX X0
#define PP_LW 896
#define PP_LY 64
#define PP_RH 56
#define PP_BX (X0 + PP_LW + 12)
#define PP_BW (X0 + XW - PP_BX)
#define PP_BH 72
static void pp_btn_rect(int i, int *x, int *y, int *w, int *h) {   /* 0 LOAD, 1 SAVE, 2 RENAME, 3 DELETE, 4 previous, 5 next */
    *h = PP_BH;
    if (i < 4) { *x = PP_BX; *y = TOP + i * (PP_BH + GAP); *w = PP_BW; return; }
    int hw = (PP_BW - GAP) / 2;
    *x = PP_BX + (i - 4) * (hw + GAP); *y = TOP + 4 * (PP_BH + GAP); *w = i == 5 ? PP_BW - hw - GAP : hw;
}
static int in_rect(int px, int py, int x, int y, int w, int h) { return px >= x && px < x + w && py >= y && py < y + h; }
int mdr_ui_pp_in_list(int x, int y) { return in_rect(x, y, PP_LX, PP_LY, PP_LW, PP_ROWS * PP_RH); }
int mdr_ui_pp_drag(const pp_t *p, int scroll0, int dy) {
    int ms = p->list.n > PP_ROWS ? p->list.n - PP_ROWS : 0, s = scroll0 - (dy + (dy < 0 ? -PP_RH / 2 : PP_RH / 2)) / PP_RH;
    return s < 0 ? 0 : s > ms ? ms : s;
}
/* the confirm box */
#define CF_X 240
#define CF_Y 120
#define CF_W 800
#define CF_H 280
static void cf_btn_rect(int i, int *x, int *y, int *w, int *h) {   /* 0 CANCEL, 1 YES */
    *w = 300; *h = 80; *y = CF_Y + CF_H - 24 - 80; *x = i == 0 ? CF_X + 32 : CF_X + CF_W - 32 - 300;
}
/* the keyboard: 1-0 -, Q-P, A-L ., Z-M DEL, then CANCEL SPACE SAVE (the same layout as the SILO plugin's) */
#define KB_U 106
#define KB_G 8
#define KB_X0 16
#define KB_Y0 150
#define KB_RH 84
static void sv_btn_rect(int i, int *x, int *y, int *w, int *h) {   /* the SAVE box: 0 CANCEL, 1 SAVE NEW, 2 SAVE OVER */
    *w = 232; *h = 80; *y = CF_Y + CF_H - 24 - 80; *x = CF_X + 32 + i * (232 + 20);
}
int mdr_ui_pp_key(int k, int *x, int *y, int *w, int *h, int *code) {
    static const char *const rows[4] = { "1234567890-", "QWERTYUIOP", "ASDFGHJKL.", "ZXCVBNM" };
    static const int indent[4] = { 0, KB_U / 2, KB_U * 3 / 4, KB_U * 5 / 4 };
    if (k < 0) return 0;
    *h = KB_RH;
    for (int r = 0; r < 4; r++) {
        int n = (int)strlen(rows[r]);
        if (k < n) { *x = KB_X0 + indent[r] + k * (KB_U + KB_G); *y = KB_Y0 + r * (KB_RH + KB_G); *w = KB_U; *code = rows[r][k]; return 1; }
        k -= n;
    }
    int y3 = KB_Y0 + 3 * (KB_RH + KB_G);
    if (k == 0) { *x = KB_X0 + indent[3] + 7 * (KB_U + KB_G); *y = y3; *w = UI_W - KB_X0 - *x; *code = PP_KEY_DEL; return 1; }
    k -= 1;
    int y4 = y3 + KB_RH + KB_G;
    if (k < 3) {
        *y = y4; *h = UI_H - 6 - y4;
        if (k == 0) { *x = KB_X0; *w = 260; *code = PP_KEY_CANCEL; }
        else if (k == 1) { *x = KB_X0 + 268; *w = UI_W - 2 * KB_X0 - 2 * 268; *code = PP_KEY_SPACE; }
        else { *x = UI_W - KB_X0 - 260; *w = 260; *code = PP_KEY_OK; }
        return 1;
    }
    return 0;
}

int mdr_ui_pp_hit(const pp_t *p, int x, int y, int *arg) {
    *arg = -1;
    int bx, by, bw, bh;
    if (p->kb) {
        for (int k = 0; mdr_ui_pp_key(k, &bx, &by, &bw, &bh, arg); k++) if (in_rect(x, y, bx, by, bw, bh)) return PP_HIT_KEY;
        *arg = -1; return PP_HIT_NONE;
    }
    if (p->confirm == PP_CONFIRM_SAVE) {
        static const int S[3] = { PP_HIT_NO, PP_HIT_NEW, PP_HIT_OVER };
        for (int i = 0; i < 3; i++) { sv_btn_rect(i, &bx, &by, &bw, &bh); if (in_rect(x, y, bx, by, bw, bh)) return S[i]; }
        return in_rect(x, y, CF_X, CF_Y, CF_W, CF_H) ? PP_HIT_NONE : PP_HIT_NO;
    }
    if (p->confirm) {
        for (int i = 0; i < 2; i++) { cf_btn_rect(i, &bx, &by, &bw, &bh); if (in_rect(x, y, bx, by, bw, bh)) return i ? PP_HIT_YES : PP_HIT_NO; }
        return in_rect(x, y, CF_X, CF_Y, CF_W, CF_H) ? PP_HIT_NONE : PP_HIT_NO;   /* a tap outside the box cancels */
    }
    static const int H[6] = { PP_HIT_LOAD, PP_HIT_SAVE, PP_HIT_RENAME, PP_HIT_DELETE, PP_HIT_PREV, PP_HIT_NEXT };
    for (int i = 0; i < 6; i++) { pp_btn_rect(i, &bx, &by, &bw, &bh); if (in_rect(x, y, bx, by, bw, bh)) return H[i]; }
    if (in_rect(x, y, PP_LX, PP_LY, PP_LW, PP_ROWS * PP_RH)) {
        int i = p->scroll + (y - PP_LY) / PP_RH;
        if (i >= 0 && i < p->list.n) { *arg = i; return PP_HIT_ROW; }
    }
    return PP_HIT_NONE;
}

static void pp_button(g_canvas_t *c, int i, const char *t, int on, int accent) {
    int x, y, w, h; pp_btn_rect(i, &x, &y, &w, &h);
    g_rrect(c, x, y, w, h, RR(10), !on ? C_TRACK : accent ? C_ACCENT : C_CARD_HI);
    if (on && !accent && TH->border) g_rrect_stroke(c, x, y, w, h, RR(10), 1, TH->border);
    g_text(c, FLB, x + w / 2, y + h / 2 + 9, t, !on ? C_FAINT : accent ? TH->on_accent : C_TEXT, G_CENTER, w - 16);
}
static void dim_all(g_canvas_t *c, float k) {
    for (int y = 0; y < UI_H; y++) for (int x = 0; x < UI_W; x++) { uint32_t *q = &c->px[y * c->stride + x]; *q = g_mix(*q, G_RGB(0x000000), k); }
}
static void draw_keyboard(g_canvas_t *c, const pp_t *p) {
    g_fill(c, 0, 0, UI_W, UI_H, C_BG);   /* the keyboard has the whole page */
    g_text(c, FLB, KB_X0, 40, p->kb == PP_KB_RENAME ? "RENAME PRESET" : "SAVE NEW PRESET", C_ACCENT, G_LEFT, 0);
    char info[64]; snprintf(info, sizeof info, "%d / %d", (int)strlen(p->kb_text), PR_NAME_MAX);
    g_text(c, FSM, UI_W - KB_X0, 40, info, C_DIM, G_RIGHT, 0);
    g_rrect(c, KB_X0, 56, UI_W - 2 * KB_X0, 84, RR(10), C_CARD);
    g_rrect_stroke(c, KB_X0, 56, UI_W - 2 * KB_X0, 84, RR(10), 2, C_ACCENT);
    char shown[PR_NAME_MAX + 2]; snprintf(shown, sizeof shown, "%s_", p->kb_text);
    g_text(c, FVL, KB_X0 + 20, 56 + 60, shown, TH->value, G_LEFT, UI_W - 2 * KB_X0 - 40);
    int x, y, w, h, code;
    for (int k = 0; mdr_ui_pp_key(k, &x, &y, &w, &h, &code); k++) {
        int hot = k == p->kb_hot, ok = code == PP_KEY_OK;
        g_rrect(c, x, y, w, h, RR(10), hot ? C_ACCENT : ok ? C_ACCENT : C_CARD);
        if (TH->border && !hot && !ok) g_rrect_stroke(c, x, y, w, h, RR(10), 1, TH->border);
        char t[8]; const char *s = t;
        if (code >= 32) { t[0] = (char)code; t[1] = 0; }
        else s = code == PP_KEY_DEL ? "DEL" : code == PP_KEY_SPACE ? "SPACE" : code == PP_KEY_CANCEL ? "CANCEL" : "SAVE";
        g_text(c, code >= 32 ? FVL : FLB, x + w / 2, y + h / 2 + (code >= 32 ? 14 : 9), s, hot || ok ? TH->on_accent : C_TEXT, G_CENTER, w - 8);
    }
}
static void draw_confirm(g_canvas_t *c, const pp_t *p) {
    dim_all(c, 0.7f);
    g_rrect(c, CF_X, CF_Y, CF_W, CF_H, RR(18), C_CARD);
    g_rrect_stroke(c, CF_X, CF_Y, CF_W, CF_H, RR(18), 2, C_ACCENT);
    char a[96];
    if (p->confirm == PP_CONFIRM_SAVE) {
        static const char *const T[3] = { "CANCEL", "SAVE NEW", "SAVE OVER" };
        g_text(c, FVL, CF_X + 32, CF_Y + 70, "SAVE PRESET", TH->value, G_LEFT, CF_W - 64);
        snprintf(a, sizeof a, "OVER %s, OR AS A NEW PRESET?", p->target);
        g_text(c, FLB, CF_X + 32, CF_Y + 118, a, C_TEXT, G_LEFT, CF_W - 64);
        for (int i = 0; i < 3; i++) {
            int x, y, w, h; sv_btn_rect(i, &x, &y, &w, &h);
            g_rrect(c, x, y, w, h, RR(10), i ? C_ACCENT : C_CARD_HI);
            g_text(c, FLB, x + w / 2, y + h / 2 + 9, T[i], i ? TH->on_accent : C_TEXT, G_CENTER, w - 16);
        }
        return;
    }
    if (p->confirm == PP_CONFIRM_DELETE) snprintf(a, sizeof a, "DELETE %s?", p->target);
    else snprintf(a, sizeof a, "REPLACE %s?", p->target);
    g_text(c, FVL, CF_X + 32, CF_Y + 70, a, TH->value, G_LEFT, CF_W - 64);
    g_text(c, FSM, CF_X + 32, CF_Y + 110, p->confirm == PP_CONFIRM_DELETE ? "THE PRESET FILE IS REMOVED" : "IT IS SAVED OVER WITH THE SOUND NOW", C_DIM, G_LEFT, CF_W - 64);
    int x, y, w, h;
    cf_btn_rect(0, &x, &y, &w, &h); g_rrect(c, x, y, w, h, RR(10), C_CARD_HI);
    g_text(c, FLB, x + w / 2, y + h / 2 + 9, "CANCEL", C_TEXT, G_CENTER, w - 16);
    cf_btn_rect(1, &x, &y, &w, &h); g_rrect(c, x, y, w, h, RR(10), C_ACCENT);
    g_text(c, FLB, x + w / 2, y + h / 2 + 9, p->confirm == PP_CONFIRM_DELETE ? "DELETE" : "REPLACE", TH->on_accent, G_CENTER, w - 16);
}

void mdr_ui_draw_presets(g_canvas_t *c, const pp_t *p) {
    char b[160];
    int nu = 0; for (int i = 0; i < p->list.n; i++) nu += !p->list.e[i].factory;
    snprintf(b, sizeof b, "PRESETS \x81 %d FACTORY \x81 %d YOURS", p->list.n - nu, nu);
    g_text(c, FLB, PP_LX + 4, TOP + 34, b, C_DIM, G_LEFT, 0);
    char now[64]; snprintf(now, sizeof now, "LOADED %s", p->loaded);
    if (p->msg[0] || p->loaded[0]) g_text(c, FSM, PP_LX + PP_LW, TOP + 32, p->msg[0] ? p->msg : now, p->msg[0] && p->msg_bad ? C_PROT : C_ACCENT, G_RIGHT, PP_LW - g_text_w(FLB, b) - 24);
    for (int r = 0; r < PP_ROWS; r++) {
        int i = p->scroll + r, y = PP_LY + r * PP_RH;
        if (i >= p->list.n) break;
        const pr_entry_t *e = &p->list.e[i];
        int sel = i == p->sel, ld = p->loaded[0] && !strcmp(e->name, p->loaded);
        g_rrect(c, PP_LX, y + 3, PP_LW, PP_RH - 6, RR(10), sel ? C_CARD_HI : C_CARD);
        if (sel) g_rrect_stroke(c, PP_LX, y + 3, PP_LW, PP_RH - 6, RR(10), TH->sel_w, C_ACCENT);
        g_text(c, FSM, PP_LX + 16, y + PP_RH / 2 + 7, e->factory ? "F" : "U", e->factory ? C_DIM : C_ACCENT, G_LEFT, 0);
        g_text(c, FLB, PP_LX + 52, y + PP_RH / 2 + 9, e->name, sel ? (TH->inv ? C_ACCENT : C_TEXT) : C_TEXT, G_LEFT, PP_LW - 220);
        if (ld) g_text(c, FSM, PP_LX + PP_LW - 18, y + PP_RH / 2 + 7, "LOADED", C_ACCENT, G_RIGHT, 0);
    }
    if (!p->list.n) {
        g_text(c, FLB, PP_LX + 16, PP_LY + 44, "NO PRESETS YET", C_FAINT, G_LEFT, 0);
        g_text(c, FSM, PP_LX + 16, PP_LY + 84, "SAVE STORES THE SOUND AS IT IS NOW", C_FAINT, G_LEFT, 0);
    }
    int user_sel = p->sel >= 0 && p->sel < p->list.n && !p->list.e[p->sel].factory;
    pp_button(c, 0, "LOAD", p->sel >= 0 && p->sel < p->list.n, 1);
    pp_button(c, 1, "SAVE", 1, 0);
    pp_button(c, 2, "RENAME", user_sel, 0);
    pp_button(c, 3, "DELETE", user_sel, 0);
    int canup = p->list.n && p->sel != 0, candn = p->list.n && p->sel < p->list.n - 1;
    for (int i = 4; i < 6; i++) {
        int x, y, w, h, on = i == 4 ? canup : candn; pp_btn_rect(i, &x, &y, &w, &h);
        g_rrect(c, x, y, w, h, RR(10), on ? C_CARD_HI : C_TRACK);
        int cx = x + w / 2, cy = y + h / 2;
        if (i == 4) g_tri(c, cx - 20, cy + 10, cx + 20, cy + 10, cx, cy - 12, on ? C_MARK : C_FAINT);
        else g_tri(c, cx - 20, cy - 10, cx + 20, cy - 10, cx, cy + 12, on ? C_MARK : C_FAINT);
    }
    if (p->confirm) draw_confirm(c, p);
    if (p->kb) draw_keyboard(c, p);
}

/* ---- the small screen: a 320 x 218 page in a host on the MPC Sample (sample_screen.h, src/mdr_vst2_entry.c) ---- */

/* three parameters a group, the three the pots K1-K3 turn */
static const struct { const char *title; const char *k[3]; } SM[SM_GROUPS] = {
    { "LOOP", { "src_bars", "res", "level" } }, { "SLICES", { "slicing", "buf", "xfade" } },
    { "PATTERN", { "prot", "seed", "aud" } }, { "PADS", { "pads" } },
#define SM_OP(n) { "OP " #n, { "o" #n "_type", "o" #n "_prob", "o" #n "_amt" } }, { "OP " #n " ZONE", { "o" #n "_zs", "o" #n "_zl", "o" #n "_ze" } }, \
                 { "OP " #n " SHAPE", { "o" #n "_shp" } }
    SM_OP(1), SM_OP(2), SM_OP(3), SM_OP(4),
#define SM_LFO(n) { "LFO " #n, { "l" #n "_wave", "l" #n "_bars", "l" #n "_depth" } }, { "LFO " #n " START", { "l" #n "_phase" } }
    SM_LFO(1), SM_LFO(2), SM_LFO(3), SM_LFO(4),
#define SM_RT(n) { "ROUTE " #n, { "r" #n "_src", "r" #n "_dst", "r" #n "_amt" } }
    SM_RT(1), SM_RT(2), SM_RT(3), SM_RT(4), SM_RT(5), SM_RT(6), SM_RT(7), SM_RT(8),
    { "PRESETS", { 0 } },
};
static const uint8_t SM_SEC[] = { 0, 4, 7, 10, 13, 16, 18, 20, 22, 24, SM_PRESETS, SM_GROUPS };   /* each section's first group */
#define SM_NSEC ((int)sizeof SM_SEC - 1)

int mdr_ui_small_param(int group, int k) {
    if (group < 0 || group >= SM_GROUPS || k < 0 || k > 2 || !SM[group].k[k]) return -1;
    return pidx(SM[group].k[k]);
}
static int sm_sec(int g) { int s = 0; while (s + 1 < SM_NSEC && SM_SEC[s + 1] <= g) s++; return s; }
int mdr_ui_small_section(int group, int dir) {
    int s = sm_sec(group) + (dir > 0 ? 1 : -1);
    return SM_SEC[s < 0 ? SM_NSEC - 1 : s >= SM_NSEC ? 0 : s];
}
int mdr_ui_small_rows(int h) { return (h - 18 - 18) / SM_ROW_H; }

static void sm_card(g_canvas_t *c, const mdr_ui_t *u, const sm_view_t *v, int k, int x, int y, int w, int h) {
    int p = mdr_ui_small_param(v->group, k);
    if (p < 0) { g_rrect_stroke(c, x, y, w, h, 0, 1, TH->border); return; }
    card_text_t t; card_text(u, p, &t);
    int sel = p == v->sel;
    g_fill(c, x, y, w, h, sel ? C_CARD_HI : C_CARD);
    g_rrect_stroke(c, x, y, w, h, 0, 1, sel ? C_ACCENT : TH->border);
    g_text(c, &F_TINY, x + 5, y + 13, t.label, sel ? C_ACCENT : t.lcol, G_LEFT, w - 10);
    const mdr_font_t *f = g_text_w(FSM, t.value) <= w - 8 ? FSM : &F_TINY;
    g_text(c, f, x + 5, y + 33, t.value, t.dim ? C_DIM : TH->value, G_LEFT, w - 8);
    /* the value on a bar, and where the pot sits while it has not picked the value up */
    const mp_param_t *m = &MP[p];
    float hi = m->nopts > 1 ? m->nopts - 1 : m->max, lo = m->nopts > 1 ? 0 : m->min, n = clamp01((u->val[p] - lo) / (hi - lo));
    int bx = x + 5, bw = w - 10, by = y + h - 7;
    g_fill(c, bx, by, bw, 3, C_TRACK);
    g_fill(c, bx, by, (int)(bw * n + 0.5f), 3, t.dim ? C_FAINT : sel ? C_ACCENT : C_WAVE);
    if (v->pots[k] >= 0 && !v->live[k]) g_fill(c, bx + (int)((bw - 2) * v->pots[k] / 127.0f), by - 2, 2, 7, TH->op[3]);
}

void mdr_ui_draw_small(g_canvas_t *c, const mdr_ui_t *u, const sm_view_t *v) {
    const int W = c->w, H = c->h, S = u->steps;
    char b[128];
    g_clear(c, C_BG);
    /* top line: the loop, and where it is */
    double all = S * u->sb, inbuf = all > 0 ? fmod(u->pos, all) : 0; if (inbuf < 0) inbuf += all;
    snprintf(b, sizeof b, "%d.%d", (int)(inbuf / 4) + 1, (int)fmod(inbuf, 4) + 1);
    g_text(c, &F_TINY, W - 4, 12, b, u->running ? C_TEXT : C_DIM, G_RIGHT, 0);
    g_fill(c, W - 48, 5, 6, 6, u->running ? C_ACCENT : C_FAINT);
    g_text(c, &F_TINY, 4, 12, u->file, TH->value, G_LEFT, W - 60);

    const int cardh = 48, infoh = 16, cy = H - cardh - 2, iy = cy - infoh;
    int wy = 18 + 4 * 4 + 1, wh = iy - 2 - wy;
    int sec = sm_sec(v->group), lfo = -1;
    if (sec >= 5 && sec <= 8) lfo = sec - 5;
    else if (sec == 9) { char k[16]; snprintf(k, sizeof k, "r%d_src", v->group - SM_SEC[9] + 1); lfo = ui_(u, k) - 1; }
    int plot = lfo >= 0 && wh >= 60 ? wh * 2 / 5 : 0;

    if (S > 0 && wh >= 24) {   /* a strip has no room for it */
        /* up to 4 bars in view, the ones playing */
        int n0 = 0, n1 = S, vs = (int)lround(16 / u->sb);
        if (vs > 0 && S > vs) { n0 = (int)(inbuf / 16) * vs; if (n0 >= S) n0 = 0; n1 = n0 + vs > S ? S : n0 + vs; }
        const float sw = (float)W / (n1 - n0);
        for (int i = 0; i < MP_NOPS; i++) {   /* each operator's lane: its zone, bright where it acted */
            if (!(int)lroundf(okey(u, i, "type"))) continue;
            float on = sec >= 1 && sec <= 4 && sec - 1 != i ? 0.45f : 1;   /* the operator in hand stands out */
            for (int n = n0; n < n1; n++) {
                if (!u->zone[i][n]) continue;
                int a = (int)((n - n0) * sw), z = (int)((n + 1 - n0) * sw);
                g_fill(c, a, 18 + i * 4, z - a > 2 ? z - a - 1 : 1, 3, g_alpha(OPC[i], on * ((u->plan[n].ops >> i) & 1 ? 1.0f : 0.3f)));
            }
        }
        draw_wave(c, u, 0, W, wy, wh - (plot ? plot + 4 : 0), n0, n1);
        if (n1 - n0 < S) {   /* which bars these are */
            snprintf(b, sizeof b, "BARS %d-%d / %d", (int)lround(n0 * u->sb / 4) + 1, (int)lround(n1 * u->sb / 4), (int)lround(all / 4));
            g_text(c, &F_TINY, W - 4, wy + 12, b, C_DIM, G_RIGHT, 0);
        }
    }
    if (plot) lfo_plot(c, u, lfo, 0, wy + wh - plot, W, plot, OPC[lfo], 0);

    /* the group in hand, and where it is among them */
    uint32_t col = sec >= 1 && sec <= 4 ? OPC[sec - 1] : lfo >= 0 && sec < 9 ? OPC[lfo] : C_ACCENT;
    int tw = g_text(c, &F_TINY, 4, iy + 12, SM[v->group].title, col, G_LEFT, 0);
    if (v->msg && *v->msg) g_text(c, &F_TINY, W - 4, iy + 12, v->msg, TH->op[3], G_RIGHT, W - tw - 20);
    else {
        g_text(c, &F_TINY, W - 4, iy + 12, v->group == SM_PRESETS ? "PUSH: LOAD / SAVE" : "PUSH: LOOPS", C_DIM, G_RIGHT, 0);
        for (int g = SM_SEC[sec], x = tw + 12; g < SM_SEC[sec + 1]; g++, x += 7) g_fill(c, x, iy + 6, 4, 4, g == v->group ? col : C_FAINT);
    }
    if (v->group == SM_PRESETS) {   /* one wide card: what is loaded */
        int on = v->preset && *v->preset;
        g_fill(c, 2, cy, W - 4, cardh, C_CARD); g_rrect_stroke(c, 2, cy, W - 4, cardh, 0, 1, TH->border);
        g_text(c, &F_TINY, 7, cy + 13, "LOADED", C_DIM, G_LEFT, 0);
        g_text(c, FSM, 7, cy + 35, on ? v->preset : "NO PRESET", on ? TH->value : C_DIM, G_LEFT, W - 16);
        return;
    }
    for (int k = 0, w = (W - 8) / 3; k < 3; k++) sm_card(c, u, v, k, 2 + k * (w + 2), cy, w, cardh);
}

void mdr_ui_draw_small_presets(g_canvas_t *c, const pp_t *p, int sel, int top, const char *const *menu, int n, int msel) {
    const int W = c->w, H = c->h, rows = mdr_ui_small_rows(H);
    g_clear(c, C_BG);
    int x = 4 + g_text(c, &F_TINY, 4, 12, "PRESETS", C_ACCENT, G_LEFT, 0);
    if (p->msg[0]) g_text(c, &F_TINY, W - 4, 12, p->msg, p->msg_bad ? C_PROT : C_ACCENT, G_RIGHT, W - x - 16);
    for (int r = 0; r < rows && top + r < p->list.n; r++) {
        const pr_entry_t *e = &p->list.e[top + r];
        int y = 18 + r * SM_ROW_H, on = top + r == sel, now = p->loaded[0] && !strcmp(e->name, p->loaded);
        if (on) g_fill(c, 0, y, W - 6, SM_ROW_H, C_ACCENT);
        uint32_t t = on ? TH->on_accent : now ? TH->value : C_TEXT;
        if (now) g_tri(c, 4, y + 4, 4, y + 14, 11, y + 9, t);
        g_text(c, &F_TINY, 18, y + 13, e->name, t, G_LEFT, W - 90);
        if (e->factory) g_text(c, &F_TINY, W - 12, y + 13, "FACTORY", on ? t : C_DIM, G_RIGHT, 0);
    }
    if (p->list.n > rows) {
        int hh = rows * SM_ROW_H, bh = hh * rows / p->list.n; if (bh < 8) bh = 8;
        g_fill(c, W - 3, 18, 3, hh, C_TRACK);
        g_fill(c, W - 3, 18 + (hh - bh) * top / (p->list.n - rows), 3, bh, C_DIM);
    }
    if (n > 0) {
        int h = 24 + n * SM_ROW_H + 6, y0 = (H - h) / 2;
        g_fill(c, 10, y0, W - 20, h, C_CARD); g_rrect_stroke(c, 10, y0, W - 20, h, 0, 1, C_ACCENT);
        g_text(c, &F_TINY, 18, y0 + 16, "SAVE PRESET", C_ACCENT, G_LEFT, 0);
        for (int i = 0; i < n; i++) {
            int y = y0 + 24 + i * SM_ROW_H;
            if (i == msel) g_fill(c, 12, y, W - 24, SM_ROW_H, C_ACCENT);
            g_text(c, &F_TINY, 18, y + 13, menu[i], i == msel ? TH->on_accent : C_TEXT, G_LEFT, W - 36);
        }
    }
    g_text(c, &F_TINY, 4, H - 4, n > 0 ? "PUSH: CHOOSE   +: CANCEL" : "PUSH: LOAD   -: SAVE   +: CLOSE", C_DIM, G_LEFT, W - 8);
}
void mdr_ui_draw_small_browser(g_canvas_t *c, const br_t *b, int sel, int top, const char *playing) {
    const int W = c->w, H = c->h, rows = mdr_ui_small_rows(H);
    g_clear(c, C_BG);
    const char *d = b->dir; int cut = 0;   /* the path's end matters most */
    while (g_text_w(&F_TINY, d) > W - 24 && *d) { d++; cut = 1; }
    if (cut) { const char *s = strchr(d, '/'); if (s) d = s; }
    int x = 4; if (cut) x += g_text(c, &F_TINY, x, 12, "..", C_DIM, G_LEFT, 0);
    g_text(c, &F_TINY, x, 12, d, C_DIM, G_LEFT, 0);
    if (!b->n) g_text(c, FSM, W / 2, H / 2, "NO LOOPS HERE", C_DIM, G_CENTER, 0);
    for (int r = 0; r < rows && top + r < b->n; r++) {
        const br_entry_t *e = &b->e[top + r];
        int y = 18 + r * SM_ROW_H, on = top + r == sel, now = playing && !strcmp(e->path, playing);
        if (on) g_fill(c, 0, y, W - 6, SM_ROW_H, C_ACCENT);
        uint32_t t = on ? TH->on_accent : e->dir ? TH->folder : now ? TH->value : C_TEXT;
        if (now) g_tri(c, 4, y + 4, 4, y + 14, 11, y + 9, t);
        else if (e->dir) { g_fill(c, 4, y + 5, 4, 2, t); g_fill(c, 4, y + 7, 9, 7, t); }
        g_text(c, &F_TINY, 18, y + 13, e->name, t, G_LEFT, W - 30);
    }
    if (b->n > rows) {   /* where the list is */
        int hh = rows * SM_ROW_H, bh = hh * rows / b->n; if (bh < 8) bh = 8;
        g_fill(c, W - 3, 18, 3, hh, C_TRACK);
        g_fill(c, W - 3, 18 + (hh - bh) * top / (b->n - rows), 3, bh, C_DIM);
    }
    g_text(c, &F_TINY, 4, H - 4, "PUSH: LOAD   -: FOLDER UP   +: CLOSE", C_DIM, G_LEFT, W - 8);
}
