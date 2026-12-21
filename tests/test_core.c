/* Offline tests of the MDR engine core (tests A-H: playback, slice resolutions, scoped ratchet, overlapping operators, modulation, protection, long evolution, manual slices; plus host-timing cases from mpc-vst-plugins MIDI_TIMING.md).
 * Synthetic source, 2 bars at 105 BPM so a 1/16 slice is exactly 6300 frames:
 *   L = (slice16 + 1) / 64 (which slice is playing), R = 0.5 * position inside its 1/16 (direction, retriggers). */
#include "../src/mdr.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BPM 105.0
#define F16 6300
#define SRC_FRAMES (32 * F16)
#define BLK 128
static float SL[SRC_FRAMES], SR_[SRC_FRAMES];
static int fails = 0, checks = 0;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("  FAIL %s:%d: ", __func__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void make_source(void) {
    for (int i = 0; i < SRC_FRAMES; i++) { SL[i] = (i / F16 + 1) / 64.0f; SR_[i] = 0.5f * (i % F16) / F16; }
}
static mdr_t *fresh(uint64_t seed) {
    mdr_t *m = mdr_create(seed);
    mdr_set_source(m, mdr_source_build(SL, SR_, SRC_FRAMES, 44100));
    mdr_set_source_bars(m, 2);
    mdr_set_resolution(m, MDR_RES_16);
    mdr_set_buffer_bars(m, 2);
    return m;
}
static void done(mdr_t *m) { mdr_source_free(mdr_set_source(m, NULL)); mdr_destroy(m); }

/* play n frames from ppq0 with an ideal host; jitter adds MPC-like noise to each block's reported ppq */
static float *play(mdr_t *m, double ppq0, int n, float **right, double jitter) {
    float *L = calloc(n, sizeof(float)), *R = calloc(n, sizeof(float));
    double bpb = BPM / 60.0 / 44100 * BLK; unsigned s = 12345;
    for (int b = 0; b * BLK < n; b++) {
        int fr = n - b * BLK < BLK ? n - b * BLK : BLK;
        s = s * 1103515245u + 12345u;
        double j = jitter * (((s >> 16) & 0x7fff) / 32767.0 * 2 - 1);
        mdr_song_pos(m, ppq0 + b * bpb + j, BPM, 1, fr);
        mdr_render(m, L + b * BLK, R + b * BLK, fr);
    }
    if (right) *right = R; else free(R);
    return L;
}
static int slice_at(float l) { return (int)floor(l * 64 + 0.5) - 1; }   /* 1/16 index from L */

static void test_A_basic_playback(void) {
    mdr_t *m = fresh(1);
    int n = 3 * SRC_FRAMES; float *R, *L = play(m, 0, n, &R, 0);
    int bad = 0, cmp = 0;
    for (int i = 0; i < n; i++) {
        int p = i % SRC_FRAMES;
        if (p < 16 || p >= SRC_FRAMES - 48) continue;   /* the loop seam's fade-in / fade-out */
        cmp++; if (fabsf(L[i] - SL[p]) > 1e-6f || fabsf(R[i] - SR_[p]) > 1e-6f) bad++;
    }
    CHECK(bad == 0, "untransformed playback differs from the source in %d of %d frames", bad, cmp);
    free(L); free(R); done(m);
}

static void test_B_slicing_resolutions(void) {
    /* hold slice s at each resolution: every step plays that slice from its start */
    static const int res[] = { MDR_RES_32, MDR_RES_16, MDR_RES_4, MDR_RES_1BAR, MDR_RES_2BAR, MDR_RES_4BAR };
    for (unsigned t = 0; t < sizeof res / sizeof *res; t++) {
        mdr_t *m = fresh(2);
        mdr_set_resolution(m, res[t]); mdr_set_buffer_bars(m, 4);
        int ns = mdr_source_slices(m), s = ns > 1 ? ns - 1 : 0;
        mdr_manual_slice(m, s, 0);
        double sb = mdr_step_beats(m); int step_fr = (int)(sb * 60 / BPM * 44100 + 0.5);
        int n = 2 * step_fr + 64; float *L = play(m, 0, n, NULL, 0);
        int src0 = (int)(s * (double)SRC_FRAMES * sb / 8.0);
        int probe = step_fr / 2, want = (src0 + probe) % SRC_FRAMES;
        CHECK(fabsf(L[step_fr + probe] - SL[want]) < 1e-6f, "res %d slice %d/%d: got slice16 %d want %d", res[t], s, ns,
              slice_at(L[step_fr + probe]), slice_at(SL[want]));
        free(L); done(m);
    }
}

static void test_C_scoped_ratchet(void) {
    mdr_t *m = fresh(3);
    mdr_op_set_type(m, 0, MDR_OP_RATCHET); mdr_op_set_enabled(m, 0, 1);
    mdr_op_set_param(m, 0, MDR_P_PROB, 1); mdr_op_set_param(m, 0, MDR_P_AMOUNT, (4 - 2) / 6.0f);   /* count 4 */
    mdr_op_zone_set(m, 0, 7.0, 8.0, 1);   /* last four 1/16 of the 2-bar loop */
    float *R, *L = play(m, 0, SRC_FRAMES, &R, 0);
    int outside_bad = 0;
    for (int i = 16; i < 28 * F16 - 48; i++) if (fabsf(L[i] - SL[i]) > 1e-6f) outside_bad++;
    CHECK(outside_bad == 0, "material outside the zone changed in %d frames", outside_bad);
    for (int st = 28; st < 32; st++)
        for (int j = 0; j < 4; j++) {
            int f = st * F16 + j * (F16 / 4) + 100;
            CHECK(slice_at(L[f]) == st && R[f] < 0.5f * 200 / F16 + 1e-4f, "step %d retrigger %d: slice %d ramp %.4f", st, j, slice_at(L[f]), R[f]);
        }
    free(L); free(R); done(m);
}

static void setup_overlap(mdr_t *m) {
    mdr_op_set_type(m, 0, MDR_OP_SHUFFLE); mdr_op_set_enabled(m, 0, 1);
    mdr_op_set_param(m, 0, MDR_P_PROB, 0.5f); mdr_op_set_param(m, 0, MDR_P_AMOUNT, 0.3f); mdr_op_zone_set(m, 0, 0, 4, 1);
    mdr_op_set_type(m, 1, MDR_OP_RATCHET); mdr_op_set_enabled(m, 1, 1);
    mdr_op_set_param(m, 1, MDR_P_PROB, 0.5f); mdr_op_set_param(m, 1, MDR_P_AMOUNT, 0.5f); mdr_op_zone_set(m, 1, 2, 6, 1);
}
static void test_D_independent_overlapping(void) {
    mdr_t *a = fresh(4), *b = fresh(4), *c = fresh(5);
    setup_overlap(a); setup_overlap(b); setup_overlap(c);
    int n = 4 * SRC_FRAMES; float *La = play(a, 0, n, NULL, 0), *Lb = play(b, 0, n, NULL, 0), *Lc = play(c, 0, n, NULL, 0);
    CHECK(memcmp(La, Lb, n * sizeof(float)) == 0, "same seed and settings rendered differently");
    CHECK(memcmp(La, Lc, n * sizeof(float)) != 0, "a different seed rendered identically");
    mdr_step_t p[MDR_MAX_STEPS]; int shuffled = 0, ratcheted = 0, both = 0, stray = 0;
    for (int cy = 0; cy < 16; cy++) {
        mdr_plan_cycle(a, cy, p);
        for (int s = 0; s < 32; s++) {
            int sh = p[s].ops & 1, ra = p[s].ops & 2;
            shuffled += !!sh; ratcheted += !!ra; both += sh && ra;
            if ((sh && s >= 16) || (ra && (s < 8 || s >= 24))) stray++;
        }
    }
    CHECK(stray == 0, "%d operator actions outside their zones", stray);
    CHECK(shuffled > 0 && ratcheted > 0 && both > 0, "overlap not exercised: shuffle %d ratchet %d both %d", shuffled, ratcheted, both);
    free(La); free(Lb); free(Lc); done(a); done(b); done(c);
}

static void test_E_modulation(void) {
    mdr_t *m = fresh(6);
    mdr_op_set_type(m, 0, MDR_OP_RATCHET); mdr_op_set_enabled(m, 0, 1); mdr_op_zone_set(m, 0, 0, 8, 1);
    mdr_op_set_param(m, 0, MDR_P_PROB, 0.5f); mdr_op_set_param(m, 0, MDR_P_AMOUNT, 0.5f);
    mdr_lfo_set(m, 0, MDR_W_SINE, 3, 0, 1, 0); mdr_lfo_set(m, 1, MDR_W_TRI, 8, 0, 1, 0);
    mdr_route_set(m, 0, 1, 0, 0, MDR_P_AMOUNT, 0.5f);   /* LFO1 -> density */
    mdr_route_set(m, 1, 1, 1, 0, MDR_P_PROB, 0.5f);     /* LFO2 -> probability */
    /* effective values follow each LFO independently */
    for (double b = 0; b < 96; b += 1.5) {
        float d = mdr_op_effective(m, 0, MDR_P_AMOUNT, b), pr = mdr_op_effective(m, 0, MDR_P_PROB, b);
        float ed = 0.5f + 0.5f * mdr_lfo_value(m, 0, b), ep = 0.5f + 0.5f * mdr_lfo_value(m, 1, b);
        CHECK(fabsf(d - ed) < 1e-6f && fabsf(pr - ep) < 1e-6f, "beat %.1f: density %.3f/%.3f prob %.3f/%.3f", b, d, ed, pr, ep);
    }
    /* audible: mean ratchet count per cycle and hit rate both move over a 24-bar phrase */
    mdr_step_t p[MDR_MAX_STEPS]; double cmin = 9, cmax = 0, hmin = 1, hmax = 0;
    for (int cy = 0; cy < 12; cy++) {
        mdr_plan_cycle(m, cy, p); int hits = 0, sum = 0;
        for (int s = 0; s < 32; s++) if (p[s].count > 1) { hits++; sum += p[s].count; }
        double mc = hits ? (double)sum / hits : 0, hr = hits / 32.0;
        if (hits) { if (mc < cmin) cmin = mc; if (mc > cmax) cmax = mc; }
        if (hr < hmin) hmin = hr; if (hr > hmax) hmax = hr;
    }
    CHECK(cmax - cmin > 1.5 && hmax - hmin > 0.3, "modulation not audible: count %.2f..%.2f hit rate %.2f..%.2f", cmin, cmax, hmin, hmax);
    done(m);
}

static void test_F_protection(void) {
    mdr_t *m = fresh(7);
    mdr_op_set_type(m, 0, MDR_OP_REPEAT); mdr_op_set_enabled(m, 0, 1); mdr_op_zone_set(m, 0, 0, 8, 1);
    mdr_op_set_param(m, 0, MDR_P_PROB, 1); mdr_op_set_param(m, 0, MDR_P_AMOUNT, 2 / 3.0f); mdr_op_set_param(m, 0, MDR_P_SHAPE, 1);  /* len 4, hold 4 */
    mdr_op_set_type(m, 1, MDR_OP_RATCHET); mdr_op_set_enabled(m, 1, 1); mdr_op_zone_set(m, 1, 0, 8, 1);
    mdr_op_set_param(m, 1, MDR_P_PROB, 0.6f);
    mdr_protect_set(m, 0, 0.25, 1); mdr_protect_set(m, 4, 4.25, 1);   /* both downbeats */
    int n = 8 * SRC_FRAMES; float *R, *L = play(m, 0, n, &R, 0);
    int bad = 0, changed = 0;
    for (int cy = 0; cy < 8; cy++)
        for (int st = 0; st < 32; st++) {
            int base = cy * SRC_FRAMES + st * F16, prot = st == 0 || st == 16;
            for (int f = 16; f < F16 - 48; f++) {
                int same = fabsf(L[base + f] - SL[st * F16 + f]) < 1e-6f && fabsf(R[base + f] - SR_[st * F16 + f]) < 1e-6f;
                if (prot && !same) bad++;
                if (!prot && !same) { changed++; break; }
            }
        }
    CHECK(bad == 0, "protected downbeats altered in %d frames", bad);
    CHECK(changed > 100, "operators barely acted (%d steps changed)", changed);
    /* the protected steps begin cleanly: nothing from the step before rings into them */
    for (int cy = 1; cy < 8; cy++) {
        int f = cy * SRC_FRAMES + 16 * F16 + 2;
        float clean = SL[16 * F16 + 2];   /* either it continues the run before it, or starts fresh inside its 16-frame fade-in */
        CHECK(fabsf(L[f] - clean) < 1e-6f || fabsf(L[f] - clean * 3 / 17.0f) < 1e-6f, "bleed into protected step at cycle %d: %.6f", cy, L[f]);
    }
    free(L); free(R); done(m);
}

static void test_G_extended_evolution(void) {
    mdr_t *m = fresh(8);
    mdr_op_set_type(m, 0, MDR_OP_SHUFFLE); mdr_op_set_enabled(m, 0, 1); mdr_op_zone_set(m, 0, 0, 8, 1);
    mdr_op_set_type(m, 1, MDR_OP_REPEAT); mdr_op_set_enabled(m, 1, 1); mdr_op_zone_set(m, 1, 4, 8, 1);
    mdr_op_set_param(m, 0, MDR_P_PROB, 0.1f); mdr_op_set_param(m, 1, MDR_P_PROB, 0.1f);
    mdr_lfo_set(m, 0, MDR_W_SINE, 3, 0, 1, 0); mdr_lfo_set(m, 1, MDR_W_TRI, 7, 0, 1, 0);
    mdr_route_set(m, 0, 1, 0, 0, MDR_P_PROB, 0.4f); mdr_route_set(m, 1, 1, 1, 1, MDR_P_PROB, 0.4f);
    mdr_route_set(m, 2, 1, 1, 0, MDR_P_AMOUNT, 0.6f);
    mdr_step_t p[MDR_MAX_STEPS]; int quiet = 0, busy = 0; double minc = 1, maxc = 0;
    for (int cy = 0; cy < 32; cy++) {   /* 64 bars */
        mdr_plan_cycle(m, cy, p); int ch = 0;
        for (int s = 0; s < 32; s++) ch += p[s].ops != 0;
        double r = ch / 32.0; if (r < minc) minc = r; if (r > maxc) maxc = r;
        quiet += r < 0.15; busy += r > 0.4;
    }
    CHECK(quiet > 0 && busy > 0, "no long-form contour over 64 bars: changed-step share %.2f..%.2f", minc, maxc);
    done(m);
}

static void test_H_manual_intervention(void) {
    mdr_t *a = fresh(9), *b = fresh(9);
    setup_overlap(a); setup_overlap(b);
    int n = SRC_FRAMES;
    float *Lb = play(b, 0, n, NULL, 0);
    /* a: same run, but hold slice 5 over steps 8..11 (pressed in step 7, quantized), released in step 11 */
    float *La = calloc(n, sizeof(float)), *Ra = calloc(n, sizeof(float));
    double bpb = BPM / 60.0 / 44100 * BLK;
    for (int k = 0; k * BLK < n; k++) {
        int f0 = k * BLK;
        if (f0 / F16 == 7 && (f0 - BLK) / F16 == 6) mdr_manual_slice(a, 5, 0);
        if (f0 / F16 == 11 && (f0 - BLK) / F16 == 10) mdr_manual_slice(a, -1, 0);
        mdr_song_pos(a, k * bpb, BPM, 1, BLK); mdr_render(a, La + f0, Ra + f0, BLK);
    }
    for (int st = 8; st < 12; st++) CHECK(slice_at(La[st * F16 + F16 / 2]) == 5, "held step %d plays slice %d", st, slice_at(La[st * F16 + F16 / 2]));
    int back = 0;
    for (int i = 12 * F16 + 16; i < 24 * F16; i++) back += fabsf(La[i] - Lb[i]) > 1e-6f;
    CHECK(back == 0, "did not return to the autonomous pattern (%d frames differ)", back);
    free(La); free(Ra); free(Lb); done(a); done(b);
}

static void test_timing_jitter_and_loops(void) {
    /* MPC 2-bar loop with MPC-like jitter; buffer 4 bars: the phrase clock keeps running across MPC's wraps */
    mdr_t *m = fresh(10); mdr_set_buffer_bars(m, 4);
    double bpb = BPM / 60.0 / 44100 * BLK, pos = 0; unsigned s = 99; int loops = 0;
    float L[BLK], R[BLK];
    while (loops < 50) {
        s = s * 1103515245u + 12345u;
        double j = (((s >> 16) & 0x7fff) / 32767.0) * 0.0011 - 0.0009;
        double rep = pos + j; if (rep < 0) rep = 0;
        mdr_song_pos(m, rep, BPM, 1, BLK); mdr_render(m, L, R, BLK);
        pos += bpb; if (pos >= 8.0) { pos -= 8.0; loops++; }
    }
    uint64_t want = 50 * 32;   /* 1/16 steps in 50 MPC loops of 2 bars */
    long d = (long)mdr_fired(m) - (long)want;
    CHECK(labs(d) <= 1, "fired %llu steps over 50 loops, want %llu", (unsigned long long)mdr_fired(m), (unsigned long long)want);
    CHECK(mdr_position(m) > 50 * 8 - 1, "phrase clock restarted at MPC's loop (%.2f)", mdr_position(m));
    done(m);

    /* tempo-change stepback: ppq steps back 0.12 beat every 40 blocks; no step may fire twice */
    m = fresh(11); pos = 0; uint64_t blocks = 0;
    while (pos < 64) {
        mdr_song_pos(m, pos, BPM, 1, BLK); mdr_render(m, L, R, BLK);
        pos += bpb; if (++blocks % 40 == 0) pos -= 0.12;
    }
    long fired = (long)mdr_fired(m), max_ok = (long)ceil(64 / 0.25) + 1;
    CHECK(fired <= max_ok, "steps doubled on tempo stepback: %ld > %ld", fired, max_ok);
    done(m);
}

static void test_bounded_and_finite(void) {
    mdr_t *m = fresh(12); mdr_set_resolution(m, MDR_RES_32);
    for (int i = 0; i < MDR_MAX_OPS; i++) {
        mdr_op_set_type(m, i, i % 2 ? MDR_OP_RATCHET : MDR_OP_REPEAT); mdr_op_set_enabled(m, i, 1);
        mdr_op_set_param(m, i, MDR_P_PROB, 1); mdr_op_set_param(m, i, MDR_P_AMOUNT, 1); mdr_op_zone_set(m, i, 0, 8, 1);
    }
    mdr_op_set_param(m, 0, MDR_P_PROB, NAN);   /* ignored */
    float L[BLK], R[BLK]; double bpb = 300.0 / 60 / 44100 * BLK; int maxv = 0, nonfinite = 0; float peak = 0;
    for (int b = 0; b < 20000; b++) {
        mdr_song_pos(m, b * bpb, 300, 1, BLK); mdr_render(m, L, R, BLK);
        int v = mdr_active_voices(m); if (v > maxv) maxv = v;
        for (int i = 0; i < BLK; i++) { if (!isfinite(L[i]) || !isfinite(R[i])) nonfinite++; if (fabsf(L[i]) > peak) peak = fabsf(L[i]); }
    }
    CHECK(maxv <= MDR_MAX_VOICES && nonfinite == 0, "voices %d nonfinite %d", maxv, nonfinite);
    CHECK(peak < 2.0f, "peak %.3f: retriggers stack up", peak);
    done(m);
}


static void test_split_blocks(void) {
    /* a host block rendered in pieces (MIDI inside it, SAMPLE_ACCURATE) sounds the same as whole blocks */
    mdr_t *a = fresh(13), *b = fresh(13); setup_overlap(a); setup_overlap(b);
    int n = 2 * SRC_FRAMES; float *La = play(a, 0, n, NULL, 0);
    float *Lb = calloc(n, sizeof(float)), R[BLK]; double bpb = BPM / 60.0 / 44100 * BLK;
    for (int k = 0; k * BLK < n; k++) {
        mdr_song_pos(b, k * bpb, BPM, 1, BLK);
        int cuts[] = { 0, 17, 90, BLK };
        for (int c = 0; c < 3; c++) mdr_render(b, Lb + k * BLK + cuts[c], R, cuts[c + 1] - cuts[c]);
    }
    int bad = 0; for (int i = 0; i < n; i++) bad += fabsf(La[i] - Lb[i]) > 1e-5f;
    CHECK(bad < 64, "split rendering differs in %d frames", bad);
    free(La); free(Lb); done(a); done(b);
}


static void test_pad_while_stopped(void) {
    mdr_t *m = fresh(14);
    float L[BLK], R[BLK]; float peak = 0;
    mdr_song_pos(m, 0, BPM, 0, BLK); mdr_render(m, L, R, BLK);
    mdr_manual_slice(m, 3, 0);
    for (int b = 0; b < 40; b++) { mdr_song_pos(m, 0, BPM, 0, BLK); mdr_render(m, L, R, BLK); for (int i = 0; i < BLK; i++) if (fabsf(L[i]) > peak) peak = fabsf(L[i]); }
    CHECK(fabsf(peak - 4 / 64.0f) < 1e-4f, "stopped pad: slice 3 did not sound (peak %.4f)", peak);
    done(m);
}


/* 0.3: the new LFO waves and modulation targets (plans only: deterministic, no audio needed) */
static void test_mod_targets(void) {
    mdr_t *m = fresh(9);
    /* every wave stays in -1..1 and is a function of the position only */
    for (int w = 0; w < MDR_W_COUNT; w++) {
        mdr_lfo_set(m, 0, w, 1, 0, 1, 0);
        float lo = 2, hi = -2; int same = 1;
        for (int k = 0; k < 400; k++) {
            double b = k * 0.05; float v = mdr_lfo_value(m, 0, b);
            if (v < lo) lo = v; if (v > hi) hi = v;
            same &= v == mdr_lfo_value(m, 0, b);
        }
        CHECK(lo >= -1 && hi <= 1 && hi - lo > 0.5f && same, "wave %d range %.3f..%.3f", w, lo, hi);
    }
    mdr_lfo_set(m, 0, MDR_W_PULSE, 1, 0, 1, 0);
    CHECK(mdr_lfo_value(m, 0, 0.5) == 1 && mdr_lfo_value(m, 0, 2.0) == -1, "pulse: high in the first quarter only");
    mdr_lfo_set(m, 0, MDR_W_STEPS, 1, 0, 1, 0);
    CHECK(mdr_lfo_value(m, 0, 0.1) == -1 && fabsf(mdr_lfo_value(m, 0, 3.9) - 1) < 1e-6f, "steps: -1 .. 1 in 4 steps");
    mdr_lfo_set(m, 0, MDR_W_SMOOTH, 1, 0, 1, 0);
    float a = mdr_lfo_value(m, 0, 3.999), b2 = mdr_lfo_value(m, 0, 4.001);
    CHECK(fabsf(a - b2) < 0.01f, "smooth random: no jump at the cycle edge (%.4f %.4f)", a, b2);

    /* SLICE SHIFT: a square LFO at full routes every unprotected step half the slices on */
    mdr_lfo_set(m, 1, MDR_W_SQUARE, 16, 0, 1, 0);   /* +1 for the first 8 bars */
    mdr_route_set(m, 0, 1, 1, MDR_RT_GLOBAL, MDR_G_SLICE, 1);
    mdr_protect_set(m, 0, 0.25, 1);
    mdr_step_t pl[MDR_MAX_STEPS]; mdr_plan_cycle(m, 0, pl);
    int S = mdr_steps(m), ns = mdr_source_slices(m), bad = 0;
    for (int n = 1; n < S; n++) bad += pl[n].slice != (n + ns / 2) % ns;
    CHECK(pl[0].slice == 0 && bad == 0, "slice shift: protected step 0 keeps slice %d, %d others wrong", pl[0].slice, bad);
    mdr_route_set(m, 0, 0, 1, MDR_RT_GLOBAL, MDR_G_SLICE, 1);
    mdr_protect_clear(m);

    /* LEVEL: a square at -1 for the second half of its cycle silences those steps, +1 leaves them alone */
    mdr_lfo_set(m, 1, MDR_W_SQUARE, 1, 0, 1, 0);   /* 1-bar cycle: +1 beats 0-2, -1 beats 2-4 */
    mdr_route_set(m, 0, 1, 1, MDR_RT_GLOBAL, MDR_G_LEVEL, 1);
    mdr_plan_cycle(m, 0, pl);
    CHECK(pl[0].gain == 1 && pl[3].gain == 1 && pl[8].gain == 0 && pl[15].gain == 0, "level: %g %g %g %g", pl[0].gain, pl[3].gain, pl[8].gain, pl[15].gain);
    mdr_route_set(m, 0, 0, 1, MDR_RT_GLOBAL, MDR_G_LEVEL, 1);

    /* ZONE MOVE: a ratchet zone on beat 1 moved +1 bar acts on beat 5 instead */
    mdr_op_set_type(m, 0, MDR_OP_RATCHET); mdr_op_set_enabled(m, 0, 1);
    mdr_op_set_param(m, 0, MDR_P_PROB, 1); mdr_op_zone_set(m, 0, 0, 1, 1);
    mdr_lfo_set(m, 2, MDR_W_SQUARE, 64, 0, 1, 0);   /* +1 for 32 bars */
    mdr_route_set(m, 1, 1, 2, 0, MDR_P_ZMOVE, 1);
    mdr_plan_cycle(m, 0, pl);
    int on = 0; for (int n = 0; n < S; n++) if (pl[n].count > 1) on |= 1 << (n / 4);
    CHECK(on == (1 << 4), "zone move: ratchet beats mask %x, want beat 5 only", on);
    CHECK(!mdr_op_in_zone_cycle(m, 0, 0, 0) && mdr_op_in_zone_cycle(m, 0, 0, 16) && mdr_op_in_zone(m, 0, 0), "zone move: display helpers");
    mdr_route_set(m, 1, 0, 2, 0, MDR_P_ZMOVE, 1);

    /* LFO DEPTH: LFO 2 at depth 0, its depth routed from a +1 square -> full; one level only (no loop) */
    mdr_lfo_set(m, 3, MDR_W_SQUARE, 64, 0, 1, 0);
    mdr_lfo_set(m, 1, MDR_W_SINE, 1, 0, 0, 0);
    CHECK(mdr_lfo_value(m, 1, 1.0) == 0, "depth 0 is silent");
    mdr_route_set(m, 2, 1, 3, MDR_RT_GLOBAL, MDR_G_LFO_DEPTH + 1, 1);
    mdr_route_set(m, 3, 1, 1, MDR_RT_GLOBAL, MDR_G_LFO_DEPTH + 3, -1);   /* and back: must not recurse */
    CHECK(fabsf(mdr_lfo_value(m, 1, 1.0) - 1) < 1e-6f && mdr_lfo_depth(m, 1, 1.0) == 1, "depth routed: %.3f", mdr_lfo_value(m, 1, 1.0));
    done(m);
}

/* 0.3b: zone rule, ZONE EVERY, LOOP LENGTH, VARIATION, random steps */
static void test_cycle_targets(void) {
    mdr_t *m = fresh(11), *r = fresh(11);
    mdr_set_buffer_bars(m, 4); mdr_set_buffer_bars(r, 4);
    /* the rule gives the same zone as the old adapter loop built from mdr_op_zone_set */
    static const double EV[] = { 0, 4, 8, 16, 32 };
    int diff = 0;
    for (int e = 0; e < 5; e++) for (double from = 0; from < 20; from += 1.75) for (double len = 0.25; len < 40; len *= 3) {
        mdr_op_zone_rule(m, 0, from, len, EV[e]);
        mdr_op_zone_clear(r, 0);
        double f = from, per = EV[e];
        if (per > 0) { f = fmod(f, per); for (double off = 0; off < 64; off += per) { double a = off + f, b = a + (len < per ? len : per); mdr_op_zone_set(r, 0, a, b > 64 ? 64 : b, 1); } }
        else mdr_op_zone_set(r, 0, f, f + len > 64 ? 64 : f + len, 1);
        for (int n = 0; n < mdr_steps(m); n++) diff += mdr_op_in_zone(m, 0, n) != mdr_op_in_zone(r, 0, n);
    }
    CHECK(diff == 0, "zone rule differs from the old zone in %d steps", diff);
    done(r);

    /* ZONE EVERY: a 1-beat zone once, moved up one place (amount 1/4 of the 4-place range): every bar */
    mdr_op_set_type(m, 0, MDR_OP_RATCHET); mdr_op_set_enabled(m, 0, 1); mdr_op_set_param(m, 0, MDR_P_PROB, 1);
    mdr_op_zone_rule(m, 0, 0, 1, 0);
    mdr_lfo_set(m, 0, MDR_W_SQUARE, 64, 0, 1, 0);   /* +1 */
    mdr_route_set(m, 0, 1, 0, 0, MDR_P_ZEVERY, 0.25f);   /* +1 place: once -> every bar */
    mdr_step_t pl[MDR_MAX_STEPS]; mdr_plan_cycle(m, 0, pl);
    int on = 0; for (int n = 0; n < mdr_steps(m); n++) if (pl[n].count > 1) on |= 1 << (n / 4);
    CHECK(on == 0x1111, "zone every: beats mask %x, want every bar's beat 1", on);
    mdr_route_set(m, 0, 0, 0, 0, MDR_P_ZEVERY, 0.25f);
    mdr_plan_cycle(m, 0, pl);
    on = 0; for (int n = 0; n < mdr_steps(m); n++) if (pl[n].count > 1) on |= 1 << (n / 4);
    CHECK(on == 1, "zone every off: mask %x", on);
    mdr_op_set_enabled(m, 0, 0);

    /* LOOP LENGTH: +1 -> 4x the source length (4x the slices, a quarter the speed) for that cycle only */
    int ns = mdr_source_slices(m);
    mdr_route_set(m, 1, 1, 0, MDR_RT_GLOBAL, MDR_G_LOOPLEN, 1);
    CHECK(mdr_cycle_slices(m, 0) == ns * 4, "loop length: %d slices, want %d", mdr_cycle_slices(m, 0), ns * 4);
    mdr_plan_cycle(m, 0, pl);
    CHECK(pl[5].slice == 5 && pl[ns + 1].slice == ns + 1, "loop length: steps walk the longer source (%d %d)", pl[5].slice, pl[ns + 1].slice);
    float *L = play(m, 0, 8 * F16, NULL, 0), mx = 0;
    for (int i = 0; i < 8 * F16; i++) mx = fmaxf(mx, fabsf(L[i]));
    CHECK(isfinite(mx) && mx > 0, "loop length renders (peak %.3f)", mx);
    free(L);
    mdr_route_set(m, 1, 0, 0, MDR_RT_GLOBAL, MDR_G_LOOPLEN, 1);
    CHECK(mdr_cycle_slices(m, 0) == ns, "loop length off");

    /* VARIATION: another seed's decisions for the cycle; the same position gives the same plan */
    mdr_op_set_type(m, 1, MDR_OP_JUMP); mdr_op_set_enabled(m, 1, 1); mdr_op_set_param(m, 1, MDR_P_PROB, 0.5f);
    mdr_op_set_param(m, 1, MDR_P_AMOUNT, 1); mdr_op_zone_rule(m, 1, 0, 64, 0);
    mdr_step_t a[MDR_MAX_STEPS], b[MDR_MAX_STEPS], c2[MDR_MAX_STEPS];
    mdr_plan_cycle(m, 0, a);
    mdr_route_set(m, 2, 1, 0, MDR_RT_GLOBAL, MDR_G_VARIATION, 0.5f);   /* +8 */
    mdr_plan_cycle(m, 0, b); mdr_plan_cycle(m, 0, c2);
    mdr_route_set(m, 2, 0, 0, MDR_RT_GLOBAL, MDR_G_VARIATION, 0.5f);
    mdr_set_seed(m, 11 + 8);
    mdr_step_t d[MDR_MAX_STEPS]; mdr_plan_cycle(m, 0, d);
    CHECK(memcmp(a, b, sizeof(mdr_step_t) * mdr_steps(m)) && !memcmp(b, c2, sizeof(mdr_step_t) * mdr_steps(m)) &&
          !memcmp(b, d, sizeof(mdr_step_t) * mdr_steps(m)), "variation +8 = seed + 8, repeatable");
    mdr_set_seed(m, 11);

    /* RANDOM STEPS: 16 levels per cycle, held between */
    mdr_lfo_set(m, 3, MDR_W_RSTEPS, 16, 0, 1, 0);   /* 16 bars: a level per bar */
    int held = 1, changes = 0;
    for (int bar = 0; bar < 16; bar++) {
        float v0 = mdr_lfo_value(m, 3, bar * 4 + 0.01);
        held &= v0 == mdr_lfo_value(m, 3, bar * 4 + 3.99);
        if (bar) changes += v0 != mdr_lfo_value(m, 3, bar * 4 - 0.01);
    }
    CHECK(held && changes >= 13, "random steps: held %d, %d changes of 15", held, changes);
    done(m);
}


/* TRANSIENT slicing (0.7.0): hits found at build time, slice starts snap to the nearest within a quarter slice */
static void test_hits_and_snapping(void) {
    static float hl[SRC_FRAMES];
    static const int hit[] = { 700, 4 * F16 + 700, 8 * F16 - 900, 10 * F16 + 2000, 16 * F16 + 300, 24 * F16 + 1200 };
    const int nh = (int)(sizeof hit / sizeof *hit);
    unsigned r = 99;
    for (int i = 0; i < SRC_FRAMES; i++) hl[i] = 0.05f * sinf(6.2831853f * 80 * i / 44100);   /* a quiet bass bed: no hits */
    for (int k = 0; k < nh; k++)
        for (int i = hit[k]; i < SRC_FRAMES && i < hit[k] + 8000; i++) {
            r = r * 1103515245u + 12345u;
            hl[i] += 0.8f * expf(-(i - hit[k]) / 1300.0f) * (((r >> 16) & 0x7fff) / 16383.5f - 1);
        }
    mdr_source_t *src = mdr_source_build(hl, hl, SRC_FRAMES, 44100);
    const int *on; int n = mdr_source_hits(src, &on);
    CHECK(n == nh, "found %d hits, want %d", n, nh);
    for (int k = 0; k < nh && k < n; k++) CHECK(abs(on[k] - hit[k]) <= 130, "hit %d at %d, want %d", k, on[k], hit[k]);
    mdr_t *m = mdr_create(1);
    mdr_set_source(m, src); mdr_set_source_bars(m, 2); mdr_set_resolution(m, MDR_RES_16); mdr_set_buffer_bars(m, 2);
    int sn;
    CHECK(fabs(mdr_slice_start(m, 4, &sn) - 4.0 * F16) < 1e-6 && !sn, "GRID mode starts on the grid");
    mdr_set_slicing(m, MDR_SLICE_TRANSIENT);
    double p = mdr_slice_start(m, 4, &sn);
    CHECK(sn && fabs(p - (on[1] - 66)) < 1e-6, "slice 4 snaps to its hit less the pre-roll (%.0f, hit %d)", p, on[1]);
    p = mdr_slice_start(m, 8, &sn);
    CHECK(sn && fabs(p - (on[2] - 66)) < 1e-6, "a hit just before the grid snaps too (%.0f)", p);
    p = mdr_slice_start(m, 10, &sn);
    CHECK(!sn && fabs(p - 10.0 * F16) < 1e-6, "a hit over a quarter slice away is ignored (%.0f)", p);
    p = mdr_slice_start(m, 1, &sn);
    CHECK(!sn && fabs(p - 1.0 * F16) < 1e-6, "no hit near: the grid (%.0f)", p);
    mdr_source_free(mdr_set_source(m, NULL)); mdr_destroy(m);
}

/* XFADE (0.7.0): jumps overlap instead of cutting through silence */
static float worst_dip(int xf_ms, float *maxstep) {
    mdr_t *m = fresh(11);
    mdr_set_xfade_ms(m, (float)xf_ms);
    mdr_op_set_type(m, 0, MDR_OP_SHUFFLE); mdr_op_set_enabled(m, 0, 1); mdr_op_zone_set(m, 0, 0, 8, 1);
    mdr_op_set_param(m, 0, MDR_P_PROB, 1);
    int n = 4 * SRC_FRAMES; float *L = play(m, 0, n, NULL, 0);
    float lo = 1, st = 0; int bad = 0;
    for (int i = F16; i < n; i++) {
        if (L[i] < lo) lo = L[i];
        /* the loop seam: a tail rings on into the source's start, as the loop itself does (this source jumps there) */
        if (i % SRC_FRAMES < 1000) continue;
        float d = fabsf(L[i] - L[i - 1]); if (d > st) st = d;
    }
    for (int i = 0; i < n; i++) bad += !isfinite(L[i]) || fabsf(L[i]) >= 2;
    CHECK(bad == 0, "xfade %d ms: %d bad samples", xf_ms, bad);
    free(L); done(m);
    *maxstep = st;
    return lo;
}
static void test_crossfade(void) {
    float st0, st10;
    float lo0 = worst_dip(0, &st0), lo10 = worst_dip(10, &st10);
    CHECK(lo0 < 0.2f / 64, "without a crossfade a jump dips to near silence (%.4f)", lo0 * 64);
    CHECK(lo10 > 0.5f / 64, "with 10 ms a jump keeps its level (lowest %.3f of the quietest slice)", lo10 * 64);
    CHECK(st10 < st0, "with 10 ms the largest sample step is smaller (%.5f vs %.5f)", st10, st0);
}

int main(void) {
    make_source();
    test_A_basic_playback();
    test_B_slicing_resolutions();
    test_C_scoped_ratchet();
    test_D_independent_overlapping();
    test_E_modulation();
    test_F_protection();
    test_G_extended_evolution();
    test_H_manual_intervention();
    test_timing_jitter_and_loops();
    test_bounded_and_finite();
    test_split_blocks();
    test_pad_while_stopped();
    test_mod_targets();
    test_cycle_targets();
    test_hits_and_snapping();
    test_crossfade();
    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
    return fails != 0;
}
