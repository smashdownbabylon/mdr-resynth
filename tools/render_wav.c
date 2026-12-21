/* Offline audition: run a loop through the engine with an ideal 128-frame host and write a WAV.
 *   render_wav <in.wav> <out.wav> <source_bars> <bpm> <bars_out> [demo]
 * demo 0 = plain, 1 = scoped ratchet + beat repeat + shuffle with LFOs and protected downbeats. */
#define DR_WAV_IMPLEMENTATION
#include "dr_wav.h"
#include "../src/mdr.h"
#include <stdio.h>
#include <stdlib.h>

static void demo(mdr_t *m) {
    mdr_set_resolution(m, MDR_RES_16); mdr_set_buffer_bars(m, 4);
    /* Ratchet A: last beat of each 2 bars, density from LFO1 (3 bars) */
    mdr_op_set_type(m, 0, MDR_OP_RATCHET); mdr_op_set_enabled(m, 0, 1);
    mdr_op_zone_set(m, 0, 7, 8, 1); mdr_op_zone_set(m, 0, 15, 16, 1);
    mdr_op_set_param(m, 0, MDR_P_PROB, 0.5f); mdr_op_set_param(m, 0, MDR_P_AMOUNT, 0.3f); mdr_op_set_param(m, 0, MDR_P_SHAPE, 0.3f);
    /* Beat Repeat A: second bar of each 2, probability from LFO2 (8 bars) */
    mdr_op_set_type(m, 1, MDR_OP_REPEAT); mdr_op_set_enabled(m, 1, 1);
    mdr_op_zone_set(m, 1, 4, 8, 1); mdr_op_zone_set(m, 1, 12, 16, 1);
    mdr_op_set_param(m, 1, MDR_P_PROB, 0.08f); mdr_op_set_param(m, 1, MDR_P_AMOUNT, 0.34f); mdr_op_set_param(m, 1, MDR_P_SHAPE, 0.4f);
    /* Shuffle A: whole buffer, light, probability from LFO3 (7 bars) */
    mdr_op_set_type(m, 2, MDR_OP_SHUFFLE); mdr_op_set_enabled(m, 2, 1); mdr_op_zone_set(m, 2, 0, 16, 1);
    mdr_op_set_param(m, 2, MDR_P_PROB, 0.05f); mdr_op_set_param(m, 2, MDR_P_AMOUNT, 0.3f);
    /* Reverse A: rare, third beat of each bar */
    mdr_op_set_type(m, 3, MDR_OP_REVERSE); mdr_op_set_enabled(m, 3, 1);
    for (int b = 0; b < 4; b++) mdr_op_zone_set(m, 3, b * 4 + 2, b * 4 + 3, 1);
    mdr_op_set_param(m, 3, MDR_P_PROB, 0.1f);
    mdr_lfo_set(m, 0, MDR_W_SINE, 3, 0, 1, 0); mdr_lfo_set(m, 1, MDR_W_TRI, 8, 0, 1, 0); mdr_lfo_set(m, 2, MDR_W_SINE, 7, 0.25f, 1, 0);
    mdr_route_set(m, 0, 1, 0, 0, MDR_P_AMOUNT, 0.6f);
    mdr_route_set(m, 1, 1, 1, 1, MDR_P_PROB, 0.5f);
    mdr_route_set(m, 2, 1, 2, 2, MDR_P_PROB, 0.25f);
    for (int b = 0; b < 4; b++) mdr_protect_set(m, b * 4, b * 4 + 0.25, 1);   /* every downbeat */
}

int main(int argc, char **argv) {
    if (argc < 6) { fprintf(stderr, "usage: %s in.wav out.wav source_bars bpm bars_out [demo]\n", argv[0]); return 2; }
    unsigned ch; unsigned sr; drwav_uint64 n;
    float *in = drwav_open_file_and_read_pcm_frames_f32(argv[1], &ch, &sr, &n, NULL);
    if (!in || n == 0) { fprintf(stderr, "cannot read %s\n", argv[1]); return 1; }
    float *l = malloc(sizeof(float) * n), *r = malloc(sizeof(float) * n);
    for (drwav_uint64 i = 0; i < n; i++) { l[i] = in[i * ch]; r[i] = in[i * ch + (ch > 1)]; }
    mdr_t *m = mdr_create(0x4d4452);
    mdr_set_source(m, mdr_source_build(l, r, (int)n, (int)sr));
    mdr_set_source_bars(m, atof(argv[3]));
    double bpm = atof(argv[4]);
    if (argc > 6 && atoi(argv[6]) == 1) demo(m);
    long frames = (long)(atof(argv[5]) * 4 * 60 / bpm * MDR_SR);
    float *out = malloc(sizeof(float) * 2 * frames), L[128], R[128];
    double bpb = bpm / 60 / MDR_SR * 128;
    for (long b = 0; b * 128 < frames; b++) {
        int fr = frames - b * 128 < 128 ? (int)(frames - b * 128) : 128;
        mdr_song_pos(m, b * bpb, bpm, 1, fr); mdr_render(m, L, R, fr);
        for (int i = 0; i < fr; i++) { out[2 * (b * 128 + i)] = L[i]; out[2 * (b * 128 + i) + 1] = R[i]; }
    }
    drwav_data_format fmt = { drwav_container_riff, DR_WAVE_FORMAT_IEEE_FLOAT, 2, MDR_SR, 32 };
    drwav w; if (!drwav_init_file_write(&w, argv[2], &fmt, NULL)) return 1;
    drwav_write_pcm_frames(&w, frames, out); drwav_uninit(&w);
    printf("%s: %ld frames, %d steps x %.3f beats, %d source slices\n", argv[2], frames, mdr_steps(m), mdr_step_beats(m), mdr_source_slices(m));
    return 0;
}
