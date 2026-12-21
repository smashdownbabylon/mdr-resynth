/* MDR Resynth screen: draws the plugin page (1280x628) from a snapshot of the instance.
 * Pages follow the skin's tabs: 0 SOURCE, 1 OP 1/2, 2 OP 3/4, 3 LFOS, 4 MATRIX A, 5 MATRIX B, 6 PRESETS.
 * Every page: controls on top (one card per parameter, the selected one outlined), the live buffer strip at the bottom.
 * PRESETS has no parameter cards (and no skin controls): its list and buttons are drawn by mdr_ui_draw_presets. */
#pragma once
#include "mdr.h"
#include "mdr_gfx.h"
#include "mdr_params.h"

#define UI_W 1280
#define UI_H 628
#define UI_PAGES 7
#define UI_PAGE_PRESETS 6
#define UI_PEAKS 2048
#define UI_SLICES 512   /* slice starts shown (16 bars at 1/32) */

typedef struct {
    const mdr_t *m;            /* read only: LFO values for the plots */
    float val[MP_N];
    int sel;                   /* selected parameter index, -1 none */
    char file[256]; int file_idx, nfiles;   /* the loop within its folder */
    char path[1024], folder[128];   /* the loaded file and its folder */
    double src_secs, src_bpm, src_bars; int src_bars_auto;
    double host_bpm; int playing, running, held_slice;
    double pos;                /* phrase clock, beats */
    int steps, nsrc; double sb;
    int64_t cycle;
    mdr_step_t plan[MDR_MAX_STEPS];
    uint8_t zone[MP_NOPS][MDR_MAX_STEPS], prot[MDR_MAX_STEPS];
    float eff[MP_NOPS][MDR_NP], lfo[MP_NLFO];
    float zmove[MP_NOPS], glevel, gslice, ldepth[MP_NLFO];   /* the other modulation targets, now */
    float zevery[MP_NOPS], gloop, gvar;   /* ... and those taken once per cycle, at this cycle's start */
    int npeaks; float pk_mn[UI_PEAKS], pk_mx[UI_PEAKS], pk_norm;
    int nss; float ss[UI_SLICES]; uint8_t ssnap[UI_SLICES];   /* slice starts (0..1 of the loop), snapped to a hit or not; 0 = too many to show */
} mdr_ui_t;

typedef struct { int param, x, y, w, h; } ui_card_t;

int mdr_ui_cards(int page, ui_card_t *out, int max);   /* the page's touch/draw rectangles */
int mdr_ui_hit(int page, int x, int y);                /* the parameter whose card holds page pixel x, y; -1 none */
int mdr_ui_qlink(int page, int param);                 /* the Q-Link (1..16) that turns param on page, 0 none: the
                                                        * page's parameter cards in reading order (tools/gen_layout.c) */
void mdr_ui_draw(g_canvas_t *c, const mdr_ui_t *u, int page);
void mdr_ui_set_theme(int i);
void mdr_ui_finish(g_canvas_t *c);   /* after everything is drawn: the look's scanlines, if any */   /* 0 = the shipped look; others are design studies */

/* the loop browser, drawn over a page (playing: the loaded file's path, marked in the list) */
#include "mdr_browse.h"
#define BR_ROWS 9
typedef struct { int px, py, pw, ph, hx, hy, hh, up_w, close_w, lx, ly, lw, rows, bx, bw; } br_layout_t;
enum { BR_HIT_NONE, BR_HIT_OUTSIDE, BR_HIT_CLOSE, BR_HIT_UP, BR_HIT_PGUP, BR_HIT_PGDN, BR_HIT_ROW };
void mdr_ui_br_layout(br_layout_t *l);
int mdr_ui_br_hit(const br_t *b, int x, int y, int *idx);   /* BR_HIT_*; *idx = the row's entry */
void mdr_ui_draw_browser(g_canvas_t *c, const br_t *b, const char *playing);

/* the PRESETS page: the list (mdr_preset.h), its buttons, and the confirm box and keyboard drawn over the page. The
 * overlay owns one; mdr_overlay.c (ov_preset_tap) acts on taps. */
#include "mdr_preset.h"
enum { PP_CONFIRM_NONE, PP_CONFIRM_OVERWRITE, PP_CONFIRM_DELETE, PP_CONFIRM_SAVE };   /* SAVE: over the target, or new */
enum { PP_KB_CLOSED, PP_KB_NEW, PP_KB_RENAME };
typedef struct {
    pr_list_t list;
    int sel;                          /* the list row selected (LOAD, RENAME and DELETE act on it), -1 none */
    int scroll;                       /* the first row shown */
    char loaded[PR_NAME_MAX + 1];     /* the preset last loaded or saved (kept with the project), "" none */
    char msg[128]; int msg_bad;       /* the last action's result, shown in the header */
    int confirm;                      /* PP_CONFIRM_* */
    char target[PR_NAME_MAX + 1];     /* the preset an overwrite replaces */
    int kb;                           /* PP_KB_* */
    char kb_text[PR_NAME_MAX + 1];
    int kb_hot;                       /* the key under the finger, -1 none */
} pp_t;
#define PP_ROWS 6
enum { PP_HIT_NONE, PP_HIT_ROW, PP_HIT_LOAD, PP_HIT_SAVE, PP_HIT_RENAME, PP_HIT_DELETE, PP_HIT_PREV, PP_HIT_NEXT,
       PP_HIT_YES, PP_HIT_NO, PP_HIT_NEW, PP_HIT_OVER, PP_HIT_KEY };   /* NEW, OVER: the SAVE box */
enum { PP_KEY_DEL = 1, PP_KEY_SPACE, PP_KEY_CANCEL, PP_KEY_OK };
int mdr_ui_pp_hit(const pp_t *p, int x, int y, int *arg);   /* PP_HIT_*; ROW: *arg = list index, KEY: *arg = key code */
int mdr_ui_pp_in_list(int x, int y);
int mdr_ui_pp_drag(const pp_t *p, int scroll0, int dy);   /* the first row shown after a finger moved dy pixels */
int mdr_ui_pp_key(int k, int *x, int *y, int *w, int *h, int *code);   /* the keyboard's key k (0..): 1 if it exists */
void mdr_ui_draw_presets(g_canvas_t *c, const pp_t *p);    /* after mdr_ui_draw(.., UI_PAGE_PRESETS) */

/* the small screen (320 x 218 on the MPC Sample): the live loop, and three parameters at a time on the pots K1-K3.
 * Drawn at the canvas's own size (240..320 x 160..240). */
#define SM_GROUPS 33
#define SM_PRESETS (SM_GROUPS - 1)   /* the last group: no pots, a push opens the presets */
#define SM_ROW_H 18          /* the loop list's rows */
typedef struct {
    int group;               /* which three parameters */
    int sel;                 /* the parameter SHIFT + wheel steps, outlined */
    int16_t pots[3]; uint8_t live[3];   /* sample_screen_frame_t's: where the pots sit (-1 unknown), whether they drive */
    const char *msg;         /* shown in place of the hint, NULL none */
    const char *preset;      /* the preset loaded, "" none */
} sm_view_t;
int mdr_ui_small_param(int group, int k);       /* the parameter pot k turns, -1 none */
int mdr_ui_small_section(int group, int dir);   /* the first group of the next (1) or previous (-1) section, round */
int mdr_ui_small_rows(int h);                   /* list rows on a page h pixels tall */
void mdr_ui_draw_small(g_canvas_t *c, const mdr_ui_t *u, const sm_view_t *v);
/* the presets; menu: the SAVE menu's n lines over them, msel the one selected */
void mdr_ui_draw_small_presets(g_canvas_t *c, const pp_t *p, int sel, int top, const char *const *menu, int n, int msel);
void mdr_ui_draw_small_browser(g_canvas_t *c, const br_t *b, int sel, int top, const char *playing);
