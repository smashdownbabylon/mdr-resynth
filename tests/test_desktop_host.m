/* A small Mac VST3 host for the built bundle: opens the plugin's window (never shown), sends it real mouse events, writes
 * pictures of every page, and checks the audio's timing and that block sizes do not change it.
 *   test_desktop_host <MDR Resynth.vst3> <out folder> */
#import <Cocoa/Cocoa.h>
#include "vst3_abi.h"
#include <dlfcn.h>
#define VT(T, p) (*(const T *const *)(p))
static int bad, n_ok;
#define OK(c, ...) do { if (c) n_ok++; else { bad++; printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)

static tresult nq(void *s, const TUID i, void **o) { (void)s; (void)i; *o = NULL; return kNoInterface; }
static uint32_t one(void *s) { (void)s; return 1; }
typedef struct { const IComponentHandlerVtbl *v; int b, p, e; uint32_t id; double val; } hand_t;
static tresult hb(void *s, uint32_t id) { ((hand_t *)s)->b++; ((hand_t *)s)->id = id; return 0; }
static tresult hp(void *s, uint32_t id, double v) { (void)id; ((hand_t *)s)->p++; ((hand_t *)s)->val = v; return 0; }
static tresult he(void *s, uint32_t id) { (void)id; ((hand_t *)s)->e++; return 0; }
static tresult hr(void *s, int32_t f) { (void)s; (void)f; return 0; }
static const IComponentHandlerVtbl HV = { nq, one, one, hb, hp, he, hr };

typedef struct { const IBStreamVtbl *v; __unsafe_unretained NSMutableData *d; } mem_t;
static tresult mw(void *s, void *b, int32_t n, int32_t *got) { [((mem_t *)s)->d appendBytes:b length:n]; if (got) *got = n; return 0; }
static tresult mr(void *s, void *b, int32_t n, int32_t *got) { (void)s; (void)b; (void)n; if (got) *got = 0; return 0; }
static tresult mk_(void *s, int64_t p, int32_t w, int64_t *r) { (void)s; (void)p; (void)w; if (r) *r = 0; return 1; }
static tresult mt(void *s, int64_t *r) { *r = ((mem_t *)s)->d.length; return 0; }
static const IBStreamVtbl MV = { nq, one, one, mr, mw, mk_, mt };
typedef struct { void *c, *p, *e; } plug_t;
static void *fac; static TUID cid;
static plug_t mk(void) {
    plug_t q = { 0 };
    VT(FactoryVtbl, fac)->createInstance(fac, (const char *)cid, (const char *)iid_IComponent, &q.c);
    VT(ComponentVtbl, q.c)->initialize(q.c, NULL);
    VT(ComponentVtbl, q.c)->queryInterface(q.c, iid_IAudioProcessor, &q.p);
    VT(ComponentVtbl, q.c)->queryInterface(q.c, iid_IEditController, &q.e);
    return q;
}
static void un(plug_t q) { VT(ControllerVtbl, q.e)->terminate(q.e); VT(ControllerVtbl, q.e)->release(q.e); VT(ProcessorVtbl, q.p)->release(q.p); VT(ComponentVtbl, q.c)->terminate(q.c); VT(ComponentVtbl, q.c)->release(q.c); }
static void start(plug_t q, double sr) { ProcessSetup s = { 0, 0, 4096, sr }; VT(ProcessorVtbl, q.p)->setupProcessing(q.p, &s); VT(ComponentVtbl, q.c)->setActive(q.c, 1); VT(ProcessorVtbl, q.p)->setProcessing(q.p, 1); }
static double wall;   /* seconds spent in process() */
static float *play(plug_t q, double sr, double bpm, int blk, int n) {
    float *l = calloc(n, 4), *r = calloc(n, 4);
    for (int i = 0; i < n; i += blk) {
        int k = n - i < blk ? n - i : blk; float *o[2] = { l + i, r + i }; AudioBusBuffers ob = { 2, 0, o };
        ProcessContext c = { 0 }; c.state = kPlaying | kProjectTimeMusicValid | kTempoValid; c.tempo = bpm; c.projectTimeMusic = i / sr * bpm / 60; c.sampleRate = sr;
        ProcessData d = { 0, 0, k, 0, 1, NULL, &ob, NULL, NULL, NULL, NULL, &c };
        double t = CFAbsoluteTimeGetCurrent(); VT(ProcessorVtbl, q.p)->process(q.p, &d); wall += CFAbsoluteTimeGetCurrent() - t;
    }
    free(r); return l;
}
static void shot(NSView *v, NSString *path) {
    NSBitmapImageRep *b = [v bitmapImageRepForCachingDisplayInRect:v.bounds]; [v cacheDisplayInRect:v.bounds toBitmapImageRep:b];
    [[b representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:path atomically:YES];
}
static void ev(NSWindow *w, NSView *v, NSEventType t, double x, double y, int clicks) {   /* page pixels */
    double k = v.bounds.size.width / 1280; NSPoint p = [v convertPoint:NSMakePoint(x * k, y * k) toView:nil];
    NSEvent *e = [NSEvent mouseEventWithType:t location:p modifierFlags:0 timestamp:0 windowNumber:w.windowNumber context:nil eventNumber:0 clickCount:clicks pressure:1];
    if (t == NSEventTypeLeftMouseDown) [v mouseDown:e]; else if (t == NSEventTypeLeftMouseUp) [v mouseUp:e]; else [v mouseDragged:e];
}

int main(int argc, char **argv) { @autoreleasepool {
    if (argc < 3) return 2;
    [NSApplication sharedApplication]; [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
    NSString *out = @(argv[2]);
    CFBundleRef bu = CFBundleCreate(NULL, (__bridge CFURLRef)[NSURL fileURLWithPath:@(argv[1])]);
    OK(bu && CFBundleLoadExecutable(bu), "the bundle loads");
    _Bool (*entry)(CFBundleRef) = CFBundleGetFunctionPointerForName(bu, CFSTR("bundleEntry"));
    void *(*gpf)(void) = CFBundleGetFunctionPointerForName(bu, CFSTR("GetPluginFactory"));
    if (!entry || !gpf || !entry(bu)) { puts("no entry"); return 1; }
    fac = gpf(); PClassInfo2 ci; VT(FactoryVtbl, fac)->getClassInfo2(fac, 0, &ci); memcpy(cid, ci.cid, 16);
    printf("%s / %s %s, %s\n", ci.vendor, ci.name, ci.version, ci.subCategories);

    /* ---- audio ---- */
    double rates[] = { 44100, 48000, 96000 };
    for (int r = 0; r < 3; r++) {
        double sr = rates[r]; int n = (int)(sr * 30); float *a[3]; int bl[3] = { 64, 512, 1000 };
        for (int b = 0; b < 3; b++) { plug_t q = mk(); start(q, sr); wall = 0; a[b] = play(q, sr, 128, bl[b], n); if (b == 1) printf("%6.0f Hz: %.2f%% of one core\n", sr, wall / 30 * 100); un(q); }
        float pk = 0; double d1 = 0, d2 = 0, e = 0; int first = -1;
        for (int i = 0; i < n; i++) { float v = fabsf(a[1][i]); if (v > pk) pk = v; if (first < 0 && v > 0.02f) first = i; e += v * v; d1 += pow(a[0][i] - a[1][i], 2); d2 += pow(a[2][i] - a[1][i], 2); }
        OK(isfinite(e) && pk > 0.1 && pk <= 1.05, "%.0f: peak %g", sr, pk);
        double x1 = 10 * log10(d1 / e + 1e-20), x2 = 10 * log10(d2 / e + 1e-20);
        printf("%6.0f Hz: peak %.3f, first sound at %.2f ms, blocks 64 and 1000 against 512: %.0f dB, %.0f dB\n", sr, pk, first / sr * 1000, x1, x2);
        OK(x1 < -20 && x2 < -20, "%.0f: the block size changes the sound", sr);
        for (int b = 0; b < 3; b++) free(a[b]);
    }

    {   /* hits land at the same time at every rate: bar 9's downbeat (protected: always slice 1) against 44.1 kHz */
        float *ref = NULL;
        for (int r = 0; r < 3; r++) {
            double sr = rates[r]; plug_t q = mk(); start(q, sr); float *a = play(q, sr, 120, 512, (int)(sr * 17)); un(q);
            if (!r) { ref = a; continue; }
            double best = 1e30, at = 0;
            for (double lag = -1e-3; lag <= 1e-3; lag += 5e-6) {
                double e = 0;
                for (int i = 0; i < 2000; i++) { double t = (16 + i / 44100.0 + lag) * sr; int k = (int)t; double f = t - k, v = a[k] * (1 - f) + a[k + 1] * f - ref[16 * 44100 + i]; e += v * v; }
                if (e < best) { best = e; at = lag; }
            }
            printf("%6.0f Hz: hits %.3f ms from 44.1 kHz's\n", sr, at * 1000);
            OK(fabs(at) < 0.03e-3, "%.0f: hits are off by %.3f ms", sr, at * 1000);
            free(a);
        }
        free(ref);
    }

    {   /* a project for the Windows and Linux tests to open */
        plug_t q = mk(); VT(ControllerVtbl, q.e)->setParamNormalized(q.e, 0, 0.5); start(q, 44100); free(play(q, 44100, 128, 512, 44100));
        NSMutableData *d = [NSMutableData data]; mem_t m = { &MV, d }; OK(VT(ComponentVtbl, q.c)->getState(q.c, (IBStream *)&m) == 0 && d.length > 100, "save");
        [d writeToFile:[out stringByAppendingString:@"/project.bin"] atomically:YES]; un(q);
    }

    /* ---- the window ---- */
    plug_t q = mk(); hand_t h = { &HV, 0, 0, 0, 0, 0 }; const ControllerVtbl *C = VT(ControllerVtbl, q.e);
    C->setComponentHandler(q.e, (IComponentHandler *)&h);
    start(q, 48000); free(play(q, 48000, 128, 512, 48000 * 12));
    void *view = C->createView(q.e, "editor"); OK(view != NULL, "a view"); if (!view) return 1;
    const PlugViewVtbl *V = VT(PlugViewVtbl, view); ViewRect sz;
    OK(V->isPlatformTypeSupported(view, "NSView") == 0 && V->isPlatformTypeSupported(view, "HWND") != 0, "platform types");
    ViewRect want = { 0, 0, 1280, 672 }; V->onSize(view, &want); V->getSize(view, &sz); OK(sz.right == 1280 && sz.bottom == 672, "size %d x %d", sz.right, sz.bottom);
    ViewRect odd = { 0, 0, 1000, 1000 }; V->checkSizeConstraint(view, &odd); OK(odd.right == 1000 && odd.bottom == 525, "keeps its shape: %d x %d", odd.right, odd.bottom);
    NSWindow *w = [[NSWindow alloc] initWithContentRect:NSMakeRect(-5000, -5000, 1280, 672) styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
    w.releasedWhenClosed = NO;
    OK(V->attached(view, (__bridge void *)w.contentView, "NSView") == 0, "attached");
    NSView *v = w.contentView.subviews.firstObject; OK(v != nil, "the view is in the window"); if (!v) return 1;
    for (int t = 0; t < 7; t++) {
        ev(w, v, NSEventTypeLeftMouseDown, 8 + t * 166 + 40, 20, 1); ev(w, v, NSEventTypeLeftMouseUp, 8 + t * 166 + 40, 20, 1);
        shot(v, [out stringByAppendingFormat:@"/window_%d.png", t]);
    }
    ev(w, v, NSEventTypeLeftMouseDown, 48, 20, 1); ev(w, v, NSEventTypeLeftMouseUp, 48, 20, 1);
    double lv = C->getParamNormalized(q.e, 0);   /* LEVEL, dragged down; the host is not running audio, so it applies at once */
    [NSThread sleepForTimeInterval:0.4]; shot(v, [out stringByAppendingString:@"/x.png"]);
    ev(w, v, NSEventTypeLeftMouseDown, 1190, 150, 1);
    for (int i = 5; i <= 60; i += 5) ev(w, v, NSEventTypeLeftMouseDragged, 1190, 150 + i, 1);
    ev(w, v, NSEventTypeLeftMouseUp, 1190, 210, 1);
    OK(h.b == 1 && h.e == 1 && h.p > 2 && h.id == 0 && h.val < lv, "the drag reached the host: %d/%d/%d on %u", h.b, h.p, h.e, h.id);
    OK(fabs(C->getParamNormalized(q.e, 0) - h.val) < 1e-6, "and the plugin, with no audio running: %g, %g", C->getParamNormalized(q.e, 0), h.val);
    ev(w, v, NSEventTypeLeftMouseDown, 200, 100, 1); ev(w, v, NSEventTypeLeftMouseUp, 200, 100, 1); shot(v, [out stringByAppendingString:@"/window_browser.png"]);
    /* a second window on another instance, and closing in either order */
    plug_t q2 = mk(); void *view2 = VT(ControllerVtbl, q2.e)->createView(q2.e, "editor"); NSWindow *w2 = [[NSWindow alloc] initWithContentRect:NSMakeRect(-5000, -5000, 1280, 672) styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO]; w2.releasedWhenClosed = NO;
    OK(VT(PlugViewVtbl, view2)->attached(view2, (__bridge void *)w2.contentView, "NSView") == 0, "second window");
    [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.3]];
    V->removed(view); OK(w.contentView.subviews.count == 0, "the view is gone"); OK(V->attached(view, (__bridge void *)w.contentView, "NSView") == 0, "opened again"); V->removed(view);
    V->release(view); un(q);
    un(q2); VT(PlugViewVtbl, view2)->removed(view2); VT(PlugViewVtbl, view2)->release(view2);   /* a host that lets the plugin go first */
    [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.2]];
    printf("test_desktop_host: %d checks, %d failed\n", n_ok + bad, bad);
    return bad != 0;
} }
