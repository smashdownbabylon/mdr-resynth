/* The desktop window's page logic (desktop/mdr_page.c) on the real plugin adapter, without a window: clicks, drags, wheel,
 * menus, presets with a typed name, the loop browser and a dropped file. Run by tests/run_desktop.sh with MDR_HOME = an
 * empty folder.   test_desktop_page <bundle Resources> */
#include "engine.h"
#include "../desktop/mdr_page.h"
#include "../src/mdr_ui.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int bad, n_ok;
#define OK(c, ...) do { if (c) n_ok++; else { bad++; printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)
static const mpc_engine_t *E; static void *I; static page_t *P;
static int nb, nv, ne, percent, lastp; static double lastn;
static double ppq;
static void run(int blocks) { int16_t o[256]; for (int i = 0; i < blocks; i++) { E->song_pos(I, ppq, 128, 1, 128); E->render(I, o, 128); ppq += 128 / 60.0 / 44100 * 128; } }
static int idx(const char *k) { for (int i = 0; i < MP_N; i++) if (!strcmp(MP[i].key, k)) return i; return -1; }
/* the host: gives each edit back to the engine, as process() does */
static void edit(void *c, int p, double n, int phase) {
    (void)c; lastp = p;
    if (phase == PG_BEGIN) nb++; else if (phase == PG_END) ne++;
    else { nv++; lastn = n; char b[32]; snprintf(b, sizeof b, "%.9g", MP[p].nopts > 1 ? n * (MP[p].nopts - 1) : MP[p].min + n * (MP[p].max - MP[p].min)); E->set_param(I, MP[p].key, b); }
}
static void size(void *c, int pc) { (void)c; percent = pc; }
static double val(const char *k) { char b[64] = ""; E->get_param(I, k, b, sizeof b); return atof(b); }
static void str(const char *k, char *b, int n) { b[0] = 0; E->get_param(I, k, b, n); }
static int at(const char *k, int *x, int *y) {
    ui_card_t c[48]; int n = mdr_ui_cards(pg_tab(P), c, 48);
    for (int i = 0; i < n; i++) if (c[i].param == idx(k)) { *x = c[i].x + c[i].w / 2; *y = c[i].y + c[i].h / 2 + PG_TAB_H; return 1; }
    printf("no card %s\n", k); bad++; return 0;
}
static void draw(void) { run(4); pg_render(P, NULL); }
static void click(int x, int y, int n) { nb = nv = ne = 0; pg_down(P, x, y, n, 0); pg_up(P, x, y); draw(); }
static void tab(int t) { click(8 + t * 166 + 20, 20, 1); OK(pg_tab(P) == t, "tab %d", t); }
static int pp_find(int want, int argw, int *x, int *y) {   /* a page point that hits `want` (no box open) */
    pp_t pp; memset(&pp, 0, sizeof pp); pp.list.n = 6; pp.sel = -1;
    for (int yy = 0; yy < UI_H; yy += 6) for (int xx = 0; xx < UI_W; xx += 6) { int a = -1; if (mdr_ui_pp_hit(&pp, xx, yy, &a) == want && (argw < 0 || a == argw)) { *x = xx; *y = yy + PG_TAB_H; return 1; } }
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2 || !getenv("MDR_HOME")) return 2;
    char loops[1024]; snprintf(loops, sizeof loops, "%s/Loops", argv[1]);
    E = mpc_engine(); I = E->create(loops);
    pg_host_t h = { NULL, edit, size };
    P = pg_create(I, &h); if (!I || !P) return 1;
    int x, y; char s[1024], s2[1024];
    char lp[1024]; snprintf(lp, sizeof lp, "%s/Loops", getenv("MDR_HOME")); OK(!access(lp, W_OK), "Loops folder made");
    str("src_name", s, sizeof s); OK(strstr(s, "MDR Test Beat"), "built-in loop: %s", s);
    draw();

    at("level", &x, &y);   /* a whole-number drag: down lowers, one gesture */
    nb = nv = ne = 0; double v0 = val("level");
    pg_down(P, x, y, 1, 0); for (int i = 1; i <= 60; i++) pg_drag(P, x, y + i, 0); pg_up(P, x, y + 60); draw();
    OK(val("level") < v0 - 5 && nb == 1 && ne == 1 && nv > 3, "level drag %g -> %g, %d/%d/%d", v0, val("level"), nb, nv, ne);
    click(x, y, 2); OK(val("level") == -2, "double click resets: %g", val("level"));
    pg_wheel(P, x, y, 1, 0); draw(); OK(val("level") == -1, "wheel: %g", val("level"));
    for (int i = 0; i < 5; i++) pg_wheel(P, x, y, 1, 0); draw(); OK(val("level") == 0, "wheel stops at the top: %g", val("level"));
    at("slicing", &x, &y); click(x, y, 1); OK(val("slicing") == 1 && nb == 1 && nv == 1 && ne == 1, "two options: a click flips");
    at("prot", &x, &y); click(x, y, 1); int mx, my; OK(pg_menu_item(P, 11, &mx, &my) && !pg_menu_item(P, 12, &mx, &my) && nv == 0, "more options: a menu of 12");
    pg_menu_item(P, 3, &mx, &my); pg_move(P, mx, my); draw(); pg_wheel(P, mx, my, 1, 0); OK(nv == 0, "the wheel is off under a menu");
    click(mx, my, 1); OK(val("prot") == 3 && nb == 1 && nv == 1 && ne == 1 && !pg_menu_item(P, 0, &mx, &my), "menu row 4 gives %g", val("prot"));
    click(x, y, 1); click(4, PG_H - 4, 1); OK(!pg_menu_item(P, 0, &mx, &my) && val("prot") == 3 && nv == 0, "a click elsewhere closes it");
    for (int t = 0; t < 6; t++) {   /* every card's menu: all rows inside the window, and each row is hit where it is drawn */
        ui_card_t c[48]; int n = mdr_ui_cards(t, c, 48); click(8 + t * 166 + 20, 20, 1);
        for (int i = 0; i < n; i++) {
            int q = c[i].param; if (q < 0 || MP[q].nopts < 3 || !strcmp(MP[q].key, "src")) continue;
            for (int r = 0; r < MP[q].nopts; r += MP[q].nopts - 1) {
                click(c[i].x + c[i].w / 2, c[i].y + c[i].h / 2 + PG_TAB_H, 1);
                if (!pg_menu_item(P, r, &mx, &my)) { OK(0, "%s: no menu", MP[q].key); break; }
                OK(mx > 0 && mx < PG_W && my > 0 && my < PG_H, "%s row %d is off the window", MP[q].key, r);
                click(mx, my, 1); OK((int)val(MP[q].key) == r, "%s row %d gives %g", MP[q].key, r, val(MP[q].key));
            }
        }
    }
    tab(0); pg_pick(P, idx("prot"), 1); draw();
    int now, n = pg_options(P, idx("prot"), &now); OK(n == 12 && now == 1, "prot options %d now %d", n, now);
    pg_pick(P, idx("prot"), 5); draw(); OK(val("prot") == 5, "picked %g", val("prot"));
    pg_option_name(P, idx("buf"), 0, s, sizeof s); pg_option_name(P, idx("buf"), 3, s2, sizeof s2); OK(!strcmp(s, "SAME AS LOOP") && !strcmp(s2, "4 BARS"), "buf names %s %s", s, s2);
    pg_option_name(P, idx("src_bars"), 1, s, sizeof s); pg_option_name(P, idx("src_bars"), 5, s2, sizeof s2); OK(!strcmp(s, "1 BAR") && !strcmp(s2, "16 BARS"), "bars names %s %s", s, s2);
    for (int p = 0; p < MP_N; p++) for (int i = 0; i < pg_options(P, p, NULL); i++) { pg_option_name(P, p, i, s, sizeof s); OK(*s, "%s option %d has no name", MP[p].key, i); pg_pick(P, p, i); draw(); if (MP[p].nopts > 1) OK((int)val(MP[p].key) == i, "%s pick %d gives %g", MP[p].key, i, val(MP[p].key)); }
    at("restore", &x, &y); click(x, y, 1); OK(nv == 1 && lastp == idx("restore") && lastn == 1, "restore");
    click(PG_W - 40, 20, 1); OK(pg_menu_item(P, 5, &mx, &my), "size menu"); click(mx, my, 1); OK(percent == 200, "size %d", percent);
    tab(1); at("o1_prob", &x, &y); v0 = val("o1_prob");
    pg_down(P, x, y, 1, 0); for (int i = 1; i <= 40; i++) pg_drag(P, x, y - i, PG_FINE); pg_up(P, x, y); draw(); double fine = val("o1_prob") - v0;
    pg_down(P, x, y, 1, 0); for (int i = 1; i <= 40; i++) pg_drag(P, x, y - i, 0); pg_up(P, x, y); draw();
    OK(fine > 0 && val("o1_prob") - v0 - fine > 3 * fine, "shift is finer: %g then %g", fine, val("o1_prob") - v0 - fine);
    for (int t = 2; t < 6; t++) tab(t);

    /* presets: save a new one with a typed name, change the sound, load it back with a double click */
    tab(0); at("seed", &x, &y); pg_pick(P, idx("res"), 2); E->set_param(I, "seed", "77"); draw();
    tab(6); OK(pp_find(PP_HIT_SAVE, -1, &x, &y), "SAVE button"); click(x, y, 1);
    OK(pg_wants_keys(P), "keyboard open"); for (int i = 0; i < 30; i++) pg_key(P, PG_KEY_DEL);
    for (const char *c = "my beat 1"; *c; c++) pg_key(P, *c); draw(); pg_key(P, PG_KEY_OK); draw();
    OK(!pg_wants_keys(P), "keyboard closed");
    char f[1100]; snprintf(f, sizeof f, "%s/Presets/MY BEAT 1.mdr", getenv("MDR_HOME")); OK(!access(f, R_OK), "preset file %s", f);
    E->set_param(I, "seed", "5"); E->set_param(I, "res", "0"); draw();
    OK(pp_find(PP_HIT_ROW, 2, &x, &y), "row 3"); click(x, y, 1); OK(val("seed") == 5, "a click only selects");
    click(x, y, 2); OK(val("seed") == 77 && val("res") == 2, "double click loads: seed %g res %g", val("seed"), val("res"));
    str("state", s, sizeof s); static char st[8192]; E->get_param(I, "state", st, sizeof st); OK(strstr(st, "preset=MY BEAT 1"), "name kept with the project");
    OK(pp_find(PP_HIT_DELETE, -1, &x, &y), "DELETE"); click(x, y, 1); OK(pg_wants_keys(P), "asks first"); pg_key(P, PG_KEY_ESC); OK(!pg_wants_keys(P) && !access(f, R_OK), "ESC keeps it");

    /* the browser, and a dropped file */
    snprintf(s, sizeof s, "%s/Loops/dropped 90 bpm.wav", getenv("MDR_HOME")); snprintf(s2, sizeof s2, "%s/Loops/MDR Test Beat 120 bpm.wav", argv[1]);
    { FILE *a = fopen(s2, "rb"), *b = fopen(s, "wb"); int c; while ((c = fgetc(a)) != EOF) fputc(c, b); fclose(a); fclose(b); }
    tab(0); at("src", &x, &y); click(x, y, 1); OK(pg_wants_keys(P), "browser open"); pg_wheel(P, 640, 300, -3, 0); draw(); pg_key(P, PG_KEY_ESC); OK(!pg_wants_keys(P), "browser closed");
    OK(!pg_can_drop("/a/b.txt") && pg_can_drop("/a/b.WAV"), "drop types");
    pg_drop(P, s); for (int i = 0; i < 100; i++) { usleep(10000); draw(); }
    str("src_name", s2, sizeof s2); OK(!strcmp(s2, "dropped 90 bpm.wav"), "dropped: %s", s2);
    OK(pg_audio_running(P), "audio running"); usleep(400000); pg_render(P, NULL); OK(!pg_audio_running(P), "audio stopped");
    pg_down(P, 640, 100, 1, 0); pg_drag(P, 640, 90, 0); pg_drag(P, 640, 60, 0);   /* closed in mid drag: the gesture is ended */
    nb = ne = 0; pg_destroy(P); OK(ne <= 1, "end on close");
    E->destroy(I);
    printf("test_desktop_page: %d checks, %d failed\n", n_ok + bad, bad);
    return bad != 0;
}
