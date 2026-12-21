/* MDR Resynth overlay: offline checks of the pure parts (src/mdr_overlay.c) and the screen's thread safety.
 *   cc -std=gnu11 -O1 -g -fsanitize=address,undefined -DMDR_UI -Ithird_party/mpc-vst-plugins/wrapper -Isrc -Ithird_party/dr_libs \
 *      -o build/test_overlay tests/test_overlay.c src/mdr_engine.c src/mdr_ui.c src/mdr_gfx.c src/mdr_overlay.c src/mdr_browse.c src/mdr_preset.c -lm -lpthread
 *   build/test_overlay <plugin_dir_with_Loops> [skin "Plugin Skins" dir with sh_bg_N.ppm]
 * (also with -fsanitize=thread instead of address,undefined, for the screen/audio threads)
 * Display facts used (MPC XL, read from MPC's picture and touch log 2026-12-03): 800x1280 XR24, MPC's landscape screen
 * turned 90 degrees clockwise, the plugin page at landscape y = 110, touch raw 0..2047 on both axes. */
#include <sys/stat.h>
#include "../src/mdr_vst.c"   /* the adapter's statics: the screen hooks */
#include "../src/mdr_overlay.h"
#include <assert.h>

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

enum { DW = 800, DH = 1280, OY = 110, OX = DW - OY - OV_PAGE_H };   /* OX = 62, as logged */

/* MPC's picture: a page image (landscape) put on the portrait display the way MPC shows it */
static void compose(uint32_t *fb, const uint32_t *page) {
    for (int i = 0; i < DW * DH; i++) fb[i] = 0x202020;
    for (int py = 0; py < OV_PAGE_H; py++)
        for (int px = 0; px < OV_PAGE_W; px++) {
            int ly = OY + py, lx = px;                    /* landscape */
            int dx = DW - 1 - ly, dy = lx;                /* turned clockwise */
            fb[dy * DW + dx] = page[py * OV_PAGE_W + px];
        }
}
static void stamp(uint32_t *page, int tab) {
    for (int b = 0; b < OV_MK_N; b++)
        for (int y = 0; y < OV_MK_SIZE; y++)
            for (int x = 0; x < OV_MK_SIZE; x++) page[(OV_MK_Y[b] + y) * OV_PAGE_W + OV_MK_X[b] + x] = ov_marker_colour(b, tab);
}
static int load_ppm(const char *p, uint32_t *px, int w, int h) {
    FILE *f = fopen(p, "rb"); if (!f) return 0;
    int W, H, M; if (fscanf(f, "P6 %d %d %d", &W, &H, &M) != 3 || W != w || H != h) { fclose(f); return 0; }
    fgetc(f);
    for (int i = 0; i < w * h; i++) { int r = fgetc(f), g = fgetc(f), b = fgetc(f); px[i] = (uint32_t)(r << 16 | g << 8 | b); }
    fclose(f); return 1;
}

static void test_markers(const char *skin) {
    static uint32_t page[OV_PAGE_W * OV_PAGE_H], fb[DW * DH];
    for (int tab = 0; tab < UI_PAGES; tab++) {
        int real = 0;
        if (skin) { char p[1024]; snprintf(p, sizeof p, "%s/sh_bg_%d.ppm", skin, tab); real = load_ppm(p, page, OV_PAGE_W, OV_PAGE_H); }
        if (!real) { for (int i = 0; i < OV_PAGE_W * OV_PAGE_H; i++) page[i] = 0x131211 + (i % 7); stamp(page, tab); }
        compose(fb, page);
        int ox = -1, t = ov_find_page(fb, DW, DH, DW, &ox, UI_PAGES);
        CHECK(t == tab && ox == OX, "tab %d (%s): found %d at %d, want %d at %d", tab, real ? "skin" : "synthetic", t, ox, tab, OX);
        int t2 = ov_find_page(fb, DW, DH, DW, &ox, UI_PAGES);   /* the cached position */
        CHECK(t2 == tab && ox == OX, "tab %d again", tab);
    }
    /* a dialog over the middle of the page hides it; another plugin's page (no markers) too; a moved page is found */
    for (int i = 0; i < OV_PAGE_W * OV_PAGE_H; i++) page[i] = 0x131211;
    stamp(page, 2);
    for (int y = 480; y < 560; y++) for (int x = 500; x < 780; x++) page[y * OV_PAGE_W + x] = 0x404040;
    compose(fb, page);
    int ox = OX; CHECK(ov_find_page(fb, DW, DH, DW, &ox, UI_PAGES) == 2, "a pop-up over the strip marker keeps the page");
    for (int y = 0; y < 40; y++) for (int x = 0; x < 40; x++) page[y * OV_PAGE_W + x] = 0x404040;   /* and over the tab marker */
    compose(fb, page);
    ox = OX; CHECK(ov_find_page(fb, DW, DH, DW, &ox, UI_PAGES) == -1, "without the tab marker the page is not ours");
    for (int i = 0; i < OV_PAGE_W * OV_PAGE_H; i++) page[i] = 0xC42E60;   /* a page full of block 0's colour, no other blocks */
    compose(fb, page);
    ox = -1; CHECK(ov_find_page(fb, DW, DH, DW, &ox, UI_PAGES) == -1, "a lookalike colour without the other blocks");
    for (int i = 0; i < OV_PAGE_W * OV_PAGE_H; i++) page[i] = 0x131211;
    stamp(page, 5);
    compose(fb, page);
    ox = 5; CHECK(ov_find_page(fb, DW, DH, DW, &ox, UI_PAGES) == 5 && ox == OX, "a stale position is searched again");
    /* tab numbers off the end are refused */
    for (int i = 0; i < OV_PAGE_W * OV_PAGE_H; i++) page[i] = 0x131211;
    stamp(page, 7);
    compose(fb, page);
    ox = -1; CHECK(ov_find_page(fb, DW, DH, DW, &ox, UI_PAGES) == -1, "tab 7 of 7 (0-6)");
}

/* the pop-up mask: a plain page has none; a pop-up's tiles (plus one) are see-through, the rest of the screen stays */
static void test_mask(void) {
    static uint32_t page[OV_PAGE_W * OV_PAGE_H], fb[DW * DH], canvas[OV_PAGE_W * OV_PAGE_H];
    static uint8_t mask[OV_TROWS * OV_TCOLS];
    for (int i = 0; i < OV_PAGE_W * OV_PAGE_H; i++) page[i] = OV_BG;
    stamp(page, 1);
    compose(fb, page);
    CHECK(ov_popup_mask(fb, DW, DH, DW, OX, mask) == 0, "a plain page has no pop-up");
    int px0 = 470, py0 = 300, px1 = 810, py1 = 600;   /* a metronome-sized pop-up over the strip, partly anti-aliased edges */
    for (int y = py0; y < py1; y++) for (int x = px0; x < px1; x++) page[y * OV_PAGE_W + x] = (x == px0 || y == py0) ? 0x141312 : 0x2a2a2a;
    compose(fb, page);
    int n = ov_popup_mask(fb, DW, DH, DW, OX, mask), miss = 0, far = 0;
    for (int ty = 0; ty < OV_TROWS; ty++) for (int tx = 0; tx < OV_TCOLS; tx++) {
        int x0 = tx * OV_TILE, y0 = ty * OV_TILE, x1 = x0 + OV_TILE, y1 = y0 + OV_TILE;
        int over = x0 < px1 && px0 < x1 && y0 < py1 && py0 < y1;
        int near_ = x0 < px1 + OV_TILE * 2 && px0 - OV_TILE * 2 < x1 && y0 < py1 + OV_TILE * 2 && py0 - OV_TILE * 2 < y1;
        if (over && !mask[ty * OV_TCOLS + tx]) miss++;
        if (!near_ && mask[ty * OV_TCOLS + tx]) far++;
    }
    CHECK(n > 0 && miss == 0 && far == 0, "pop-up mask: %d tiles, %d of the pop-up missed, %d far off", n, miss, far);
    for (int i = 0; i < OV_PAGE_W * OV_PAGE_H; i++) canvas[i] = 0xFF123456;
    ov_apply_mask(canvas, mask);
    CHECK(canvas[400 * OV_PAGE_W + 600] == 0 && canvas[100 * OV_PAGE_W + 100] == 0xFF123456 && canvas[627 * OV_PAGE_W + 1279] == 0xFF123456,
          "the pop-up is see-through, the rest is drawn");
    int ox = -1; CHECK(ov_find_page(fb, DW, DH, DW, &ox, UI_PAGES) == 1, "the page is still ours under the pop-up");
}

static void test_turn(void) {
    static uint32_t page[OV_PAGE_W * OV_PAGE_H], buf[640 * OV_PAGE_W], fb[DW * DH], want[DW * DH];
    for (int i = 0; i < OV_PAGE_W * OV_PAGE_H; i++) page[i] = 0xFF000000u | (uint32_t)(i * 2654435761u >> 8);
    ov_turn_copy(page, buf, 640);
    /* the plane (628 x 1280 at display x = OX) must show exactly what MPC would show for that page */
    compose(want, page);
    for (int i = 0; i < DW * DH; i++) fb[i] = 0x202020;
    for (int y = 0; y < OV_PAGE_W; y++) for (int x = 0; x < OV_PAGE_H; x++) fb[y * DW + OX + x] = buf[y * 640 + x];
    int bad = 0;
    for (int i = 0; i < DW * DH; i++) bad += (fb[i] & 0xFFFFFF) != (want[i] & 0xFFFFFF);
    CHECK(bad == 0, "turned copy differs from MPC's placement at %d pixels", bad);
}

static void test_touch(void) {
    /* raw touches and the page positions the same display gave in another plugin's log on this XL (2026-12-10):
     * raw (86,139) -> page (86,656), raw (109,556) -> (347,647), raw (81,1287) -> (804,658): all on the tab strip below */
    static const int T[][4] = { { 86, 139, 86, 656 }, { 109, 556, 347, 647 }, { 81, 1287, 804, 658 }, { 78, 1548, 967, 659 } };
    for (int i = 0; i < 4; i++) {
        int dx = T[i][0] * DW / 2048, dy = T[i][1] * DH / 2048, px, py;
        int in = ov_touch_to_page(dx, dy, OX, &px, &py);
        CHECK(!in && abs(px - T[i][2]) <= 1 && abs(py - T[i][3]) <= 1, "raw %d,%d -> %d,%d (in %d), logged %d,%d", T[i][0], T[i][1], px, py, in, T[i][2], T[i][3]);
    }
    /* the middle of OP 1's CHANCE card on page 1 */
    ui_card_t c[48]; int n = mdr_ui_cards(1, c, 48), want = -1, cx = 0, cy = 0;
    for (int i = 0; i < n; i++) if (c[i].param >= 0 && !strcmp(MP[c[i].param].key, "o1_prob")) { want = c[i].param; cx = c[i].x + c[i].w / 2; cy = c[i].y + c[i].h / 2; }
    int dx = OX + (OV_PAGE_H - 1) - cy, dy = cx, rx = (dx * 2048 + DW - 1) / DW, ry = (dy * 2048 + DH - 1) / DH, px, py;
    int in = ov_touch_to_page(rx * DW / 2048, ry * DH / 2048, OX, &px, &py);
    CHECK(in && mdr_ui_hit(1, px, py) == want, "a tap on the CHANCE card selects o1_prob (%d,%d -> %d)", px, py, mdr_ui_hit(1, px, py));
    CHECK(mdr_ui_hit(1, 640, 560) == -1, "the strip selects nothing");
    CHECK(mdr_ui_qlink(1, want) == 2, "o1_prob is Q-Link 2 on page 1 (%d)", mdr_ui_qlink(1, want));
    for (int pg = 0; pg < UI_PAGES; pg++) {   /* every card's parameter is reachable by tap, Q-Link numbers 1..n with none above 16 */
        n = mdr_ui_cards(pg, c, 48); int q = 0;
        for (int i = 0; i < n; i++) if (c[i].param >= 0) {
            q++;
            CHECK(mdr_ui_hit(pg, c[i].x + 3, c[i].y + 3) == c[i].param, "page %d card %d hit", pg, i);
            CHECK(mdr_ui_qlink(pg, c[i].param) == q && q <= 16, "page %d card %d Q-Link %d", pg, i, q);
        }
    }
}

/* ---- threads: audio, host edits and the screen at once (run under -fsanitize=thread too) ---- */
static int stop_all;   /* atomic */
#define STOPPED() __atomic_load_n(&stop_all, __ATOMIC_ACQUIRE)
static void *audio_thread(void *p) {
    int16_t out[256]; double ppq = 0;
    while (!STOPPED()) { API.song_pos(p, ppq, 128, 1, 128); API.render(p, out, 128); ppq += 128 / 60.0 / 44100 * 128; usleep(1000); }
    return NULL;
}
static void *host_thread(void *p) {
    static const char *K[] = { "o1_prob", "o2_amt", "res", "buf", "src_bars", "l1_depth", "r1_amt", "prot", "src", "seed" };
    char v[32]; unsigned r = 1;
    for (int i = 0; !STOPPED(); i++) {
        r = r * 1103515245 + 12345;
        const char *k = K[r % 10];
        int idx = idx_of(k);
        float x = MP[idx].min + (MP[idx].max - MP[idx].min) * ((r >> 8) % 1000) / 999.0f;
        if (!strcmp(k, "src")) x = 1 + (r >> 8) % 3;   /* loop changes: the worker decodes, audio swaps */
        snprintf(v, sizeof v, "%g", x);
        API.set_param(p, k, v);
        if (i % 50 == 0) { uint8_t on[3] = { 0x90, 40, 100 }, off[3] = { 0x80, 40, 0 }; API.midi(p, on, 3); API.midi(p, off, 3); }
        usleep(500);
    }
    return NULL;
}
static void test_threads(const char *plug) {
    char loops[1024]; snprintf(loops, sizeof loops, "%s/Loops", plug);
    void *a = API.create(loops), *b = API.create(loops);
    CHECK(a && b, "create");
    pthread_t ta, tb, ha, hb;
    pthread_create(&ta, NULL, audio_thread, a); pthread_create(&tb, NULL, audio_thread, b);
    pthread_create(&ha, NULL, host_thread, a); pthread_create(&hb, NULL, host_thread, b);
    static mdr_ui_t u; static uint32_t px[UI_W * UI_H]; g_canvas_t c = { px, UI_W, UI_H, UI_W };
    int frames = 0, shown_a = 0, shown_b = 0;
    double t_end = mono_s() + 3.0;
    while (mono_s() < t_end) {   /* the overlay thread's work, minus the display */
        if (hook_snapshot(&u)) {
            frames++;
            mdr_ui_draw(&c, &u, frames % UI_PAGES);
            if (frames % 7 == 0) hook_select(idx_of("o3_amt"));
            CHECK(u.steps > 0 && u.steps <= MDR_MAX_STEPS && u.sb > 0, "snapshot sane: steps %d sb %g", u.steps, u.sb);
            for (int n = 0; n < u.steps; n++) CHECK(u.plan[n].slice >= 0 && u.plan[n].slice < (u.nsrc > 0 ? u.nsrc : 1), "slice in range");
        }
        pthread_mutex_lock(&g_reg); shown_a += g_cur == a; shown_b += g_cur == b; pthread_mutex_unlock(&g_reg);
    }
    __atomic_store_n(&stop_all, 1, __ATOMIC_RELEASE);
    pthread_join(ha, NULL); pthread_join(hb, NULL); pthread_join(ta, NULL); pthread_join(tb, NULL);
    CHECK(frames > 20, "screen frames drawn: %d", frames);
    CHECK(shown_a > 0 && shown_b > 0, "the edited instance is the one shown (a %d, b %d)", shown_a, shown_b);
    /* selection: a host change selects it (after the quiet second), a tap selects too */
    ((inst_t *)a)->quiet_until = 0;
    API.set_param(a, "o2_shp", "0.77");
    hook_snapshot(&u);
    CHECK(u.sel == idx_of("o2_shp"), "a host change selects its card (%d)", u.sel);
    hook_select(idx_of("l2_bars")); hook_snapshot(&u);
    CHECK(u.sel == idx_of("l2_bars"), "a tap selects its card");
    API.set_param(a, "o2_shp", "0.77");   /* no change: no new selection */
    hook_snapshot(&u);
    CHECK(u.sel == idx_of("l2_bars"), "an unchanged value does not select");
    ((inst_t *)a)->quiet_until = mono_s() + 10;
    API.set_param(a, "o4_prob", "0.31"); hook_snapshot(&u);
    CHECK(u.sel == idx_of("l2_bars"), "a project loading does not select");
    {   /* stepped values are reported back to MPC (its wheel position must follow them, XL trace 2026-12-11) */
        char k[64]; while (mpc_engine_changed(a, k, sizeof k) > 0) {}   /* drain what the threads left */
        API.set_param(a, "seed", "7");
        CHECK(mpc_engine_changed(a, k, sizeof k) == 1 && !strcmp(k, "seed"), "a stepped whole number is reported (%s)", k);
        CHECK(mpc_engine_changed(a, k, sizeof k) == 0, "reported once");
        API.set_param(a, "seed", "7");   /* MPC's echo of the report */
        CHECK(mpc_engine_changed(a, k, sizeof k) == 0, "the echo is not reported again");
        API.set_param(a, "l3_wave", "4");
        CHECK(mpc_engine_changed(a, k, sizeof k) == 1 && !strcmp(k, "l3_wave"), "a stepped option is reported (%s)", k);
        API.set_param(a, "o2_shp", "0.5");
        CHECK(mpc_engine_changed(a, k, sizeof k) == 0, "a continuous value is not reported");
    }
    {   /* 0.6.0: level in dB, route amounts in percent; a 0.5 save (MDR 1) converts on load, a new one round-trips */
        inst_t *ia = a;
        API.set_param(a, "state", "MDR 1\nlevel=0.5\nr1_amt=-0.25\nr2_amt=1\nseed=42\n");
        CHECK(ia->val[idx_of("level")] == -6 && ia->val[idx_of("r1_amt")] == -25 && ia->val[idx_of("r2_amt")] == 100 && ia->val[idx_of("seed")] == 42,
              "a 0.5 save converts (level %g dB, amounts %g %g)", ia->val[idx_of("level")], ia->val[idx_of("r1_amt")], ia->val[idx_of("r2_amt")]);
        API.set_param(a, "state", "MDR 1\nlevel=0\n");
        CHECK(ia->val[idx_of("level")] == -60, "a silent 0.5 level stays silent");
        static char st[8192]; API.set_param(a, "level", "-13"); API.set_param(a, "r3_amt", "-7");
        CHECK(API.get_param(a, "state", st, sizeof st) > 0 && !strncmp(st, "MDR 2\n", 6), "saves as MDR 2");
        API.set_param(a, "level", "0"); API.set_param(a, "r3_amt", "0");
        API.set_param(a, "state", st);
        CHECK(ia->val[idx_of("level")] == -13 && ia->val[idx_of("r3_amt")] == -7, "an MDR 2 save round-trips");
    }
    API.destroy(a);
    CHECK(hook_snapshot(&u) == 1 && g_cur == b, "after destroying the shown instance the other is shown");
    API.destroy(b);
    CHECK(hook_snapshot(&u) == 0 && !g_list, "nothing to show after the last one");
}

/* the loop browser's listing, hit areas, and the Loop knob's folder list (wraps round) */
static void mk(const char *p) { FILE *f = fopen(p, "w"); if (f) fclose(f); }
static void test_browser(void) {
    char root[256]; snprintf(root, sizeof root, "/tmp/mdr_br_%d", (int)getpid());
    char p[512];
    mkdir(root, 0755);
    snprintf(p, sizeof p, "%s/Beats", root); mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/beats b", root); mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/.hidden", root); mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/b.WAV", root); mk(p);
    snprintf(p, sizeof p, "%s/a.flac", root); mk(p);
    snprintf(p, sizeof p, "%s/notes.txt", root); mk(p);
    snprintf(p, sizeof p, "%s/Beats/x.wav", root); mk(p);
    br_t b; memset(&b, 0, sizeof b);
    char rp[1024]; realpath(root, rp);
    br_open(&b, rp);
    CHECK(!strcmp(b.dir, rp) && b.n == 4 && b.e[0].dir && b.e[1].dir && !strcmp(b.e[0].name, "Beats") && !strcmp(b.e[1].name, "beats b") &&
          !strcmp(b.e[2].name, "a.flac") && !strcmp(b.e[3].name, "b.WAV"), "folders first then audio, sorted, hidden and other files out (%d)", b.n);
    snprintf(p, sizeof p, "%s/Beats/x.wav", rp);
    br_open_at(&b, p, BR_ROWS);
    CHECK(b.n == 1 && !strcmp(b.e[0].path, p), "open at a file's folder");
    br_up(&b); CHECK(!strcmp(b.dir, rp), "up: the real parent");
    for (int k = 0; k < 20 && !br_at_top(&b); k++) br_up(&b);
    CHECK(br_at_top(&b) && !strcmp(b.dir, "/"), "up and up: /");
    int sys = 0, tmp = 0; for (int i = 0; i < b.n; i++) { sys |= !strcmp(b.e[i].name, "dev") || !strcmp(b.e[i].name, "proc"); tmp |= !strcmp(b.e[i].name, "tmp") || !strcmp(b.e[i].name, "private"); }
    CHECK(!sys && tmp && !strncmp(b.e[0].path, "/", 1) && b.e[0].path[1] != '/', "at /: real folders, no virtual ones, paths /name");
    br_up(&b); CHECK(br_at_top(&b), "nothing above /");
    snprintf(p, sizeof p, "%s/gone/deeper", rp);
    CHECK(br_open(&b, p) == -1 && !strcmp(b.dir, rp), "a missing folder: its nearest parent");
    /* hits */
    br_open(&b, rp);
    br_layout_t L; mdr_ui_br_layout(&L);
    int idx;
    CHECK(mdr_ui_br_hit(&b, L.lx + 100, L.ly + BR_ROW_H + 10, &idx) == BR_HIT_ROW && idx == 1, "row 2");
    CHECK(mdr_ui_br_hit(&b, L.lx + 100, L.ly + 6 * BR_ROW_H, &idx) == BR_HIT_NONE, "below the last row");
    CHECK(mdr_ui_br_hit(&b, UI_W - 40, L.hy + 10, &idx) == BR_HIT_CLOSE && mdr_ui_br_hit(&b, L.hx + 10, L.hy + 10, &idx) == BR_HIT_UP, "close, up");
    CHECK(mdr_ui_br_hit(&b, 4, 4, &idx) == BR_HIT_OUTSIDE, "outside");
    CHECK(mdr_ui_br_hit(&b, L.bx + 10, L.ly + 10, &idx) == BR_HIT_PGUP && mdr_ui_br_hit(&b, L.bx + 10, L.ly + L.rows * BR_ROW_H - 10, &idx) == BR_HIT_PGDN, "page buttons");
    static uint32_t px[UI_W * UI_H]; g_canvas_t c = { px, UI_W, UI_H, UI_W };
    mdr_ui_draw_browser(&c, &b, NULL);   /* draws (ASan watches the scrolled rows) */
    b.scroll = 10000; mdr_ui_draw_browser(&c, &b, NULL);
    /* the Loop knob's list: the loaded file's folder, wrapping */
    inst_t *s = calloc(1, sizeof *s);
    for (int i = 0; i < MP_N; i++) s->val[i] = MP[i].def;
    snprintf(p, sizeof p, "%s/b.WAV", rp);
    char **f; int n = list_folder(p, &f);
    CHECK(n == 2 && !strcmp(base(f[0]), "a.flac") && !strcmp(base(f[1]), "b.WAV"), "folder list %d", n);
    memcpy(s->files, f, sizeof(char *) * (size_t)n); s->nfiles = n; free(f);
    point_at(s, p);
    CHECK(VI(s, "src") == 2 && s->chg[idx_of("src")], "pointed at the loaded file, MPC told");
    s->val[idx_of("src")] = 7; CHECK(cur_file(s) == 0, "7 of 2 wraps to the 1st");
    s->val[idx_of("src")] = 0; CHECK(cur_file(s) == 1, "0 wraps to the last");
    for (int i = 0; i < s->nfiles; i++) free(s->files[i]);
    free(s);
    br_free(&b);
    char cmd[300]; snprintf(cmd, sizeof cmd, "rm -rf '%s'", root); if (system(cmd)) {}
}


/* ---- presets (0.8.0): the PRESETS page driven by taps, on a real instance, files in a temporary folder ---- */
static char PR_ROOT[256], PR_PLUG[512], PR_LOOPS[512], PR_USER[512];
static void sh(const char *cmd) { if (system(cmd)) {} }
static int file_exists(const char *p) { struct stat st; return !stat(p, &st); }
/* the loop the instance asked for is decoded and in use */
static void wait_loaded(inst_t *s) {
    for (int i = 0; i < 4000; i++) {
        pthread_mutex_lock(&s->snap); pickup_source(s); pthread_mutex_unlock(&s->snap);
        pthread_mutex_lock(&s->mu); int done = s->want_gen == s->done_gen && !s->ready; pthread_mutex_unlock(&s->mu);
        if (done) return;
        usleep(500);
    }
    CHECK(0, "loop load timed out");
}
/* a point on the page where a tap hits `kind` (and for keys, key code `code`) */
static int find_hit(const pp_t *p, int kind, int code, int *x, int *y) {
    for (int yy = 2; yy < UI_H; yy += 6) for (int xx = 2; xx < UI_W; xx += 6) {
        int arg, h = mdr_ui_pp_hit(p, xx, yy, &arg);
        if (h == kind && (kind != PP_HIT_KEY || arg == code) && (kind != PP_HIT_ROW || arg == code)) { *x = xx + 3; *y = yy + 3; return 1; }
    }
    return 0;
}
static int tap(pp_t *p, int kind, int code) {
    int x, y;
    if (!find_hit(p, kind, code, &x, &y)) return 0;
    ov_preset_down(p, x, y); ov_preset_tap(p, x, y, &HOOKS);
    return 1;
}
static void type_text(pp_t *p, const char *t) {
    while (p->kb_text[0]) tap(p, PP_HIT_KEY, PP_KEY_DEL);
    for (; *t; t++) tap(p, PP_HIT_KEY, *t == ' ' ? PP_KEY_SPACE : *t);
}
static int row_of(const pp_t *p, const char *name, int factory) {
    for (int i = 0; i < p->list.n; i++) if (!strcmp(p->list.e[i].name, name) && p->list.e[i].factory == factory) return i;
    return -1;
}
/* tap a list row (scrolling to it first, as a person would with the arrows) */
static int tap_row(pp_t *p, int i) {
    while (i < p->scroll) tap(p, PP_HIT_PREV, 0);
    while (i >= p->scroll + PP_ROWS) tap(p, PP_HIT_NEXT, 0);
    return tap(p, PP_HIT_ROW, i);
}
/* select it, then LOAD */
static int load_row(pp_t *p, int i) { return tap_row(p, i) && tap(p, PP_HIT_LOAD, 0); }
/* SAVE, and SAVE NEW when the box asks */
static int save_new(pp_t *p) { int r = tap(p, PP_HIT_SAVE, 0); if (p->confirm == PP_CONFIRM_SAVE) r = tap(p, PP_HIT_NEW, 0); return r; }
static unsigned rnd_state = 12345;
static unsigned rnd(void) { rnd_state = rnd_state * 1103515245u + 12345u; return rnd_state >> 8; }
static void randomize(void *inst) {
    char v[48];
    for (int i = 0; i < MP_N; i++) {
        const mp_param_t *m = &MP[i];
        if (m->is_string || m->momentary || !strcmp(m->key, "src")) continue;
        if (m->nopts) snprintf(v, sizeof v, "%d", (int)(rnd() % (unsigned)m->nopts));
        else if (m->is_int) snprintf(v, sizeof v, "%d", (int)m->min + (int)(rnd() % (unsigned)(m->max - m->min + 1)));
        else snprintf(v, sizeof v, "%.9g", m->min + (m->max - m->min) * (rnd() % 100001) / 100000.0);
        API.set_param(inst, m->key, v);
    }
    snprintf(v, sizeof v, "%d", 1 + (int)(rnd() % 3)); API.set_param(inst, "src", v);
    wait_loaded(inst);
}
static int same_vals(const inst_t *a, const inst_t *b, char *which) {
    for (int i = 0; i < MP_N; i++) if (!MP[i].is_string && !MP[i].momentary && a->val[i] != b->val[i]) { snprintf(which, 64, "%s %.9g %.9g", MP[i].key, a->val[i], b->val[i]); return 0; }
    return 1;
}
static void test_presets(const char *plug_src) {
    snprintf(PR_ROOT, sizeof PR_ROOT, "/tmp/mdr_pr_%d", (int)getpid());
    snprintf(PR_PLUG, sizeof PR_PLUG, "%s/plug", PR_ROOT); snprintf(PR_LOOPS, sizeof PR_LOOPS, "%s/loops", PR_ROOT);
    snprintf(PR_USER, sizeof PR_USER, "%s/user presets", PR_ROOT);
    char cmd[3000], p[1200];
    snprintf(cmd, sizeof cmd, "rm -rf '%s' && mkdir -p '%s/Loops' '%s/Presets' '%s/sub' && cp '%s/Loops/'*.wav '%s/Loops/' && cp '%s/Presets/'*.mdr '%s/Presets/' && "
             "for n in A B C; do cp '%s/Loops/'*.wav \"%s/$n 120 bpm.wav\"; done && cp '%s/Loops/'*.wav '%s/sub/MOVED 120 bpm.wav' && "
             "printf 'loops=%s\\npresets=%s\\n' > '%s/mdr_paths.conf'",
             PR_ROOT, PR_PLUG, PR_PLUG, PR_LOOPS, plug_src, PR_PLUG, plug_src, PR_PLUG, plug_src, PR_LOOPS, plug_src, PR_LOOPS, PR_LOOPS, PR_USER, PR_PLUG);
    sh(cmd);
    snprintf(p, sizeof p, "%s/Loops", PR_PLUG);
    inst_t *s = API.create(p);
    CHECK(s && !strcmp(s->user_presets, PR_USER), "presets= in mdr_paths.conf sets the user folder (%s)", s ? s->user_presets : "-");
    wait_loaded(s);
    static pp_t pp; memset(&pp, 0, sizeof pp); pp.sel = -1; pp.kb_hot = -1;
    ov_preset_open(&pp, &HOOKS);
    char w[64];

    /* names */
    char nm[PR_NAME_MAX + 1];
    pr_clean_name("  dusty__  beat!!  ", nm); CHECK(!strcmp(nm, "DUSTY BEAT"), "names cleaned (%s)", nm);
    pr_clean_name("..hidden", nm); CHECK(!strcmp(nm, "HIDDEN"), "no hidden file names (%s)", nm);
    pr_clean_name("abcdefghijklmnopqrstuvwxyz0123", nm); CHECK(strlen(nm) == PR_NAME_MAX, "names cut to %d", PR_NAME_MAX);
    pr_clean_name("!!!", nm); CHECK(!nm[0], "nothing left: empty");
    pr_default_name("/x/MDR Test Beat 120 bpm.wav", nm); CHECK(!strcmp(nm, "MDR TEST BEAT 120 BPM"), "default name from the loop (%s)", nm);

    /* factory presets: listed first, load, read only */
    CHECK(pp.list.n == 2 && pp.list.e[0].factory && !strcmp(pp.list.e[0].name, "DEMO EVOLVE") && !strcmp(pp.list.e[1].name, "INIT"), "the factory presets are listed (%d)", pp.list.n);
    API.set_param(s, "seed", "999");
    CHECK(load_row(&pp, row_of(&pp, "INIT", 1)), "tap INIT");
    wait_loaded(s);
    snprintf(p, sizeof p, "%s/Loops/MDR Test Beat 120 bpm.wav", PR_PLUG);
    CHECK(s->val[idx_of("o1_type")] == 0 && s->val[idx_of("r1_src")] == 0 && s->val[idx_of("seed")] == MP[idx_of("seed")].def, "INIT loads: operators and routes off, seed default");
    CHECK(!strcmp(s->cur_path, p), "a factory preset finds its loop in the plugin folder (%s)", s->cur_path);
    CHECK(!strcmp(pp.msg, "LOADED INIT") && !pp.msg_bad && !strcmp(pp.loaded, "INIT"), "says LOADED INIT (%s)", pp.msg);
    {   char k[64]; int n = 0, want = 0;
        for (int i = 0; i < MP_N; i++) want += !MP[i].is_string && !MP[i].momentary;
        while (mpc_engine_changed(s, k, sizeof k) > 0 && n < 1000) n++;
        CHECK(n == want, "every value is reported to MPC after a preset load (%d of %d)", n, want); }
    tap(&pp, PP_HIT_DELETE, 0); tap(&pp, PP_HIT_RENAME, 0);
    CHECK(!pp.confirm && !pp.kb, "factory presets cannot be deleted or renamed");
    tap(&pp, PP_HIT_SAVE, 0);
    CHECK(!pp.confirm && pp.kb == PP_KB_NEW, "a factory preset cannot be saved over: SAVE goes straight to a new name");
    tap(&pp, PP_HIT_KEY, PP_KEY_CANCEL);

    /* selecting never loads; the arrows move the selection and stop at the ends */
    API.set_param(s, "seed", "999");
    tap_row(&pp, row_of(&pp, "DEMO EVOLVE", 1));
    CHECK(pp.sel == 0 && s->val[idx_of("seed")] == 999 && !strcmp(pp.loaded, "INIT"), "a tap on a row only selects it");
    tap(&pp, PP_HIT_NEXT, 0); CHECK(pp.sel == 1 && s->val[idx_of("seed")] == 999, "the arrow selects the next one, nothing loads");
    tap(&pp, PP_HIT_NEXT, 0); CHECK(pp.sel == 1, "it stops at the last");
    tap(&pp, PP_HIT_PREV, 0); tap(&pp, PP_HIT_PREV, 0); CHECK(pp.sel == 0, "and at the first");
    {   static pp_t q; memset(&q, 0, sizeof q); q.list.n = 20; q.sel = -1;
        for (int i = 0; i < 20; i++) tap(&q, PP_HIT_NEXT, 0);
        CHECK(q.sel == 19 && q.scroll == 20 - PP_ROWS, "the list follows the selection down (%d, %d)", q.sel, q.scroll);
        for (int i = 0; i < 30; i++) tap(&q, PP_HIT_PREV, 0);
        CHECK(q.sel == 0 && q.scroll == 0, "and up");
        CHECK(mdr_ui_pp_drag(&q, 5, 0) == 5 && mdr_ui_pp_drag(&q, 5, -112) == 7 && mdr_ui_pp_drag(&q, 5, 5000) == 0 && mdr_ui_pp_drag(&q, 5, -5000) == 14, "a drag scrolls, within the list"); }
    tap(&pp, PP_HIT_LOAD, 0); wait_loaded(s);
    CHECK(!strcmp(pp.loaded, "DEMO EVOLVE") && s->val[idx_of("seed")] != 999, "LOAD loads the selected one");

    /* SAVE NEW: the keyboard, a typed name */
    CHECK(save_new(&pp) && pp.kb == PP_KB_NEW && !strcmp(pp.kb_text, "MDR TEST BEAT 120 BPM"), "SAVE NEW opens the keyboard with the loop's name (%s)", pp.kb_text);
    type_text(&pp, "MY BEAT 1");
    CHECK(!strcmp(pp.kb_text, "MY BEAT 1"), "typed (%s)", pp.kb_text);
    tap(&pp, PP_HIT_KEY, PP_KEY_SPACE); tap(&pp, PP_HIT_KEY, PP_KEY_SPACE);
    CHECK(!strcmp(pp.kb_text, "MY BEAT 1 "), "no double spaces (%s)", pp.kb_text);
    tap(&pp, PP_HIT_KEY, PP_KEY_DEL);
    for (int i = 0; i < 30; i++) tap(&pp, PP_HIT_KEY, 'X');
    CHECK(strlen(pp.kb_text) == PR_NAME_MAX, "at most %d characters", PR_NAME_MAX);
    type_text(&pp, "MY BEAT 1");
    tap(&pp, PP_HIT_KEY, PP_KEY_OK);
    snprintf(p, sizeof p, "%s/MY BEAT 1.mdr", PR_USER);
    CHECK(!pp.kb && file_exists(p), "saved to %s", p);
    int ri = row_of(&pp, "MY BEAT 1", 0);
    CHECK(ri >= 0 && pp.sel == ri && !strcmp(pp.loaded, "MY BEAT 1") && !strcmp(pp.msg, "SAVED MY BEAT 1"), "listed, selected, marked loaded (%s)", pp.msg);
    {   static char t[PR_TEXT_MAX]; char lp[1024];
        CHECK(pr_read(p, t, sizeof t) > 0, "the file is an MDR state");
        pr_state_loop(t, lp, sizeof lp);
        CHECK(!strcmp(lp, "Loops/MDR Test Beat 120 bpm.wav"), "a loop in the plugin folder is stored relative to it (%s)", lp);
        snprintf(cmd, sizeof cmd, "ls -a '%s' | grep -c tmp", PR_USER);
        FILE *f = popen(cmd, "r"); int ntmp = -1; if (f) { if (fscanf(f, "%d", &ntmp) != 1) ntmp = -1; pclose(f); }
        CHECK(ntmp == 0, "no temporary files left (%d)", ntmp); }
    save_new(&pp); type_text(&pp, ""); tap(&pp, PP_HIT_KEY, PP_KEY_OK);
    CHECK(pp.kb == PP_KB_NEW && pp.msg_bad, "an empty name is refused (%s)", pp.msg);
    tap(&pp, PP_HIT_KEY, PP_KEY_CANCEL);
    CHECK(!pp.kb, "CANCEL closes the keyboard");

    /* test 1: round trip, random settings and loops, 1000 times */
    static inst_t shadow; int rt_bad = 0, loop_bad = 0;
    for (int it = 0; it < 1000; it++) {
        randomize(s);
        memcpy(shadow.val, s->val, sizeof shadow.val); snprintf(shadow.cur_path, sizeof shadow.cur_path, "%s", s->cur_path);
        int r = row_of(&pp, "RT", 0);
        if (r < 0) { save_new(&pp); type_text(&pp, "RT"); tap(&pp, PP_HIT_KEY, PP_KEY_OK); }
        else { load_row(&pp, r); wait_loaded(s); randomize(s);   /* select it (loading it), then a new sound to save over it */
               memcpy(shadow.val, s->val, sizeof shadow.val); snprintf(shadow.cur_path, sizeof shadow.cur_path, "%s", s->cur_path);
               tap(&pp, PP_HIT_SAVE, 0); tap(&pp, PP_HIT_OVER, 0); }
        randomize(s);   /* something else */
        load_row(&pp, row_of(&pp, "RT", 0)); wait_loaded(s);
        if (!same_vals(&shadow, s, w)) { if (!rt_bad++) CHECK(0, "round trip %d: %s", it, w); }
        if (strcmp(shadow.cur_path, s->cur_path)) { if (!loop_bad++) CHECK(0, "round trip %d: loop %s, %s", it, shadow.cur_path, s->cur_path); }
    }
    CHECK(!rt_bad && !loop_bad, "1000 save/load round trips: settings and loop identical (%d, %d bad)", rt_bad, loop_bad);

    /* test 2: a preset sounds the same as a project with the same state */
    {   randomize(s);
        static char t[PR_TEXT_MAX]; API.get_param(s, "state", t, sizeof t);
        snprintf(p, sizeof p, "%s/Loops", PR_PLUG);
        inst_t *a = API.create(p), *b = API.create(p);   /* b is the one shown: the page acts on it */
        API.set_param(a, "state", t);
        snprintf(p, sizeof p, "%s/EQ.mdr", PR_USER); pr_write(p, t);
        ov_preset_open(&pp, &HOOKS);
        load_row(&pp, row_of(&pp, "EQ", 0));
        wait_loaded(a); wait_loaded(b);
        CHECK(same_vals(a, b, w) && !strcmp(a->cur_path, b->cur_path), "preset and project: same settings and loop (%s)", w);
        static int16_t oa[256], ob[256]; double ppq = 0; int diff = 0;
        for (int k = 0; k < 6000; k++) {   /* about 17 s at 128 BPM */
            API.song_pos(a, ppq, 128, 1, 128); API.render(a, oa, 128);
            API.song_pos(b, ppq, 128, 1, 128); API.render(b, ob, 128);
            diff += memcmp(oa, ob, sizeof oa) != 0; ppq += 128 / 60.0 / 44100 * 128;
        }
        CHECK(diff == 0, "preset and project render the same audio (%d of 6000 blocks differ)", diff);
        API.destroy(b); API.destroy(a);
    }

    /* test 3: a moved loop is found by name; a deleted one leaves the loop playing and says so */
    {   static char t[PR_TEXT_MAX], t2[PR_TEXT_MAX];
        API.get_param(s, "state", t, sizeof t);
        pr_state_set_loop(t, "/no/such/folder/MOVED 120 bpm.wav", t2, sizeof t2);
        snprintf(p, sizeof p, "%s/MOVED.mdr", PR_USER); pr_write(p, t2);
        ov_preset_open(&pp, &HOOKS); load_row(&pp, row_of(&pp, "MOVED", 0)); wait_loaded(s);
        snprintf(p, sizeof p, "%s/sub/MOVED 120 bpm.wav", PR_LOOPS);
        CHECK(!strcmp(s->cur_path, p) && !pp.msg_bad, "a moved loop is found by its name (%s; %s)", s->cur_path, pp.msg);
        char before[1024]; snprintf(before, sizeof before, "%s", s->cur_path);
        pr_state_set_loop(t, "/no/such/folder/GONE.wav", t2, sizeof t2);
        char *sd = strstr(t2, "\nseed="); if (sd) { char *e = strchr(sd + 1, '\n'); char rest[PR_TEXT_MAX]; snprintf(rest, sizeof rest, "%s", e); snprintf(sd, sizeof t2 - (size_t)(sd - t2), "\nseed=77%s", rest); }
        snprintf(p, sizeof p, "%s/GONE.mdr", PR_USER); pr_write(p, t2);
        ov_preset_open(&pp, &HOOKS); load_row(&pp, row_of(&pp, "GONE", 0)); wait_loaded(s);
        CHECK(!strcmp(s->cur_path, before) && s->val[idx_of("seed")] == 77, "a missing loop: the settings load, the loop playing stays");
        CHECK(pp.msg_bad && strstr(pp.msg, "LOOP MISSING: GONE.wav"), "and says LOOP MISSING (%s)", pp.msg);
        snprintf(p, sizeof p, "%s/BROKEN.mdr", PR_USER); pr_write(p, "not a preset\n");
        ov_preset_open(&pp, &HOOKS); load_row(&pp, row_of(&pp, "BROKEN", 0));
        CHECK(pp.msg_bad && strstr(pp.msg, "COULD NOT READ"), "a file that is not a preset is refused (%s)", pp.msg);
    }

    /* the SAVE box, and the preset's name kept with the project */
    load_row(&pp, row_of(&pp, "MY BEAT 1", 0)); wait_loaded(s);
    {   static char t[PR_TEXT_MAX], f0[PR_TEXT_MAX], f1[PR_TEXT_MAX]; char mb[1200]; snprintf(mb, sizeof mb, "%s/MY BEAT 1.mdr", PR_USER);
        tap_row(&pp, row_of(&pp, "RT", 0));
        tap(&pp, PP_HIT_SAVE, 0);
        CHECK(pp.confirm == PP_CONFIRM_SAVE && !strcmp(pp.target, "MY BEAT 1"), "SAVE offers the preset that is loaded, not the one selected (%s)", pp.target);
        pr_read(mb, f0, sizeof f0); API.set_param(s, "seed", "321");
        tap(&pp, PP_HIT_NO, 0); pr_read(mb, f1, sizeof f1);
        CHECK(!pp.confirm && !strcmp(f0, f1), "CANCEL writes nothing");
        tap(&pp, PP_HIT_SAVE, 0); tap(&pp, PP_HIT_OVER, 0); pr_read(mb, f1, sizeof f1);
        CHECK(!pp.confirm && strstr(f1, "\nseed=321\n") && !strstr(f1, "preset="), "SAVE OVER writes the sound now, without a name line");
        API.get_param(s, "state", t, sizeof t);
        CHECK(strstr(t, "\npreset=MY BEAT 1\n") != NULL, "the project state names the preset");
        snprintf(p, sizeof p, "%s/Loops", PR_PLUG);
        inst_t *r = API.create(p); API.set_param(r, "state", t); wait_loaded(r);   /* a project reopened */
        static pp_t q; memset(&q, 0, sizeof q); q.sel = -1; q.kb_hot = -1; ov_preset_open(&q, &HOOKS);
        CHECK(!strcmp(q.loaded, "MY BEAT 1") && q.sel == row_of(&q, "MY BEAT 1", 0) && same_vals(s, r, w), "reopened: the same sound, the preset shown and selected (%s)", q.loaded);
        char *n = strstr(t, "preset="); char *e = strchr(n, '\n'); memmove(n, e + 1, strlen(e + 1) + 1);
        API.set_param(r, "state", t); ov_preset_open(&q, &HOOKS);
        CHECK(!q.loaded[0], "a project from an older version: no preset shown");
        API.destroy(r); ov_preset_open(&pp, &HOOKS); }

    /* rename, name taken, replace, delete */
    load_row(&pp, row_of(&pp, "MY BEAT 1", 0)); wait_loaded(s);
    tap(&pp, PP_HIT_RENAME, 0);
    CHECK(pp.kb == PP_KB_RENAME && !strcmp(pp.kb_text, "MY BEAT 1"), "RENAME opens the keyboard with the name");
    type_text(&pp, "RT"); tap(&pp, PP_HIT_KEY, PP_KEY_OK);
    CHECK(pp.kb == PP_KB_RENAME && pp.msg_bad && strstr(pp.msg, "NAME TAKEN"), "a taken name is refused (%s)", pp.msg);
    type_text(&pp, "MY BEAT 2"); tap(&pp, PP_HIT_KEY, PP_KEY_OK);
    snprintf(p, sizeof p, "%s/MY BEAT 2.mdr", PR_USER);
    CHECK(!pp.kb && file_exists(p) && row_of(&pp, "MY BEAT 1", 0) < 0 && !strcmp(pp.loaded, "MY BEAT 2"), "renamed (%s)", pp.msg);
    save_new(&pp); type_text(&pp, "MY BEAT 2"); tap(&pp, PP_HIT_KEY, PP_KEY_OK);
    CHECK(pp.confirm == PP_CONFIRM_OVERWRITE && !strcmp(pp.target, "MY BEAT 2"), "saving under a taken name asks to replace it");
    tap(&pp, PP_HIT_NO, 0);
    CHECK(!pp.confirm, "CANCEL keeps it");
    tap(&pp, PP_HIT_DELETE, 0);
    CHECK(pp.confirm == PP_CONFIRM_DELETE, "DELETE asks first");
    { int x, y; find_hit(&pp, PP_HIT_NO, 0, &x, &y); ov_preset_tap(&pp, 5, 5, &HOOKS); }
    CHECK(!pp.confirm && file_exists(p), "a tap outside the box cancels");
    tap(&pp, PP_HIT_DELETE, 0); tap(&pp, PP_HIT_YES, 0);
    CHECK(!file_exists(p) && row_of(&pp, "MY BEAT 2", 0) < 0 && !pp.loaded[0], "deleted (%s)", pp.msg);

    /* test 4: loading and saving while audio plays and the host turns knobs (run under -fsanitize=thread too) */
    {   __atomic_store_n(&stop_all, 0, __ATOMIC_RELEASE);
        pthread_t ta, th; pthread_create(&ta, NULL, audio_thread, s); pthread_create(&th, NULL, host_thread, s);
        int a_row = row_of(&pp, "RT", 0), e_row = row_of(&pp, "EQ", 0);
        for (int i = 0; i < 300; i++) {
            load_row(&pp, (i & 1) ? a_row : e_row);
            if (i % 30 == 29) { tap(&pp, PP_HIT_SAVE, 0); tap(&pp, PP_HIT_NO, 0); }
            usleep(200);
        }
        __atomic_store_n(&stop_all, 1, __ATOMIC_RELEASE);
        pthread_join(th, NULL); pthread_join(ta, NULL);
        static char t[PR_TEXT_MAX]; static inst_t ref;
        load_row(&pp, e_row); wait_loaded(s);
        snprintf(p, sizeof p, "%s/EQ.mdr", PR_USER); pr_read(p, t, sizeof t);
        memcpy(ref.val, s->val, sizeof ref.val);
        API.set_param(s, "state", t); wait_loaded(s);
        CHECK(same_vals(&ref, s, w), "after 300 loads during playback the last one is what plays (%s)", w);
    }

    /* test 5: older saves still open (the 0.5 MDR 1 conversion is checked in test_threads); a factory preset's text
     * loads as a project would */
    {   static char t[PR_TEXT_MAX], back[PR_TEXT_MAX];
        snprintf(p, sizeof p, "%s/Presets/DEMO EVOLVE.mdr", PR_PLUG);
        CHECK(pr_read(p, t, sizeof t) > 0, "factory file readable");
        snprintf(p, sizeof p, "%s/Loops/MDR Test Beat 120 bpm.wav", PR_PLUG);
        char t2[PR_TEXT_MAX]; pr_state_set_loop(t, p, t2, sizeof t2);
        API.set_param(s, "state", t2); wait_loaded(s);
        int bad = 0;   /* every value in the file is the value now (as a float: C prints 0.35 as 0.349999994) */
        for (const char *l = t2; *l;) {
            const char *e = strchr(l, '\n'); char line[256]; int n = e ? (int)(e - l) : (int)strlen(l);
            snprintf(line, sizeof line, "%.*s", n, l);
            char *eq = strchr(line, '=');
            if (eq) { *eq = 0; int i = idx_of(line);
                      if (i >= 0 && strcmp(line, "src") && s->val[i] != (float)strtod(eq + 1, NULL)) { if (!bad++) CHECK(0, "%s: file %s, now %.9g", line, eq + 1, s->val[i]); } }
            l = e ? e + 1 : l + n;
        }
        CHECK(!bad && !strcmp(s->cur_path, p), "a state written by the build tool loads as a project would (%d values differ)", bad);
        (void)back;
    }

    API.destroy(s);
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", PR_ROOT); sh(cmd);
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s plugin_dir [skin_ppm_dir]\n", argv[0]); return 2; }
    test_markers(argc > 2 ? argv[2] : NULL);
    test_browser();
    test_mask();
    test_turn();
    test_touch();
    test_threads(argv[1]);
    test_presets(argv[1]);
    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
    return fails != 0;
}
