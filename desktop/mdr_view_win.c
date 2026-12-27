/* The Windows view: see mdr_view.h. A child window drawn from memory; no DLLs beyond Windows' own. */
#define _USE_MATH_DEFINES
#include "mdr_view.h"
#include "mdr_view_scale.h"
#undef access
#undef unlink
#undef rename
#undef mkdir
#undef stat
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>

typedef struct { HWND hwnd; page_t *page; mv_host_t host; uint32_t *px; int w, h, down, keys, fresh; } view_t;
static HINSTANCE g_inst; static wchar_t g_class[64]; static int g_views;

static void at(view_t *v, int x, int y, int *px, int *py) { *px = (int)floor((double)x * PG_W / v->w); *py = (int)floor((double)y * PG_H / v->h); }
static int mods(void) { return (GetKeyState(VK_SHIFT) < 0 ? PG_FINE : 0) | (GetKeyState(VK_CONTROL) < 0 || GetKeyState(VK_MENU) < 0 ? PG_RESET : 0); }
static void draw(view_t *v, int force) {
    int ch; pg_set_percent(v->page, (int)lround(v->w * 100.0 / mv_full_width()));
    const uint32_t *p = pg_render(v->page, &ch);
    if (!v->px || !(ch || force || v->fresh)) return;
    v->fresh = 0; scale_page(p, v->px, v->w, v->h, v->w); InvalidateRect(v->hwnd, NULL, FALSE);
}
static void tick(view_t *v) {
    if (!IsWindowVisible(v->hwnd)) return;
    draw(v, 0);
    int k = pg_wants_keys(v->page);   /* the keyboard only while a name is typed or a box is open; else it stays the host's */
    if (k && !v->keys) SetFocus(v->hwnd); else if (!k && v->keys && GetFocus() == v->hwnd) SetFocus(GetParent(v->hwnd));
    v->keys = k;
}
static LRESULT CALLBACK proc(HWND hw, UINT m, WPARAM wp, LPARAM lp) {
    view_t *v = (view_t *)GetWindowLongPtrW(hw, GWLP_USERDATA); int x, y;
    if (!v || !v->page) return DefWindowProcW(hw, m, wp, lp);
    switch (m) {
    case WM_TIMER: tick(v); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(hw, &ps);
        BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), v->w, -v->h, 1, 32, BI_RGB, 0, 0, 0, 0, 0 }, { { 0 } } };
        if (v->fresh) { v->fresh = 0; scale_page(pg_render(v->page, NULL), v->px, v->w, v->h, v->w); }
        if (v->px) SetDIBitsToDevice(dc, 0, 0, (DWORD)v->w, (DWORD)v->h, 0, 0, 0, (UINT)v->h, v->px, &bi, DIB_RGB_COLORS);
        EndPaint(hw, &ps); return 0;
    }
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK:
        SetCapture(hw); v->down = 1; at(v, GET_X_LPARAM(lp), GET_Y_LPARAM(lp), &x, &y);
        pg_down(v->page, x, y, m == WM_LBUTTONDBLCLK ? 2 : 1, mods()); return 0;
    case WM_MOUSEMOVE: at(v, GET_X_LPARAM(lp), GET_Y_LPARAM(lp), &x, &y); if (v->down) pg_drag(v->page, x, y, mods()); else pg_move(v->page, x, y); return 0;
    case WM_LBUTTONUP:
        if (!v->down) return 0;
        v->down = 0; at(v, GET_X_LPARAM(lp), GET_Y_LPARAM(lp), &x, &y); pg_up(v->page, x, y); ReleaseCapture(); tick(v); return 0;
    case WM_CAPTURECHANGED: if (v->down) { v->down = 0; pg_drag(v->page, -9999, -9999, 0); pg_up(v->page, -9999, -9999); } return 0;   /* taken away: end the gesture, click nothing */
    case WM_MOUSEWHEEL: {
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) }; ScreenToClient(hw, &p); at(v, p.x, p.y, &x, &y);
        pg_wheel(v->page, x, y, GET_WHEEL_DELTA_WPARAM(wp) / 120.0, mods()); return 0;
    }
    case WM_GETDLGCODE: return pg_wants_keys(v->page) ? DLGC_WANTALLKEYS : 0;
    case WM_CHAR: if (wp < 128 && pg_key(v->page, (int)wp)) { tick(v); return 0; } break;
    case WM_KEYDOWN: if (pg_wants_keys(v->page)) return 0; break;
    case WM_DROPFILES: {
        wchar_t w[1024]; char u[3072];
        if (DragQueryFileW((HDROP)wp, 0, w, 1024) && WideCharToMultiByte(CP_UTF8, 0, w, -1, u, sizeof u, NULL, NULL)) pg_drop(v->page, u);
        DragFinish((HDROP)wp); return 0;
    }
    }
    return DefWindowProcW(hw, m, wp, lp);
}

static void cb_edit(void *c, int p, double n, int phase) { view_t *v = c; v->host.edit(v->host.ctx, p, n, phase); }
static void cb_size(void *c, int pc) { view_t *v = c; int w = mv_full_width() * pc / 100; v->host.resize(v->host.ctx, w, (int)lround((double)w * PG_H / PG_W)); }

void *mv_create(void *parent, void *engine, int w, int h, const mv_host_t *host) {
    if (!g_views) {
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)(void *)&proc, &g_inst);
        swprintf(g_class, 64, L"HelmzMDRResynth_%p", (void *)g_inst);
        WNDCLASSEXW c = { .cbSize = sizeof c, .style = CS_DBLCLKS, .lpfnWndProc = proc, .hInstance = g_inst, .hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW), .lpszClassName = g_class };
        if (!RegisterClassExW(&c)) return NULL;
    }
    g_views++;
    view_t *v = calloc(1, sizeof *v);
    if (v) {
        v->host = *host; pg_host_t ph = { v, cb_edit, cb_size };
        v->page = pg_create(engine, &ph);
        if (v->page) v->hwnd = CreateWindowExW(WS_EX_ACCEPTFILES, g_class, L"", WS_CHILD | WS_CLIPSIBLINGS, 0, 0, w, h, (HWND)parent, NULL, g_inst, NULL);
        if (v->hwnd) {
            mv_set_size(v, w, h); SetWindowLongPtrW(v->hwnd, GWLP_USERDATA, (LONG_PTR)v);
            SetTimer(v->hwnd, 1, 33, NULL); ShowWindow(v->hwnd, SW_SHOWNA);
            return v;
        }
    }
    mv_destroy(v); return NULL;
}
void mv_destroy(void *view) {
    view_t *v = view;
    if (v) {
        page_t *p = v->page; v->page = NULL;
        if (v->hwnd && IsWindow(v->hwnd)) { KillTimer(v->hwnd, 1); SetWindowLongPtrW(v->hwnd, GWLP_USERDATA, 0); DestroyWindow(v->hwnd); }
        pg_destroy(p); free(v->px); free(v);
    }
    if (!--g_views) UnregisterClassW(g_class, g_inst);   /* the class must not outlive the DLL */
}
void mv_set_size(void *view, int w, int h) {
    view_t *v = view; uint32_t *n = calloc((size_t)w * h, 4);
    if (!n) return;
    free(v->px); v->px = n; v->w = w; v->h = h; v->fresh = 1;
    SetWindowPos(v->hwnd, NULL, 0, 0, w, h, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOMOVE); InvalidateRect(v->hwnd, NULL, FALSE);
}
page_t *mv_page(void *view) { return ((view_t *)view)->page; }
int mv_full_width(void) {   /* 96 dpi = 100%; a host that is not DPI aware sees 96 and is scaled by Windows */
    HDC dc = GetDC(NULL); int d = GetDeviceCaps(dc, LOGPIXELSX); ReleaseDC(NULL, dc);
    return PG_W * (d < 96 ? 96 : d) / 96;
}
int mv_saved_width(void) { return saved_width(mv_full_width(), GetSystemMetrics(SM_CXSCREEN)); }
void mv_save_width(int w) { save_width(w); }
