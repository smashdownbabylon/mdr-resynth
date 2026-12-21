/* MDR Resynth: the VST2 entry. The wrapper (mpc-vst-plugins, included whole and unchanged) does everything an MPC needs;
 * this adds the plugin's page on the MPC Sample in a host that shows one (sample_screen.h: Melodee). In any other host,
 * the MPC XL's own app among them, every call goes straight to the wrapper.
 *
 * On the page: K1-K3 turn the three parameters shown; the wheel goes through the groups of three and -/+ through the
 * sections (loop, operators, LFOs, routes); SHIFT + wheel steps the outlined parameter (the one last turned) by one. Push
 * opens the loop list: wheel and push pick, - goes up a folder, + closes. On the PRESETS group (the last one) it opens the
 * presets instead: wheel and push load, - saves (over the one loaded or as a new one, named after the loop), + closes.
 *
 * In the MPC's own app the preset loaded is shown in MPC's preset column: one VST program, whose name is the preset's.
 * It is a name only. MPC saves a program's number with a project, so a list of files there could load the wrong one.
 *
 * Threads: draw, input and controls come from one thread of the host's; setParameter, processReplacing and the loop
 * worker only touch the page through its atomics. */
#define VSTPluginMain mdr_wrapped_main
#include "vst2_wrap.c"
#undef VSTPluginMain
#include "mdr_ui.h"
#include "mdr_browse.h"
#include "mdr_overlay.h"
#include "sample_screen.h"

extern int mdr_host_screen;
size_t mdr_sizeof(void);
void mdr_inst_fill(void *p, mdr_ui_t *u, mdr_t *view, unsigned *pk_gen);
void mdr_inst_load(void *p, const char *path);
void mdr_inst_browse_from(void *p, char *path, int n);
void mdr_inst_on_wake(void *p, void (*fn)(void *), void *ctx);

const ov_hooks_t *mdr_inst_presets(void *p);
unsigned mdr_inst_preset_gen(void *p);
void mdr_inst_preset_name(void *p, char *out, int n);

_Static_assert(NPARAMS == MP_N, "the wrapper's parameters are mdr_params.h's");
enum { audioMasterVendorSpecific_ = 35, audioMasterCanDo_ = 37, effVendorSpecific_ = 50 };
#define PAGE_SEEN_MS 600   /* the page is in view while it was drawn this recently (it asks to be, every 200 ms) */

typedef struct {
    wrap_t *w;
    mdr_ui_t u; mdr_t *view; unsigned pk_gen;
    int group, sel;
    int seen[3];                 /* the pots' parameters, for setParameter (atomic) */
    float shown[MP_N]; char shown_path[1024]; double shown_pos; int shown_run, shown_held; int16_t shown_pots[3]; uint8_t shown_live[3];
    int dirty;
    br_t br; int browsing, br_sel, br_top;
    pp_t pp; int presets, pp_sel, pp_top;      /* the preset list */
    int menu, msel, over; char newname[PR_NAME_MAX + 1], line[3][64];   /* its SAVE menu: lines (0 closed), the first is SAVE OVER */
    uint64_t drawn_ms;           /* the last draw, 0 never (atomic) */
    int touched;                 /* 1 + the parameter a pot last turned, 0 none since the last draw (atomic) */
    int moving;                  /* the pattern runs: ask for draws often (atomic) */
    int owed;                    /* audio frames since the last draw asked for */
} page_t;

static uint64_t now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000; }
static void ask(wrap_t *w, int flags) { w->master(&w->fx, audioMasterVendorSpecific_, SAMPLE_SCREEN_VST2, flags, NULL, 0); }
static void wake(void *ctx) { ask(ctx, SAMPLE_SCREEN_RUN); }   /* a loop is ready: a block takes it, then draw */
static page_t *page_of(const void *e) { return ((wrap_t *)((const AEffect *)e)->object)->spage; }

static void set_group(page_t *p, int g) {
    p->group = (g % SM_GROUPS + SM_GROUPS) % SM_GROUPS;
    p->sel = mdr_ui_small_param(p->group, 0);
    for (int k = 0; k < 3; k++) __atomic_store_n(&p->seen[k], mdr_ui_small_param(p->group, k), __ATOMIC_RELAXED);
    p->dirty = 1;
}

static void br_show(page_t *p, int sel, int h) {
    int rows = mdr_ui_small_rows(h);
    p->br_sel = sel < 0 ? 0 : sel >= p->br.n ? (p->br.n ? p->br.n - 1 : 0) : sel;
    if (p->br_top > p->br_sel) p->br_top = p->br_sel;
    if (p->br_top < p->br_sel - rows + 1) p->br_top = p->br_sel - rows + 1;
    p->dirty = 1;
}
static int br_find(const br_t *b, const char *path) { for (int i = 0; i < b->n; i++) if (!strcmp(b->e[i].path, path)) return i; return 0; }

static void pp_move(page_t *p, long to) { p->pp_sel = to < 0 || !p->pp.list.n ? 0 : to >= p->pp.list.n ? p->pp.list.n - 1 : (int)to; }
static void pp_enter(page_t *p) {
    p->pp.sel = -1; p->pp.msg[0] = 0; p->menu = 0; p->presets = 1; p->pp_top = 0;
    ov_preset_open(&p->pp, mdr_inst_presets(p->w->dsp));   /* selects the one loaded */
    pp_move(p, p->pp.sel);
}
static void pp_input(page_t *p, const sample_screen_input_t *in) {
    const ov_hooks_t *h = mdr_inst_presets(p->w->dsp);
    if (p->menu) {
        if (in->kind == SAMPLE_SCREEN_WHEEL) { long s = (long)p->msel + in->value; p->msel = s < 0 ? 0 : s >= p->menu ? p->menu - 1 : (int)s; }
        else if (in->kind == SAMPLE_SCREEN_PUSH) {
            int what = p->msel + !p->over;   /* 0 over, 1 new, 2 cancel */
            p->menu = 0;
            if (what < 2) { char nm[PR_NAME_MAX + 1]; snprintf(nm, sizeof nm, "%s", what ? p->newname : p->pp.target); ov_preset_save(&p->pp, nm, h); pp_move(p, p->pp.sel); }
        } else p->menu = 0;
        return;
    }
    if (in->kind == SAMPLE_SCREEN_WHEEL) { pp_move(p, (long)p->pp_sel + (long)in->value * (in->shift ? 10 : 1)); p->pp.msg[0] = 0; }
    else if (in->kind == SAMPLE_SCREEN_PUSH) { ov_preset_load(&p->pp, p->pp_sel, h); wake(p->w); }   /* the list stays, to try the next one */
    else if (in->value < 0) {
        p->pp.sel = p->pp_sel;
        int o = ov_preset_over(&p->pp);
        p->over = o >= 0; p->menu = p->msel = 0;
        if (p->over) { snprintf(p->pp.target, sizeof p->pp.target, "%s", p->pp.list.e[o].name); snprintf(p->line[p->menu++], 64, "OVER %s", p->pp.target); }
        ov_preset_new_name(h, p->newname);
        snprintf(p->line[p->menu++], 64, "NEW: %s", p->newname); snprintf(p->line[p->menu++], 64, "CANCEL");
    } else p->presets = 0;
}

static bool page_draw(const void *e, const sample_screen_frame_t *f) {
    page_t *p = page_of(e);
    if (!p || !f->pixels || f->width < SAMPLE_SCREEN_MIN_WIDTH || f->height < SAMPLE_SCREEN_MIN_STRIP_HEIGHT) return false;
    __atomic_store_n(&p->drawn_ms, now_ms(), __ATOMIC_RELEASE);
    mdr_inst_fill(p->w->dsp, &p->u, p->view, &p->pk_gen);
    const mdr_ui_t *u = &p->u;
    __atomic_store_n(&p->moving, u->running, __ATOMIC_RELAXED);
    int t = __atomic_exchange_n(&p->touched, 0, __ATOMIC_ACQ_REL) - 1;
    for (int k = 0; k < 3; k++) if (t >= 0 && mdr_ui_small_param(p->group, k) == t && p->sel != t) { p->sel = t; p->dirty = 1; }
    int same = !f->redraw_all && !p->dirty && !strcmp(p->shown_path, u->path);
    if (same && !p->browsing && !p->presets)
        same = !u->running && !p->shown_run && u->pos == p->shown_pos && u->held_slice == p->shown_held &&
               !memcmp(p->shown, u->val, sizeof p->shown) && !memcmp(p->shown_pots, f->pots, sizeof p->shown_pots) &&
               !memcmp(p->shown_live, f->pots_live, sizeof p->shown_live);
    if (same) return false;
    memcpy(p->shown, u->val, sizeof p->shown); snprintf(p->shown_path, sizeof p->shown_path, "%s", u->path);
    p->shown_pos = u->pos; p->shown_run = u->running; p->shown_held = u->held_slice;
    memcpy(p->shown_pots, f->pots, sizeof p->shown_pots); memcpy(p->shown_live, f->pots_live, sizeof p->shown_live);
    p->dirty = 0;
    g_canvas_t c = { f->pixels, (int)f->width, (int)f->height, (int)f->stride };
    if (p->browsing) { br_show(p, p->br_sel, c.h); p->dirty = 0; mdr_ui_draw_small_browser(&c, &p->br, p->br_sel, p->br_top, u->path); return true; }
    if (p->presets) {
        int rows = mdr_ui_small_rows(c.h);
        if (p->pp_top > p->pp_sel) p->pp_top = p->pp_sel;
        if (p->pp_top < p->pp_sel - rows + 1) p->pp_top = p->pp_sel - rows + 1;
        const char *m[3] = { p->line[0], p->line[1], p->line[2] };
        mdr_ui_draw_small_presets(&c, &p->pp, p->pp_sel, p->pp_top, m, p->menu, p->msel);
        return true;
    }
    char preset[32]; mdr_inst_preset_name(p->w->dsp, preset, sizeof preset);
    sm_view_t v = { .preset = preset, .group = p->group, .sel = p->sel, .msg = u->npeaks ? NULL : "NO LOOP: PUSH" };
    memcpy(v.pots, f->pots, sizeof v.pots); memcpy(v.live, f->pots_live, sizeof v.live);
    mdr_ui_draw_small(&c, u, &v);
    return true;
}

/* one step of a parameter: an option, a whole number, a hundredth */
static void nudge(page_t *p, int i, int by) {
    if (i < 0) return;
    const param_t *q = &PARAMS[i];
    char b[32]; if (eng_get(p->w, q->key, b, sizeof b) <= 0) return;
    float lo = q->nopts ? 0 : q->min, hi = q->nopts ? q->nopts - 1 : q->max;
    float v = (float)atof(b) + by * (q->nopts || q->int_display ? 1.0f : (hi - lo) / 100);
    snprintf(b, sizeof b, "%g", v < lo ? lo : v > hi ? hi : v);
    eng_set(p->w, q->key, b);
}

static bool page_input(const void *e, const sample_screen_input_t *in) {
    page_t *p = page_of(e);
    if (!p) return false;
    if (p->presets) {
        if (in->kind != SAMPLE_SCREEN_WHEEL && in->kind != SAMPLE_SCREEN_PUSH && in->kind != SAMPLE_SCREEN_STEP) return false;
        pp_input(p, in); p->dirty = 1;
        return true;
    }
    if (p->browsing) {
        const br_entry_t *it = p->br_sel < p->br.n ? &p->br.e[p->br_sel] : NULL;
        if (in->kind == SAMPLE_SCREEN_WHEEL) {
            long s = (long)p->br_sel + (long)in->value * (in->shift ? 10 : 1);
            p->br_sel = s < 0 ? 0 : s >= p->br.n ? (p->br.n ? p->br.n - 1 : 0) : (int)s;
        }
        else if (in->kind == SAMPLE_SCREEN_PUSH && it) {
            if (it->dir) { char d[2048]; snprintf(d, sizeof d, "%s", it->path); br_open(&p->br, d); p->br_sel = p->br_top = 0; }
            else mdr_inst_load(p->w->dsp, it->path);   /* the list stays, to try the next one */
        } else if (in->kind == SAMPLE_SCREEN_STEP && in->value < 0) {
            char d[1024]; snprintf(d, sizeof d, "%s", p->br.dir);
            br_up(&p->br); p->br_top = 0; p->br_sel = br_find(&p->br, d);
        } else if (in->kind == SAMPLE_SCREEN_STEP) p->browsing = 0;
        else return false;
        p->dirty = 1;
        return true;
    }
    switch (in->kind) {
    case SAMPLE_SCREEN_WHEEL:
        if (in->shift) nudge(p, p->sel, in->value); else set_group(p, p->group + in->value);
        break;
    case SAMPLE_SCREEN_STEP: set_group(p, mdr_ui_small_section(p->group, in->value)); break;
    case SAMPLE_SCREEN_PUSH: {
        if (p->group == SM_PRESETS) { pp_enter(p); break; }
        char from[1100]; mdr_inst_browse_from(p->w->dsp, from, sizeof from);
        br_open_at(&p->br, from, 1);
        p->br_top = 0; p->br_sel = br_find(&p->br, from); p->browsing = 1;
        break; }
    default: return false;
    }
    p->dirty = 1;
    return true;
}

static void page_controls(const void *e, uint32_t ids[3]) {
    page_t *p = page_of(e);
    for (int k = 0; k < 3; k++) {
        int i = p && !p->browsing && !p->presets ? mdr_ui_small_param(p->group, k) : -1;
        ids[k] = i < 0 ? SAMPLE_SCREEN_NO_CONTROL : (uint32_t)i;
    }
}
static const sample_screen_t SCREEN = { page_draw, page_input, page_controls };

/* A pot sends where it is, 0..1. The wrapper reads a small move as one click of the XL's data wheel, so a pot's value goes
 * to the engine as it is, for the page's three parameters while the page is in view. */
static void entry_set(AEffect *e, int32_t i, float n) {
    wrap_t *w = e->object; page_t *p = w->spage;
    uint64_t seen = __atomic_load_n(&p->drawn_ms, __ATOMIC_ACQUIRE);
    if (seen && now_ms() - seen < PAGE_SEEN_MS)
        for (int k = 0; k < 3; k++) if (i >= 0 && i == __atomic_load_n(&p->seen[k], __ATOMIC_RELAXED)) {
            char b[32]; norm_to_str(&PARAMS[i], n, b, sizeof b);
            eng_set(w, PARAMS[i].key, b);
            w->last_pos[i] = -1; w->qacc[i] = 0;
            __atomic_store_n(&p->touched, i + 1, __ATOMIC_RELEASE);
            ask(w, 0);
            return;
        }
    setParameter(e, i, n);
}

static void entry_run(AEffect *e, float **in, float **out, int32_t n) {
    wrap_t *w = e->object; page_t *p = w->spage;
    processReplacing(e, in, out, n);
    /* a moving picture about 25 times a second, else a look now and then: draw() answers when nothing changed */
    p->owed += n;
    if (p->owed >= (__atomic_load_n(&p->moving, __ATOMIC_RELAXED) ? 1764 : 8820)) { p->owed = 0; ask(w, 0); }
}

static intptr_t entry_dispatch(AEffect *e, int32_t op, int32_t idx, intptr_t v, void *ptr, float o) {
    wrap_t *w = e->object; page_t *p = w->spage;
    if (op == effCanDo && ptr && !strcmp(ptr, SAMPLE_SCREEN_VST2_CANDO)) return 1;
    if (op == effVendorSpecific_ && idx == SAMPLE_SCREEN_VST2) return (intptr_t)&SCREEN;
    intptr_t r = dispatcher(e, op, idx, v, ptr, o);
    if (op == effClose) { br_free(&p->br); free(p->view); free(p); }   /* after the engine, whose worker may still wake it */
    return r;
}

/* MPC's own app: its preset column shows the preset loaded (one program; choosing it changes nothing) */
typedef struct { unsigned gen; } column_t;
static intptr_t column_dispatch(AEffect *e, int32_t op, int32_t idx, intptr_t v, void *ptr, float o) {
    wrap_t *w = e->object;
    switch (op) {
    case effSetProgram: return 1;
    case effGetProgram: return 0;
    case effGetProgramName: idx = 0;   /* fall through */
    case effGetProgramNameIndexed: {
        char nm[32]; mdr_inst_preset_name(w->dsp, nm, sizeof nm);
        if (idx) { *(char *)ptr = 0; return 0; }
        snprintf(ptr, 24, "%s", *nm ? nm : "NO PRESET");
        return 1; }
    }
    column_t *k = w->spage;
    intptr_t r = dispatcher(e, op, idx, v, ptr, o);
    if (op == effClose) free(k);
    return r;
}
static void column_run(AEffect *e, float **in, float **out, int32_t n) {
    wrap_t *w = e->object; column_t *k = w->spage;
    unsigned g = mdr_inst_preset_gen(w->dsp);
    if (g != k->gen) { k->gen = g; w->need_update_display = 1; }   /* MPC reads the name again */
    processReplacing(e, in, out, n);
}

__attribute__((visibility("default"))) AEffect *VSTPluginMain(audioMasterCallback master) {
    int screen = master && master(NULL, audioMasterCanDo_, 0, 0, (void *)SAMPLE_SCREEN_VST2_CANDO, 0) == 1;
    if (screen) mdr_host_screen = 1;   /* before the engine starts its own screen */
    AEffect *e = mdr_wrapped_main(master);
    if (!e) return e;
    wrap_t *w = e->object;
    if (!screen) {
        column_t *k = calloc(1, sizeof *k);
        if (!k) return e;
        w->spage = k; e->numPrograms = 1;
        e->dispatcher = column_dispatch; e->processReplacing = column_run;
        return e;
    }
    page_t *p = calloc(1, sizeof *p);
    if (!p || !(p->view = malloc(mdr_sizeof()))) { free(p); return e; }   /* no page: the host's own */
    p->w = w; p->pk_gen = ~0u; p->u.sel = -1;
    set_group(p, 0);
    w->spage = p;
    e->dispatcher = entry_dispatch; e->setParameter = entry_set; e->processReplacing = entry_run;
    mdr_inst_on_wake(w->dsp, wake, w);
    return e;
}
