/* MDR Resynth overlay: see mdr_overlay.h. Written for this project from the Linux kernel's DRM and evdev interfaces
 * (raw ioctls, no libdrm), so the plugin still needs only libc, libm and libpthread. */
#define _GNU_SOURCE
#include "mdr_overlay.h"
#include <stddef.h>
#include <string.h>
#include <strings.h>

/* ---------------- pure helpers ---------------- */

uint32_t ov_marker_colour(int block, int tab) {
    return block == 0 ? (OV_MK0_RG | (uint32_t)(OV_MK0_B + tab * OV_MK0_STEP)) : OV_MK_FIXED[block];
}
static int near(uint32_t a, uint32_t b) {
    for (int s = 0; s < 24; s += 8) {
        int d = (int)((a >> s) & 255) - (int)((b >> s) & 255);
        if (d > OV_MK_TOL || d < -OV_MK_TOL) return 0;
    }
    return 1;
}
static int px_at(const uint32_t *fb, int w, int h, int pitch, int ox, int px, int py, uint32_t *out) {
    int dx = ox + (OV_PAGE_H - 1) - py, dy = px;
    if (dx < 0 || dx >= w || dy < 0 || dy >= h) return 0;
    *out = fb[(size_t)dy * pitch + dx] & 0xFFFFFFu;
    return 1;
}
static int block_ok(const uint32_t *fb, int w, int h, int pitch, int ox, int b, int tab) {
    for (int k = 0; k < OV_MK_SIZE; k++) {   /* the block's diagonal: a position one pixel out fails */
        uint32_t c;
        if (!px_at(fb, w, h, pitch, ox, OV_MK_X[b] + k, OV_MK_Y[b] + k, &c) || !near(c, ov_marker_colour(b, tab))) return 0;
    }
    return 1;
}
/* the tab if the top-left marker and at least one other are where a page at ox puts them, else -1 (a pop-up may cover
 * one of the others) */
static int check_at(const uint32_t *fb, int w, int h, int pitch, int ox, int ntabs) {
    uint32_t c;
    if (!px_at(fb, w, h, pitch, ox, OV_MK_X[0] + 1, OV_MK_Y[0] + 1, &c)) return -1;
    int t = ((int)(c & 255) - OV_MK0_B + OV_MK0_STEP / 2) / OV_MK0_STEP;
    if ((int)(c & 255) < OV_MK0_B - OV_MK_TOL || t < 0 || t >= ntabs || !block_ok(fb, w, h, pitch, ox, 0, t)) return -1;
    for (int b = 1; b < OV_MK_N; b++) if (block_ok(fb, w, h, pitch, ox, b, t)) return t;
    return -1;
}
int ov_find_page(const uint32_t *fb, int w, int h, int pitch, int *ox, int ntabs) {
    if (*ox >= 0) { int t = check_at(fb, w, h, pitch, *ox, ntabs); if (t >= 0) return t; }
    /* look along the display row of page pixel x = 1 for block 0's red and green */
    if (h < 2) return -1;
    const uint32_t *row = fb + (size_t)1 * pitch;
    for (int dx = 0; dx < w; dx++) {
        if (!near(row[dx] & 0xFFFF00u, OV_MK0_RG)) continue;
        for (int y = 0; y < OV_MK_SIZE; y++) {   /* which of the block's rows this pixel is */
            int cand = dx - (OV_PAGE_H - 1) + y;
            int t = check_at(fb, w, h, pitch, cand, ntabs);
            if (t >= 0) { *ox = cand; return t; }
        }
    }
    return -1;
}
static int in_marker(int px, int py) {
    for (int b = 0; b < OV_MK_N; b++)
        if (px >= OV_MK_X[b] && px < OV_MK_X[b] + OV_MK_SIZE && py >= OV_MK_Y[b] && py < OV_MK_Y[b] + OV_MK_SIZE) return 1;
    return 0;
}
int ov_popup_mask(const uint32_t *fb, int w, int h, int pitch, int ox, uint8_t *mask) {
    uint8_t raw[OV_TROWS * OV_TCOLS];
    static const int OFF[4][2] = { { 3, 3 }, { 11, 4 }, { 4, 11 }, { 12, 12 } };   /* 4 looks per tile */
    for (int ty = 0; ty < OV_TROWS; ty++)
        for (int tx = 0; tx < OV_TCOLS; tx++) {
            int hit = 0;
            for (int k = 0; k < 4 && !hit; k++) {
                int px = tx * OV_TILE + OFF[k][0], py = ty * OV_TILE + OFF[k][1];
                uint32_t c;
                if (py >= OV_PAGE_H || in_marker(px, py) || !px_at(fb, w, h, pitch, ox, px, py, &c)) continue;
                hit = !near(c, OV_BG);
            }
            raw[ty * OV_TCOLS + tx] = (uint8_t)hit;
        }
    int n = 0;
    for (int ty = 0; ty < OV_TROWS; ty++)
        for (int tx = 0; tx < OV_TCOLS; tx++) {
            int m = 0;
            for (int dy = -1; dy <= 1 && !m; dy++)
                for (int dx = -1; dx <= 1 && !m; dx++) {
                    int y = ty + dy, x = tx + dx;
                    if (y >= 0 && y < OV_TROWS && x >= 0 && x < OV_TCOLS) m = raw[y * OV_TCOLS + x];
                }
            mask[ty * OV_TCOLS + tx] = (uint8_t)m; n += m;
        }
    return n;
}
void ov_apply_mask(uint32_t *page, const uint8_t *mask) {
    for (int ty = 0; ty < OV_TROWS; ty++)
        for (int tx = 0; tx < OV_TCOLS; tx++) {
            if (!mask[ty * OV_TCOLS + tx]) continue;
            int y1 = (ty + 1) * OV_TILE < OV_PAGE_H ? (ty + 1) * OV_TILE : OV_PAGE_H;
            for (int y = ty * OV_TILE; y < y1; y++) memset(page + (size_t)y * OV_PAGE_W + tx * OV_TILE, 0, OV_TILE * sizeof(uint32_t));
        }
}
void ov_turn_copy(const uint32_t *page, uint32_t *dst, int dst_pitch) {
    enum { T = 32 };
    for (int by0 = 0; by0 < OV_PAGE_W; by0 += T)
        for (int bx0 = 0; bx0 < OV_PAGE_H; bx0 += T) {
            int by1 = by0 + T < OV_PAGE_W ? by0 + T : OV_PAGE_W, bx1 = bx0 + T < OV_PAGE_H ? bx0 + T : OV_PAGE_H;
            for (int by = by0; by < by1; by++) {
                uint32_t *d = dst + (size_t)by * dst_pitch;
                for (int bx = bx0; bx < bx1; bx++) d[bx] = page[(size_t)(OV_PAGE_H - 1 - bx) * OV_PAGE_W + by];
            }
        }
}
int ov_touch_to_page(int dx, int dy, int ox, int *px, int *py) {
    *px = dy; *py = (OV_PAGE_H - 1) - (dx - ox);
    return *px >= 0 && *px < OV_PAGE_W && *py >= 0 && *py < OV_PAGE_H;
}

/* ---------------- presets (pure: file calls and hooks only, no device) ---------------- */
#include <stdio.h>
#include <stdlib.h>

static void pp_say(pp_t *p, int bad, const char *fmt, const char *arg) { snprintf(p->msg, sizeof p->msg, fmt, arg); p->msg_bad = bad; }
static void pp_show(pp_t *p, int i) {   /* select row i and scroll it into view */
    p->sel = i;
    if (i >= 0 && i < p->scroll) p->scroll = i;
    if (i >= p->scroll + PP_ROWS) p->scroll = i - PP_ROWS + 1;
    int ms = p->list.n > PP_ROWS ? p->list.n - PP_ROWS : 0;
    if (p->scroll > ms) p->scroll = ms;
    if (p->scroll < 0) p->scroll = 0;
}
static void pp_loaded(pp_t *p, const char *name, const ov_hooks_t *h) {
    char nm[PR_NAME_MAX + 1]; snprintf(nm, sizeof nm, "%s", name);
    snprintf(p->loaded, sizeof p->loaded, "%s", nm);
    if (h->preset_name) h->preset_name(nm);
}
void ov_preset_open(pp_t *p, const ov_hooks_t *h) {
    char keep[PR_NAME_MAX + 1] = ""; int kf = 0;
    if (p->sel >= 0 && p->sel < p->list.n) { snprintf(keep, sizeof keep, "%s", p->list.e[p->sel].name); kf = p->list.e[p->sel].factory; }
    ov_preset_env_t env; memset(&env, 0, sizeof env);
    if (h->preset_env) h->preset_env(&env);
    pr_scan(&p->list, env.factory, env.user);
    p->sel = -1;
    for (int i = 0; i < p->list.n && *keep; i++) if (!strcmp(p->list.e[i].name, keep) && p->list.e[i].factory == kf) p->sel = i;
    if (h->preset_env) snprintf(p->loaded, sizeof p->loaded, "%s", env.loaded);
    if (p->sel < 0 && !*keep && p->loaded[0]) p->sel = pr_find(&p->list, p->loaded);
    pp_show(p, p->sel);
}
/* save the sound now as user preset `name` (its file replaced if it exists) */
int ov_preset_save(pp_t *p, const char *name, const ov_hooks_t *h) {
    ov_preset_env_t env; memset(&env, 0, sizeof env);
    if (h->preset_env) h->preset_env(&env);
    static char text[PR_TEXT_MAX], out[PR_TEXT_MAX];
    if (!h->preset_get || h->preset_get(text, sizeof text) <= 0) { pp_say(p, 1, "COULD NOT READ THE SOUND", ""); return -1; }
    char loop[1024], stored[1024];
    pr_state_loop(text, loop, sizeof loop);
    pr_store_loop(loop, env.plug, stored, sizeof stored);
    pr_state_set_loop(text, stored, out, sizeof out);
    char path[1100]; pr_user_path(env.user, name, path, sizeof path);
    if (pr_write(path, out)) { pp_say(p, 1, "COULD NOT SAVE %s", name); return -1; }
    ov_preset_open(p, h);
    int i = -1;
    for (int k = 0; k < p->list.n; k++) if (!p->list.e[k].factory && !strcmp(p->list.e[k].name, name)) i = k;
    pp_show(p, i);
    pp_loaded(p, name, h);
    pp_say(p, 0, "SAVED %s", name);
    return 0;
}
int ov_preset_load(pp_t *p, int i, const ov_hooks_t *h) {
    if (i < 0 || i >= p->list.n) return -1;
    const pr_entry_t *e = &p->list.e[i];
    static char text[PR_TEXT_MAX], out[PR_TEXT_MAX];
    if (pr_read(e->path, text, sizeof text) < 0) { pp_say(p, 1, "COULD NOT READ %s", e->name); return -1; }
    ov_preset_env_t env; memset(&env, 0, sizeof env);
    if (h->preset_env) h->preset_env(&env);
    char stored[1024], found[1024];
    pr_state_loop(text, stored, sizeof stored);
    int ok = pr_resolve_loop(stored, env.plug, env.dirs, env.ndirs, found, sizeof found);
    /* a missing loop: the settings load and the loop playing stays */
    pr_state_set_loop(text, ok ? found : "", out, sizeof out);
    if (h->preset_apply) h->preset_apply(out);
    char name[PR_NAME_MAX + 1]; snprintf(name, sizeof name, "%s", e->name);
    pp_show(p, i);
    pp_loaded(p, name, h);
    if (ok || !*stored) pp_say(p, 0, "LOADED %s", name);
    else {
        const char *b = strrchr(stored, '/'); b = b ? b + 1 : stored;
        char m[128]; snprintf(m, sizeof m, "LOADED %s \x81 LOOP MISSING: %.60s", name, b);
        pp_say(p, 1, "%s", m);
    }
    return 0;
}
void ov_preset_down(pp_t *p, int x, int y) {
    int arg, k = -1;
    if (p->kb && mdr_ui_pp_hit(p, x, y, &arg) == PP_HIT_KEY) {
        int bx, by, bw, bh, code;
        for (int j = 0; mdr_ui_pp_key(j, &bx, &by, &bw, &bh, &code); j++) if (x >= bx && x < bx + bw && y >= by && y < by + bh) k = j;
    }
    p->kb_hot = k;
}
static void kb_ok(pp_t *p, const ov_hooks_t *h) {
    char nm[PR_NAME_MAX + 1]; pr_clean_name(p->kb_text, nm);
    if (!*nm) { pp_say(p, 1, "TYPE A NAME FIRST", ""); return; }
    ov_preset_env_t env; memset(&env, 0, sizeof env);
    if (h->preset_env) h->preset_env(&env);
    if (p->kb == PP_KB_RENAME) {
        if (p->sel < 0 || p->sel >= p->list.n || p->list.e[p->sel].factory) { p->kb = PP_KB_CLOSED; return; }
        char old[PR_NAME_MAX + 1]; snprintf(old, sizeof old, "%s", p->list.e[p->sel].name);
        if (pr_rename(env.user, p->list.e[p->sel].path, nm)) { pp_say(p, 1, "NAME TAKEN: %s", nm); return; }
        p->kb = PP_KB_CLOSED;
        if (!strcmp(p->loaded, old)) pp_loaded(p, nm, h);
        ov_preset_open(p, h);
        for (int k = 0; k < p->list.n; k++) if (!p->list.e[k].factory && !strcmp(p->list.e[k].name, nm)) pp_show(p, k);
        pp_say(p, 0, "RENAMED TO %s", nm);
        return;
    }
    p->kb = PP_KB_CLOSED;
    for (int k = 0; k < p->list.n; k++)
        if (!p->list.e[k].factory && !strcasecmp(p->list.e[k].name, nm)) {   /* that name is taken: ask before replacing */
            pp_show(p, k); snprintf(p->target, sizeof p->target, "%s", p->list.e[k].name); p->confirm = PP_CONFIRM_OVERWRITE;
            return;
        }
    ov_preset_save(p, nm, h);
}
void ov_preset_new_name(const ov_hooks_t *h, char *out) {
    ov_preset_env_t env; memset(&env, 0, sizeof env);
    if (h->preset_env) h->preset_env(&env);
    char base[PR_NAME_MAX + 1]; pr_default_name(env.cur, base);
    pr_unique_name(env.user, base, out);
}
static void pp_new(pp_t *p, const ov_hooks_t *h) {   /* the keyboard, with a free name filled in */
    ov_preset_new_name(h, p->kb_text);
    p->kb = PP_KB_NEW; p->kb_hot = -1;
}
/* the user preset SAVE offers to save over: the one loaded, else the one selected; -1 none */
int ov_preset_over(const pp_t *p) {
    for (int i = 0; i < p->list.n && p->loaded[0]; i++) if (!p->list.e[i].factory && !strcmp(p->list.e[i].name, p->loaded)) return i;
    return p->sel >= 0 && p->sel < p->list.n && !p->list.e[p->sel].factory ? p->sel : -1;
}
void ov_preset_tap(pp_t *p, int x, int y, const ov_hooks_t *h) {
    int arg, hit = mdr_ui_pp_hit(p, x, y, &arg);
    p->kb_hot = -1;
    if (p->kb) {
        if (hit != PP_HIT_KEY) return;
        size_t n = strlen(p->kb_text);
        if (arg >= 32) { if (n < PR_NAME_MAX) { p->kb_text[n] = (char)arg; p->kb_text[n + 1] = 0; } }
        else if (arg == PP_KEY_DEL) { if (n) p->kb_text[n - 1] = 0; }
        else if (arg == PP_KEY_SPACE) { if (n && n < PR_NAME_MAX && p->kb_text[n - 1] != ' ') { p->kb_text[n] = ' '; p->kb_text[n + 1] = 0; } }
        else if (arg == PP_KEY_CANCEL) p->kb = PP_KB_CLOSED;
        else if (arg == PP_KEY_OK) kb_ok(p, h);
        return;
    }
    if (p->confirm == PP_CONFIRM_SAVE) {
        if (hit != PP_HIT_NO && hit != PP_HIT_NEW && hit != PP_HIT_OVER) return;
        p->confirm = PP_CONFIRM_NONE;
        if (hit == PP_HIT_NEW) pp_new(p, h); else if (hit == PP_HIT_OVER) ov_preset_save(p, p->target, h);
        return;
    }
    if (p->confirm) {
        if (hit == PP_HIT_NO) { p->confirm = PP_CONFIRM_NONE; return; }
        if (hit != PP_HIT_YES) return;
        int what = p->confirm; p->confirm = PP_CONFIRM_NONE;
        if (what == PP_CONFIRM_OVERWRITE) { ov_preset_save(p, p->target, h); return; }
        int i = pr_find(&p->list, p->target);
        if (i < 0 || p->list.e[i].factory) return;
        if (pr_delete(p->list.e[i].path)) { pp_say(p, 1, "COULD NOT DELETE %s", p->target); return; }
        if (!strcmp(p->loaded, p->target)) pp_loaded(p, "", h);
        char gone[PR_NAME_MAX + 1]; snprintf(gone, sizeof gone, "%s", p->target);
        p->sel = -1; ov_preset_open(p, h);
        pp_show(p, i < p->list.n ? i : p->list.n - 1);
        pp_say(p, 0, "DELETED %s", gone);
        return;
    }
    int user_sel = p->sel >= 0 && p->sel < p->list.n && !p->list.e[p->sel].factory;
    switch (hit) {
    case PP_HIT_ROW: pp_show(p, arg); p->msg[0] = 0; break;   /* only selects: LOAD loads */
    case PP_HIT_LOAD: ov_preset_load(p, p->sel, h); break;
    case PP_HIT_SAVE: {
        int i = ov_preset_over(p);
        if (i < 0) { pp_new(p, h); break; }
        snprintf(p->target, sizeof p->target, "%s", p->list.e[i].name); p->confirm = PP_CONFIRM_SAVE;
        break;
    }
    case PP_HIT_DELETE: if (user_sel) { snprintf(p->target, sizeof p->target, "%s", p->list.e[p->sel].name); p->confirm = PP_CONFIRM_DELETE; } break;
    case PP_HIT_RENAME: if (user_sel) { snprintf(p->kb_text, sizeof p->kb_text, "%s", p->list.e[p->sel].name); p->kb = PP_KB_RENAME; p->kb_hot = -1; } break;
    case PP_HIT_PREV: case PP_HIT_NEXT: {   /* move the selection one row; the list follows it */
        int i = p->sel < 0 ? p->scroll : p->sel + (hit == PP_HIT_NEXT ? 1 : -1);
        if (i >= 0 && i < p->list.n) { pp_show(p, i); p->msg[0] = 0; }
        break;
    }
    }
}

#if defined(__linux__) && !defined(MDR_NO_OVERLAY)
/* ---------------- the thread ---------------- */
#include "mdr_ui.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include <linux/dma-buf.h>
#include <linux/input.h>
#include <drm/drm.h>
#include <drm/drm_mode.h>

#define FOURCC(a, b, c, d) ((uint32_t)(a) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) | ((uint32_t)(d) << 24))
#define FMT_AR24 FOURCC('A', 'R', '2', '4')
#define FMT_XR24 FOURCC('X', 'R', '2', '4')
#define PLANE_TYPE_OVERLAY 0     /* the "type" property: 0 overlay, 1 primary, 2 cursor */
#define FRAME_NS 66666667L      /* 15 frames a second while shown */
#define HIDDEN_NS 150000000L    /* a look every 150 ms while hidden */
#define START_DELAY_S 1         /* MPC creates and drops instances while it scans: touch nothing for a second */
#define BUF_W 640               /* plane buffer: 628 used, 640 keeps the pitch a multiple of 64 bytes */

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_t g_th; static int g_running; static volatile int g_quit;
static ov_hooks_t H;

static void say(const char *fmt, ...) {
    if (!H.log) return;
    char b[400]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    H.log(b);
}
static int64_t now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (int64_t)t.tv_sec * 1000000000 + t.tv_nsec; }

typedef struct {
    int mfd;                 /* MPC's own DRM file (DRM master): the plane is set through it. Not ours to close. */
    int rfd;                 /* our own DRM file: reading MPC's picture */
    uint32_t crtc_id, crtc_idx, plane_id;
    uint32_t handle, fb_id, pitch; uint64_t size; uint32_t *map;
    int shown, shown_ox;
} drm_t;

static int ioc(int fd, unsigned long req, void *arg) {
    int r; do r = ioctl(fd, req, arg); while (r == -1 && (errno == EINTR || errno == EAGAIN));
    return r;
}

/* the active CRTC (the one scanning out a picture) */
static int find_crtc(int fd, uint32_t *id, uint32_t *idx) {
    struct drm_mode_card_res r = { 0 };
    if (ioc(fd, DRM_IOCTL_MODE_GETRESOURCES, &r)) return -1;
    uint32_t crtcs[32]; if (r.count_crtcs > 32) r.count_crtcs = 32;
    struct drm_mode_card_res r2 = { 0 }; r2.crtc_id_ptr = (uintptr_t)crtcs; r2.count_crtcs = r.count_crtcs;
    if (ioc(fd, DRM_IOCTL_MODE_GETRESOURCES, &r2)) return -1;
    for (uint32_t i = 0; i < r2.count_crtcs; i++) {
        struct drm_mode_crtc c = { 0 }; c.crtc_id = crtcs[i];
        if (!ioc(fd, DRM_IOCTL_MODE_GETCRTC, &c) && c.fb_id && c.mode_valid) { *id = crtcs[i]; *idx = i; return 0; }
    }
    return -1;
}

/* a plane property's value by name, -1 if absent */
static int64_t plane_prop(int fd, uint32_t plane, const char *name) {
    struct drm_mode_obj_get_properties gp = { 0 }; gp.obj_id = plane; gp.obj_type = DRM_MODE_OBJECT_PLANE;
    if (ioc(fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &gp) || !gp.count_props) return -1;
    uint32_t ids[64]; uint64_t vals[64]; if (gp.count_props > 64) gp.count_props = 64;
    gp.props_ptr = (uintptr_t)ids; gp.prop_values_ptr = (uintptr_t)vals;
    if (ioc(fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &gp)) return -1;
    for (uint32_t i = 0; i < gp.count_props; i++) {
        struct drm_mode_get_property p = { 0 }; p.prop_id = ids[i];
        if (!ioc(fd, DRM_IOCTL_MODE_GETPROPERTY, &p) && !strcmp(p.name, name)) return (int64_t)vals[i];
    }
    return -1;
}

/* a free overlay plane on the CRTC that takes AR24: the second highest eligible id (the highest is left for other
 * plugins that take the last one), or the only one */
static uint32_t pick_plane(int fd, uint32_t crtc_idx) {
    struct drm_mode_get_plane_res pr = { 0 };
    if (ioc(fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &pr) || !pr.count_planes) return 0;
    uint32_t ids[64]; if (pr.count_planes > 64) pr.count_planes = 64;
    pr.plane_id_ptr = (uintptr_t)ids;
    if (ioc(fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &pr)) return 0;
    uint32_t ok[64]; int n = 0;
    for (uint32_t i = 0; i < pr.count_planes; i++) {
        struct drm_mode_get_plane p = { 0 }; p.plane_id = ids[i];
        if (ioc(fd, DRM_IOCTL_MODE_GETPLANE, &p)) continue;
        if (p.fb_id || p.crtc_id || !(p.possible_crtcs & (1u << crtc_idx))) continue;
        uint32_t fmts[128]; if (p.count_format_types > 128) p.count_format_types = 128;
        p.format_type_ptr = (uintptr_t)fmts;
        if (ioc(fd, DRM_IOCTL_MODE_GETPLANE, &p)) continue;
        int ar = 0; for (uint32_t f = 0; f < p.count_format_types; f++) ar |= fmts[f] == FMT_AR24;
        if (!ar || plane_prop(fd, ids[i], "type") != PLANE_TYPE_OVERLAY) continue;
        ok[n++] = ids[i];
    }
    if (!n) return 0;
    for (int i = 1; i < n; i++) for (int j = i; j > 0 && ok[j] < ok[j - 1]; j--) { uint32_t t = ok[j]; ok[j] = ok[j - 1]; ok[j - 1] = t; }
    char list[200] = ""; for (int i = 0; i < n; i++) snprintf(list + strlen(list), sizeof list - strlen(list), " %u", ok[i]);
    say("overlay: free AR24 overlay planes:%s", list);
    return n >= 2 ? ok[n - 2] : ok[0];
}

static int set_plane(drm_t *d, int show, int ox) {
    struct drm_mode_set_plane sp = { 0 };
    sp.plane_id = d->plane_id; sp.crtc_id = d->crtc_id;
    if (show) {
        sp.fb_id = d->fb_id; sp.crtc_x = ox; sp.crtc_y = 0; sp.crtc_w = OV_PAGE_H; sp.crtc_h = OV_PAGE_W;
        sp.src_w = (uint32_t)OV_PAGE_H << 16; sp.src_h = (uint32_t)OV_PAGE_W << 16;
    }
    return ioc(d->mfd, DRM_IOCTL_MODE_SETPLANE, &sp);
}

static int drm_open(drm_t *d) {
    memset(d, 0, sizeof *d); d->mfd = d->rfd = -1;
    /* MPC's DRM file, among this process's open files */
    char path[64] = "", node[64] = "";
    int cands[8], nc = 0;
    DIR *dir = opendir("/proc/self/fd");
    if (!dir) { say("overlay: no /proc/self/fd"); return -1; }
    struct dirent *e;
    while ((e = readdir(dir)) && nc < 8) {
        if (e->d_name[0] == '.') continue;
        char l[64], t[64]; snprintf(l, sizeof l, "/proc/self/fd/%s", e->d_name);
        ssize_t n = readlink(l, t, sizeof t - 1); if (n <= 0) continue; t[n] = 0;
        if (!strncmp(t, "/dev/dri/card", 13)) { cands[nc++] = atoi(e->d_name); snprintf(node, sizeof node, "%s", t); }
    }
    closedir(dir);
    if (!nc) { say("overlay: MPC has no DRM device open: no screen of our own"); return -1; }
    snprintf(path, sizeof path, "%s", node);
    d->rfd = open(path, O_RDWR | O_CLOEXEC);
    if (d->rfd < 0) { say("overlay: open %s: %s", path, strerror(errno)); return -1; }
    if (find_crtc(d->rfd, &d->crtc_id, &d->crtc_idx)) { say("overlay: no active CRTC"); return -1; }
    for (int i = 0; i < nc && !d->plane_id; i++) {
        uint32_t pl = pick_plane(cands[i], d->crtc_idx);
        if (!pl) continue;
        d->mfd = cands[i]; d->plane_id = pl;
        if (set_plane(d, 0, 0)) { say("overlay: fd %d cannot set planes (%s)", cands[i], strerror(errno)); d->plane_id = 0; d->mfd = -1; }
    }
    if (!d->plane_id) { say("overlay: no free overlay plane: no screen of our own"); return -1; }
    struct drm_mode_create_dumb cd = { 0 }; cd.width = BUF_W; cd.height = OV_PAGE_W; cd.bpp = 32;
    if (ioc(d->mfd, DRM_IOCTL_MODE_CREATE_DUMB, &cd)) { say("overlay: buffer: %s", strerror(errno)); return -1; }
    d->handle = cd.handle; d->pitch = cd.pitch; d->size = cd.size;
    struct drm_mode_fb_cmd2 fb = { 0 };
    fb.width = OV_PAGE_H; fb.height = OV_PAGE_W; fb.pixel_format = FMT_AR24; fb.handles[0] = d->handle; fb.pitches[0] = d->pitch;
    if (ioc(d->mfd, DRM_IOCTL_MODE_ADDFB2, &fb)) { say("overlay: framebuffer: %s", strerror(errno)); return -1; }
    d->fb_id = fb.fb_id;
    struct drm_mode_map_dumb md = { 0 }; md.handle = d->handle;
    if (ioc(d->mfd, DRM_IOCTL_MODE_MAP_DUMB, &md)) { say("overlay: map: %s", strerror(errno)); return -1; }
    void *m = mmap(NULL, d->size, PROT_READ | PROT_WRITE, MAP_SHARED, d->mfd, (off_t)md.offset);
    if (m == MAP_FAILED) { say("overlay: mmap: %s", strerror(errno)); return -1; }
    d->map = m;
    memset(d->map, 0, d->size);
    say("overlay: plane %u on crtc %u (%s, MPC fd %d), buffer %ux%u pitch %u, fb %u", d->plane_id, d->crtc_id, path, d->mfd,
        BUF_W, OV_PAGE_W, d->pitch, d->fb_id);
    return 0;
}
static void drm_close(drm_t *d) {
    if (d->shown) set_plane(d, 0, 0);
    if (d->map) munmap(d->map, d->size);
    if (d->fb_id) { uint32_t id = d->fb_id; ioc(d->mfd, DRM_IOCTL_MODE_RMFB, &id); }
    if (d->handle) { struct drm_mode_destroy_dumb dd = { d->handle }; ioc(d->mfd, DRM_IOCTL_MODE_DESTROY_DUMB, &dd); }
    if (d->rfd >= 0) close(d->rfd);
    memset(d, 0, sizeof *d); d->mfd = d->rfd = -1;
}

/* diagnostics: a copy of MPC's picture, written as PPM by the overlay thread (never the audio thread) */
static uint32_t *g_shot; static int g_shot_w, g_shot_h;
static void shot_take(const uint32_t *pic, int w, int h, int pitch) {
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096) return;
    if (!g_shot || g_shot_w * g_shot_h < w * h) { free(g_shot); g_shot = malloc((size_t)w * h * 4); if (!g_shot) return; }
    for (int y = 0; y < h; y++) memcpy(g_shot + (size_t)y * w, pic + (size_t)y * pitch, (size_t)w * 4);
    g_shot_w = w; g_shot_h = h;
}
static void shot_save(const char *name) {
    const char *dir = H.dir ? H.dir() : NULL;
    if (!g_shot || !dir || !*dir) return;
    char p[700]; snprintf(p, sizeof p, "%s/%s", dir, name);
    FILE *f = fopen(p, "wb"); if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", g_shot_w, g_shot_h);
    uint8_t *row = malloc((size_t)g_shot_w * 3);
    if (row) {
        for (int y = 0; y < g_shot_h; y++) {
            for (int x = 0; x < g_shot_w; x++) { uint32_t c = g_shot[(size_t)y * g_shot_w + x]; row[x * 3] = c >> 16; row[x * 3 + 1] = c >> 8; row[x * 3 + 2] = c; }
            fwrite(row, 3, (size_t)g_shot_w, f);
        }
        free(row);
    }
    fclose(f);
    say("overlay: saved MPC's picture to %s", name);
}

/* read MPC's current picture (read only) and look for our page: tab or -1; *dw, *dh = the display. want_shot: keep a
 * copy of the picture (shot_save writes it) */
static int look(drm_t *d, int *ox, int *dw, int *dh, int *warned, uint8_t *mask, int *nmask, int want_shot) {
    struct drm_mode_crtc c = { 0 }; c.crtc_id = d->crtc_id;
    if (ioc(d->rfd, DRM_IOCTL_MODE_GETCRTC, &c) || !c.fb_id) return -1;
    struct drm_mode_fb_cmd2 f = { 0 }; f.fb_id = c.fb_id;
    if (ioc(d->rfd, DRM_IOCTL_MODE_GETFB2, &f)) return -1;
    int tab = -1; *nmask = 0;
    if (!f.handles[0]) { if (!(*warned & 1)) say("overlay: MPC's picture has no readable handle"); *warned |= 1; return -1; }
    if ((f.pixel_format != FMT_XR24 && f.pixel_format != FMT_AR24) || ((f.flags & DRM_MODE_FB_MODIFIERS) && f.modifier[0])) {
        if (!(*warned & 2)) say("overlay: MPC's picture is %.4s modifier %llx: cannot read it", (char *)&f.pixel_format, (unsigned long long)f.modifier[0]);
        *warned |= 2;
    } else {
        struct drm_prime_handle p = { 0 }; p.handle = f.handles[0]; p.flags = DRM_CLOEXEC;
        if (!ioc(d->rfd, DRM_IOCTL_PRIME_HANDLE_TO_FD, &p)) {
            size_t len = (size_t)f.pitches[0] * f.height + f.offsets[0];
            uint8_t *px = mmap(NULL, len, PROT_READ, MAP_SHARED, p.fd, 0);
            if (px != MAP_FAILED) {
                struct dma_buf_sync s = { DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ };
                ioc(p.fd, DMA_BUF_IOCTL_SYNC, &s);
                const uint32_t *pic = (const uint32_t *)(px + f.offsets[0]);
                int pw = (int)f.width, ph = (int)f.height, pp = (int)(f.pitches[0] / 4);
                tab = ov_find_page(pic, pw, ph, pp, ox, UI_PAGES);
                *nmask = tab >= 0 ? ov_popup_mask(pic, pw, ph, pp, *ox, mask) : 0;
                if (want_shot) shot_take(pic, pw, ph, pp);
                s.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ;
                ioc(p.fd, DMA_BUF_IOCTL_SYNC, &s);
                munmap(px, len);
                *dw = (int)f.width; *dh = (int)f.height;
            }
            close(p.fd);
        }
    }
    struct drm_gem_close gc = { 0 }; gc.handle = f.handles[0];
    ioc(d->rfd, DRM_IOCTL_GEM_CLOSE, &gc);   /* our own file's handle: MPC's buffer is untouched */
    return tab;
}

/* ---- touch ---- */
typedef struct { int fd, maxx, maxy, slot; int x[16], y[16], down[16]; int prim, px, py; int grabbed; } touch_t;
enum { T_DOWN, T_MOVE, T_UP };
static int test_bit(const unsigned long *b, int n) { return (b[n / (8 * sizeof(long))] >> (n % (8 * sizeof(long)))) & 1; }
static void touch_open(touch_t *t) {
    memset(t, 0, sizeof *t); t->fd = -1;
    for (int i = 0; i < 16 && t->fd < 0; i++) {
        char p[32]; snprintf(p, sizeof p, "/dev/input/event%d", i);
        int fd = open(p, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        unsigned long abs[(ABS_MAX + 1) / (8 * sizeof(long)) + 1] = { 0 };
        struct input_absinfo ax, ay;
        if (ioctl(fd, EVIOCGBIT(EV_ABS, sizeof abs), abs) >= 0 && test_bit(abs, ABS_MT_POSITION_X) && test_bit(abs, ABS_MT_POSITION_Y) &&
            !ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &ax) && !ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &ay) && ax.maximum > 0 && ay.maximum > 0) {
            t->fd = fd; t->maxx = ax.maximum; t->maxy = ay.maximum;
            say("overlay: touch %s, %d x %d (read only, not grabbed)", p, ax.maximum + 1, ay.maximum + 1);
        } else close(fd);
    }
    for (int s = 0; s < 16; s++) t->x[s] = t->y[s] = -1;
    t->prim = -1;
}
/* the browser takes the touchscreen while it is open, so MPC's (invisible) controls under it get no taps or drags */
static void touch_grab(touch_t *t, int on) {
    if (t->fd < 0 || t->grabbed == on) return;
    if (ioctl(t->fd, EVIOCGRAB, on ? 1 : 0)) { say("overlay: touch %s failed: %s", on ? "grab" : "release", strerror(errno)); if (on) return; }
    t->grabbed = on;
    say("overlay: touch %s", on ? "taken for the loop browser" : "given back to MPC");
}
/* the first finger's down, moves and up, in raw coordinates, via cb (other fingers are ignored) */
static void touch_read(touch_t *t, void (*cb)(int kind, int rx, int ry, void *ctx), void *ctx) {
    if (t->fd < 0) return;
    struct input_event ev[64];
    for (;;) {
        ssize_t n = read(t->fd, ev, sizeof ev);
        if (n <= 0) break;
        for (int i = 0; i < (int)(n / (ssize_t)sizeof ev[0]); i++) {
            const struct input_event *e = &ev[i];
            if (e->type == EV_ABS) {
                if (e->code == ABS_MT_SLOT) t->slot = e->value >= 0 && e->value < 16 ? e->value : 0;
                else if (e->code == ABS_MT_TRACKING_ID) { if (e->value >= 0) t->down[t->slot] = 1; else { t->down[t->slot] = 0; t->x[t->slot] = t->y[t->slot] = -1; } }
                else if (e->code == ABS_MT_POSITION_X) t->x[t->slot] = e->value;
                else if (e->code == ABS_MT_POSITION_Y) t->y[t->slot] = e->value;
            } else if (e->type == EV_SYN && e->code == SYN_REPORT) {
                if (t->prim >= 0 && !t->down[t->prim]) { int p = t->prim; t->prim = -1; cb(T_UP, t->px, t->py, ctx); (void)p; }
                if (t->prim >= 0 && (t->x[t->prim] != t->px || t->y[t->prim] != t->py) && t->x[t->prim] >= 0 && t->y[t->prim] >= 0) {
                    t->px = t->x[t->prim]; t->py = t->y[t->prim]; cb(T_MOVE, t->px, t->py, ctx);
                }
                for (int s = 0; s < 16; s++)
                    if (t->down[s] == 1 && t->x[s] >= 0 && t->y[s] >= 0) {
                        t->down[s] = 2;
                        if (t->prim < 0) { t->prim = s; t->px = t->x[s]; t->py = t->y[s]; cb(T_DOWN, t->px, t->py, ctx); }
                    }
            }
        }
    }
}

/* the loop browser: opened by a tap on the LOOP card, then it has the touchscreen (see touch_grab) until it closes */
#define BR_IDLE_NS (60LL * 1000000000)   /* closes after a minute without a touch */
typedef struct {
    touch_t *t; int tab, ox, dw, dh;
    br_t b; int open; int64_t last;            /* the browser */
    int down, dx, dy, dscroll, moved;          /* the finger, page pixels */
    int open_on_up;                            /* the finger went down on the LOOP card: open when it lifts */
    char playing[1024];
    pp_t pp; int pdown, pdx, pdy, pmoved, pscroll;     /* the PRESETS page and a finger on it */
} tap_ctx_t;
static void br_close(tap_ctx_t *c) { if (c->open) { c->open = 0; touch_grab(c->t, 0); } }
static void on_touch(int kind, int rx, int ry, void *p) {
    tap_ctx_t *c = p;
    if (c->tab < 0 || c->dw <= 0 || c->dh <= 0) return;
    int dx = (int)((int64_t)rx * c->dw / (c->t->maxx + 1)), dy = (int)((int64_t)ry * c->dh / (c->t->maxy + 1)), px, py;
    int in = ov_touch_to_page(dx, dy, c->ox, &px, &py);
    if (c->tab == UI_PAGE_PRESETS) {   /* no skin controls on this tab: MPC does nothing with these taps */
        if (kind == T_DOWN) { c->pdown = in; c->pdx = px; c->pdy = py; c->pmoved = 0; c->pscroll = c->pp.scroll; if (in) ov_preset_down(&c->pp, px, py); }
        else if (kind == T_MOVE && c->pdown) { if (abs(px - c->pdx) > 14 || abs(py - c->pdy) > 14) { c->pmoved = 1; c->pp.kb_hot = -1; }
            if (c->pmoved && !c->pp.kb && !c->pp.confirm && mdr_ui_pp_in_list(c->pdx, c->pdy)) c->pp.scroll = mdr_ui_pp_drag(&c->pp, c->pscroll, py - c->pdy); }
        else if (kind == T_UP && c->pdown) { c->pdown = 0; if (!c->pmoved) ov_preset_tap(&c->pp, c->pdx, c->pdy, &H); else c->pp.kb_hot = -1; }
        return;
    }
    if (!c->open) {   /* the page: a tap selects its card; on the LOOP card it opens the browser when the finger lifts */
        if (kind == T_DOWN) {
            c->open_on_up = 0;
            if (!in) return;
            int prm = mdr_ui_hit(c->tab, px, py);
            if (prm >= 0 && H.select) H.select(prm);
            c->open_on_up = c->tab == 0 && prm >= 0 && !strcmp(MP[prm].key, "src");
        } else if (kind == T_UP && c->open_on_up) {
            c->open_on_up = 0;
            br_open_at(&c->b, c->playing, BR_ROWS);
            c->open = 1; c->last = now_ns(); c->down = 0;
            touch_grab(c->t, 1);   /* after the lift: MPC has had this whole tap */
            say("overlay: loop browser open at %s", c->b.dir);
        }
        return;
    }
    c->last = now_ns();
    if (kind == T_DOWN) { c->down = 1; c->dx = px; c->dy = py; c->dscroll = c->b.scroll; c->moved = 0; return; }
    if (!c->down) return;
    br_layout_t L; mdr_ui_br_layout(&L);
    int ms = br_max_scroll(&c->b, L.rows);
    if (kind == T_MOVE) {   /* a drag on the list scrolls it */
        if (abs(py - c->dy) > 14 || abs(px - c->dx) > 14) c->moved = 1;
        if (c->moved && c->dx >= L.lx && c->dx < L.lx + L.lw && c->dy >= L.ly) {
            int sc = c->dscroll - (py - c->dy);
            c->b.scroll = sc < 0 ? 0 : sc > ms ? ms : sc;
        }
        return;
    }
    c->down = 0;   /* T_UP: a tap acts where it went down */
    if (c->moved) return;
    int idx, h = mdr_ui_br_hit(&c->b, c->dx, c->dy, &idx), page = (L.rows - 1) * BR_ROW_H;
    switch (h) {
    case BR_HIT_OUTSIDE: case BR_HIT_CLOSE: br_close(c); say("overlay: loop browser closed"); break;
    case BR_HIT_UP: br_up(&c->b); break;
    case BR_HIT_PGUP: c->b.scroll = c->b.scroll - page < 0 ? 0 : c->b.scroll - page; break;
    case BR_HIT_PGDN: c->b.scroll = c->b.scroll + page > ms ? ms : c->b.scroll + page; break;
    case BR_HIT_ROW: {
        const br_entry_t *e = &c->b.e[idx];
        if (e->dir) { char d[2048]; snprintf(d, sizeof d, "%s", e->path); br_open(&c->b, d); }
        else if (H.load) { H.load(e->path); snprintf(c->playing, sizeof c->playing, "%s", e->path); }
        break;
    }
    }
}

static void *run(void *arg) {
    (void)arg;
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10);   /* below MPC's own threads */
    for (int i = 0; i < START_DELAY_S * 20 && !g_quit; i++) usleep(50000);
    if (g_quit) return NULL;
    drm_t d;
    if (drm_open(&d)) { drm_close(&d); say("overlay: off (the skin's own controls stay usable)"); return NULL; }
    touch_t t; touch_open(&t);
    static mdr_ui_t u;
    uint32_t *canvas = malloc(sizeof(uint32_t) * OV_PAGE_W * OV_PAGE_H);
    if (!canvas) { drm_close(&d); return NULL; }
    g_canvas_t gc = { canvas, OV_PAGE_W, OV_PAGE_H, OV_PAGE_W };
    int ox = -1, dw = 0, dh = 0, warned = 0, last_tab = -2, last_mask = 0, shots_ok = 0, shots_lost = 0;
    static uint8_t mask[OV_TROWS * OV_TCOLS];
    static tap_ctx_t tc; memset(&tc, 0, sizeof tc); tc.t = &t; tc.tab = -1; tc.ox = -1; tc.pp.sel = -1; tc.pp.kb_hot = -1;
    int64_t next = now_ns();
    while (!g_quit) {
        int64_t n = now_ns();
        if (n < next) {   /* wait for the next frame, taking taps meanwhile */
            int ms = (int)((next - n) / 1000000) + 1;
            if (t.fd >= 0) { struct pollfd pf = { t.fd, POLLIN, 0 }; poll(&pf, 1, ms); touch_read(&t, on_touch, &tc); }
            else usleep((useconds_t)ms * 1000);
            continue;
        }
        int nmask = 0;
        /* diagnostics: the first time a page is shown, and the first 3 times it is lost, keep MPC's picture */
        int tab = look(&d, &ox, &dw, &dh, &warned, mask, &nmask, shots_ok == 0 || (last_tab >= 0 && shots_lost < 3));
        int have = tab >= 0 && H.snapshot && H.snapshot(&u);
        if (have) snprintf(tc.playing, sizeof tc.playing, "%s", u.path);
        /* the browser closes when its page goes (another tab, another screen) or after a minute untouched */
        if (tc.open && (!have || tab != 0 || n - tc.last > BR_IDLE_NS)) { br_close(&tc); say("overlay: loop browser closed (page left or idle)"); }
        if (have) {
            mdr_ui_draw(&gc, &u, tab);
            if (tab == UI_PAGE_PRESETS) {
                if (tc.tab != UI_PAGE_PRESETS) { tc.pp.confirm = PP_CONFIRM_NONE; tc.pp.kb = PP_KB_CLOSED; tc.pp.msg[0] = 0; ov_preset_open(&tc.pp, &H); }
                mdr_ui_draw_presets(&gc, &tc.pp);
            }
            if (tc.open) mdr_ui_draw_browser(&gc, &tc.b, u.path);
            mdr_ui_finish(&gc);   /* the look's scanlines; before the mask so pop-up tiles stay see-through */
            if (nmask) ov_apply_mask(canvas, mask);
            if ((nmask > 0) != (last_mask > 0)) {   /* a pop-up came or went: where, for the log */
                int x0 = OV_TCOLS, y0 = OV_TROWS, x1 = -1, y1 = -1;
                for (int i = 0; i < OV_TROWS * OV_TCOLS; i++) if (mask[i]) {
                    int x = i % OV_TCOLS, y = i / OV_TCOLS;
                    if (x < x0) x0 = x; if (y < y0) y0 = y; if (x > x1) x1 = x; if (y > y1) y1 = y;
                }
                if (nmask) say("overlay: MPC draws over the page (%d tiles, x %d-%d y %d-%d): left see-through", nmask,
                               x0 * OV_TILE, (x1 + 1) * OV_TILE, y0 * OV_TILE, (y1 + 1) * OV_TILE);
                else say("overlay: nothing over the page any more");
            }
            last_mask = nmask;
            ov_turn_copy(canvas, d.map, (int)(d.pitch / 4));
            if (!d.shown || d.shown_ox != ox) {
                if (set_plane(&d, 1, ox)) say("overlay: show failed: %s", strerror(errno));
                else { d.shown = 1; d.shown_ox = ox; }
            }
        } else if (d.shown) {
            if (set_plane(&d, 0, 0)) say("overlay: hide failed: %s", strerror(errno));
            d.shown = 0;
        }
        if ((have ? tab : -1) != last_tab) {
            int was = last_tab;
            last_tab = have ? tab : -1;
            if (last_tab >= 0) say("overlay: shown, tab %d, page at display x %d (display %dx%d)", tab, ox, dw, dh);
            else say("overlay: hidden (no page of ours on the display)");
            if (last_tab >= 0 && !shots_ok) { shot_save("mdr_screen_ok.ppm"); shots_ok = 1; }
            else if (last_tab < 0 && was >= 0 && shots_lost < 3) { char nm[40]; snprintf(nm, sizeof nm, "mdr_screen_lost_%d.ppm", ++shots_lost); shot_save(nm); }
        }
        tc.tab = have ? tab : -1; tc.ox = ox; tc.dw = dw; tc.dh = dh;
        touch_read(&t, on_touch, &tc);
        next = n + (have ? FRAME_NS : HIDDEN_NS);
    }
    br_close(&tc); br_free(&tc.b);
    drm_close(&d);
    if (t.fd >= 0) close(t.fd);
    free(canvas);
    say("overlay: stopped");
    free(g_shot); g_shot = NULL; g_shot_w = g_shot_h = 0;
    return NULL;
}

/* Kill switch: a file "overlay.off" in the plugin folder keeps the overlay off (no plane, no screen reads, no touch
 * thread). Checked whenever the thread would start, i.e. when the first MDR instance is created. The skin underneath is
 * blank by design, so the page then shows empty; sound, Q-Links and the data wheel work as before. */
static int overlay_off(const ov_hooks_t *h) {
    const char *dir = h->dir ? h->dir() : NULL;
    if (!dir || !*dir) return 0;
    char p[600]; snprintf(p, sizeof p, "%s/overlay.off", dir);
    return access(p, F_OK) == 0;
}
void ov_start(const ov_hooks_t *h) {
    pthread_mutex_lock(&g_mu);
    if (!g_running) {
        H = *h; g_quit = 0;
        if (overlay_off(h)) say("overlay: off (overlay.off in the plugin folder): skin only");
        else g_running = !pthread_create(&g_th, NULL, run, NULL);
    }
    pthread_mutex_unlock(&g_mu);
}
void ov_stop(void) {
    pthread_mutex_lock(&g_mu);
    if (g_running) { g_quit = 1; pthread_join(g_th, NULL); g_running = 0; }
    pthread_mutex_unlock(&g_mu);
}
#else
void ov_start(const ov_hooks_t *h) { (void)h; }
void ov_stop(void) {}
#endif
