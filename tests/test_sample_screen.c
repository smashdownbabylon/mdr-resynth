/* MDR Resynth's page on the MPC Sample, driven the way Melodee does: a small VST2 host with a running transport loads the
 * built plugin, turns the pots, wheel and buttons, checks what comes back and writes the pictures.
 *   test_sample_screen <plugin library> <out_dir> [bench]
 * The library's folder holds mdr_paths.conf (a loops= folder with a second loop in it) and Loops/. */
#define VSTPluginMain unused_main   /* the wrapper's VST2 types */
#include "vst2_wrap.c"
#undef VSTPluginMain
#include "sample_screen.h"
#include <dlfcn.h>
#include <unistd.h>
const mpc_engine_t *mpc_engine(void) { return NULL; }

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static VstTimeInfo ti; static int has_screen = 1; static _Atomic int asked, ask_run, updates;
static intptr_t host(AEffect *e, int32_t op, int32_t i, intptr_t v, void *p, float o) {
    (void)e; (void)o;
    if (op == audioMasterGetTime) return (intptr_t)&ti;
    if (op == 37) return has_screen && !strcmp(p, SAMPLE_SCREEN_VST2_CANDO);
    if (op == 35 && i == SAMPLE_SCREEN_VST2) { asked++; if (v & SAMPLE_SCREEN_RUN) ask_run++; return 1; }
    if (op == audioMasterUpdateDisplay) updates++;
    return 0;
}
static AEffect *E; static const sample_screen_t *S;
static uint32_t px[320 * 240]; static sample_screen_frame_t F;
static const char *out; static double draw_worst, draw_sum; static int draws;
static void blocks(int n) {
    static float l[128], r[128]; float *o[2] = { l, r };
    for (int i = 0; i < n; i++) { E->processReplacing(E, NULL, o, 128); if (ti.flags & kVstTransportPlaying) ti.ppqPos += 128.0 / 44100 * ti.tempo / 60; }
}
static int draw(const char *name) {
    struct timespec a, b; clock_gettime(CLOCK_MONOTONIC, &a);
    int r = S->draw(E, &F);
    clock_gettime(CLOCK_MONOTONIC, &b);
    double ms = (b.tv_sec - a.tv_sec) * 1e3 + (b.tv_nsec - a.tv_nsec) / 1e6; draw_sum += ms; draws++; if (ms > draw_worst) draw_worst = ms;
    F.redraw_all = 0;
    if (name) {
        char p[1024]; snprintf(p, sizeof p, "%s/%s.ppm", out, name); FILE *f = fopen(p, "wb");
        fprintf(f, "P6\n%u %u\n255\n", F.width, F.height);
        for (uint32_t y = 0; y < F.height; y++) for (uint32_t x = 0; x < F.width; x++) { uint32_t c = px[y * F.stride + x]; fputc(c >> 16 & 255, f); fputc(c >> 8 & 255, f); fputc(c & 255, f); }
        fclose(f);
    }
    return r;
}
static void in(uint32_t kind, int v, int shift) { sample_screen_input_t i = { kind, v, shift }; S->input(E, &i); }
static int idx(const char *key) { for (int i = 0; i < NPARAMS; i++) if (!strcmp(PARAMS[i].key, key)) return i; return -1; }
static float unit(const char *key) { const param_t *p = &PARAMS[idx(key)]; float n = E->getParameter(E, idx(key)); return p->nopts ? n * (p->nopts - 1) : p->min + n * (p->max - p->min); }
static int controls_are(const char *a, const char *b, const char *c) {
    uint32_t id[3]; S->controls(E, id); const char *k[3] = { a, b, c };
    for (int i = 0; i < 3; i++) if (id[i] != (k[i] ? (uint32_t)idx(k[i]) : SAMPLE_SCREEN_NO_CONTROL)) return 0;
    return 1;
}
static void state_path(char *o, int n) { char *c = NULL; E->dispatcher(E, effGetChunk, 1, 0, &c, 0); const char *p = c ? strstr(c, "src_path=") : NULL; snprintf(o, n, "%s", p ? p + 9 : ""); o[strcspn(o, "\n")] = 0; }

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    out = argv[2];
    char user[1024]; snprintf(user, sizeof user, "%s", argv[1]); { char *sl = strrchr(user, '/'); snprintf(sl ? sl : user, 20, "/../user"); }
    void *lib = dlopen(argv[1], RTLD_NOW); if (!lib) { printf("%s\n", dlerror()); return 2; }
    AEffect *(*entry)(audioMasterCallback) = (AEffect * (*)(audioMasterCallback))dlsym(lib, "VSTPluginMain");
    ti.tempo = 128; ti.sampleRate = 44100; ti.timeSigNumerator = ti.timeSigDenominator = 4; ti.flags = kVstTempoValid | kVstPpqPosValid;

    has_screen = 0;   /* a host without screens (the MPC's own): the wrapper alone, nothing asked */
    if (argc < 4) { E = entry(host); blocks(50); CHECK(E->dispatcher(E, effCanDo, 0, 0, SAMPLE_SCREEN_VST2_CANDO, 0) != 1, "a screen offered to a host without any"); CHECK(!asked, "asked");
        /* MPC's preset column: one program, named after the preset in the project; choosing it changes nothing */
        char nm[64] = ""; char st[8192], *c = NULL; E->dispatcher(E, effGetProgramName, 0, 0, nm, 0);
        CHECK(E->numPrograms == 1 && !strcmp(nm, "NO PRESET"), "no preset: %d %s", E->numPrograms, nm);
        E->dispatcher(E, effGetChunk, 1, 0, &c, 0); snprintf(st, sizeof st, "%s", c);
        char *sp = strstr(st, "src_path="); char tail[1200]; snprintf(tail, sizeof tail, "%s", sp); snprintf(sp, 1300, "preset=ABCDEFGHIJKLMNOPQRSTUVWX\n%s", tail);
        updates = 0; E->dispatcher(E, effSetChunk, 1, (intptr_t)strlen(st) + 1, st, 0); blocks(50);
        CHECK(updates >= 1 && updates < 5, "MPC is asked to read the name again (%d)", updates);
        updates = 0; blocks(500); CHECK(!updates, "and only when it changes (%d)", updates);
        CHECK(E->dispatcher(E, effGetProgramNameIndexed, 0, -1, nm, 0) == 1 && !strcmp(nm, "ABCDEFGHIJKLMNOPQRSTUVW"), "named, cut to 23: %s", nm);
        E->dispatcher(E, effSetProgram, 0, 0, NULL, 0); c = NULL; E->dispatcher(E, effGetChunk, 1, 0, &c, 0);
        CHECK(!strcmp(c, st), "choosing the program changes nothing");
        E->dispatcher(E, effClose, 0, 0, NULL, 0); }
    has_screen = 1;
    E = entry(host); if (!E) return 2;
    CHECK(E->dispatcher(E, effCanDo, 0, 0, SAMPLE_SCREEN_VST2_CANDO, 0) == 1, "canDo");
    S = (const sample_screen_t *)E->dispatcher(E, 50, SAMPLE_SCREEN_VST2, 0, NULL, 0); if (!S) return 2;
    F = (sample_screen_frame_t){ px, 320, 218, 320, SAMPLE_SCREEN_PAGE, 1, 0x3fa9f5, 0, 0, 0, { 0 }, 1, { -1, -1, -1 } };
    blocks(4); CHECK(draw("00_stopped") == 1, "first draw"); CHECK(draw(NULL) == 0, "nothing changed, yet drawn");
    ti.flags |= kVstTransportPlaying; draw(NULL); blocks(80); draw(NULL); asked = 0; blocks(2600); CHECK(asked > 150 && asked < 230, "draws asked while playing: %d", asked);
    CHECK(draw("01_loop") == 1, "playing"); CHECK(controls_are("src_bars", "res", "level"), "LOOP's pots");
    if (argc > 3) {
        for (int i = 0; i < 400; i++) { blocks(14); if (i % 40 == 0) in(SAMPLE_SCREEN_STEP, 1, 0); draw(NULL); }
        printf("draw: %.2f ms mean, %.2f ms worst of %d\n", draw_sum / draws, draw_worst, draws); return 0;
    }
    /* pots are absolute while the page is in view: every position of a sweep lands on its own value */
    E->setParameter(E, idx("res"), 1); CHECK(lroundf(unit("res")) == 7, "res %g", unit("res"));
    for (int v = 127; v >= 0; v--) { E->setParameter(E, idx("res"), v / 127.0f); CHECK(lroundf(unit("res")) == lroundf(v / 127.0f * 7), "res at pot %d: %g", v, unit("res")); }
    E->setParameter(E, idx("res"), 1 / 7.0f); blocks(2);
    E->setParameter(E, idx("level"), 0.5f); blocks(2); CHECK(lroundf(unit("level")) == -30, "level %g", unit("level")); E->setParameter(E, idx("level"), 58 / 60.0f); blocks(2);
    draw(NULL); in(SAMPLE_SCREEN_WHEEL, -1, 1); blocks(2); CHECK(lroundf(unit("level")) == -3, "SHIFT + wheel steps the last turned: %g", unit("level"));
    in(SAMPLE_SCREEN_WHEEL, 1, 0); draw("02_slices"); CHECK(controls_are("slicing", "buf", "xfade"), "SLICES");
    in(SAMPLE_SCREEN_STEP, 1, 0); CHECK(controls_are("o1_type", "o1_prob", "o1_amt"), "OP 1");
    F.pots[1] = 100; F.pots_live[1] = 0; draw("03_op1"); F.pots[1] = -1;
    in(SAMPLE_SCREEN_WHEEL, 1, 0); draw("04_op1_zone"); CHECK(controls_are("o1_zs", "o1_zl", "o1_ze"), "OP 1 ZONE");
    in(SAMPLE_SCREEN_WHEEL, 1, 0); draw("05_op1_shape"); CHECK(controls_are("o1_shp", NULL, NULL), "OP 1 SHAPE");
    for (int i = 0; i < 4; i++) in(SAMPLE_SCREEN_STEP, 1, 0);
    draw("06_lfo1"); CHECK(controls_are("l1_wave", "l1_bars", "l1_depth"), "LFO 1");
    for (int i = 0; i < 4; i++) in(SAMPLE_SCREEN_STEP, 1, 0);
    draw("07_route1"); CHECK(controls_are("r1_src", "r1_dst", "r1_amt"), "ROUTE 1");
    in(SAMPLE_SCREEN_STEP, 1, 0); draw("16_presets_group"); CHECK(controls_are(NULL, NULL, NULL), "PRESETS has no pots");
    in(SAMPLE_SCREEN_STEP, 1, 0); CHECK(controls_are("src_bars", "res", "level"), "round to LOOP");
    E->setParameter(E, idx("buf"), 1); blocks(2);   /* 16 bars: four in view */
    draw("08_long"); E->setParameter(E, idx("buf"), 0); blocks(2);
    /* the loop list: opens on the loop folder, loads on push even though no block has run, stays open */
    in(SAMPLE_SCREEN_PUSH, 1, 0); draw("09_list"); CHECK(controls_are(NULL, NULL, NULL), "pots idle over the list");
    in(SAMPLE_SCREEN_WHEEL, 1000, 0); ask_run = 0;
    in(SAMPLE_SCREEN_PUSH, 1, 0);   /* the last one */
    for (int i = 0; i < 300 && !ask_run; i++) usleep(10000);
    CHECK(ask_run > 0, "the loaded loop asks for a block"); blocks(4); draw("10_list_loaded");
    char path[1024]; state_path(path, sizeof path); CHECK(strstr(path, "/Breaks/Some loop 9"), "loaded %s", path);
    in(SAMPLE_SCREEN_STEP, -1, 0); draw("11_list_up"); in(SAMPLE_SCREEN_STEP, 1, 0); blocks(800); draw("12_new_loop");
    CHECK(controls_are("src_bars", "res", "level"), "back on the page");
    /* a project saved with the built-in loop from another session's RAM copy of the plug-in folder loads this copy's,
       so the list opens on the first loop folder again */
    { char *c = NULL; E->dispatcher(E, effGetChunk, 1, 0, &c, 0); char st[8192]; snprintf(st, sizeof st, "%s", c);
      char *sp = strstr(st, "src_path="); *sp = 0;
      strcat(st, "src_path=/run/melodee-plugins/stage/e1-2/plug/Loops/MDR Test Beat 120 bpm.wav\n");
      E->dispatcher(E, effSetChunk, 1, (intptr_t)strlen(st) + 1, st, 0); blocks(4);
      for (int i = 0; i < 300; i++) { state_path(path, sizeof path); if (strstr(path, "Test Beat")) break; usleep(10000); }
      CHECK(strstr(path, "/build/cmp/plug/Loops/MDR Test Beat 120 bpm.wav") && !strstr(path, "/run/"), "stale built-in path now %s", path);
      in(SAMPLE_SCREEN_PUSH, 1, 0); draw("15_list_after_stale"); in(SAMPLE_SCREEN_STEP, 1, 0); }
    /* presets: - from LOOP reaches them; save new, change, save over, load, a factory one */
    { char f1[1200], f2[1200]; snprintf(f1, sizeof f1, "%s/MDR TEST BEAT 120 BPM.mdr", user); snprintf(f2, sizeof f2, "%s/MDR TEST BEAT 120 BPM 2.mdr", user);
      in(SAMPLE_SCREEN_STEP, -1, 0); in(SAMPLE_SCREEN_PUSH, 1, 0); draw("17_presets"); CHECK(controls_are(NULL, NULL, NULL), "pots idle over the presets");
      E->setParameter(E, idx("res"), 3 / 7.0f); blocks(2);
      in(SAMPLE_SCREEN_STEP, -1, 0); draw("18_save_new"); in(SAMPLE_SCREEN_STEP, 1, 0); CHECK(access(f1, F_OK), "+ cancels, nothing saved");
      in(SAMPLE_SCREEN_STEP, -1, 0); in(SAMPLE_SCREEN_WHEEL, 5, 0); in(SAMPLE_SCREEN_PUSH, 1, 0); CHECK(access(f1, F_OK), "CANCEL saves nothing");
      in(SAMPLE_SCREEN_STEP, -1, 0); in(SAMPLE_SCREEN_PUSH, 1, 0); draw("19_saved"); CHECK(!access(f1, F_OK), "NEW saved %s", f1);
      float r0 = unit("res"); E->setParameter(E, idx("res"), 1); blocks(2); CHECK(unit("res") != r0, "changed");
      in(SAMPLE_SCREEN_PUSH, 1, 0); blocks(4); CHECK(unit("res") == r0, "push loads the saved sound: %g %g", unit("res"), r0);
      E->setParameter(E, idx("res"), 1); blocks(2); float r1 = unit("res");
      in(SAMPLE_SCREEN_STEP, -1, 0); draw("20_save_over"); in(SAMPLE_SCREEN_PUSH, 1, 0);   /* OVER is first */
      CHECK(access(f2, F_OK), "OVER makes no second file");
      E->setParameter(E, idx("res"), 0); blocks(2); in(SAMPLE_SCREEN_PUSH, 1, 0); blocks(4); CHECK(unit("res") == r1, "saved over: %g %g", unit("res"), r1);
      in(SAMPLE_SCREEN_STEP, -1, 0); in(SAMPLE_SCREEN_WHEEL, 1, 0); in(SAMPLE_SCREEN_PUSH, 1, 0); CHECK(!access(f2, F_OK), "NEW beside it");
      in(SAMPLE_SCREEN_WHEEL, -100, 0); in(SAMPLE_SCREEN_PUSH, 1, 0); blocks(4); draw("21_factory");
      char *c = NULL; E->dispatcher(E, effGetChunk, 1, 0, &c, 0); CHECK(strstr(c, "\npreset=DEMO EVOLVE\n") != NULL, "the project names the factory preset");
      in(SAMPLE_SCREEN_STEP, 1, 0); draw("22_loaded_group"); in(SAMPLE_SCREEN_STEP, 1, 0); CHECK(controls_are("src_bars", "res", "level"), "+ closes, + again: LOOP"); }
    /* the smallest page a host may give, and a strip */
    F.width = 240; F.height = 160; F.redraw_all = 1; draw("13_small"); in(SAMPLE_SCREEN_PUSH, 1, 0); draw(NULL); in(SAMPLE_SCREEN_STEP, 1, 0);
    F.height = 96; F.area = SAMPLE_SCREEN_STRIP; F.redraw_all = 1; draw("14_strip");
    E->dispatcher(E, effClose, 0, 0, NULL, 0);
    printf("%d checks, %d failed; draw %.2f ms mean, %.2f worst\n", checks, fails, draw_sum / draws, draw_worst);
    return fails != 0;
}
