/* MDR Resynth — modulation-driven rhythmic resynthesis engine (core).
 *
 * Host-independent C core: immutable source audio, slicing, a working event pattern, ordered operator chain with
 * per-instance zones, LFO modulation matrix, global protection, manual slice intervention, and a sample-accurate
 * renderer. The VST2/MPC layer (params, skin, overlay) sits on top of this API.
 *
 * Threads: every function except mdr_source_build/mdr_source_free is called with the instance serialized against
 * render (the mpc-vst-plugins wrapper's per-instance lock). Building a source (file decode, resampling) happens off the
 * audio thread; mdr_set_source only swaps a pointer.
 *
 * Time: 4/4 assumed (a bar = 4 beats). All musical positions are in beats (quarter notes). */
#pragma once
#include <stddef.h>
#include <stdint.h>

#define MDR_SR          44100
#define MDR_MAX_STEPS   512     /* 16 bars of 1/32 */
#define MDR_FINE_BEATS  0.125   /* zone/protection grid: 1/32 note */
#define MDR_FINE_CELLS  512     /* 16 bars */
#define MDR_MAX_OPS     8
#define MDR_MAX_LFOS    4
#define MDR_MAX_ROUTES  16
#define MDR_MAX_VOICES  24
#define MDR_MAX_SUB     8       /* retriggers per step (ratchet ceiling) */
#define MDR_MAX_BARS    16

typedef struct mdr mdr_t;
typedef struct mdr_source mdr_source_t;

/* slice resolutions, index -> beats */
enum { MDR_RES_32, MDR_RES_16, MDR_RES_8, MDR_RES_4, MDR_RES_2, MDR_RES_1BAR, MDR_RES_2BAR, MDR_RES_4BAR, MDR_RES_COUNT };
double mdr_res_beats(int res);

/* operator types (processing order = instance index order) */
enum { MDR_OP_NONE, MDR_OP_RATCHET, MDR_OP_REPEAT, MDR_OP_SHUFFLE, MDR_OP_REVERSE, MDR_OP_JUMP, MDR_OP_TYPES };
/* operator parameters, all normalized 0..1 (the modulation destinations) */
enum { MDR_P_PROB, MDR_P_AMOUNT, MDR_P_SHAPE, MDR_NP };
#define MDR_P_ZMOVE 3   /* modulation-only operator target: moves the zone, -1..1 = -1..+1 bar (no knob, base 0) */
#define MDR_P_ZEVERY 4  /* modulation-only operator target: the zone rule's repeat, +-4 places on ONCE/1/2/4/8 bars,
                           taken at each cycle's start (needs mdr_op_zone_rule) */
/* AMOUNT: ratchet count 2..8 | repeat length 1/2/4/8 steps | shuffle distance 1..8 | jump range
 * SHAPE:  ratchet decay 0..0.9 | repeat hold 1..4 repeats */

enum { MDR_W_SINE, MDR_W_TRI, MDR_W_SAW_UP, MDR_W_SAW_DOWN, MDR_W_SQUARE, MDR_W_SH,
       /* added in 0.3 (appended: saved indices keep their wave) */
       MDR_W_SMOOTH,    /* random values glided into each other (cosine) */
       MDR_W_PULSE,     /* high for the first quarter of the cycle */
       MDR_W_EXP_UP,    /* slow start, fast rise */
       MDR_W_EXP_DOWN,  /* fast fall, slow tail */
       MDR_W_STEPS,     /* a rising staircase of 4 steps */
       MDR_W_ARCH,      /* one smooth hump per cycle */
       MDR_W_RSTEPS,    /* a new random level 16 times per cycle (S&H holds one per cycle) */
       MDR_W_COUNT };

/* one planned step of the working pattern (after the operator chain) */
typedef struct {
    int16_t slice;      /* source slice index */
    uint8_t rev;        /* play backwards */
    uint8_t count;      /* triggers in the step (1 = plain) */
    float gain;
    float decay;        /* per-retrigger gain decay */
    uint16_t ops;       /* bitmask of operator instances that changed this step */
    uint8_t prot;       /* protected step */
    uint8_t manual;     /* played from a manual intervention (render-time only) */
} mdr_step_t;

/* ---- lifecycle ---- */
mdr_t *mdr_create(uint64_t seed);
void mdr_destroy(mdr_t *m);

/* ---- source (build off the audio thread; set swaps and returns the previous one for the caller to free later) ---- */
mdr_source_t *mdr_source_build(const float *l, const float *r, int frames, int sample_rate);   /* also finds its hits */
int mdr_source_hits(const mdr_source_t *s, const int **on);   /* hit frames (ascending), for tests and the screen */
#define MDR_SLICE_GRID      0
#define MDR_SLICE_TRANSIENT 1
void mdr_set_xfade_ms(mdr_t *m, float ms);   /* 0 = the old ~1 ms cut at each jump */
void mdr_set_slicing(mdr_t *m, int mode);    /* MDR_SLICE_GRID / MDR_SLICE_TRANSIENT */
double mdr_slice_start(const mdr_t *m, int slice, int *snapped);   /* source frame a slice starts at (the set slice size) */
double mdr_slice_frac(const mdr_t *m, int slice, int *snapped);    /* the same, as a fraction of the source (the screen) */
void mdr_source_free(mdr_source_t *s);
mdr_source_t *mdr_set_source(mdr_t *m, mdr_source_t *s);
int mdr_source_frames(const mdr_source_t *s);

/* ---- structure ---- */
void mdr_set_seed(mdr_t *m, uint64_t seed);
void mdr_set_source_bars(mdr_t *m, double bars);  /* musical length of the source; sets its tempo */
void mdr_set_resolution(mdr_t *m, int res);
void mdr_set_buffer_bars(mdr_t *m, int bars);      /* working buffer length, 1..16 */
int mdr_steps(const mdr_t *m);
int mdr_source_slices(const mdr_t *m);
double mdr_step_beats(const mdr_t *m);

/* ---- operators ---- */
void mdr_op_set_type(mdr_t *m, int i, int type);
void mdr_op_set_enabled(mdr_t *m, int i, int on);
void mdr_op_set_param(mdr_t *m, int i, int p, float v);
void mdr_op_zone_clear(mdr_t *m, int i);
void mdr_op_zone_set(mdr_t *m, int i, double beat_from, double beat_to, int on);   /* [from, to) within the buffer */
/* the zone as a rule: len beats from beat `from`, repeated every `every` beats (0 = once), cut at 64 beats. Replaces the
 * zone; ZEVERY routes vary `every` along 0, 4, 8, 16, 32. mdr_op_zone_clear/set drop the rule. */
void mdr_op_zone_rule(mdr_t *m, int i, double from, double len, double every);

/* ---- protection (global, on the fine grid) ---- */
void mdr_protect_clear(mdr_t *m);
void mdr_protect_set(mdr_t *m, double beat_from, double beat_to, int on);

/* ---- modulation ---- */
void mdr_lfo_set(mdr_t *m, int i, int wave, double cycle_bars, float phase, float depth, float offset);
float mdr_lfo_value(const mdr_t *m, int i, double beat);   /* -1..1 */
/* a route's target: op >= 0 with param MDR_P_PROB/AMOUNT/SHAPE/ZMOVE, or op = MDR_RT_GLOBAL with param one of MDR_G_* */
#define MDR_RT_GLOBAL -1
enum { MDR_G_LEVEL,        /* step level: 1 + mod, clamped 0..1 (the modulation can only lower it) */
       MDR_G_SLICE,        /* which slice each step plays: shifted by mod x half the slices (protected steps keep theirs) */
       MDR_G_LFO_DEPTH,    /* + LFO index: that LFO's depth (one level: the source LFO is taken at its own depth) */
       MDR_G_LOOPLEN = MDR_G_LFO_DEPTH + MDR_MAX_LFOS,   /* the source's length: x 1/4 .. x4 (powers of two), per cycle */
       MDR_G_VARIATION,    /* the seed of the cycle's decisions: +-16, per cycle (the LFOs' own randomness keeps the set seed) */
       MDR_G_COUNT };
float mdr_cycle_mod(const mdr_t *m, int g, int64_t cycle);   /* a global target at cycle c's start */
int mdr_cycle_slices(const mdr_t *m, int64_t cycle);          /* source slices in cycle c (LOOPLEN) */
void mdr_route_set(mdr_t *m, int r, int enabled, int lfo, int op, int param, float amount);  /* amount -1..1 */
float mdr_op_effective(const mdr_t *m, int i, int p, double beat);   /* 0..1; MDR_P_ZMOVE: -1..1 */
float mdr_mod_global(const mdr_t *m, int g, double beat);           /* the sum of the routes to global target g, -1..1 */
float mdr_lfo_depth(const mdr_t *m, int i, double beat);            /* LFO i's depth after modulation */

/* ---- working pattern ---- */
void mdr_restore(mdr_t *m);                       /* working pattern = original source order */

/* ---- performance ---- */
void mdr_manual_slice(mdr_t *m, int slice, int immediate);   /* hold a slice; -1 releases (back to the pattern) */

/* ---- transport + audio ---- */
void mdr_set_audition(mdr_t *m, int on);   /* internal transport while the host is stopped */
/* once per host block, before render: ppq at block start (<0 if unknown), tempo, playing */
void mdr_song_pos(mdr_t *m, double ppq, double bpm, int playing, int frames);
void mdr_render(mdr_t *m, float *l, float *r, int frames);   /* adds nothing: overwrites l/r */

/* ---- introspection (tests, display) ---- */
void mdr_plan_cycle(mdr_t *m, int64_t cycle, mdr_step_t *out);  /* deterministic plan of one buffer cycle */
double mdr_position(const mdr_t *m);       /* engine (phrase) clock in beats at the last block start */
uint64_t mdr_fired(const mdr_t *m);        /* steps fired since create (tests) */
int mdr_active_voices(const mdr_t *m);
/* display: min/max of the current source (mono) in bins equal parts; returns bins written (0 without a source) */
int mdr_source_peaks(const mdr_t *m, int bins, float *mn, float *mx);
int mdr_source_peaks_of(const mdr_source_t *s, int bins, float *mn, float *mx);   /* any thread that owns s */
/* a copy of the instance for a screen thread to read at leisure (no audio, no source: the copy's source is NULL, so
 * only the pattern, operator, LFO and transport functions may be used on it; never render it) */
size_t mdr_sizeof(void);
void mdr_copy_view(mdr_t *dst, const mdr_t *src);
int mdr_op_in_zone(const mdr_t *m, int i, int step);   /* operator i may act on buffer step n (zone as set) */
int mdr_op_in_zone_cycle(const mdr_t *m, int i, int64_t cycle, int step);   /* ... in that cycle (ZMOVE, ZEVERY) */
void mdr_op_zone_steps(const mdr_t *m, int i, int64_t cycle, uint8_t *out);  /* the same for every step at once */
int mdr_step_protected(const mdr_t *m, int step);
