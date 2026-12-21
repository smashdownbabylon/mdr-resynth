/* MDR Resynth: the loop browser's listing (see mdr_browse.h). */
#define _GNU_SOURCE
#include "mdr_browse.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

int br_is_audio(const char *n) {
    const char *e = strrchr(n, '.');
    return e && (!strcasecmp(e, ".wav") || !strcasecmp(e, ".flac"));
}
static int is_dir(const char *p) { struct stat st; return !stat(p, &st) && S_ISDIR(st.st_mode); }

static void clear(br_t *b) {
    for (int i = 0; i < b->n; i++) { free(b->e[i].name); free(b->e[i].path); }
    b->n = 0; b->truncated = 0; b->scroll = 0;
}
static void add(br_t *b, const char *name, const char *path, int dir) {
    if (b->n == b->cap) {
        int c = b->cap ? b->cap * 2 : 64;
        br_entry_t *e = realloc(b->e, sizeof *e * (size_t)c);
        if (!e) return;
        b->e = e; b->cap = c;
    }
    char *nm = strdup(name), *pt = strdup(path);
    if (!nm || !pt) { free(nm); free(pt); return; }
    b->e[b->n++] = (br_entry_t){ nm, pt, dir };
}
static int cmp_entry(const void *x, const void *y) {
    const br_entry_t *a = x, *c = y;
    if (a->dir != c->dir) return a->dir ? -1 : 1;   /* folders first */
    return strcasecmp(a->name, c->name);
}
static void parent(char *d) {
    char *sl = strrchr(d, '/');
    if (!sl || sl == d) snprintf(d, 2, "/"); else *sl = 0;
}
static int skip_at_top(const char *n) { return !strcmp(n, "proc") || !strcmp(n, "sys") || !strcmp(n, "dev") || !strcmp(n, "run") || !strcmp(n, "lost+found"); }

int br_open(br_t *b, const char *dir) {
    clear(b);
    char d[1024]; snprintf(d, sizeof d, "%s", dir && *dir ? dir : "/");
    size_t l = strlen(d); while (l > 1 && d[l - 1] == '/') d[--l] = 0;   /* "a/b/" -> "a/b" */
    int r = 0;
    DIR *dd;
    while (!(dd = opendir(d))) {   /* unreadable or gone: the nearest parent that opens */
        r = -1;
        if (!strcmp(d, "/")) { snprintf(b->dir, sizeof b->dir, "/"); return -1; }
        parent(d);
    }
    snprintf(b->dir, sizeof b->dir, "%s", d);
    int top = !strcmp(d, "/");
    struct dirent *e;
    while ((e = readdir(dd))) {
        if (e->d_name[0] == '.' || (top && skip_at_top(e->d_name))) continue;
        if (b->n >= BR_MAX) { b->truncated = 1; break; }
        char p[2048]; if (snprintf(p, sizeof p, "%s/%s", top ? "" : d, e->d_name) >= (int)sizeof p) continue;
        int isd = e->d_type == DT_DIR;
        if (e->d_type == DT_UNKNOWN || e->d_type == DT_LNK) isd = is_dir(p);
        if (isd) add(b, e->d_name, p, 1);
        else if (br_is_audio(e->d_name)) add(b, e->d_name, p, 0);
    }
    closedir(dd);
    qsort(b->e, (size_t)b->n, sizeof *b->e, cmp_entry);
    return r;
}

int br_max_scroll(const br_t *b, int rows) { int m = (b->n - rows) * BR_ROW_H; return m > 0 ? m : 0; }

void br_open_at(br_t *b, const char *path, int rows) {
    char d[1024]; snprintf(d, sizeof d, "%s", path && *path ? path : "/");
    parent(d);
    br_open(b, d);
    for (int i = 0; path && i < b->n; i++)
        if (!strcmp(b->e[i].path, path)) {
            int s = (i - rows / 2) * BR_ROW_H, m = br_max_scroll(b, rows);
            b->scroll = s < 0 ? 0 : s > m ? m : s;
            break;
        }
}

int br_at_top(const br_t *b) { return !strcmp(b->dir, "/"); }
void br_up(br_t *b) {
    if (br_at_top(b)) return;
    char d[1024]; snprintf(d, sizeof d, "%s", b->dir);
    parent(d);
    char from[1024]; snprintf(from, sizeof from, "%s", b->dir);
    br_open(b, d);
    for (int i = 0; i < b->n; i++) if (!strcmp(b->e[i].path, from)) { b->scroll = i * BR_ROW_H; int m = br_max_scroll(b, 9); if (b->scroll > m) b->scroll = m; break; }   /* the folder we came from in view */
}

void br_free(br_t *b) { clear(b); free(b->e); b->e = NULL; b->cap = 0; }
