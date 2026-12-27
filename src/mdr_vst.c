/* MDR Resynth: the mpc-vst-plugins engine adapter (wrapper/engine.h) around the core in mdr_engine.c.
 *
 * Parameters (src/mdr_params.h, generated) are kept here as values and applied to the core. Loops are WAV/FLAC files
 * found under the folders in "<plugin>/mdr_paths.conf" (default: /nvme/MPC Documents/MDR Resynth/Loops, then the
 * plugin's own Loops folder); a worker thread decodes them, the audio thread only swaps a pointer.
 * Presets (mdr_preset.h): the saved-project state as a file; the screen's PRESETS page loads and saves them through the
 * hooks at the end of this file. User presets: "presets=<folder>" in mdr_paths.conf, default
 * /nvme/MPC Documents/MDR Resynth/Presets; factory presets: the plugin's own Presets folder.
 * Pads: note 36 (C1) and up hold slice 0, 1, 2, ... while held (quantized to the next step, or at once).
 * Diagnostics: a file "<plugin>/diag.on" makes the worker write the host's song position once a second to
 * "<plugin>/mdr.log" (never from the audio thread). Without it only create/load lines are written.
 * Screen (built with MDR_UI): the overlay thread (mdr_overlay.c) shows one instance, the one last created or edited.
 * It copies what it draws under `snap`, a short priority-inheriting lock that the engine calls (render, song_pos, midi,
 * set_param) also take, so it never reads a half-applied change; the drawing itself runs on the copy, outside the lock. */
#define _GNU_SOURCE
#include "engine.h"
#include "mdr.h"
#include "mdr_params.h"
#define DR_WAV_IMPLEMENTATION
#include "dr_wav.h"
#define DR_FLAC_IMPLEMENTATION
#include "dr_flac.h"
#include <dirent.h>
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MDR_VERSION "0.9.2"
#define MAX_FILES 999
#define MAX_SECONDS 300
#define BLK 128
#define PEAKS 2048   /* = UI_PEAKS (mdr_ui.h) */

typedef struct {
    mdr_t *m;
    float val[MP_N];
    char plug_dir[512];
    char dirs[4][512]; int ndirs;
    char user_presets[512];
    char *files[MAX_FILES]; int nfiles;
    /* files[]: the audio files in the loaded file's folder (the Loop knob steps through them); replaced by the worker,
     * under snap, after each load from another folder */
    /* values to report to MPC (mpc_engine_changed), one flag per param (atomic): ones the plugin changed itself (src),
     * and every option or whole-number value a host write stepped. On the XL the data wheel sends MPC's own position
     * +-0.01 and ignores what getParameter reads back (trace 2026-12-11), so after the wrapper steps a whole value
     * MPC's position must be set to it, or the next click is judged against a position far from the value (a click down
     * counted as up, values out of reach). */
    unsigned char chg[MP_N];
    char cur_path[1024];
    char preset[32];   /* the preset the sound came from, "" none: shown on the PRESETS page, saved with the project */
    unsigned preset_gen;   /* counts its changes, for MPC's own preset column */

    pthread_t th; int th_ok;
    pthread_mutex_t mu; pthread_cond_t cv;
    int quit;
    char want_path[1024]; int want_gen, done_gen;
    mdr_source_t *ready; double ready_bpm_hint; char ready_path[1024];   /* worker -> audio (under mu, trylock on audio) */
    mdr_source_t *retire;                                              /* audio -> worker */
    double src_secs, name_bpm, auto_bars;
    int held_note;
    double host_bpm;
    /* diagnostics: written by the audio thread, read by the worker */
    volatile double d_ppq, d_bpm; volatile int d_playing; volatile unsigned long d_blocks;
    /* screen */
    pthread_mutex_t snap;                                  /* see the top of the file */
    float pk_mn[PEAKS], pk_mx[PEAKS]; int pk_n; unsigned pk_gen;   /* the playing loop's outline (under snap) */
    float rpk_mn[PEAKS], rpk_mx[PEAKS]; int rpk_n;         /* the loaded loop's outline, with `ready` (under mu) */
    int sel;                                               /* the last parameter changed or tapped, -1 none */
    double quiet_until;                                    /* changes before this (a project loading) don't select */
    void *next;                                            /* the instance list (screen) */
    void (*wake)(void *); void *wake_ctx;                  /* asks the host to run a block and draw (mdr_inst_on_wake) */
} inst_t;

static int idx_of(const char *key) { for (int i = 0; i < MP_N; i++) if (!strcmp(MP[i].key, key)) return i; return -1; }
static float V(inst_t *s, const char *key) { int i = idx_of(key); return i < 0 ? 0 : s->val[i]; }
static int VI(inst_t *s, const char *key) { return (int)lroundf(V(s, key)); }

#ifdef MPC_DESKTOP   /* the desktop VST3 (desktop/): the user's own folder, and nothing written inside the signed bundle */
#include "mdr_desktop.h"
#include "mdr_preset.h"
#ifdef __x86_64__
#include <xmmintrin.h>
#endif
#endif
static void logf_(inst_t *s, const char *fmt, ...) {
#ifdef MPC_DESKTOP
    (void)s; char p[600]; mdr_desktop_log(p, sizeof p);
#else
    char p[600]; snprintf(p, sizeof p, "%s/mdr.log", s->plug_dir);
#endif
    FILE *f = fopen(p, "a"); if (!f) return;
    time_t t = time(NULL); struct tm tm; gmtime_r(&t, &tm);
    fprintf(f, "%04d-%02d-%02dT%02d:%02d:%02dZ ", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f); fclose(f);
}

/* ---------------- loop files ---------------- */

static int is_audio(const char *n) {
    const char *e = strrchr(n, '.');
    return e && (!strcasecmp(e, ".wav") || !strcasecmp(e, ".flac"));
}
static void scan(inst_t *s, const char *dir, int depth) {
    DIR *d = opendir(dir); if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) && s->nfiles < MAX_FILES) {
        if (e->d_name[0] == '.') continue;
        char p[1024]; if (snprintf(p, sizeof p, "%s/%s", dir, e->d_name) >= (int)sizeof p) continue;
        struct stat st; if (stat(p, &st)) continue;
        if (S_ISDIR(st.st_mode)) { if (depth < 3) scan(s, p, depth + 1); }
        else if (S_ISREG(st.st_mode) && is_audio(e->d_name)) s->files[s->nfiles++] = strdup(p);
    }
    closedir(d);
}
static int cmpstr(const void *a, const void *b) { return strcasecmp(*(char *const *)a, *(char *const *)b); }
/* v (1-based, any size) round n: 0 .. n-1 */
static int wrapi(int v, int n) { return n > 0 ? (((v - 1) % n) + n) % n : 0; }
static int cur_file(inst_t *s) { return s->nfiles ? wrapi(VI(s, "src"), s->nfiles) : -1; }
/* the audio files of path's folder, sorted, into a new array (*out: free each and it); the count */
static int list_folder(const char *path, char ***out) {
    char d[1024]; snprintf(d, sizeof d, "%s", path);
    char *sl = strrchr(d, '/');
    *out = NULL;
    if (!sl) return 0;
    *sl = 0;
    char **f = calloc(MAX_FILES, sizeof *f); int n = 0;
    if (!f) return 0;
    DIR *dd = opendir(d);
    if (dd) {
        struct dirent *e;
        while ((e = readdir(dd)) && n < MAX_FILES) {
            if (e->d_name[0] == '.' || !is_audio(e->d_name)) continue;
            char p[1024]; if (snprintf(p, sizeof p, "%s/%s", d, e->d_name) >= (int)sizeof p) continue;
            struct stat st; if (stat(p, &st) || !S_ISREG(st.st_mode)) continue;
            if (!(f[n] = strdup(p))) break;
            n++;
        }
        closedir(dd);
        qsort(f, (size_t)n, sizeof *f, cmpstr);
    }
    *out = f; return n;
}
/* point the Loop value at path in the list (under snap) */
static void point_at(inst_t *s, const char *path) {
    for (int i = 0; i < s->nfiles; i++) if (!strcmp(s->files[i], path)) {
        int si = idx_of("src");
        if (s->val[si] != (float)(i + 1)) { s->val[si] = (float)(i + 1); __atomic_store_n(&s->chg[si], 1, __ATOMIC_RELEASE); }
    }
}
/* swap in a folder's list (under snap): the old entries go to *old (n_old), to free outside the lock */
static void set_list(inst_t *s, char **f, int n, char **old, int *n_old) {
    memcpy(old, s->files, sizeof(char *) * (size_t)s->nfiles); *n_old = s->nfiles;
    memcpy(s->files, f, sizeof(char *) * (size_t)n); s->nfiles = n;
}
static int same_folder(const char *a, const char *b) {
    const char *x = strrchr(a, '/'), *y = strrchr(b, '/');
    return x && y && x - a == y - b && !strncmp(a, b, (size_t)(x - a));
}

static void scan_all(inst_t *s) {
    for (int i = 0; i < s->ndirs; i++) {
        int from = s->nfiles;
        scan(s, s->dirs[i], 0);
        qsort(s->files + from, s->nfiles - from, sizeof(char *), cmpstr);   /* each folder sorted, folders in conf order */
    }
    if (s->nfiles) {   /* the first loop found; the list is then its folder's */
        char first[1024]; snprintf(first, sizeof first, "%s", s->files[0]);
        char **f; int n = list_folder(first, &f);
        if (n) {
            for (int i = 0; i < s->nfiles; i++) free(s->files[i]);
            memcpy(s->files, f, sizeof(char *) * (size_t)n); s->nfiles = n;
            point_at(s, first);
        }
        free(f);
    }
}
static void read_conf(inst_t *s) {
#ifdef MPC_DESKTOP
    char p[600]; mdr_desktop_folder("mdr_paths.conf", p, sizeof p);
#else
    char p[600]; snprintf(p, sizeof p, "%s/mdr_paths.conf", s->plug_dir);
#endif
    FILE *f = fopen(p, "r");
    if (f) {
        char line[600];
        while (fgets(line, sizeof line, f)) {
            line[strcspn(line, "\r\n")] = 0;
#ifdef _WIN32
            { char *v = strchr(line, '='), t[600]; if (v) { mdr_win_path(v + 1, t, sizeof t); snprintf(v + 1, sizeof line - (size_t)(v + 1 - line), "%s", t); } }
#endif
            if (!strncmp(line, "loops=", 6) && line[6] && s->ndirs < 3) snprintf(s->dirs[s->ndirs++], sizeof s->dirs[0], "%s", line + 6);
            else if (!strncmp(line, "presets=", 8) && line[8]) snprintf(s->user_presets, sizeof s->user_presets, "%s", line + 8);
        }
        fclose(f);
    }
#ifdef MPC_DESKTOP
    if (!*s->user_presets) mdr_desktop_folder("Presets", s->user_presets, sizeof s->user_presets);
    if (!s->ndirs) mdr_desktop_folder("Loops", s->dirs[s->ndirs++], sizeof s->dirs[0]);
#endif
    if (!*s->user_presets) snprintf(s->user_presets, sizeof s->user_presets, "%s", "/nvme/MPC Documents/MDR Resynth/Presets");
    if (!s->ndirs) snprintf(s->dirs[s->ndirs++], sizeof s->dirs[0], "%s", "/nvme/MPC Documents/MDR Resynth/Loops");
    snprintf(s->dirs[s->ndirs++], sizeof s->dirs[0], "%s/Loops", s->plug_dir);
}
static const char *base(const char *p) { const char *b = strrchr(p, '/'); return b ? b + 1 : p; }

/* "... 108 bpm ...", "108bpm", "_108BPM" -> 108; 0 when there is none */
static double bpm_from_name(const char *n) {
    char low[512]; int i = 0;
    for (; n[i] && i < 511; i++) low[i] = (char)((n[i] >= 'A' && n[i] <= 'Z') ? n[i] + 32 : n[i]);
    low[i] = 0;
    for (char *p = strstr(low, "bpm"); p; p = strstr(p + 3, "bpm")) {
        char *q = p; while (q > low && q[-1] == ' ') q--;
        char *d = q; while (d > low && ((d[-1] >= '0' && d[-1] <= '9') || d[-1] == '.')) d--;
        if (d < q) { double b = atof(d); if (b >= 40 && b <= 300) return b; }
    }
    return 0;
}

static mdr_source_t *decode(const char *path, double *secs) {
    unsigned ch = 0, sr = 0; drwav_uint64 n = 0; float *pcm = NULL;
    const char *e = strrchr(path, '.');
    int flac = e && !strcasecmp(e, ".flac");
    if (flac) { drflac_uint64 fn = 0; pcm = drflac_open_file_and_read_pcm_frames_f32(path, &ch, &sr, &fn, NULL); n = fn; }
    else pcm = drwav_open_file_and_read_pcm_frames_f32(path, &ch, &sr, &n, NULL);
#define PCM_FREE(x) do { if (flac) drflac_free((x), NULL); else drwav_free((x), NULL); } while (0)
    if (!pcm || !ch || !sr || !n) { if (pcm) PCM_FREE(pcm); return NULL; }
    if (n > (drwav_uint64)sr * MAX_SECONDS) n = (drwav_uint64)sr * MAX_SECONDS;
    float *l = malloc(sizeof(float) * n), *r = malloc(sizeof(float) * n);
    mdr_source_t *src = NULL;
    if (l && r) {
        for (drwav_uint64 i = 0; i < n; i++) { l[i] = pcm[i * ch]; r[i] = pcm[i * ch + (ch > 1)]; }
        src = mdr_source_build(l, r, (int)n, (int)sr);
        *secs = (double)n / sr;
    }
    free(l); free(r); PCM_FREE(pcm);
#undef PCM_FREE
    return src;
}

static void *worker(void *arg) {
    inst_t *s = arg;
    char diag[600]; snprintf(diag, sizeof diag, "%s/diag.on", s->plug_dir);
    unsigned long last_blocks = 0;
    pthread_mutex_lock(&s->mu);
    while (!s->quit) {
        if (s->retire) { mdr_source_t *o = s->retire; s->retire = NULL; pthread_mutex_unlock(&s->mu); mdr_source_free(o); pthread_mutex_lock(&s->mu); }
        if (s->want_gen != s->done_gen && !s->ready) {
            int gen = s->want_gen; char path[1024]; snprintf(path, sizeof path, "%s", s->want_path);
            pthread_mutex_unlock(&s->mu);
            double secs = 0; mdr_source_t *src = decode(path, &secs);
            logf_(s, "load %s: %s (%.3f s)", src ? "ok" : "FAILED", path, secs);
            if (src) {   /* the Loop knob now steps through this file's folder (listed outside the locks) */
                pthread_mutex_lock(&s->snap);
                int same = s->nfiles && same_folder(s->files[0], path);
                pthread_mutex_unlock(&s->snap);
                char **f = NULL; int n = same ? 0 : list_folder(path, &f), n_old = 0;
                static __thread char *old[MAX_FILES];
                pthread_mutex_lock(&s->snap);
                if (n) set_list(s, f, n, old, &n_old);
                point_at(s, path);
                pthread_mutex_unlock(&s->snap);
                for (int i = 0; i < n_old; i++) free(old[i]);
                free(f);
            }
            static __thread float mn[PEAKS], mx[PEAKS];
            int npk = src ? mdr_source_peaks_of(src, PEAKS, mn, mx) : 0;
            pthread_mutex_lock(&s->mu);
            s->done_gen = gen;
            if (src && gen == s->want_gen) {
                s->ready = src; s->ready_bpm_hint = secs; snprintf(s->ready_path, sizeof s->ready_path, "%s", path);
                memcpy(s->rpk_mn, mn, sizeof mn); memcpy(s->rpk_mx, mx, sizeof mx); s->rpk_n = npk;
            }
            else if (src) { pthread_mutex_unlock(&s->mu); mdr_source_free(src); pthread_mutex_lock(&s->mu); }
            void (*wake)(void *) = __atomic_load_n(&s->wake, __ATOMIC_ACQUIRE);
            if (wake) { pthread_mutex_unlock(&s->mu); wake(s->wake_ctx); pthread_mutex_lock(&s->mu); }
            continue;
        }
        struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts); ts.tv_sec += 1;
        pthread_cond_timedwait(&s->cv, &s->mu, &ts);
        if (!access(diag, F_OK) && s->d_blocks != last_blocks) {
            last_blocks = s->d_blocks;
            double ppq = s->d_ppq, bpm = s->d_bpm; int pl = s->d_playing;
            pthread_mutex_unlock(&s->mu);
            logf_(s, "diag: blocks %lu playing %d ppq %.4f bpm %.3f phrase %.3f", last_blocks, pl, ppq, bpm, mdr_position(s->m));
            pthread_mutex_lock(&s->mu);
        }
    }
    pthread_mutex_unlock(&s->mu);
    return NULL;
}

/* A loop saved from another copy of this plugin's own folder (Melodee runs plug-ins from a RAM copy whose
   name changes between sessions) points at the same file in this copy's folder. */
static void own_copy_path(const inst_t *s, const char *path, char *out, size_t n) {
    snprintf(out, n, "%s", path);
    const char *me = strrchr(s->plug_dir, '/');
    if (!me || !me[1] || !strncmp(path, s->plug_dir, strlen(s->plug_dir))) return;
    char key[600]; snprintf(key, sizeof key, "%s/Loops/", me);   /* "/<plugin folder>/Loops/" */
    const char *at = strstr(path, key);
    if (at && !strchr(at + strlen(key), '/')) snprintf(out, n, "%s/Loops/%s", s->plug_dir, at + strlen(key));
}

static void request_load(inst_t *s, const char *path) {
    if (!path || !*path || !strcmp(path, s->cur_path)) return;
    snprintf(s->cur_path, sizeof s->cur_path, "%s", path);
    pthread_mutex_lock(&s->mu);
    snprintf(s->want_path, sizeof s->want_path, "%s", path); s->want_gen++;
    pthread_cond_signal(&s->cv);
    pthread_mutex_unlock(&s->mu);
}

/* ---------------- applying parameters to the core ---------------- */

static double src_bars(inst_t *s) {
    static const double B[] = { 0, 1, 2, 4, 8, 16 };
    int o = VI(s, "src_bars");
    if (o > 0 && o < 6) return B[o];
    return s->auto_bars > 0 ? s->auto_bars : 2;
}
static void auto_bars(inst_t *s) {
    if (s->src_secs <= 0) { s->auto_bars = 0; return; }
    double bpm = s->name_bpm > 0 ? s->name_bpm : (s->host_bpm > 0 ? s->host_bpm : 120);
    double bars = s->src_secs * bpm / 240.0, best = 1;
    for (double c = 0.5; c <= 16; c *= 2) if (fabs(log2(bars / c)) < fabs(log2(bars / best))) best = c;   /* nearest power of two */
    s->auto_bars = best;
}
static void apply_structure(inst_t *s) {
    mdr_set_source_bars(s->m, src_bars(s));
    mdr_set_resolution(s->m, VI(s, "res"));
    static const int BUF[] = { 0, 1, 2, 4, 8, 16 };
    int b = VI(s, "buf"), bars = b > 0 && b < 6 ? BUF[b] : (int)lround(src_bars(s));
    mdr_set_buffer_bars(s->m, bars < 1 ? 1 : bars > 16 ? 16 : bars);
}
static void apply_protect(inst_t *s) {
    mdr_protect_clear(s->m);
    switch (VI(s, "prot")) {
    case 1: for (int b = 0; b < 16; b++) mdr_protect_set(s->m, b * 4, b * 4 + 0.25, 1); break;
    case 2: for (int b = 0; b < 32; b++) mdr_protect_set(s->m, b * 2, b * 2 + 0.25, 1); break;
    case 3: for (int b = 0; b < 64; b++) mdr_protect_set(s->m, b, b + 0.25, 1); break;
    case 4: mdr_protect_set(s->m, 0, 0.25, 1); break;
    /* 0.3 (appended) */
    case 5: for (int b = 0; b < 32; b++) mdr_protect_set(s->m, b * 2 + 1, b * 2 + 1.25, 1); break;              /* backbeats: 2 and 4 */
    case 6: for (int b = 0; b < 64; b++) mdr_protect_set(s->m, b + 0.5, b + 0.75, 1); break;                    /* off-beats: every "and" */
    case 7: for (int b = 0; b < 16; b++) { mdr_protect_set(s->m, b * 4, b * 4 + 0.25, 1);                         /* 1 + backbeats: 1, 2, 4 */
                                           mdr_protect_set(s->m, b * 4 + 1, b * 4 + 1.25, 1); mdr_protect_set(s->m, b * 4 + 3, b * 4 + 3.25, 1); } break;
    case 8: for (int b = 0; b < 16; b += 2) mdr_protect_set(s->m, b * 4, b * 4 + 4, 1); break;                  /* bars 1, 3, 5 ... whole */
    case 9: for (int b = 0; b < 16; b++) if (b % 4 != 3) mdr_protect_set(s->m, b * 4, b * 4 + 4, 1); break;      /* all but every 4th bar */
    case 10: for (int b = 0; b < 16; b++) if (b % 8 != 7) mdr_protect_set(s->m, b * 4, b * 4 + 4, 1); break;    /* all but every 8th bar */
    case 11: for (int b = 0; b < 16; b++) mdr_protect_set(s->m, b * 4 + 2, b * 4 + 4, 1); break;               /* second half of every bar */
    }
}
static void apply_op(inst_t *s, int i) {
    char k[16]; int n = i + 1;
#define OK(suffix) (snprintf(k, sizeof k, "o%d_%s", n, suffix), k)
    int type = VI(s, OK("type"));
    mdr_op_set_type(s->m, i, type);
    mdr_op_set_enabled(s->m, i, type != MDR_OP_NONE);
    mdr_op_set_param(s->m, i, MDR_P_PROB, V(s, OK("prob")));
    mdr_op_set_param(s->m, i, MDR_P_AMOUNT, V(s, OK("amt")));
    mdr_op_set_param(s->m, i, MDR_P_SHAPE, V(s, OK("shp")));
    int zs = VI(s, OK("zs")), zl = VI(s, OK("zl")), ze = VI(s, OK("ze"));
#undef OK
    static const double EV[] = { 0, 4, 8, 16, 32 };
    mdr_op_zone_rule(s->m, i, (zs - 1) * 0.25, zl * 0.25, ze > 0 && ze < 5 ? EV[ze] : 0);
}
static void apply_lfo(inst_t *s, int i) {
    char k[16]; int n = i + 1;
    snprintf(k, sizeof k, "l%d_wave", n); int w = VI(s, k);
    snprintf(k, sizeof k, "l%d_bars", n); int b = VI(s, k);
    snprintf(k, sizeof k, "l%d_depth", n); float d = V(s, k);
    snprintf(k, sizeof k, "l%d_phase", n); float ph = V(s, k);
    int nb = (int)(sizeof MP_LFO_BARS / sizeof *MP_LFO_BARS);
    mdr_lfo_set(s->m, i, w, MP_LFO_BARS[b < 0 ? 0 : b >= nb ? nb - 1 : b], ph, d, 0);
}
static void apply_route(inst_t *s, int r) {
    char k[16]; int n = r + 1;
    snprintf(k, sizeof k, "r%d_src", n); int src = VI(s, k);
    snprintf(k, sizeof k, "r%d_dst", n); int dst = VI(s, k);
    snprintf(k, sizeof k, "r%d_amt", n); float a = V(s, k) / 100;   /* whole percent */
    int op, prm;   /* the target list (tools/gen_params.py DESTS) */
    if (dst < 12) { op = dst / 3; prm = dst % 3; }
    else if (dst < 16) { op = dst - 12; prm = MDR_P_ZMOVE; }
    else if (dst == 16) { op = MDR_RT_GLOBAL; prm = MDR_G_LEVEL; }
    else if (dst == 17) { op = MDR_RT_GLOBAL; prm = MDR_G_SLICE; }
    else if (dst < 22) { op = MDR_RT_GLOBAL; prm = MDR_G_LFO_DEPTH + (dst - 18); }
    else if (dst < 26) { op = dst - 22; prm = MDR_P_ZEVERY; }
    else if (dst == 26) { op = MDR_RT_GLOBAL; prm = MDR_G_LOOPLEN; }
    else { op = MDR_RT_GLOBAL; prm = MDR_G_VARIATION; }
    mdr_route_set(s->m, r, src > 0, src - 1, op, prm, a);
}
static void apply_key(inst_t *s, const char *key) {
    if (!strcmp(key, "src_bars") || !strcmp(key, "res") || !strcmp(key, "buf")) apply_structure(s);
    else if (!strcmp(key, "seed")) mdr_set_seed(s->m, (uint64_t)VI(s, "seed"));
    else if (!strcmp(key, "aud")) mdr_set_audition(s->m, VI(s, "aud"));
    else if (!strcmp(key, "xfade")) mdr_set_xfade_ms(s->m, V(s, "xfade"));
    else if (!strcmp(key, "slicing")) mdr_set_slicing(s->m, VI(s, "slicing"));
    else if (!strcmp(key, "prot")) apply_protect(s);
    else if (key[0] == 'o' && key[2] == '_') apply_op(s, key[1] - '1');
    else if (key[0] == 'l' && key[2] == '_') apply_lfo(s, key[1] - '1');
    else if (key[0] == 'r' && key[2] == '_') apply_route(s, key[1] - '1');
    else if (!strcmp(key, "src")) {
        /* the loaded file's folder, round and round: the value is put back in range and MPC told, so turning back always
         * steps back */
        int si = idx_of("src"), i = cur_file(s);
        if (i < 0) return;
        if (s->val[si] != (float)(i + 1)) { s->val[si] = (float)(i + 1); __atomic_store_n(&s->chg[si], 1, __ATOMIC_RELEASE); }
        if (strcmp(s->files[i], s->cur_path)) request_load(s, s->files[i]);
    }
}
static void apply_all(inst_t *s) {
    apply_structure(s); apply_protect(s);
    mdr_set_seed(s->m, (uint64_t)VI(s, "seed")); mdr_set_audition(s->m, VI(s, "aud"));
    mdr_set_xfade_ms(s->m, V(s, "xfade")); mdr_set_slicing(s->m, VI(s, "slicing"));
    for (int i = 0; i < MP_NOPS; i++) apply_op(s, i);
    for (int i = 0; i < MP_NLFO; i++) apply_lfo(s, i);
    for (int i = 0; i < MP_NROUTE; i++) apply_route(s, i);
}

/* a value from the host or a saved state: finite, clamped, whole where the param is whole */
static int store(inst_t *s, int i, const char *val) {
    char *end; double v = strtod(val, &end);
    if (end == val || !isfinite(v)) return 0;
    if (v < MP[i].min) v = MP[i].min;
    if (v > MP[i].max) v = MP[i].max;
    if (MP[i].nopts || MP[i].is_int) v = floor(v + 0.5);
    s->val[i] = (float)v;
    return 1;
}

/* ---------------- engine.h ---------------- */

static double mono_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
static void snap_init(pthread_mutex_t *m) {
    pthread_mutexattr_t a; pthread_mutexattr_init(&a);
    pthread_mutexattr_setprotocol(&a, PTHREAD_PRIO_INHERIT);   /* audio waiting on the screen's copy lends it priority */
    pthread_mutex_init(m, &a); pthread_mutexattr_destroy(&a);
}
#ifdef MDR_UI
static void ui_add(inst_t *s);
static void ui_remove(inst_t *s);
static void ui_touched(inst_t *s);
#else
static void ui_add(inst_t *s) { (void)s; }
static void ui_remove(inst_t *s) { (void)s; }
static void ui_touched(inst_t *s) { (void)s; }
#endif

static void *create(const char *data_dir) {
    inst_t *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->m = mdr_create(1);
    if (!s->m) { free(s); return NULL; }
    if (data_dir) {   /* data_dir = <plugin folder>/Loops (vst.json MODULE_SUBDIR) */
        snprintf(s->plug_dir, sizeof s->plug_dir, "%s", data_dir);
        char *sl = strrchr(s->plug_dir, '/'); if (sl) *sl = 0;
    } else snprintf(s->plug_dir, sizeof s->plug_dir, "/tmp");
    for (int i = 0; i < MP_N; i++) s->val[i] = MP[i].def;
    s->held_note = -1; s->host_bpm = 0; s->sel = -1; s->quiet_until = mono_s() + 1.5;
    pthread_mutex_init(&s->mu, NULL); pthread_cond_init(&s->cv, NULL); snap_init(&s->snap);
    read_conf(s); scan_all(s);
    logf_(s, "create MDR Resynth %s: %d loop files (%s; %s)", MDR_VERSION, s->nfiles, s->dirs[0], s->ndirs > 1 ? s->dirs[1] : "");
    if (s->nfiles) {   /* the first loop loads here, so a new instance plays at once (create is not on the audio thread) */
        double secs = 0; mdr_source_t *src = decode(s->files[0], &secs);
        if (src) {
            s->pk_n = mdr_source_peaks_of(src, PEAKS, s->pk_mn, s->pk_mx); s->pk_gen = 1;
            mdr_source_free(mdr_set_source(s->m, src));
            snprintf(s->cur_path, sizeof s->cur_path, "%s", s->files[0]);
            s->src_secs = secs; s->name_bpm = bpm_from_name(base(s->files[0])); auto_bars(s);
        }
        logf_(s, "load %s: %s (%.3f s)", src ? "ok" : "FAILED", s->files[0], secs);
    }
    apply_all(s);
    s->th_ok = !pthread_create(&s->th, NULL, worker, s);
    ui_add(s);
    return s;
}

static void destroy(void *p) {
    inst_t *s = p;
    ui_remove(s);   /* first: the screen stops reading it */
    if (s->th_ok) { pthread_mutex_lock(&s->mu); s->quit = 1; pthread_cond_signal(&s->cv); pthread_mutex_unlock(&s->mu); pthread_join(s->th, NULL); }
    mdr_source_free(s->ready); mdr_source_free(s->retire);
    mdr_source_free(mdr_set_source(s->m, NULL));
    mdr_destroy(s->m);
    for (int i = 0; i < s->nfiles; i++) free(s->files[i]);
    pthread_mutex_destroy(&s->mu); pthread_cond_destroy(&s->cv); pthread_mutex_destroy(&s->snap);
    logf_(s, "destroy");
    free(s);
}

static void midi_locked(inst_t *s, const uint8_t *msg, int len) {
    if (len < 2) return;
    uint8_t st = msg[0] & 0xf0;
    if (st == 0x90 && len >= 3 && msg[2] > 0) {
        if (msg[1] < 36) return;
        s->held_note = msg[1];
        mdr_manual_slice(s->m, (msg[1] - 36) % mdr_source_slices(s->m), VI(s, "pads") == 1);
    } else if ((st == 0x80 || (st == 0x90 && len >= 3 && msg[2] == 0)) && msg[1] == s->held_note) {
        s->held_note = -1; mdr_manual_slice(s->m, -1, 0);
    } else if (st == 0xb0 && len >= 3 && (msg[1] == 123 || msg[1] == 120)) {
        s->held_note = -1; mdr_manual_slice(s->m, -1, 0);
    }
}
static void midi(void *p, const uint8_t *msg, int len) {
    inst_t *s = p;
    pthread_mutex_lock(&s->snap); midi_locked(s, msg, len); pthread_mutex_unlock(&s->snap);
}

/* the screen selects what was just changed: not while a project or preset is loading */
static void touched(inst_t *s, int i) {
    if (mono_s() < s->quiet_until) return;
    s->sel = i; ui_touched(s);
}
static void set_param_locked(inst_t *s, const char *key, const char *val) {
    if (!strcmp(key, "state")) {
        s->quiet_until = mono_s() + 1.5;
        int v1 = !strncmp(val, "MDR 1\n", 6);   /* 0.5 and older: level a 0..1 gain, route amounts -1..1 */
        if (!v1 && strncmp(val, "MDR 2\n", 6)) return;   /* not ours: keep the current sound */
        char path[1024] = "";
        s->preset[0] = 0; __atomic_add_fetch(&s->preset_gen, 1, __ATOMIC_RELEASE);
        const char *l = val + 6;
        while (*l) {
            const char *e = strchr(l, '\n'); size_t n = e ? (size_t)(e - l) : strlen(l);
            char line[1200]; if (n >= sizeof line) n = sizeof line - 1;
            memcpy(line, l, n); line[n] = 0;
            char *eq = strchr(line, '=');
            if (eq) {
                *eq = 0;
                if (!strcmp(line, "src_path")) snprintf(path, sizeof path, "%s", eq + 1);
                else if (!strcmp(line, "preset")) snprintf(s->preset, sizeof s->preset, "%.24s", eq + 1);
                else {
                    int i = idx_of(line); char cv[32]; const char *v = eq + 1;
                    if (v1 && !strcmp(line, "level")) { double g = atof(v); snprintf(cv, sizeof cv, "%.0f", g > 0.001 ? 20 * log10(g) : -60.0); v = cv; }
                    else if (v1 && line[0] == 'r' && strstr(line, "_amt")) { snprintf(cv, sizeof cv, "%.0f", atof(v) * 100); v = cv; }
                    if (i >= 0 && !MP[i].is_string && !MP[i].momentary) store(s, i, v);
                }
            }
            l = e ? e + 1 : l + n;
        }
        apply_all(s);
        if (*path) {   /* the saved file, wherever the list now puts it */
            char mine[1024]; own_copy_path(s, path, mine, sizeof mine);
#ifdef MPC_DESKTOP   /* a project from another computer: the loop by its name, in the built-in and the user's folders */
            struct stat st; char found[1024];
            if (stat(mine, &st) && pr_resolve_loop(mine, s->plug_dir, s->dirs, s->ndirs, found, sizeof found)) snprintf(mine, sizeof mine, "%s", found);
#endif
            request_load(s, mine);   /* the worker lists its folder and points the Loop value at it */
        }
        return;
    }
    int i = idx_of(key);
    if (i < 0 || MP[i].is_string) return;
    if (MP[i].momentary) {
        if (atof(val) >= 0.5 && !strcmp(key, "restore")) { mdr_restore(s->m); touched(s, i); }
        return;
    }
    float before = s->val[i];
    if (store(s, i, val)) {
        apply_key(s, key);
        if (s->val[i] != before) {
            touched(s, i);
            /* a stepped value: tell MPC where it landed (see chg). MPC's echo of the report carries the same value,
             * so it changes nothing and is not reported again. */
            if (MP[i].nopts > 1 || MP[i].is_int) __atomic_store_n(&s->chg[i], 1, __ATOMIC_RELEASE);
        }
    }
}
static void set_param(void *p, const char *key, const char *val) {
    inst_t *s = p;
    pthread_mutex_lock(&s->snap); set_param_locked(s, key, val); pthread_mutex_unlock(&s->snap);
}

/* presets: a state text loaded as a project's would be, and then every value reported to MPC (MPC did not send them,
 * so its knobs and the data wheel must be told); under snap */
__attribute__((unused)) static void preset_apply_locked(inst_t *s, const char *text) {
    set_param_locked(s, "state", text);
    for (int i = 0; i < MP_N; i++) if (!MP[i].is_string && !MP[i].momentary) __atomic_store_n(&s->chg[i], 1, __ATOMIC_RELEASE);
}
static int state_text(inst_t *s, char *buf, int n, int with_name);
__attribute__((unused)) static int preset_get_locked(inst_t *s, char *buf, int n) { return state_text(s, buf, n, 0); }

/* the wrapper asks once per block (engine lock held) which values the plugin changed itself, and tells MPC */
int mpc_engine_changed(void *p, char *key, int len) {
    inst_t *s = p;
    for (int i = 0; i < MP_N; i++)
        if (__atomic_exchange_n(&s->chg[i], 0, __ATOMIC_ACQ_REL)) { snprintf(key, len, "%s", MP[i].key); return 1; }
    return 0;
}

/* what MPC saves with a project; a preset file has the same text without the preset's name (the file name says it) */
static int state_text(inst_t *s, char *buf, int n, int with_name) {
    int o = snprintf(buf, n, "MDR 2\n");   /* 2 (0.6.0): level in dB, route amounts in percent */
    for (int i = 0; i < MP_N && o < n; i++)
        if (!MP[i].is_string && !MP[i].momentary) o += snprintf(buf + o, n - o, "%s=%.9g\n", MP[i].key, s->val[i]);
    if (o < n && with_name && *s->preset) o += snprintf(buf + o, n - o, "preset=%s\n", s->preset);
    if (o < n) o += snprintf(buf + o, n - o, "src_path=%s\n", s->cur_path);
    return o < n ? o : 0;
}
#ifdef MPC_DESKTOP
#define NO_LOOPS "No loops: add WAVs to Music/MDR Resynth/Loops"
#else
#define NO_LOOPS "No loops: add WAVs to MPC Documents/MDR Resynth/Loops"
#endif
static int get_param(void *p, const char *key, char *buf, int n) {
    inst_t *s = p;
    if (!strcmp(key, "state")) return state_text(s, buf, n, 1);
    if (!strcmp(key, "src_name")) {
        return snprintf(buf, n, "%s", *s->cur_path ? base(s->cur_path) : s->nfiles ? "-" : NO_LOOPS);
    }
    size_t kl = strlen(key);
    if (kl > 8 && !strcmp(key + kl - 8, "_display")) {
        char k[32]; snprintf(k, sizeof k, "%.*s", (int)(kl - 8), key);
        if (!strcmp(k, "src")) {
            pthread_mutex_lock(&s->snap);   /* the worker replaces the list */
            int i = cur_file(s), r = snprintf(buf, n, "%s", i >= 0 ? base(s->files[i]) : "-");
            pthread_mutex_unlock(&s->snap);
            return r;
        }
        if (!strcmp(k, "src_bars")) { if (VI(s, "src_bars") == 0) return snprintf(buf, n, "AUTO (%g)", src_bars(s)); return 0; }
        if (k[0] == 'o' && k[2] == '_' && k[3] == 'z') {
            int v = VI(s, k);
            if (k[4] == 's') return snprintf(buf, n, "%d.%d.%d", (v - 1) / 16 + 1, ((v - 1) % 16) / 4 + 1, (v - 1) % 4 + 1);
            if (v % 16 == 0) return snprintf(buf, n, "%d BAR%s", v / 16, v == 16 ? "" : "S");
            if (v % 4 == 0) return snprintf(buf, n, "%d BEAT%s", v / 4, v == 4 ? "" : "S");
            return snprintf(buf, n, "%d/16", v);
        }
        return 0;
    }
    int i = idx_of(key);
    if (i < 0) return 0;
    if (MP[i].nopts || MP[i].is_int) return snprintf(buf, n, "%d", (int)lroundf(s->val[i]));
    return snprintf(buf, n, "%g", s->val[i]);
}

static void pickup_source(inst_t *s) {
    if (pthread_mutex_trylock(&s->mu)) return;   /* never wait on the audio thread: next block */
    if (s->ready && !s->retire) {
        s->retire = mdr_set_source(s->m, s->ready);
        s->src_secs = s->ready_bpm_hint;
        s->name_bpm = bpm_from_name(base(s->ready_path));
        s->ready = NULL;
        memcpy(s->pk_mn, s->rpk_mn, sizeof s->pk_mn); memcpy(s->pk_mx, s->rpk_mx, sizeof s->pk_mx); s->pk_n = s->rpk_n; s->pk_gen++;
        auto_bars(s); apply_all(s);
        pthread_cond_signal(&s->cv);
    }
    pthread_mutex_unlock(&s->mu);
}

static void song_pos(void *p, double ppq, double bpm, int playing, int frames) {
    inst_t *s = p;
    pthread_mutex_lock(&s->snap);
    if (bpm > 0 && fabs(bpm - s->host_bpm) > 1e-6) {
        s->host_bpm = bpm;
        if (s->name_bpm <= 0 && VI(s, "src_bars") == 0) {   /* AUTO from the host tempo: re-guess only if it changes the bars */
            double before = s->auto_bars; auto_bars(s); if (s->auto_bars != before) apply_structure(s);
        }
    }
    s->d_ppq = ppq; s->d_bpm = bpm; s->d_playing = playing; s->d_blocks++;
    mdr_song_pos(s->m, ppq, bpm, playing, frames);
    pthread_mutex_unlock(&s->snap);
}

/* Flush-to-zero for the audio call. MPC sets it on its 32-bit products but not on the 64-bit XL, where denormal tails
 * in the engine (envelopes, filters, feedback) cost many times more per sample. FZ (FPCR bit 24) is set for the call
 * and the host's value put back before returning, so MPC's own floating-point state is untouched. Nothing elsewhere
 * (host tests, offline tools). */
static inline uint64_t ftz_on(void) {
#if defined(__aarch64__)
    uint64_t fpcr;
    __asm__ __volatile__("mrs %0, fpcr" : "=r"(fpcr));
    __asm__ __volatile__("msr fpcr, %0" : : "r"(fpcr | (1ull << 24)));
    return fpcr;
#elif defined(MPC_DESKTOP) && defined(__x86_64__)
    unsigned csr = _mm_getcsr(); _mm_setcsr(csr | 0x8040);   /* FTZ, DAZ */
    return csr;
#else
    return 0;
#endif
}
static inline void ftz_restore(uint64_t saved) {
#if defined(__aarch64__)
    __asm__ __volatile__("msr fpcr, %0" : : "r"(saved));
#elif defined(MPC_DESKTOP) && defined(__x86_64__)
    _mm_setcsr((unsigned)saved);
#else
    (void)saved;
#endif
}

static void render(void *p, int16_t *out, int frames) {
    inst_t *s = p;
    float l[BLK], r[BLK];
    uint64_t fpsave = ftz_on();   /* host FP state restored at the end */
    pthread_mutex_lock(&s->snap);
    pickup_source(s);
    float lev = s->val[0] <= -60 ? 0 : powf(10, s->val[0] / 20);   /* level: whole dB, -60 = silent */
    for (int done = 0; done < frames;) {
        int n = frames - done > BLK ? BLK : frames - done;
        mdr_render(s->m, l, r, n);
        for (int i = 0; i < n; i++) {
            float a = l[i] * lev, b = r[i] * lev;
            a = a > 1 ? 1 : a < -1 ? -1 : a; b = b > 1 ? 1 : b < -1 ? -1 : b;
            out[2 * (done + i)] = (int16_t)lrintf(a * 32767.0f);
            out[2 * (done + i) + 1] = (int16_t)lrintf(b * 32767.0f);
        }
        done += n;
    }
    pthread_mutex_unlock(&s->snap);
    ftz_restore(fpsave);
}

static const mpc_engine_t API = { create, destroy, midi, set_param, get_param, render, NULL, song_pos };
const mpc_engine_t *mpc_engine(void) { return &API; }

#ifdef MDR_UI
/* ---------------- the screen (mdr_ui.c, mdr_overlay.c) ---------------- */
#ifdef WRAP_TRACE
/* Diagnostic builds only (MDR_TRACE=1 ./build_xl_aarch64.sh): every raw setParameter (S) and every changed getParameter
 * (G) from the host, as in the framework's poc/inputprobe: "<ms> S|G <key> <host value> <value in the param's units>".
 * /tmp/mdr_input.log, stops at 2 MB. Used to see what the XL's data wheel sends (2026-12-11). */
static pthread_mutex_t g_tr_mu = PTHREAD_MUTEX_INITIALIZER;
static FILE *g_tr; static long g_tr_bytes; static struct timespec g_tr_t0; static float g_tr_last[MP_N];   /* MP[] is in the wrapper's PARAMS order (params.json) */
void wrap_trace(int kind, int idx, float v) {
    if (idx < 0 || idx >= MP_N) return;
    pthread_mutex_lock(&g_tr_mu);
    if (!g_tr) {
        g_tr = fopen("/tmp/mdr_input.log", "a"); clock_gettime(CLOCK_MONOTONIC, &g_tr_t0);
        for (int i = 0; i < MP_N; i++) g_tr_last[i] = -2.0f;
        if (g_tr) g_tr_bytes += fprintf(g_tr, "# mdr input trace start (" MDR_VERSION "), %d params\n", MP_N);
    }
    if (g_tr && g_tr_bytes < (2L << 20) && !(kind == 1 && fabsf(v - g_tr_last[idx]) < 1e-6f)) {
        if (kind == 1) g_tr_last[idx] = v;
        const mp_param_t *p = &MP[idx];
        double u = p->nopts > 1 ? v * (p->nopts - 1) : p->min + v * (p->max - p->min);
        struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
        long ms = (t.tv_sec - g_tr_t0.tv_sec) * 1000L + (t.tv_nsec - g_tr_t0.tv_nsec) / 1000000L;
        g_tr_bytes += fprintf(g_tr, "%ld %c %s %.6f %.4f\n", ms, kind ? 'G' : 'S', p->key, v, u);
        fflush(g_tr);
    }
    pthread_mutex_unlock(&g_tr_mu);
}
#endif
#include "mdr_ui.h"
#include "mdr_overlay.h"
_Static_assert(PEAKS == UI_PEAKS, "peak counts");

static pthread_mutex_t g_reg = PTHREAD_MUTEX_INITIALIZER;   /* lock order: g_reg, then an instance's snap */
static inst_t *g_list, *g_cur;
static inst_t *g_want;                                      /* an instance just edited: becomes g_cur at the next frame (atomic) */
static char g_logdir[512];

/* the raw copy, under snap: everything the drawing needs, the engine as a view without its audio */
static void fill_raw(inst_t *s, mdr_ui_t *u, mdr_t *view, unsigned *pk_gen) {
    mdr_copy_view(view, s->m);
    u->m = view;
    memcpy(u->val, s->val, sizeof u->val);
    u->sel = s->sel;
    const char *b = *s->cur_path ? base(s->cur_path) : "NO LOOP";
    snprintf(u->file, sizeof u->file, "%s", b);
    char *dot = strrchr(u->file, '.'); if (dot) *dot = 0;
    { int i = -1;
      for (int k = 0; k < s->nfiles; k++) if (!strcmp(s->files[k], s->cur_path)) i = k;
      u->file_idx = i + 1; u->nfiles = s->nfiles;
      snprintf(u->path, sizeof u->path, "%s", s->cur_path);
      char d[1024]; snprintf(d, sizeof d, "%s", s->cur_path); char *sl = strrchr(d, '/');
      if (sl) { *sl = 0; sl = strrchr(d, '/'); }
      snprintf(u->folder, sizeof u->folder, "%s", sl ? sl + 1 : "");
      char own[600]; snprintf(own, sizeof own, "%s/Loops/", s->plug_dir);
      if (!strncmp(s->cur_path, own, strlen(own))) snprintf(u->folder, sizeof u->folder, "BUILT-IN"); }
    u->src_secs = s->src_secs; u->src_bars = src_bars(s); u->src_bars_auto = VI(s, "src_bars") == 0;
    u->host_bpm = s->host_bpm > 0 ? s->host_bpm : 120;
    u->playing = s->d_playing; u->running = s->d_playing || VI(s, "aud");
    int ns = mdr_source_slices(view);
    /* where each slice starts (TRANSIENT: snapped to its hit); needs the source, so here under the lock */
    u->nss = ns <= UI_SLICES ? ns : 0;
    for (int i = 0; i < u->nss; i++) { int sn; u->ss[i] = (float)mdr_slice_frac(s->m, i, &sn); u->ssnap[i] = (uint8_t)sn; }
    u->held_slice = s->held_note >= 0 ? (s->held_note - 36) % (ns > 0 ? ns : 1) : -1;
    if (*pk_gen != s->pk_gen) {   /* the outline only when the loop changed */
        memcpy(u->pk_mn, s->pk_mn, sizeof u->pk_mn); memcpy(u->pk_mx, s->pk_mx, sizeof u->pk_mx);
        u->npeaks = s->pk_n; *pk_gen = s->pk_gen;
        float norm = 1e-3f;
        for (int i = 0; i < u->npeaks; i++) { if (-u->pk_mn[i] > norm) norm = -u->pk_mn[i]; if (u->pk_mx[i] > norm) norm = u->pk_mx[i]; }
        u->pk_norm = norm;
    }
}
/* the rest, from the copy alone (no lock) */
static void fill_derived(mdr_ui_t *u, mdr_t *m) {
    u->src_bpm = u->src_secs > 0 ? u->src_bars * 240.0 / u->src_secs : 0;
    u->pos = mdr_position(m);
    u->steps = mdr_steps(m); u->sb = mdr_step_beats(m);
    u->cycle = (int64_t)floor(u->pos / (u->steps * u->sb));
    u->nsrc = mdr_cycle_slices(m, u->cycle);   /* this cycle's (LOOPLEN) */
    mdr_plan_cycle(m, u->cycle, u->plan);
    for (int n = 0; n < u->steps; n++) u->prot[n] = (uint8_t)mdr_step_protected(m, n);
    for (int i = 0; i < MP_NOPS; i++) mdr_op_zone_steps(m, i, u->cycle, u->zone[i]);
    double t0 = u->cycle * u->steps * u->sb;
    for (int i = 0; i < MP_NOPS; i++) u->zevery[i] = mdr_op_effective(m, i, MDR_P_ZEVERY, t0);
    u->gloop = mdr_cycle_mod(m, MDR_G_LOOPLEN, u->cycle); u->gvar = mdr_cycle_mod(m, MDR_G_VARIATION, u->cycle);
    for (int i = 0; i < MP_NOPS; i++) for (int q = 0; q < MDR_NP; q++) u->eff[i][q] = mdr_op_effective(m, i, q, u->pos);
    for (int i = 0; i < MP_NLFO; i++) { u->lfo[i] = mdr_lfo_value(m, i, u->pos); u->ldepth[i] = mdr_lfo_depth(m, i, u->pos); }
    for (int i = 0; i < MP_NOPS; i++) u->zmove[i] = mdr_op_effective(m, i, MDR_P_ZMOVE, u->pos);
    u->glevel = mdr_mod_global(m, MDR_G_LEVEL, u->pos); u->gslice = mdr_mod_global(m, MDR_G_SLICE, u->pos);
}

/* one-thread use (tools/render_ui.c): the instance given, whatever the list says */
void mdr_vst_ui_fill(void *p, mdr_ui_t *u) {
    static mdr_t *view; static unsigned gen = ~0u;
    if (!view) view = malloc(mdr_sizeof());
    inst_t *s = p;
    pthread_mutex_lock(&s->snap); fill_raw(s, u, view, &gen); pthread_mutex_unlock(&s->snap);
    gen = ~0u;   /* the caller may have cleared u: copy the outline every time */
    fill_derived(u, view);
}

/* for a page the host shows for one instance (src/mdr_vst2_entry.c): that instance, with the caller's own copies */
int mdr_host_screen;   /* the host shows the plugin's page itself: the XL's overlay stays off */
void mdr_inst_fill(void *p, mdr_ui_t *u, mdr_t *view, unsigned *pk_gen) {
    inst_t *s = p;
    pthread_mutex_lock(&s->snap); fill_raw(s, u, view, pk_gen); pthread_mutex_unlock(&s->snap);
    fill_derived(u, view);
}
void mdr_inst_load(void *p, const char *path) {
    inst_t *s = p;
    pthread_mutex_lock(&s->snap); request_load(s, path); pthread_mutex_unlock(&s->snap);
}
/* the loop folder to browse from: the loaded loop's, or the first loop folder while that is the built-in one */
void mdr_inst_browse_from(void *p, char *path, int n) {
    inst_t *s = p;
    pthread_mutex_lock(&s->snap);
    size_t l = strlen(s->plug_dir);
    char d[1024]; snprintf(d, sizeof d, "%s", s->cur_path); char *sl = strrchr(d, '/'); if (sl) *sl = 0;
    struct stat st;   /* a loop in a folder that no longer exists starts the list in the first loop folder too */
    if (*s->cur_path && strncmp(s->cur_path, s->plug_dir, l) && sl && !stat(d, &st) && S_ISDIR(st.st_mode))
        snprintf(path, (size_t)n, "%s", s->cur_path);
    else snprintf(path, (size_t)n, "%s/", s->dirs[0]);
    pthread_mutex_unlock(&s->snap);
}
#ifdef MPC_DESKTOP
unsigned long mdr_inst_blocks(void *p) { return ((inst_t *)p)->d_blocks; }   /* host blocks so far: is audio running? */
#endif
unsigned mdr_inst_preset_gen(void *p) { return __atomic_load_n(&((inst_t *)p)->preset_gen, __ATOMIC_ACQUIRE); }
void mdr_inst_preset_name(void *p, char *out, int n) {
    inst_t *s = p;
    pthread_mutex_lock(&s->snap); snprintf(out, (size_t)n, "%s", s->preset); pthread_mutex_unlock(&s->snap);
}
void mdr_inst_on_wake(void *p, void (*fn)(void *), void *ctx) {
    inst_t *s = p;
    s->wake_ctx = ctx; __atomic_store_n(&s->wake, fn, __ATOMIC_RELEASE);
}

static int hook_snapshot(void *pu) {
    static mdr_t *view; static unsigned gen = ~0u; static inst_t *last;
    mdr_ui_t *u = pu;
    if (!view && !(view = malloc(mdr_sizeof()))) return 0;
    pthread_mutex_lock(&g_reg);
    inst_t *w = __atomic_exchange_n(&g_want, NULL, __ATOMIC_ACQ_REL);
    if (w) for (inst_t *i = g_list; i; i = i->next) if (i == w) g_cur = w;
    inst_t *s = g_cur;
    if (s) {
        if (s != last) { gen = ~0u; last = s; }
        pthread_mutex_lock(&s->snap); fill_raw(s, u, view, &gen); pthread_mutex_unlock(&s->snap);
    }
    pthread_mutex_unlock(&g_reg);
    if (!s) return 0;
    fill_derived(u, view);
    return 1;
}
static void hook_select(int param) {
    pthread_mutex_lock(&g_reg);
    if (g_cur && param >= 0 && param < MP_N) { pthread_mutex_lock(&g_cur->snap); g_cur->sel = param; pthread_mutex_unlock(&g_cur->snap); }
    pthread_mutex_unlock(&g_reg);
}
static void hook_log(const char *msg) {
    char p[600]; snprintf(p, sizeof p, "%s/mdr.log", g_logdir);
    FILE *f = fopen(p, "a"); if (!f) return;
    time_t t = time(NULL); struct tm tm; gmtime_r(&t, &tm);
    fprintf(f, "%04d-%02d-%02dT%02d:%02d:%02dZ %s\n", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, msg);
    fclose(f);
}
static const char *hook_dir(void) { return g_logdir; }   /* set once, before the overlay starts */
static void hook_load(const char *path) {
    pthread_mutex_lock(&g_reg);
    if (g_cur) { pthread_mutex_lock(&g_cur->snap); request_load(g_cur, path); touched(g_cur, idx_of("src")); pthread_mutex_unlock(&g_cur->snap); }
    pthread_mutex_unlock(&g_reg);
}
/* the instance the preset calls act on: the one the overlay shows, or on the MPC Sample the one whose page asks (its
 * page calls all come from one thread, and the overlay's thread does not run there); under g_reg */
static inst_t *g_page;
#define PCUR (g_page ? g_page : g_cur)
static void hook_preset_env(ov_preset_env_t *env) {
    pthread_mutex_lock(&g_reg);
    if (PCUR) {
        inst_t *s = PCUR;
        pthread_mutex_lock(&s->snap);
        snprintf(env->plug, sizeof env->plug, "%s", s->plug_dir);
        snprintf(env->factory, sizeof env->factory, "%s/Presets", s->plug_dir);
        snprintf(env->user, sizeof env->user, "%s", s->user_presets);
        env->ndirs = s->ndirs; for (int i = 0; i < s->ndirs; i++) snprintf(env->dirs[i], sizeof env->dirs[i], "%s", s->dirs[i]);
        snprintf(env->cur, sizeof env->cur, "%s", s->cur_path);
        snprintf(env->loaded, sizeof env->loaded, "%.24s", s->preset);
        pthread_mutex_unlock(&s->snap);
    }
    pthread_mutex_unlock(&g_reg);
}
static int hook_preset_get(char *buf, int n) {
    int r = 0;
    pthread_mutex_lock(&g_reg);
    if (PCUR) { pthread_mutex_lock(&PCUR->snap); r = preset_get_locked(PCUR, buf, n); pthread_mutex_unlock(&PCUR->snap); }
    pthread_mutex_unlock(&g_reg);
    return r;
}
static void hook_preset_apply(const char *text) {
    pthread_mutex_lock(&g_reg);
    if (PCUR) {
        pthread_mutex_lock(&PCUR->snap); preset_apply_locked(PCUR, text); pthread_mutex_unlock(&PCUR->snap);
        logf_(PCUR, "preset loaded");
    }
    pthread_mutex_unlock(&g_reg);
}
static void hook_preset_name(const char *name) {
    pthread_mutex_lock(&g_reg);
    if (PCUR) { pthread_mutex_lock(&PCUR->snap); snprintf(PCUR->preset, sizeof PCUR->preset, "%.24s", name); __atomic_add_fetch(&PCUR->preset_gen, 1, __ATOMIC_RELEASE); pthread_mutex_unlock(&PCUR->snap); }
    pthread_mutex_unlock(&g_reg);
}
static const ov_hooks_t HOOKS = { hook_snapshot, hook_select, hook_log, hook_dir, hook_load, hook_preset_env, hook_preset_get, hook_preset_apply, hook_preset_name };
const ov_hooks_t *mdr_inst_presets(void *p) {
    pthread_mutex_lock(&g_reg); g_page = p; pthread_mutex_unlock(&g_reg);
    return &HOOKS;
}

static void ui_add(inst_t *s) {
    pthread_mutex_lock(&g_reg);
    s->next = g_list; g_list = s; g_cur = s;
    if (!*g_logdir) snprintf(g_logdir, sizeof g_logdir, "%s", s->plug_dir);
    pthread_mutex_unlock(&g_reg);
    if (!mdr_host_screen) ov_start(&HOOKS);
}
static void ui_remove(inst_t *s) {
    pthread_mutex_lock(&g_reg);
    for (inst_t **pp = &g_list; *pp; pp = (inst_t **)&(*pp)->next) if (*pp == s) { *pp = s->next; break; }
    if (g_cur == s) g_cur = g_list;
    if (g_page == s) g_page = NULL;
    inst_t *mine = s; __atomic_compare_exchange_n(&g_want, &mine, NULL, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
    int empty = !g_list;
    pthread_mutex_unlock(&g_reg);
    if (empty) ov_stop();   /* outside g_reg: the thread may be waiting for it */
}
static void ui_touched(inst_t *s) { __atomic_store_n(&g_want, s, __ATOMIC_RELEASE); }
#endif
