/* The Mac view: see mdr_view.h. */
#import <Cocoa/Cocoa.h>
#include "mdr_view.h"

/* Objective-C class names are shared by everything loaded in the host: a name of our own, with the version */
#define MDRView HelmzMDRResynthView_0_9_2
static NSString *const kApp = @"stu.helmz.mdr-resynth";

@interface MDRView : NSView {
@public
    page_t *page; mv_host_t host; NSTimer *timer; int hadKeys;
}
@end

@implementation MDRView
- (BOOL)isFlipped { return YES; }
- (BOOL)isOpaque { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)e { (void)e; return YES; }
- (BOOL)acceptsFirstResponder { return page && pg_wants_keys(page); }   /* else the keys stay the host's */
- (BOOL)mouseDownCanMoveWindow { return NO; }

- (void)tick:(NSTimer *)t {
    (void)t;
    if (!page || !self.window || !(self.window.occlusionState & NSWindowOcclusionStateVisible)) return;
    int changed; pg_set_percent(page, (int)lround(self.bounds.size.width * 100 / PG_W)); pg_render(page, &changed);
    if (changed) [self setNeedsDisplay:YES];
    int keys = pg_wants_keys(page);
    if (keys && !hadKeys) [self.window makeFirstResponder:self];
    else if (!keys && hadKeys && self.window.firstResponder == self) [self.window makeFirstResponder:nil];
    hadKeys = keys;
}
- (void)drawRect:(NSRect)r {
    (void)r;
    if (!page) return;
    const uint32_t *px = pg_render(page, NULL);
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGDataProviderRef dp = CGDataProviderCreateWithData(NULL, px, PG_W * PG_H * 4, NULL);
    CGImageRef img = CGImageCreate(PG_W, PG_H, 8, 32, PG_W * 4, cs, (CGBitmapInfo)kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little, dp, NULL, false, kCGRenderingIntentDefault);
    CGContextRef c = NSGraphicsContext.currentContext.CGContext;
    NSSize s = self.bounds.size;
    double k = [self convertSizeToBacking:s].width / PG_W;   /* screen pixels per page pixel: whole = keep them sharp */
    CGContextSaveGState(c);
    CGContextSetInterpolationQuality(c, fabs(k - round(k)) < 1e-3 && k >= 1 ? kCGInterpolationNone : kCGInterpolationHigh);
    CGContextTranslateCTM(c, 0, s.height); CGContextScaleCTM(c, 1, -1);
    CGContextDrawImage(c, CGRectMake(0, 0, s.width, s.height), img);
    CGContextRestoreGState(c);
    CGImageRelease(img); CGDataProviderRelease(dp); CGColorSpaceRelease(cs);
}

- (NSPoint)at:(NSEvent *)e {
    NSPoint p = [self convertPoint:e.locationInWindow fromView:nil];
    return NSMakePoint(floor(p.x * PG_W / self.bounds.size.width), floor(p.y * PG_H / self.bounds.size.height));
}
static int mods(NSEvent *e) {
    return (e.modifierFlags & NSEventModifierFlagShift ? PG_FINE : 0) | (e.modifierFlags & NSEventModifierFlagOption ? PG_RESET : 0);
}
- (void)mouseDown:(NSEvent *)e { NSPoint p = [self at:e]; if (page) pg_down(page, (int)p.x, (int)p.y, (int)e.clickCount, mods(e)); }
- (void)mouseDragged:(NSEvent *)e { NSPoint p = [self at:e]; if (page) pg_drag(page, (int)p.x, (int)p.y, mods(e)); }
- (void)mouseUp:(NSEvent *)e { NSPoint p = [self at:e]; if (page) { pg_up(page, (int)p.x, (int)p.y); [self tick:nil]; } }
- (void)mouseMoved:(NSEvent *)e { NSPoint p = [self at:e]; if (page) pg_move(page, (int)p.x, (int)p.y); }
- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    for (NSTrackingArea *a in self.trackingAreas) [self removeTrackingArea:a];
    [self addTrackingArea:[[NSTrackingArea alloc] initWithRect:NSZeroRect options:NSTrackingMouseMoved | NSTrackingActiveAlways | NSTrackingInVisibleRect owner:self userInfo:nil]];
}
- (void)scrollWheel:(NSEvent *)e {
    if (!page || e.momentumPhase != NSEventPhaseNone) return;   /* no coasting: a value stops with the fingers */
    double d = e.scrollingDeltaY;
    if (d == 0) d = e.scrollingDeltaX;   /* shift turns a wheel sideways */
    if (e.hasPreciseScrollingDeltas) d /= 12; else d = d > 0 ? fmax(1, round(d)) : d < 0 ? fmin(-1, round(d)) : 0;
    if (e.directionInvertedFromDevice) d = -d;   /* pushing up turns up, whatever the scroll direction setting */
    NSPoint p = [self at:e];
    if (d != 0) pg_wheel(page, (int)p.x, (int)p.y, d, mods(e));
}
- (void)keyDown:(NSEvent *)e {
    NSString *s = e.characters;
    if (page && s.length && !(e.modifierFlags & (NSEventModifierFlagCommand | NSEventModifierFlagControl))) {
        unichar c = [s characterAtIndex:0];
        int k = c == 0x7F || c == NSDeleteFunctionKey ? PG_KEY_DEL : c == 3 ? PG_KEY_OK : c < 128 ? c : 0;
        if (k && pg_key(page, k)) { [self tick:nil]; return; }
    }
    [super keyDown:e];
}

/* ---- a loop file dropped on the window ---- */
static NSString *dropped(id<NSDraggingInfo> i) {
    NSURL *u = [[i.draggingPasteboard readObjectsForClasses:@[NSURL.class] options:@{NSPasteboardURLReadingFileURLsOnlyKey: @YES}] firstObject];
    return u.path && pg_can_drop(u.path.fileSystemRepresentation) ? u.path : nil;
}
- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)i { return dropped(i) ? NSDragOperationCopy : NSDragOperationNone; }
- (BOOL)performDragOperation:(id<NSDraggingInfo>)i {
    NSString *p = dropped(i);
    if (!p || !page) return NO;
    pg_drop(page, p.fileSystemRepresentation);
    return YES;
}
@end

static void cb_size(void *ctx, int pc) { MDRView *v = (__bridge MDRView *)ctx; v->host.resize(v->host.ctx, PG_W * pc / 100, PG_H * pc / 100); }
static void cb_edit(void *ctx, int p, double n, int phase) { MDRView *v = (__bridge MDRView *)ctx; v->host.edit(v->host.ctx, p, n, phase); }

void *mv_create(void *parent, void *engine, int w, int h, const mv_host_t *host) {
    MDRView *v = [[MDRView alloc] initWithFrame:NSMakeRect(0, 0, w, h)];
    v->host = *host;
    pg_host_t ph = { (__bridge void *)v, cb_edit, cb_size };
    if (!(v->page = pg_create(engine, &ph))) return NULL;
    [v registerForDraggedTypes:@[NSPasteboardTypeFileURL]];
    [(__bridge NSView *)parent addSubview:v];
    __weak MDRView *wv = v;   /* the timer must not keep the view alive */
    v->timer = [NSTimer timerWithTimeInterval:1.0 / 30 repeats:YES block:^(NSTimer *t) { MDRView *s = wv; if (s) [s tick:t]; else [t invalidate]; }];
    [NSRunLoop.mainRunLoop addTimer:v->timer forMode:NSRunLoopCommonModes];   /* also while a menu is open */
    return (__bridge_retained void *)v;
}
void mv_destroy(void *view) {
    MDRView *v = (__bridge_transfer MDRView *)view;
    [v->timer invalidate]; v->timer = nil;
    page_t *p = v->page; v->page = NULL;
    [v removeFromSuperview];
    pg_destroy(p);
}
void mv_set_size(void *view, int w, int h) { MDRView *v = (__bridge MDRView *)view; [v setFrame:NSMakeRect(0, 0, w, h)]; [v setNeedsDisplay:YES]; }
page_t *mv_page(void *view) { return ((__bridge MDRView *)view)->page; }

int mv_full_width(void) { return PG_W; }
int mv_saved_width(void) {
    if (getenv("MDR_HOME")) return PG_W;   /* tests: not the user's settings */
    Boolean ok = false;
    CFIndex w = CFPreferencesGetAppIntegerValue(CFSTR("windowWidth"), (__bridge CFStringRef)kApp, &ok);
    if (ok && w >= PG_W / 2 && w <= PG_W * 2) return (int)w;
    CGFloat sw = NSScreen.mainScreen.visibleFrame.size.width;
    return sw > 0 && sw < 1500 ? PG_W * 3 / 4 : PG_W;
}
void mv_save_width(int w) {
    if (getenv("MDR_HOME")) return;
    CFPreferencesSetAppValue(CFSTR("windowWidth"), (__bridge CFNumberRef)@(w), (__bridge CFStringRef)kApp);
    CFPreferencesAppSynchronize((__bridge CFStringRef)kApp);
}
