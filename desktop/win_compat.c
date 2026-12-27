/* See win_compat.h (not force-included here: this file is the one that talks to Windows). */
#define COBJMACROS
#include <windows.h>
#include <shlobj.h>
#include <errno.h>
#include <io.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <wchar.h>

typedef struct { int d_type; char d_name[1024]; } mdr_dirent_t;
typedef struct mdr_dir { HANDLE h; WIN32_FIND_DATAW f; int first; DWORD drives; int letter; mdr_dirent_t e; } mdr_dir_t;

static int to_w(const char *p, wchar_t *w, int n) {
    if (p[0] == '/' && p[1] && p[2] == ':') p++;
    int k = MultiByteToWideChar(CP_UTF8, 0, p, -1, w, n - 2);
    if (k <= 0) { errno = ENAMETOOLONG; return 0; }
    for (wchar_t *c = w; *c; c++) if (*c == L'/') *c = L'\\';
    if (k == 3 && w[1] == L':') { w[2] = L'\\'; w[3] = 0; }   /* "C:" alone means the drive's current folder */
    return 1;
}
static int fail(void) {
    DWORD e = GetLastError();
    errno = e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND ? ENOENT : e == ERROR_ALREADY_EXISTS || e == ERROR_FILE_EXISTS ? EEXIST : EACCES;
    return -1;
}
void mdr_win_path(const char *in, char *out, size_t n) {
    int bare = in[0] && in[1] == ':';
    snprintf(out, n, "%s%s", bare ? "/" : "", in);
    for (char *c = out; *c; c++) if (*c == '\\') *c = '/';
}
static int from_w(const wchar_t *w, char *out, size_t n) {
    char b[2048];
    if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, b, sizeof b, NULL, NULL)) return 0;
    mdr_win_path(b, out, n); return 1;
}
FILE *mdr_fopen(const char *p, const char *mode) {
    wchar_t w[1100], m[8]; int i = 0, b = 0;
    if (!to_w(p, w, 1100)) return NULL;
    for (; mode[i] && i < 5; i++) { m[i] = (wchar_t)mode[i]; b |= mode[i] == 'b'; }
    if (!b) m[i++] = L'b';
    m[i] = 0;
    return _wfopen(w, m);
}
mdr_dir_t *mdr_opendir(const char *p) {
    mdr_dir_t *d = calloc(1, sizeof *d); wchar_t w[1100];
    if (!d) return NULL;
    d->h = INVALID_HANDLE_VALUE;
    if (!strcmp(p, "/")) { d->drives = GetLogicalDrives(); return d; }
    if (!to_w(p, w, 1100)) { free(d); return NULL; }
    size_t l = wcslen(w);
    wcscpy(w + l, l && w[l - 1] == L'\\' ? L"*" : L"\\*");
    d->h = FindFirstFileW(w, &d->f); d->first = 1;
    if (d->h == INVALID_HANDLE_VALUE && GetLastError() != ERROR_FILE_NOT_FOUND) { fail(); free(d); return NULL; }   /* an empty drive has no "." */
    return d;
}
mdr_dirent_t *mdr_readdir(mdr_dir_t *d) {
    while (d->letter < 26 && d->drives) {
        int k = d->letter++;
        if (d->drives >> k & 1) { snprintf(d->e.d_name, sizeof d->e.d_name, "%c:", 'A' + k); d->e.d_type = 4; return &d->e; }
    }
    if (d->h == INVALID_HANDLE_VALUE) return NULL;
    for (;;) {
        if (!d->first && !FindNextFileW(d->h, &d->f)) return NULL;
        d->first = 0;
        if (d->f.dwFileAttributes & (FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_HIDDEN)) continue;   /* as ".name" is left out */
        if (!WideCharToMultiByte(CP_UTF8, 0, d->f.cFileName, -1, d->e.d_name, sizeof d->e.d_name, NULL, NULL)) continue;
        d->e.d_type = d->f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ? 4 : 8;
        return &d->e;
    }
}
int mdr_closedir(mdr_dir_t *d) { if (d->h != INVALID_HANDLE_VALUE) FindClose(d->h); free(d); return 0; }
int mdr_stat(const char *p, struct stat *st) {
    wchar_t w[1100]; WIN32_FILE_ATTRIBUTE_DATA a;
    if (!to_w(p, w, 1100)) return -1;
    if (!GetFileAttributesExW(w, GetFileExInfoStandard, &a)) return fail();
    memset(st, 0, sizeof *st);
    st->st_mode = a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ? S_IFDIR | 0755 : S_IFREG | 0644;
    return 0;
}
int mdr_mkdir(const char *p) {
    wchar_t w[1100]; struct stat st;
    if (!mdr_stat(p, &st)) { errno = EEXIST; return -1; }
    return to_w(p, w, 1100) && CreateDirectoryW(w, NULL) ? 0 : fail();
}
int mdr_unlink(const char *p) { wchar_t w[1100]; return to_w(p, w, 1100) && DeleteFileW(w) ? 0 : fail(); }
int mdr_rename(const char *a, const char *b) {
    wchar_t x[1100], y[1100];
    return to_w(a, x, 1100) && to_w(b, y, 1100) && MoveFileExW(x, y, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) ? 0 : fail();
}
int mdr_access(const char *p, int mode) { wchar_t w[1100]; return to_w(p, w, 1100) ? _waccess(w, mode & 6) : -1; }
int mdr_win_folder(int which, char *out, size_t n) {
    PWSTR w = NULL;
    int ok = SHGetKnownFolderPath(which ? &FOLDERID_LocalAppData : &FOLDERID_Music, 0, NULL, &w) == S_OK && from_w(w, out, n);
    CoTaskMemFree(w);
    return ok;
}
int mdr_win_module(char *out, size_t n) {
    HMODULE m = NULL; wchar_t w[1024];
    return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)(void *)&mdr_win_module, &m)
        && GetModuleFileNameW(m, w, 1024) < 1024 && from_w(w, out, n);
}
