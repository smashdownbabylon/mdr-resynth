/* MDR Resynth: its own screen on the MPC XL, drawn on a spare DRM overlay plane above MPC's picture (written for this
 * project; no third-party overlay code).
 *
 * How it works:
 * - The skin underneath draws nothing but a plain background (OV_BG) and small marker blocks (tools/skin_post.py);
 *   its controls are invisible touch areas. Every frame the overlay thread reads MPC's scanout picture back (read only):
 *   the top-left marker (which carries the tab) and at least one other tell it that one of our pages is on the display,
 *   which tab and where. Anything else MPC draws over the page (a pop-up such as the metronome's) is whatever differs
 *   from the plain background: the overlay leaves those tiles transparent, so MPC's pop-up shows through the screen.
 *   When no page of ours is showing, the plane is switched off.
 * - The page is drawn (mdr_ui.c) into a private canvas, then copied, turned to the display's orientation, into the
 *   plane's own buffer. The plane is committed only when it is shown, moved or hidden, never per frame, so MPC's own
 *   frame commits are not delayed.
 * - Touch is read from the touchscreen's event device without grabbing it (MPC still gets every touch). A tap on a card
 *   selects it; the skin has a control under every card, so MPC focuses the same parameter for the data wheel.
 * One overlay per process: with several MDR instances it shows the one last created or edited.
 *
 * The functions below the line are pure (no device access) so they can be tested offline (tests/test_overlay.c). */
#pragma once
#include <stdint.h>
#include "mdr_browse.h"

#define OV_PAGE_W 1280
#define OV_PAGE_H 628

/* the marker blocks (skin_post.py writes the same values) */
#define OV_MK_SIZE 4
#define OV_MK_N 3
/* page pixel positions of the blocks' top-left corners: top-left of the page, bottom-right, and the middle of the
 * strip (no skin control lies over any of them; skin_post.py checks) */
static const int OV_MK_X[OV_MK_N] = { 0, 1276, 638 };
static const int OV_MK_Y[OV_MK_N] = { 0, 624, 520 };
/* colours 0xRRGGBB; block 0's blue carries the tab: OV_MK0_B + tab * OV_MK0_STEP */
#define OV_MK0_RG 0xC42E00u
#define OV_MK0_B 0x60
#define OV_MK0_STEP 8
static const uint32_t OV_MK_FIXED[OV_MK_N] = { 0, 0x1EC49Au, 0x9A1EC4u };
#define OV_MK_TOL 3
#define OV_BG 0x0F0E0Du   /* the skin's page colour (= mdr_ui.c C_BG) */
/* the pop-up mask: tiles of OV_TILE px over the page */
#define OV_TILE 16
#define OV_TCOLS (OV_PAGE_W / OV_TILE)
#define OV_TROWS ((OV_PAGE_H + OV_TILE - 1) / OV_TILE)

/* The display: MPC's 1280-wide landscape screen turned 90 degrees clockwise onto a portrait display (MPC XL, read from
 * the display 2026-12-03). Page pixel (px, py) is display pixel (ox + 627 - py, px): ox = the display column of the
 * page's bottom edge. */

uint32_t ov_marker_colour(int block, int tab);
/* the tab shown in a display picture (XRGB, pitch in pixels), -1 if none. *ox: last known position, updated when the
 * page is found elsewhere (pass -1 when unknown). */
int ov_find_page(const uint32_t *fb, int w, int h, int pitch, int *ox, int ntabs);
/* the tiles where MPC draws something over our page (a pop-up), widened by one tile; mask[OV_TROWS * OV_TCOLS]. Returns
 * the number of tiles set. */
int ov_popup_mask(const uint32_t *fb, int w, int h, int pitch, int ox, uint8_t *mask);
/* clear the masked tiles of a page canvas to transparent */
void ov_apply_mask(uint32_t *page, const uint8_t *mask);
/* copy the page (OV_PAGE_W x OV_PAGE_H, row-major) into the plane buffer (OV_PAGE_H wide, OV_PAGE_W tall), turned */
void ov_turn_copy(const uint32_t *page, uint32_t *dst, int dst_pitch);
/* a touch, already scaled to display pixels, to page pixels; returns 1 inside the page */
int ov_touch_to_page(int dx, int dy, int ox, int *px, int *py);

/* ---- presets ---- */
#include "mdr_ui.h"
typedef struct { char plug[512], factory[600], user[512]; char dirs[4][512]; int ndirs; char cur[1024]; char loaded[PR_NAME_MAX + 1]; } ov_preset_env_t;
struct ov_hooks;
/* (re)list the presets, keeping the selection on the same preset (none yet: the loaded one) */
void ov_preset_open(pp_t *p, const struct ov_hooks *h);
/* a finger down at page pixel x, y (the keyboard lights the key) and a tap (the finger lifted where it went down) */
void ov_preset_down(pp_t *p, int x, int y);
void ov_preset_tap(pp_t *p, int x, int y, const struct ov_hooks *h);
/* load list entry i: read, find its loop, apply; 0 on success */
int ov_preset_load(pp_t *p, int i, const struct ov_hooks *h);
int ov_preset_save(pp_t *p, const char *name, const struct ov_hooks *h);   /* the sound now, as user preset name */
int ov_preset_over(const pp_t *p);                                     /* the preset SAVE offers to save over, -1 none */
void ov_preset_new_name(const struct ov_hooks *h, char *out);          /* a free name from the loop's */

/* ---- the thread (Linux only; elsewhere these do nothing) ---- */
typedef struct ov_hooks {
    /* fill u (an mdr_ui_t) from the instance to show; 0 = nothing to show */
    int (*snapshot)(void *u);
    /* a card was tapped on page `page`: param index */
    void (*select)(int param);
    void (*log)(const char *msg);
    /* a folder for diagnostic pictures (the plugin's), or NULL for none */
    const char *(*dir)(void);
    /* the loop browser: load a file into the instance shown */
    void (*load)(const char *path);
    /* presets (the PRESETS page): the folders and the loop now, the sound now as a state text (its length, 0 none), and
     * a state text to load into the instance shown (as if a project were reopened, MPC told every value) */
    void (*preset_env)(ov_preset_env_t *env);
    int (*preset_get)(char *buf, int n);
    void (*preset_apply)(const char *text);
    /* the preset the sound came from ("" none): the instance keeps it and saves it with the project */
    void (*preset_name)(const char *name);
} ov_hooks_t;
void ov_start(const ov_hooks_t *h);   /* idempotent */
void ov_stop(void);
