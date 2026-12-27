/* MDR Resynth's VST3 editor: IPlugView around the view of the system it is built for (mdr_view.h). The framework's vst3_wrap.c includes a
 * file of this name at its end; the build puts this one in place of the framework's (X11, the MPC skin), so it shares the
 * wrapper's statics. The Mac bundle's entry points are here too (the others' are in the wrapper).
 * User edits go to the host (beginEdit / performEdit / endEdit), which hands them back in process(): automation and undo work.
 * While the host runs no audio nothing comes back, so then they are applied here as well. */
#include "mdr_view.h"
#if defined(__APPLE__)
#define PLATFORM_TYPE "NSView"
#elif defined(_WIN32)
#define PLATFORM_TYPE "HWND"
#else
#define PLATFORM_TYPE "X11EmbedWindowID"
#endif

extern int mdr_host_screen;   /* mdr_vst.c */

typedef struct {
    const PlugViewVtbl *v; uint32_t refs;
    v3_t *w; void *view; void *frame; int width;
    const EventHandlerVtbl *ev; const TimerHandlerVtbl *tm; void *loop;   /* Linux: the host's run loop calls these */
} ed_t;
#define ED(s) ((ed_t *)(s))
static int height_for(int w) { return (int)lround((double)w * PG_H / PG_W); }

static void ed_edit(void *ctx, int p, double n, int phase) {
    ed_t *e = ctx; v3_t *w = e->w; IComponentHandler *h = w->handler; uint32_t id = (uint32_t)p;
    if (h) {
        if (phase == PG_BEGIN) h->v->beginEdit(h, id);
        else if (phase == PG_VALUE) h->v->performEdit(h, id, n);
        else h->v->endEdit(h, id);
    }
    if (phase != PG_VALUE) return;
    if (e->view && !pg_audio_running(mv_page(e->view))) { apply_param(w, p, n); return; }
    if (h) return;
    unsigned head = w->uiq_head;   /* no handler: process() applies it and tells the host */
    if (head - __atomic_load_n(&w->uiq_tail, __ATOMIC_ACQUIRE) >= UIQ) return;
    w->uiq[head % UIQ].p = p; w->uiq[head % UIQ].v = n;
    __atomic_store_n(&w->uiq_head, head + 1, __ATOMIC_RELEASE);
}
static tresult ed_on_size(void *s, ViewRect *r);
static void ed_resize(void *ctx, int w, int h) {
    ed_t *e = ctx; ViewRect r = { 0, 0, w, h };
    if (e->frame && (*(const PlugFrameVtbl *const *)e->frame)->resizeView(e->frame, e, &r) == kResultOk && e->width != w) ed_on_size(e, &r);
}

static tresult ed_query(void *s, const TUID iid, void **o) {
    if (iid_eq(iid, iid_FUnknown) || iid_eq(iid, iid_IPlugView)) { ED(s)->refs++; *o = s; return kResultOk; }
#ifdef __linux__
    if (iid_eq(iid, iid_IEventHandler)) { ED(s)->refs++; *o = &ED(s)->ev; return kResultOk; }
    if (iid_eq(iid, iid_ITimerHandler)) { ED(s)->refs++; *o = &ED(s)->tm; return kResultOk; }
#endif
    *o = NULL; return kNoInterface;
}
static uint32_t ed_addref(void *s) { return ++ED(s)->refs; }
static void loop_leave(ed_t *e);
static tresult ed_removed(void *s) { ed_t *e = ED(s); loop_leave(e); if (e->view) { void *v = e->view; mv_destroy(v); e->view = NULL; } return kResultOk; }
static uint32_t ed_release(void *s) {
    ed_t *e = ED(s); uint32_t r = --e->refs;
    if (!r) { ed_removed(s); release(e->w); free(e); }
    return r;
}
#ifdef __linux__
#define EV_ED(s) ((ed_t *)((char *)(s) - offsetof(ed_t, ev)))
#define TM_ED(s) ((ed_t *)((char *)(s) - offsetof(ed_t, tm)))
static tresult ev_q(void *s, const TUID i, void **o) { return ed_query(EV_ED(s), i, o); }
static uint32_t ev_ref(void *s) { return ed_addref(EV_ED(s)); }
static uint32_t ev_rel(void *s) { return ed_release(EV_ED(s)); }
static void ev_fd(void *s, int fd) { (void)fd; ed_t *e = EV_ED(s); if (e->view) mv_events(e->view); }
static tresult tm_q(void *s, const TUID i, void **o) { return ed_query(TM_ED(s), i, o); }
static uint32_t tm_ref(void *s) { return ed_addref(TM_ED(s)); }
static uint32_t tm_rel(void *s) { return ed_release(TM_ED(s)); }
static void tm_fire(void *s) { ed_t *e = TM_ED(s); if (e->view) mv_events(e->view); if (e->view) mv_tick(e->view); }
static const EventHandlerVtbl ev_vtbl = { ev_q, ev_ref, ev_rel, ev_fd };
static const TimerHandlerVtbl tm_vtbl = { tm_q, tm_ref, tm_rel, tm_fire };
#define RL(l) (*(const RunLoopVtbl *const *)(l))
static int loop_join(ed_t *e) {   /* every Linux VST3 host with editors has one */
    FUnknown *f = e->frame;
    if (!f || f->v->queryInterface(f, iid_IRunLoop, &e->loop) != kResultOk || !e->loop) { e->loop = NULL; return 0; }
    RL(e->loop)->registerEventHandler(e->loop, &e->ev, mv_fd(e->view)); RL(e->loop)->registerTimer(e->loop, &e->tm, 33);
    return 1;
}
static void loop_leave(ed_t *e) {
    void *l = e->loop; e->loop = NULL;
    if (l) { RL(l)->unregisterTimer(l, &e->tm); RL(l)->unregisterEventHandler(l, &e->ev); RL(l)->release(l); }
}
#else
static int loop_join(ed_t *e) { (void)e; return 1; }
static void loop_leave(ed_t *e) { (void)e; }
#endif
static tresult ed_supported(void *s, const char *t) { (void)s; return t && !strcmp(t, PLATFORM_TYPE) ? kResultOk : kResultFalse; }
static tresult ed_attached(void *s, void *parent, const char *t) {
    ed_t *e = ED(s);
    if (!parent || ed_supported(s, t) != kResultOk || e->view) return kResultFalse;
    mv_host_t h = { e, ed_edit, ed_resize };
    e->view = mv_create(parent, e->w->dsp, e->width, height_for(e->width), &h);
    if (e->view && !loop_join(e)) { mv_destroy(e->view); e->view = NULL; }
    return e->view ? kResultOk : kResultFalse;
}
static tresult ed_wheel(void *s, float d) { (void)s; (void)d; return kResultFalse; }   /* the view gets its own events */
static tresult ed_key(void *s, char16 k, int16_t c, int16_t m) { (void)s; (void)k; (void)c; (void)m; return kResultFalse; }
static tresult ed_get_size(void *s, ViewRect *r) { ed_t *e = ED(s); *r = (ViewRect){ 0, 0, e->width, height_for(e->width) }; return kResultOk; }
static tresult ed_on_size(void *s, ViewRect *r) {
    ed_t *e = ED(s); int w = r->right - r->left, h = r->bottom - r->top;
    if (w <= 0 || h <= 0) return kInvalidArgument;
    if (e->view) mv_set_size(e->view, w, h);
    if (w != e->width) { e->width = w; mv_save_width(w); }
    return kResultOk;
}
static tresult ed_focus(void *s, uint8_t st) { (void)s; (void)st; return kResultOk; }
static tresult ed_set_frame(void *s, void *f) { ED(s)->frame = f; return kResultOk; }   /* not counted: the host owns both */
static tresult ed_can_resize(void *s) { (void)s; return kResultOk; }
static tresult ed_constrain(void *s, ViewRect *r) {
    (void)s;
    int w = r->right - r->left; int full = mv_full_width(); w = w < PG_W / 2 ? PG_W / 2 : w > full * 2 ? full * 2 : w;
    r->right = r->left + w; r->bottom = r->top + height_for(w);
    return kResultOk;
}
static const PlugViewVtbl ed_vtbl = { ed_query, ed_addref, ed_release, ed_supported, ed_attached, ed_removed, ed_wheel, ed_key, ed_key,
                                      ed_get_size, ed_on_size, ed_focus, ed_set_frame, ed_can_resize, ed_constrain };
static void *editor_create(v3_t *w, const char *name) {
    if (!name || strcmp(name, "editor")) return NULL;
    ed_t *e = calloc(1, sizeof *e);
    if (!e) return NULL;
    mdr_host_screen = 1;
#ifdef __linux__
    e->ev = &ev_vtbl; e->tm = &tm_vtbl;
#endif
    e->v = &ed_vtbl; e->refs = 1; e->w = w; e->width = mv_saved_width();
    add_ref(w);
    return e;
}

#ifdef __APPLE__
VST3_EXPORT _Bool bundleEntry(void *bundle) { (void)bundle; mdr_host_screen = 1; init_tables(); return 1; }
VST3_EXPORT _Bool bundleExit(void) { return 1; }
#endif
