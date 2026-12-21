/* MDR Resynth engine core. See mdr.h for the contract and docs/DESIGN.md for the decisions. */
#include "mdr.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define FADE_IN   16    /* frames (0.36 ms): only on a jump in the source, never inside a continuous run */
#define FADE_OUT  48    /* frames (1.1 ms): ends exactly at the event's end, so nothing bleeds into the next step */
#define MAX_PEND  32
#define CONT_INF  0x3fffffff

struct mdr_source { float *l, *r; int frames; int *on, non; };   /* on: hit (onset) frames, ascending (mdr_source_build) */
#define PREROLL   66    /* frames (1.5 ms): a snapped slice starts this far before its hit, so the attack is whole */

typedef struct {
    uint8_t type, enabled;
    float p[MDR_NP];
    uint64_t zone[MDR_FINE_CELLS / 64];
    int rule; double zfrom, zlen, zevery;   /* the zone came from mdr_op_zone_rule */
} op_t;

typedef struct { int wave; double bars; float phase, depth, offset; } lfo_t;
typedef struct { int enabled, lfo, op, param; float amount; } route_t;

typedef struct {
    int active;
    double pos, dir;      /* source frame position, +1 / -1 */
    int remain;           /* frames left; CONT_INF while a continuation is expected */
    int faded_in;         /* frames since start, for the fade-in */
    int fade_in;          /* apply a fade-in */
    int fade_len;         /* fade-out length used once remain <= fade_len */
    int fin;              /* fade-in length, frames */
    float gain;
    int16_t slice;        /* last slice this voice played (continuation check) */
    double sbeats;        /* the source's length in beats when it started (its playback rate) */
    uint32_t age;
} voice_t;

typedef struct { double t, dur; int16_t slice; uint8_t rev; float gain; } pend_t;

struct mdr {
    mdr_source_t *src;
    uint64_t seed;
    double src_bars; int res, buf_bars;
    double sb; int steps, nsrc; double slice_frames, src_beats;
    int16_t work[MDR_MAX_STEPS];
    op_t ops[MDR_MAX_OPS];
    lfo_t lfo[MDR_MAX_LFOS];
    route_t route[MDR_MAX_ROUTES];
    uint64_t prot[MDR_FINE_CELLS / 64];

    int64_t plan_cycle; int plan_dirty;
    double cyc_sbeats, cyc_sf;   /* source beats and slice frames of the planned cycle (LOOPLEN) */
    mdr_step_t plan[MDR_MAX_STEPS];

    /* transport */
    double ppq, bpm; int playing, have_ppq, was_running;
    double offset;        /* phrase clock = ppq + offset (multiple of a bar) */
    double mono;          /* phrase clock at the current block start */
    double sent_to;       /* everything before this (phrase beats) has been fired */
    int64_t next_k; int resync;   /* next step index to fire (exact high-water mark); resync after a grid change */
    int audition; double aud_pos;

    pend_t pend[MAX_PEND]; int npend;
    voice_t v[MDR_MAX_VOICES]; uint32_t age;
    int primary;          /* voice index that may continue into the next step, -1 */

    int xf;               /* crossfade, frames: a jump overlaps the outgoing slice by this much (0 = the old 1 ms cut) */
    int slicing;          /* 0 grid, 1 transient (slice starts snap to hits) */
    int man_slice, man_now, man_trig;   /* man_trig: a press not yet sounded while the transport is stopped */
    uint64_t fired;
};

static const double RES_BEATS[MDR_RES_COUNT] = { 0.125, 0.25, 0.5, 1, 2, 4, 8, 16 };
double mdr_res_beats(int res) { return (res < 0 || res >= MDR_RES_COUNT) ? 0.25 : RES_BEATS[res]; }

static float clampf(float x, float lo, float hi) { return !(x >= lo) ? lo : x > hi ? hi : x; }

static uint64_t mix64(uint64_t z) {
    z += 0x9E3779B97F4A7C15ull;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}
static double rnd(uint64_t seed, int64_t c, int i, int n, int salt) {
    uint64_t h = mix64(seed ^ mix64((uint64_t)c * 0xD6E8FEB86659FD93ull ^ ((uint64_t)i << 48) ^ ((uint64_t)n << 16) ^ (uint64_t)salt));
    return (h >> 11) * (1.0 / 9007199254740992.0);
}
static int64_t floordiv(int64_t a, int64_t b) { int64_t q = a / b; return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q; }

/* ---------------- structure ---------------- */

static void derive(mdr_t *m) {
    m->sb = mdr_res_beats(m->res);
    double buf = m->buf_bars * 4.0;
    int steps = (int)floor(buf / m->sb + 1e-9);
    if (steps < 1) steps = 1;
    if (steps > MDR_MAX_STEPS) steps = MDR_MAX_STEPS;
    m->steps = steps;
    m->src_beats = m->src_bars * 4.0;
    int n = (int)floor(m->src_beats / m->sb + 0.5);
    m->nsrc = n < 1 ? 1 : n;
    m->slice_frames = m->src ? m->src->frames * (m->sb / m->src_beats) : 0;
    for (int k = 0; k < MDR_MAX_STEPS; k++) m->work[k] = (int16_t)(k % m->nsrc);
    m->plan_dirty = 1;
    m->resync = 1;
}

mdr_t *mdr_create(uint64_t seed) {
    mdr_t *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    m->seed = seed; m->src_bars = 2; m->res = MDR_RES_16; m->buf_bars = 2;
    m->primary = -1; m->man_slice = -1; m->plan_cycle = INT64_MIN; m->bpm = 120;
    for (int i = 0; i < MDR_MAX_LFOS; i++) m->lfo[i] = (lfo_t){ MDR_W_SINE, 1 << (i + 1), 0, 1, 0 };
    for (int i = 0; i < MDR_MAX_OPS; i++) { m->ops[i].p[MDR_P_PROB] = 0.5f; m->ops[i].p[MDR_P_AMOUNT] = 0.5f; }
    derive(m);
    return m;
}
void mdr_destroy(mdr_t *m) { free(m); }   /* the source belongs to the caller (mdr_set_source returns it) */

/* Hits (onsets) for TRANSIENT slicing, found once when the source is built (the loader's thread, never audio).
 * Energy of the first difference (it favours the attack of a hit over a sustained low note) per 256-frame hop, in log
 * units; a hit is a rise of 4 dB or more over the hop before, a local peak, within 40 dB of the loudest hop, at least
 * 40 ms after the last. Its frame is the first sample in the two hops up to it louder than 30% of their largest. */
#define HIT_HOP 256
static void find_hits(mdr_source_t *s) {
    int nh = s->frames / HIT_HOP;
    s->on = NULL; s->non = 0;
    if (nh < 3) return;
    float *L = malloc(sizeof(float) * nh); int *on = malloc(sizeof(int) * (nh / 2 + 1));
    if (!L || !on) { free(L); free(on); return; }
    float top = -1e9f;
    for (int h = 0; h < nh; h++) {
        double e = 0;
        for (int i = h * HIT_HOP; i < (h + 1) * HIT_HOP; i++) {
            float x = 0.5f * (s->l[i] + s->r[i]), p = i ? 0.5f * (s->l[i - 1] + s->r[i - 1]) : x, d = x - p;
            e += (double)d * d;
        }
        L[h] = (float)(10 * log10(e + 1e-12)); if (L[h] > top) top = L[h];
    }
    int n = 0, last = -1000000, gap = (int)(0.040 * MDR_SR);
    for (int h = 1; h < nh; h++) {
        float rise = L[h] - L[h - 1];
        if (rise < 4 || L[h] < top - 40) continue;
        if (h + 1 < nh && L[h + 1] - L[h] > rise) continue;   /* still rising: the next hop is the hit */
        int a = (h - 1) * HIT_HOP, b = (h + 1) * HIT_HOP; if (b > s->frames) b = s->frames;
        float pk = 0;
        for (int i = a + 1; i < b; i++) { float d = fabsf(0.5f * (s->l[i] + s->r[i] - s->l[i - 1] - s->r[i - 1])); if (d > pk) pk = d; }
        int f = a;
        for (int i = a + 1; i < b; i++) if (fabsf(0.5f * (s->l[i] + s->r[i] - s->l[i - 1] - s->r[i - 1])) > 0.3f * pk) { f = i; break; }
        if (f - last < gap) continue;
        on[n++] = f; last = f;
    }
    free(L);
    if (!n) { free(on); return; }
    s->on = on; s->non = n;
}

mdr_source_t *mdr_source_build(const float *l, const float *r, int frames, int sr) {
    if (!l || frames <= 0 || sr <= 0) return NULL;
    if (!r) r = l;
    int out = sr == MDR_SR ? frames : (int)((double)frames * MDR_SR / sr);
    if (out < 1) return NULL;
    mdr_source_t *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->l = malloc(sizeof(float) * out); s->r = malloc(sizeof(float) * out);
    if (!s->l || !s->r) { mdr_source_free(s); return NULL; }
    s->frames = out;
    for (int i = 0; i < out; i++) {
        if (sr == MDR_SR) { s->l[i] = l[i]; s->r[i] = r[i]; continue; }
        double p = (double)i * sr / MDR_SR; int a = (int)p; double f = p - a; int b = a + 1 < frames ? a + 1 : a;
        s->l[i] = (float)(l[a] + (l[b] - l[a]) * f); s->r[i] = (float)(r[a] + (r[b] - r[a]) * f);
    }
    for (int i = 0; i < out; i++) {   /* no NaN/inf from a file ever reaches the mix */
        if (!isfinite(s->l[i])) s->l[i] = 0;
        if (!isfinite(s->r[i])) s->r[i] = 0;
    }
    find_hits(s);
    return s;
}
void mdr_source_free(mdr_source_t *s) { if (s) { free(s->l); free(s->r); free(s->on); free(s); } }
int mdr_source_hits(const mdr_source_t *s, const int **on) { if (on) *on = s ? s->on : NULL; return s ? s->non : 0; }
int mdr_source_frames(const mdr_source_t *s) { return s ? s->frames : 0; }

mdr_source_t *mdr_set_source(mdr_t *m, mdr_source_t *s) {
    mdr_source_t *old = m->src;
    for (int i = 0; i < MDR_MAX_VOICES; i++) m->v[i].active = 0;
    m->primary = -1; m->npend = 0;
    m->src = s;
    derive(m);
    return old;
}

void mdr_set_seed(mdr_t *m, uint64_t seed) { m->seed = seed; m->plan_dirty = 1; }
void mdr_set_xfade_ms(mdr_t *m, float ms) { m->xf = ms > 0 ? (int)floor(ms * MDR_SR / 1000.0 + 0.5) : 0; }
void mdr_set_slicing(mdr_t *m, int mode) { m->slicing = mode == MDR_SLICE_TRANSIENT; }

/* where a slice starts in the source, in frames: the grid, or in TRANSIENT mode the nearest hit within a quarter
 * slice of it, less the pre-roll. *snapped says which. */
static double slice_at(const mdr_t *m, int slice, double sf, int *snapped) {
    double g = slice * sf;
    if (snapped) *snapped = 0;
    const mdr_source_t *s = m->src;
    if (!m->slicing || !s || !s->non) return g;
    double w = sf * 0.25;
    int lo = 0, hi = s->non;   /* the first hit at or after g */
    while (lo < hi) { int mid = (lo + hi) / 2; if (s->on[mid] < g) lo = mid + 1; else hi = mid; }
    double best = -1, bd = w + 1;
    if (lo < s->non && s->on[lo] - g < bd) { bd = s->on[lo] - g; best = s->on[lo]; }
    if (lo > 0 && g - s->on[lo - 1] < bd) { bd = g - s->on[lo - 1]; best = s->on[lo - 1]; }
    if (best < 0 || bd > w) return g;
    if (snapped) *snapped = 1;
    double p = best - PREROLL;
    return p < 0 ? 0 : p;
}
double mdr_slice_start(const mdr_t *m, int slice, int *snapped) { return slice_at(m, slice, m->slice_frames, snapped); }
double mdr_slice_frac(const mdr_t *m, int slice, int *snapped) {
    if (!m->src || m->src->frames <= 0) { if (snapped) *snapped = 0; return m->nsrc > 0 ? (double)slice / m->nsrc : 0; }
    return slice_at(m, slice, m->slice_frames, snapped) / m->src->frames;
}

/* the crossfade a jump gets after an event of `frames`: the set time, at most a quarter of the event (ratchets keep their punch) */
static int xf_for(const mdr_t *m, int frames) { int x = m->xf, q = frames / 4; return x < q ? x : q; }
void mdr_set_source_bars(mdr_t *m, double bars) { if (bars >= 0.25 && bars <= 64) { m->src_bars = bars; derive(m); } }
void mdr_set_resolution(mdr_t *m, int res) { if (res >= 0 && res < MDR_RES_COUNT) { m->res = res; derive(m); } }
void mdr_set_buffer_bars(mdr_t *m, int bars) { if (bars >= 1 && bars <= MDR_MAX_BARS) { m->buf_bars = bars; derive(m); } }
int mdr_steps(const mdr_t *m) { return m->steps; }
int mdr_source_slices(const mdr_t *m) { return m->nsrc; }
double mdr_step_beats(const mdr_t *m) { return m->sb; }

/* ---------------- fine grid (zones, protection) ---------------- */

static void bits_set(uint64_t *b, double from, double to, int on) {
    int a = (int)floor(from / MDR_FINE_BEATS + 1e-9), z = (int)ceil(to / MDR_FINE_BEATS - 1e-9);
    if (a < 0) a = 0;
    if (z > MDR_FINE_CELLS) z = MDR_FINE_CELLS;
    for (int c = a; c < z; c++) {
        if (on) b[c >> 6] |= 1ull << (c & 63); else b[c >> 6] &= ~(1ull << (c & 63));
    }
}
static int bit(const uint64_t *b, int c) { return c >= 0 && c < MDR_FINE_CELLS && (b[c >> 6] >> (c & 63)) & 1; }

/* an operator may act on step n when the cell at the step's start is in its zone */
static int in_zone(const mdr_t *m, const op_t *o, int n) { return bit(o->zone, (int)floor(n * m->sb / MDR_FINE_BEATS + 1e-9)); }
/* a step is protected when any cell it covers is protected (a 1-bar slice holding a protected downbeat is protected) */
static int is_prot(const mdr_t *m, int n) {
    int a = (int)floor(n * m->sb / MDR_FINE_BEATS + 1e-9), z = (int)ceil((n + 1) * m->sb / MDR_FINE_BEATS - 1e-9);
    for (int c = a; c < z; c++) if (bit(m->prot, c)) return 1;
    return 0;
}

void mdr_op_set_type(mdr_t *m, int i, int t) { if (i >= 0 && i < MDR_MAX_OPS && t >= 0 && t < MDR_OP_TYPES) { m->ops[i].type = t; m->plan_dirty = 1; } }
void mdr_op_set_enabled(mdr_t *m, int i, int on) { if (i >= 0 && i < MDR_MAX_OPS) { m->ops[i].enabled = !!on; m->plan_dirty = 1; } }
void mdr_op_set_param(mdr_t *m, int i, int p, float v) {
    if (i >= 0 && i < MDR_MAX_OPS && p >= 0 && p < MDR_NP && isfinite(v)) { m->ops[i].p[p] = clampf(v, 0, 1); m->plan_dirty = 1; }
}
void mdr_op_zone_clear(mdr_t *m, int i) { if (i >= 0 && i < MDR_MAX_OPS) { memset(m->ops[i].zone, 0, sizeof m->ops[i].zone); m->ops[i].rule = 0; m->plan_dirty = 1; } }
void mdr_op_zone_set(mdr_t *m, int i, double a, double b, int on) { if (i >= 0 && i < MDR_MAX_OPS) { bits_set(m->ops[i].zone, a, b, on); m->ops[i].rule = 0; m->plan_dirty = 1; } }
static void rule_bits(uint64_t *z, double from, double len, double per) {
    memset(z, 0, sizeof(uint64_t) * (MDR_FINE_CELLS / 64));
    if (per > 0) {
        from = fmod(from, per);
        for (double off = 0; off < 64; off += per) { double a = off + from, b = a + (len < per ? len : per); bits_set(z, a, b > 64 ? 64 : b, 1); }
    } else bits_set(z, from, from + len > 64 ? 64 : from + len, 1);
}
void mdr_op_zone_rule(mdr_t *m, int i, double from, double len, double every) {
    if (i < 0 || i >= MDR_MAX_OPS) return;
    op_t *o = &m->ops[i];
    rule_bits(o->zone, from, len, every);
    o->rule = 1; o->zfrom = from; o->zlen = len; o->zevery = every;
    m->plan_dirty = 1;
}
void mdr_protect_clear(mdr_t *m) { memset(m->prot, 0, sizeof m->prot); m->plan_dirty = 1; }
void mdr_protect_set(mdr_t *m, double a, double b, int on) { bits_set(m->prot, a, b, on); m->plan_dirty = 1; }

/* ---------------- modulation ---------------- */

void mdr_lfo_set(mdr_t *m, int i, int wave, double bars, float phase, float depth, float offset) {
    if (i < 0 || i >= MDR_MAX_LFOS || !(bars > 0)) return;
    m->lfo[i] = (lfo_t){ wave, bars, clampf(phase, 0, 1), clampf(depth, 0, 1), clampf(offset, -1, 1) };
    m->plan_dirty = 1;
}

/* LFO phase is a function of the phrase clock only, so every rendering of the same position gives the same value */
static double lfo_wave(const mdr_t *m, int i, double beat) {
    const lfo_t *L = &m->lfo[i];
    double x = beat / (L->bars * 4.0) + L->phase, p = x - floor(x);
    switch (L->wave) {
    case MDR_W_TRI: return 1.0 - 4.0 * fabs(p - 0.5);
    case MDR_W_SAW_UP: return 2.0 * p - 1.0;
    case MDR_W_SAW_DOWN: return 1.0 - 2.0 * p;
    case MDR_W_SQUARE: return p < 0.5 ? 1.0 : -1.0;
    case MDR_W_SH: return rnd(m->seed, (int64_t)floor(x), 100 + i, 0, 7) * 2.0 - 1.0;
    case MDR_W_SMOOTH: {
        int64_t k = (int64_t)floor(x);
        double a = rnd(m->seed, k, 100 + i, 0, 7) * 2.0 - 1.0, b = rnd(m->seed, k + 1, 100 + i, 0, 7) * 2.0 - 1.0;
        double t = 0.5 - 0.5 * cos(M_PI * p);
        return a + (b - a) * t;
    }
    case MDR_W_PULSE: return p < 0.25 ? 1.0 : -1.0;
    case MDR_W_EXP_UP: return 2.0 * (exp(4.0 * p) - 1.0) / (exp(4.0) - 1.0) - 1.0;
    case MDR_W_EXP_DOWN: return 2.0 * (exp(4.0 * (1.0 - p)) - 1.0) / (exp(4.0) - 1.0) - 1.0;
    case MDR_W_STEPS: return floor(p * 4.0) / 3.0 * 2.0 - 1.0;
    case MDR_W_ARCH: return 2.0 * sin(M_PI * p) - 1.0;
    case MDR_W_RSTEPS: return rnd(m->seed, (int64_t)floor(x * 16.0), 200 + i, 0, 7) * 2.0 - 1.0;
    default: return sin(2.0 * M_PI * p);
    }
}
/* the LFO at its own depth (what other LFOs' depth routes read: one level, no loops) */
static float lfo_plain(const mdr_t *m, int i, double beat) {
    const lfo_t *L = &m->lfo[i];
    return clampf((float)(L->offset + L->depth * lfo_wave(m, i, beat)), -1, 1);
}
float mdr_lfo_depth(const mdr_t *m, int i, double beat) {
    if (i < 0 || i >= MDR_MAX_LFOS) return 0;
    float d = m->lfo[i].depth;
    for (int r = 0; r < MDR_MAX_ROUTES; r++) {
        const route_t *R = &m->route[r];
        if (R->enabled && R->op == MDR_RT_GLOBAL && R->param == MDR_G_LFO_DEPTH + i && R->lfo >= 0 && R->lfo < MDR_MAX_LFOS)
            d += R->amount * lfo_plain(m, R->lfo, beat);
    }
    return clampf(d, 0, 1);
}
float mdr_lfo_value(const mdr_t *m, int i, double beat) {
    if (i < 0 || i >= MDR_MAX_LFOS) return 0;
    const lfo_t *L = &m->lfo[i];
    return clampf((float)(L->offset + mdr_lfo_depth(m, i, beat) * lfo_wave(m, i, beat)), -1, 1);
}

void mdr_route_set(mdr_t *m, int r, int en, int lfo, int op, int param, float amount) {
    if (r < 0 || r >= MDR_MAX_ROUTES) return;
    m->route[r] = (route_t){ !!en, lfo, op, param, clampf(amount, -1, 1) };
    m->plan_dirty = 1;
}

float mdr_op_effective(const mdr_t *m, int i, int p, double beat) {
    if (i < 0 || i >= MDR_MAX_OPS || p < 0 || p > MDR_P_ZEVERY) return 0;
    float v = p >= MDR_P_ZMOVE ? 0 : m->ops[i].p[p];
    for (int r = 0; r < MDR_MAX_ROUTES; r++) {
        const route_t *R = &m->route[r];
        if (R->enabled && R->op == i && R->param == p) v += R->amount * mdr_lfo_value(m, R->lfo, beat);
    }
    return p >= MDR_P_ZMOVE ? clampf(v, -1, 1) : clampf(v, 0, 1);
}
float mdr_mod_global(const mdr_t *m, int g, double beat) {
    float v = 0;
    for (int r = 0; r < MDR_MAX_ROUTES; r++) {
        const route_t *R = &m->route[r];
        if (R->enabled && R->op == MDR_RT_GLOBAL && R->param == g) v += R->amount * mdr_lfo_value(m, R->lfo, beat);
    }
    return clampf(v, -1, 1);
}
static int has_global(const mdr_t *m, int g) {
    for (int r = 0; r < MDR_MAX_ROUTES; r++) if (m->route[r].enabled && m->route[r].op == MDR_RT_GLOBAL && m->route[r].param == g) return 1;
    return 0;
}
static int has_route(const mdr_t *m, int op, int p) {
    for (int r = 0; r < MDR_MAX_ROUTES; r++) if (m->route[r].enabled && m->route[r].op == op && m->route[r].param == p) return 1;
    return 0;
}
static double cycle_t(const mdr_t *m, int64_t c) { return (double)c * m->steps * m->sb; }
float mdr_cycle_mod(const mdr_t *m, int g, int64_t c) { return mdr_mod_global(m, g, cycle_t(m, c)); }
/* operator i's zone cells in cycle c: the rule's repeat moved by ZEVERY (taken at the cycle's start) */
static const uint64_t *zone_of(const mdr_t *m, int i, int64_t c, uint64_t *tmp) {
    const op_t *o = &m->ops[i];
    if (!o->rule || !has_route(m, i, MDR_P_ZEVERY)) return o->zone;
    static const double EV[] = { 0, 4, 8, 16, 32 };
    int b = 0;
    for (int k = 1; k < 5; k++) if (fabs(EV[k] - o->zevery) < fabs(EV[b] - o->zevery)) b = k;
    int k = b + (int)lround(mdr_op_effective(m, i, MDR_P_ZEVERY, cycle_t(m, c)) * 4);
    k = k < 0 ? 0 : k > 4 ? 4 : k;
    if (EV[k] == o->zevery) return o->zone;
    rule_bits(tmp, o->zfrom, o->zlen, EV[k]);
    return tmp;
}
/* every step's zone membership in cycle c, the zone moved by its ZMOVE routes (+-1 bar, at each step's time), wrapping
 * inside the buffer */
void mdr_op_zone_steps(const mdr_t *m, int i, int64_t c, uint8_t *out) {
    if (i < 0 || i >= MDR_MAX_OPS) return;
    uint64_t tmp[MDR_FINE_CELLS / 64];
    const uint64_t *z = zone_of(m, i, c, tmp);
    const int mv = has_route(m, i, MDR_P_ZMOVE);
    int cells = (int)lround(m->steps * m->sb / MDR_FINE_BEATS);
    for (int n = 0; n < m->steps; n++) {
        int cell = (int)floor(n * m->sb / MDR_FINE_BEATS + 1e-9);
        if (mv) {
            double t = ((double)c * m->steps + n) * m->sb;
            cell -= (int)lround(mdr_op_effective(m, i, MDR_P_ZMOVE, t) * (4.0 / MDR_FINE_BEATS));
            if (cells > 0) { cell %= cells; if (cell < 0) cell += cells; }
        }
        out[n] = (uint8_t)bit(z, cell);
    }
}
/* the source's length in cycle c (LOOPLEN: x 2^round(2 mod), kept within 1/4..64 bars) */
static double cycle_src_beats(const mdr_t *m, int64_t c) {
    if (!has_route(m, MDR_RT_GLOBAL, MDR_G_LOOPLEN)) return m->src_beats;
    int e = (int)lround(mdr_cycle_mod(m, MDR_G_LOOPLEN, c) * 2);
    double b = m->src_beats * ldexp(1.0, e);
    while (b > 256) b /= 2;
    while (b < 1) b *= 2;
    return b;
}
static int slices_of(const mdr_t *m, double sbeats) { int n = (int)floor(sbeats / m->sb + 0.5); return n < 1 ? 1 : n; }
int mdr_cycle_slices(const mdr_t *m, int64_t c) { return slices_of(m, cycle_src_beats(m, c)); }

static int q(float v, int lo, int hi) { int x = lo + (int)floor(v * (hi - lo) + 0.5f); return x < lo ? lo : x > hi ? hi : x; }

void mdr_plan_cycle(mdr_t *m, int64_t c, mdr_step_t *out) {
    const int S = m->steps;
    uint8_t prot[MDR_MAX_STEPS];
    const int gslice = has_global(m, MDR_G_SLICE), glevel = has_global(m, MDR_G_LEVEL);
    /* the cycle's own source length and seed (LOOPLEN, VARIATION: fixed for the cycle) */
    const double sbeats = cycle_src_beats(m, c);
    const int ns = sbeats == m->src_beats ? m->nsrc : slices_of(m, sbeats);
    uint64_t sd = m->seed;
    if (has_global(m, MDR_G_VARIATION)) sd += (uint64_t)(int64_t)lround(mdr_cycle_mod(m, MDR_G_VARIATION, c) * 16);
    for (int n = 0; n < S; n++) {
        prot[n] = (uint8_t)is_prot(m, n);
        out[n] = (mdr_step_t){ ns == m->nsrc ? m->work[n] : (int16_t)(n % ns), 0, 1, 1.0f, 0, 0, prot[n], 0 };
        double t = ((double)c * S + n) * m->sb;
        if (gslice && !prot[n] && ns > 1) {   /* SLICE SHIFT: +-half the slices */
            int d = (int)lround(mdr_mod_global(m, MDR_G_SLICE, t) * (ns / 2));
            int sl = (out[n].slice + d) % ns; if (sl < 0) sl += ns;
            out[n].slice = (int16_t)sl;
        }
        if (glevel) out[n].gain = clampf(1.0f + mdr_mod_global(m, MDR_G_LEVEL, t), 0, 1);
    }
    for (int i = 0; i < MDR_MAX_OPS; i++) {
        const op_t *o = &m->ops[i];
        if (!o->enabled || o->type == MDR_OP_NONE) continue;
        const uint16_t bitm = (uint16_t)(1u << i);
        uint8_t done[MDR_MAX_STEPS]; memset(done, 0, (size_t)S);
        uint8_t zin[MDR_MAX_STEPS];
        mdr_op_zone_steps(m, i, c, zin);
        for (int n = 0; n < S; n++) {
            if (!zin[n] || prot[n] || done[n]) continue;
            double t = ((double)c * S + n) * m->sb;
            float prob = mdr_op_effective(m, i, MDR_P_PROB, t);
            if (rnd(sd, c, i, n, 1) >= prob) continue;
            float amt = mdr_op_effective(m, i, MDR_P_AMOUNT, t), shp = mdr_op_effective(m, i, MDR_P_SHAPE, t);
            mdr_step_t *s = &out[n];
            switch (o->type) {
            case MDR_OP_RATCHET:
                s->count = (uint8_t)q(amt, 2, MDR_MAX_SUB); s->decay = shp * 0.9f; s->ops |= bitm; break;
            case MDR_OP_REVERSE:
                s->rev ^= 1; s->ops |= bitm; break;
            case MDR_OP_JUMP: {
                int range = ns - 1; if (range < 1) break;
                int d = 1 + (int)floor(rnd(sd, c, i, n, 2) * q(amt, 1, range));
                if (d > range) d = range;
                s->slice = (int16_t)((s->slice + d) % ns); s->ops |= bitm; break;
            }
            case MDR_OP_SHUFFLE: {
                int d = q(amt, 1, 8), k = n + d;
                if (k >= S || !zin[k] || prot[k] || done[k]) { k = n - d; if (k < 0 || !zin[k] || prot[k] || done[k]) break; }
                mdr_step_t a = *s; s->slice = out[k].slice; s->rev = out[k].rev; out[k].slice = a.slice; out[k].rev = a.rev;
                s->ops |= bitm; out[k].ops |= bitm; done[n] = done[k] = 1; break;
            }
            case MDR_OP_REPEAT: {
                static const int LEN[4] = { 1, 2, 4, 8 };
                int len = LEN[q(amt, 0, 3)], hold = q(shp, 1, 4);
                if (n % len) break;   /* repeats start on their own grid */
                for (int h = 1; h <= hold; h++)
                    for (int j = 0; j < len; j++) {
                        int d = n + h * len + j;
                        if (d >= S) break;
                        done[d] = 1;
                        if (!zin[d] || prot[d]) continue;   /* protected material keeps its own slice */
                        mdr_step_t cp = out[n + j]; cp.prot = 0; cp.ops |= bitm; out[d] = cp;
                    }
                s->ops |= bitm;
                for (int j = 0; j < len && n + j < S; j++) done[n + j] = 1;
                break;
            }
            }
        }
    }
}

void mdr_restore(mdr_t *m) { for (int k = 0; k < MDR_MAX_STEPS; k++) m->work[k] = (int16_t)(k % m->nsrc); m->plan_dirty = 1; }

/* ---------------- performance ---------------- */

void mdr_manual_slice(mdr_t *m, int slice, int immediate) {
    if (slice >= 0) slice %= m->nsrc;
    m->man_slice = slice < 0 ? -1 : slice;
    if (slice >= 0 && immediate) m->man_now = 1;
    if (slice >= 0) m->man_trig = 1;
}

/* ---------------- voices ---------------- */

static voice_t *voice_alloc(mdr_t *m) {
    voice_t *best = NULL;
    for (int i = 0; i < MDR_MAX_VOICES; i++) {
        if (!m->v[i].active) return &m->v[i];
        /* steal the one nearest its end (a fading tail), else the oldest (bounded voices, never growth) */
        if (!best || m->v[i].remain < best->remain || (m->v[i].remain == best->remain && m->v[i].age < best->age)) best = &m->v[i];
    }
    return best;
}
static void voice_fade(voice_t *v) {
    if (!v->active) return;
    if (v->remain > FADE_OUT) v->remain = FADE_OUT;
    v->fade_len = FADE_OUT;
}

static int contiguous(const mdr_step_t *a, const mdr_step_t *b) {
    return a->count == 1 && b->count == 1 && !a->rev && !b->rev && !a->manual && !b->manual && a->gain == b->gain &&
           b->slice == a->slice + 1;
}

/* start one event: slice played forward/backward from its edge for dur beats; cont = the next step continues it */
static void spawn(mdr_t *m, int slice, int rev, float gain, double dur, double bpf, int cont) {
    /* the planned cycle's slice size (LOOPLEN); before any plan, the set one */
    double sf = m->plan_cycle != INT64_MIN && m->cyc_sf > 0 ? m->cyc_sf : m->slice_frames;
    double sbeats = m->plan_cycle != INT64_MIN && m->cyc_sbeats > 0 ? m->cyc_sbeats : m->src_beats;
    if (!m->src || sf <= 0) return;
    voice_t *v = voice_alloc(m);
    *v = (voice_t){ 0 };
    v->active = 1; v->dir = rev ? -1 : 1; v->gain = gain; v->slice = (int16_t)slice; v->age = ++m->age; v->sbeats = sbeats;
    int snapped = 0;
    v->pos = rev ? slice_at(m, slice + 1, sf, NULL) - 1 : slice_at(m, slice, sf, &snapped);
    v->fade_in = 1;
    int frames = (int)floor(dur / bpf + 0.5); if (frames < 1) frames = 1;
    if (m->xf > 0) {
        /* crossfade: the event rings on past its end by xe, fading out, while the next fades in over the same time
         * (equal power). A start snapped to a hit fades in only over its pre-roll, so the attack stays sharp. */
        int xe = xf_for(m, frames);
        v->fin = snapped ? (xe < PREROLL ? xe : PREROLL) : xe;
        if (v->fin < FADE_IN) v->fin = FADE_IN;
        v->fade_len = xe > 0 ? xe : 1;
        v->remain = cont ? CONT_INF : frames + xe;
    } else {
        v->fin = FADE_IN;
        v->fade_len = frames / 4 < FADE_OUT ? frames / 4 : FADE_OUT;
        v->remain = cont ? CONT_INF : frames;
    }
    m->primary = cont ? (int)(v - m->v) : -1;
}

static void ensure_plan(mdr_t *m, int64_t c) {
    if (m->plan_cycle != c || m->plan_dirty) {
        mdr_plan_cycle(m, c, m->plan); m->plan_cycle = c; m->plan_dirty = 0;
        m->cyc_sbeats = cycle_src_beats(m, c);
        m->cyc_sf = m->cyc_sbeats == m->src_beats ? m->slice_frames : (m->src ? m->src->frames * (m->sb / m->cyc_sbeats) : 0);
    }
}

static void fire_step(mdr_t *m, int64_t k, double bpf) {
    const int S = m->steps;
    int64_t c = floordiv(k, S); int n = (int)(k - c * S);
    ensure_plan(m, c);
    mdr_step_t st = m->plan[n];
    if (m->man_slice >= 0) st = (mdr_step_t){ (int16_t)m->man_slice, 0, 1, 1.0f, 0, 0, st.prot, 1 };
    m->fired++;
    double sub = m->sb / st.count;

    /* continue the running voice when this step is the next stretch of the same source run */
    voice_t *pv = m->primary >= 0 ? &m->v[m->primary] : NULL;
    if (pv && pv->active && pv->remain == CONT_INF) {
        mdr_step_t prev = { pv->slice, 0, 1, st.gain, 0, 0, 0, 0 };
        if (contiguous(&prev, &st)) {
            pv->slice = st.slice;
            int cont = n + 1 < S && m->man_slice < 0 && contiguous(&st, &m->plan[n + 1]);
            if (!cont) {
                int fr = (int)floor(m->sb / bpf + 0.5);
                if (m->xf > 0) { int xe = xf_for(m, fr); pv->remain = fr + xe; pv->fade_len = xe > 0 ? xe : 1; }
                else { pv->remain = fr; pv->fade_len = fr / 4 < FADE_OUT ? fr / 4 : FADE_OUT; }
                m->primary = -1;
            }
            return;
        }
        voice_fade(pv);   /* expected continuation did not come (a manual step): 1 ms tail */
    }
    m->primary = -1;
    int cont = st.count == 1 && n + 1 < S && m->man_slice < 0 && contiguous(&st, &m->plan[n + 1]);
    spawn(m, st.slice, st.rev, st.gain, sub, bpf, cont);
    double t0 = (double)k * m->sb;
    float g = st.gain;
    for (int j = 1; j < st.count && m->npend < MAX_PEND; j++) {
        g *= 1.0f - st.decay;
        m->pend[m->npend++] = (pend_t){ t0 + j * sub, sub, st.slice, st.rev, g };
    }
}

static void render_span(mdr_t *m, float *l, float *r, int a, int b) {
    const mdr_source_t *s = m->src;
    for (int f = a; f < b; f++) { l[f] = 0; r[f] = 0; }
    if (!s) return;
    for (int i = 0; i < MDR_MAX_VOICES; i++) {
        voice_t *v = &m->v[i];
        if (!v->active) continue;
        double rate = m->bpm > 0 ? m->bpm / (v->sbeats * 60.0 * MDR_SR / s->frames) : 1.0;  /* host tempo / source tempo */
        for (int f = a; f < b; f++) {
            if (v->remain <= 0) { v->active = 0; if (m->primary == i) m->primary = -1; break; }
            double p = fmod(v->pos, (double)s->frames); if (p < 0) p += s->frames;
            int i0 = (int)p; double fr = p - i0; int i1 = i0 + 1 < s->frames ? i0 + 1 : 0;
            float sl = (float)(s->l[i0] + (s->l[i1] - s->l[i0]) * fr), sr = (float)(s->r[i0] + (s->r[i1] - s->r[i0]) * fr);
            float g = v->gain;
            /* with a crossfade, equal-power (sine) fades: an outgoing tail and the next event's fade-in sum to a steady
             * level; without one, the old short linear de-click */
            if (v->fade_in && v->faded_in < v->fin) { float x = (v->faded_in + 1) / (float)(v->fin + 1); g *= m->xf > 0 ? sinf(1.5707963f * x) : x; }
            if (v->remain != CONT_INF && v->fade_len > 0 && v->remain <= v->fade_len) { float x = (v->remain - 1) / (float)v->fade_len; g *= m->xf > 0 ? sinf(1.5707963f * x) : x; }
            l[f] += sl * g; r[f] += sr * g;
            v->faded_in++;
            v->pos += v->dir * rate;
            if (v->remain != CONT_INF) v->remain--;
        }
    }
}

/* ---------------- transport + render ---------------- */

void mdr_set_audition(mdr_t *m, int on) { m->audition = !!on; }

void mdr_song_pos(mdr_t *m, double ppq, double bpm, int playing, int frames) {
    (void)frames;
    m->have_ppq = ppq >= 0 && isfinite(ppq);
    m->ppq = m->have_ppq ? ppq : 0;
    if (bpm > 0 && isfinite(bpm)) m->bpm = bpm;
    m->playing = !!playing;
}

void mdr_render(mdr_t *m, float *l, float *r, int frames) {
    if (frames <= 0) return;
    const double bpf = m->bpm / 60.0 / MDR_SR;
    int running = 0;
    if (m->playing && m->have_ppq) {
        running = 1;
        if (!m->was_running) {                 /* transport start: the phrase restarts at the song position */
            m->offset = 0; m->mono = m->ppq; m->sent_to = m->mono; m->npend = 0; m->resync = 1;
        } else {
            m->mono = m->ppq + m->offset;
            if (fabs(m->mono - m->sent_to) > 1.0) {
                /* a loop wrap or locate: keep the phrase clock running, bar-aligned to MPC's position */
                m->offset = floor((m->sent_to - m->ppq) / 4.0 + 0.5) * 4.0;
                m->mono = m->ppq + m->offset;
                if (fabs(m->mono - m->sent_to) > 1.0) { m->sent_to = m->mono; m->npend = 0; m->resync = 1; }
            }
        }
    } else if (m->audition) {
        running = 1;
        if (!m->was_running) { m->aud_pos = 0; m->sent_to = 0; m->npend = 0; m->resync = 1; }
        m->mono = m->aud_pos;
        m->aud_pos += frames * bpf;
    }
    if (!running) {
        if (m->was_running) { for (int i = 0; i < MDR_MAX_VOICES; i++) voice_fade(&m->v[i]); m->primary = -1; m->npend = 0; }
        m->was_running = 0;
        if (m->man_trig && m->man_slice >= 0) {   /* stopped: a pad plays its slice once, like a sampler */
            for (int i = 0; i < MDR_MAX_VOICES; i++) voice_fade(&m->v[i]);
            spawn(m, m->man_slice, 0, 1.0f, m->sb, bpf, 0);
            m->primary = -1;
        }
        m->man_trig = m->man_now = 0;
        render_span(m, l, r, 0, frames);
        return;
    }
    m->was_running = 1;
    m->man_trig = 0;

    const double end = m->mono + frames * bpf;
    double start = m->sent_to;
    if (start < m->mono - 1.0) { start = m->mono; m->resync = 1; }   /* never replay more than the jitter allows */
    if (m->resync) { m->next_k = (int64_t)ceil(start / m->sb - 1e-9); m->resync = 0; }
    if (end <= start) {   /* a tempo change stepped back: nothing twice */
        render_span(m, l, r, 0, frames);
        if (m->playing && m->have_ppq) m->ppq += frames * bpf;
        return;
    }

    if (m->man_now) {                          /* immediate pad: sound now, until the next step boundary */
        m->man_now = 0;
        double next = (floor(m->mono / m->sb + 1e-9) + 1) * m->sb;
        voice_t *pv = m->primary >= 0 ? &m->v[m->primary] : NULL;
        if (pv) voice_fade(pv);
        m->primary = -1;
        spawn(m, m->man_slice >= 0 ? m->man_slice : 0, 0, 1.0f, next - m->mono, bpf, 0);
    }

    int64_t k = m->next_k;   /* exact: a boundary fired once is never fired again, however close the float ends fall */
    int cur = 0;
    for (;;) {
        double tk = (double)k * m->sb;
        int pi = -1; double tp = 1e300;
        for (int i = 0; i < m->npend; i++) if (m->pend[i].t < tp) { tp = m->pend[i].t; pi = i; }
        int is_step = tk <= tp;
        double t = is_step ? tk : tp;
        int at = (int)floor((t - m->mono) / bpf + 0.5);   /* the frame it lands on; a piece only takes what lands in it */
        if (at >= frames) break;
        if (at < cur) at = cur;
        render_span(m, l, r, cur, at);
        cur = at;
        if (is_step) { fire_step(m, k, bpf); m->next_k = ++k; }
        else {
            pend_t p = m->pend[pi]; m->pend[pi] = m->pend[--m->npend];
            spawn(m, p.slice, p.rev, p.gain, p.dur, bpf, 0);   /* the queue is emptied on every re-anchor */
        }
    }
    render_span(m, l, r, cur, frames);
    m->sent_to = end;
    if (m->playing && m->have_ppq) m->ppq += frames * bpf;   /* a block rendered in pieces (MIDI inside it): the next piece starts here */
}

double mdr_position(const mdr_t *m) { return m->mono; }
uint64_t mdr_fired(const mdr_t *m) { return m->fired; }
int mdr_active_voices(const mdr_t *m) { int n = 0; for (int i = 0; i < MDR_MAX_VOICES; i++) n += m->v[i].active; return n; }

int mdr_source_peaks_of(const mdr_source_t *s, int bins, float *mn, float *mx) {
    if (!s || bins <= 0) return 0;
    for (int b = 0; b < bins; b++) {
        int a = (int)((int64_t)s->frames * b / bins), z = (int)((int64_t)s->frames * (b + 1) / bins);
        float lo = 0, hi = 0;
        for (int f = a; f < z; f++) { float v = 0.5f * (s->l[f] + s->r[f]); if (v < lo) lo = v; if (v > hi) hi = v; }
        mn[b] = lo; mx[b] = hi;
    }
    return bins;
}
int mdr_source_peaks(const mdr_t *m, int bins, float *mn, float *mx) { return mdr_source_peaks_of(m->src, bins, mn, mx); }
size_t mdr_sizeof(void) { return sizeof(mdr_t); }
void mdr_copy_view(mdr_t *dst, const mdr_t *src) { memcpy(dst, src, sizeof *dst); dst->src = NULL; }
int mdr_op_in_zone(const mdr_t *m, int i, int n) { return i >= 0 && i < MDR_MAX_OPS && n >= 0 && n < m->steps && in_zone(m, &m->ops[i], n); }
int mdr_op_in_zone_cycle(const mdr_t *m, int i, int64_t c, int n) {
    if (i < 0 || i >= MDR_MAX_OPS || n < 0 || n >= m->steps) return 0;
    uint8_t z[MDR_MAX_STEPS]; mdr_op_zone_steps(m, i, c, z); return z[n];
}
int mdr_step_protected(const mdr_t *m, int n) { return n >= 0 && n < m->steps && is_prot(m, n); }
