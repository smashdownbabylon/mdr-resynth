/* Offline screen mock-ups: run the real plugin adapter (mdr_vst.c through engine.h) with an ideal 128 BPM host, then
 * draw the MDR screen pages to PPM files.
 *   render_ui <plugin_dir> <out_dir> [anim_page anim_frames] [key=value ...]
 * plugin_dir holds mdr_paths.conf and Loops/ like the installed plugin. Writes page_<n>.ppm (n = 0..6) at bar 13.5,
 * browse_<k>.ppm (the loop browser), presets_<k>.ppm (the PRESETS page: list, replace box, keyboard),
 * and with anim_page, anim_<page>_<i>.ppm: frames at 15 fps of real time from the same point. */
#include "engine.h"
#include "../src/mdr_ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void mdr_vst_ui_fill(void *p, mdr_ui_t *u);

static int write_ppm(const char *path, const g_canvas_t *c) {
    FILE *f = fopen(path, "wb"); if (!f) return -1;
    fprintf(f, "P6\n%d %d\n255\n", c->w, c->h);
    for (int i = 0; i < c->w * c->h; i++) { uint32_t p = c->px[i]; fputc((p >> 16) & 255, f); fputc((p >> 8) & 255, f); fputc(p & 255, f); }
    fclose(f); return 0;
}

static const mpc_engine_t *E; static void *I;
static double ppq; static const double BPM = 128;
static void run_beats(double beats) {
    int16_t out[2 * 128];
    double bpb = BPM / 60.0 / 44100.0 * 128;
    long blocks = (long)(beats / bpb + 0.5);
    for (long b = 0; b < blocks; b++) { E->song_pos(I, ppq, BPM, 1, 128); E->render(I, out, 128); ppq += bpb; }
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: %s plugin_dir out_dir [anim_page frames]\n", argv[0]); return 2; }
    char loops[1024]; snprintf(loops, sizeof loops, "%s/Loops", argv[1]);
    E = mpc_engine(); I = E->create(loops);
    if (!I) return 1;
    int na = 0;   /* key=value arguments: parameters set before playing; the rest are positional */
    for (int i = 3; i < argc; i++) {
        char *eq = strchr(argv[i], '=');
        if (eq) { char k[64]; snprintf(k, sizeof k, "%.*s", (int)(eq - argv[i]), argv[i]); E->set_param(I, k, eq + 1); }
        else argv[3 + na++] = argv[i];
    }
    argc = 3 + na;
    static mdr_ui_t u;
    uint32_t *px = malloc(sizeof(uint32_t) * UI_W * UI_H);
    g_canvas_t c = { px, UI_W, UI_H, UI_W };
    run_beats(12 * 4 + 5.5);   /* into the 4th cycle of a 4-bar buffer, mid bar 2: the LFOs have moved */
    /* the selected card on each page, as if that control had just been turned */
    static const char *SEL[UI_PAGES] = { "src", "o1_amt", "o3_prob", "l1_bars", "r2_amt", "r5_src", "" };
    char path[1200];
    for (int pg = 0; pg < UI_PAGES; pg++) {
        memset(&u, 0, sizeof u);
        mdr_vst_ui_fill(I, &u);
        u.sel = -1;
        for (int i = 0; i < MP_N; i++) if (!strcmp(MP[i].key, SEL[pg])) u.sel = i;
        mdr_ui_draw(&c, &u, pg); mdr_ui_finish(&c);
        snprintf(path, sizeof path, "%s/page_%d.ppm", argv[2], pg);
        if (write_ppm(path, &c)) return 1;
    }
    {   /* the loop browser over page 0: at the playing file's folder, and one up */
        br_t b; memset(&b, 0, sizeof b);
        for (int k = 0; k < 2; k++) {
            memset(&u, 0, sizeof u); mdr_vst_ui_fill(I, &u); u.sel = -1;
            mdr_ui_draw(&c, &u, 0);
            br_open_at(&b, u.path, BR_ROWS); if (k == 1) br_up(&b);
            mdr_ui_draw_browser(&c, &b, u.path); mdr_ui_finish(&c);
            snprintf(path, sizeof path, "%s/browse_%d.ppm", argv[2], k);
            if (write_ppm(path, &c)) return 1;
        }
        br_free(&b);
    }
    {   /* the PRESETS page: the factory presets plus a few made-up user ones (written to <out_dir>/user_presets), then
         * the same with the replace box and with the keyboard */
        static pp_t pp; memset(&pp, 0, sizeof pp); pp.kb_hot = -1;
        char fac[1100], usr[1100]; snprintf(fac, sizeof fac, "%s/Presets", argv[1]); snprintf(usr, sizeof usr, "%s/user_presets", argv[2]);
        static const char *NM[] = { "AMEN CHOPS", "BROKEN RADIO BEAT", "DUSTY 90 BPM", "GHOST SNARES", "HALF TIME ROLL", "SLOW EVOLVE 2" };
        for (int i = 0; i < 6; i++) { char f[1200]; pr_user_path(usr, NM[i], f, sizeof f); pr_write(f, "MDR 2\n"); }
        pr_scan(&pp.list, fac, usr);
        pp.sel = pr_find(&pp.list, "DUSTY 90 BPM"); snprintf(pp.loaded, sizeof pp.loaded, "DUSTY 90 BPM");
        snprintf(pp.msg, sizeof pp.msg, "SAVED DUSTY 90 BPM");
        for (int k = 0; k < 3; k++) {
            memset(&u, 0, sizeof u); mdr_vst_ui_fill(I, &u); u.sel = -1;
            mdr_ui_draw(&c, &u, UI_PAGE_PRESETS);
            if (k == 1) { pp.confirm = PP_CONFIRM_SAVE; pp.msg[0] = 0; snprintf(pp.target, sizeof pp.target, "DUSTY 90 BPM"); }
            if (k == 2) { pp.confirm = PP_CONFIRM_NONE; pp.kb = PP_KB_NEW; snprintf(pp.kb_text, sizeof pp.kb_text, "MDR TEST BEAT 120"); pp.kb_hot = 14; }
            mdr_ui_draw_presets(&c, &pp); mdr_ui_finish(&c);
            snprintf(path, sizeof path, "%s/presets_%d.ppm", argv[2], k);
            if (write_ppm(path, &c)) return 1;
        }
    }
    if (argc >= 5) {
        int pg = atoi(argv[3]), nf = atoi(argv[4]);
        for (int f = 0; f < nf; f++) {
            memset(&u, 0, sizeof u);
            mdr_vst_ui_fill(I, &u);
            u.sel = -1;
            for (int i = 0; i < MP_N; i++) if (!strcmp(MP[i].key, SEL[pg])) u.sel = i;
            mdr_ui_draw(&c, &u, pg);
            snprintf(path, sizeof path, "%s/anim_%d_%03d.ppm", argv[2], pg, f);
            if (write_ppm(path, &c)) return 1;
            run_beats(BPM / 60.0 / 15.0);
        }
    }
    E->destroy(I);
    free(px);
    return 0;
}
