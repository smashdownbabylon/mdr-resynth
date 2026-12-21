/* MDR Resynth presets: see mdr_preset.h. Written for this project. */
#define _GNU_SOURCE
#include "mdr_preset.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static int is_file(const char *p) { struct stat st; return !stat(p, &st) && S_ISREG(st.st_mode); }
static int ends_mdr(const char *n) { size_t l = strlen(n); return l > 4 && !strcasecmp(n + l - 4, ".mdr"); }
static int cmp_entry(const void *a, const void *b) { return strcasecmp(((const pr_entry_t *)a)->name, ((const pr_entry_t *)b)->name); }

static void scan_dir(pr_list_t *l, const char *dir, int factory) {
    if (!dir || !*dir) return;
    DIR *d = opendir(dir); if (!d) return;
    int from = l->n;
    struct dirent *e;
    while ((e = readdir(d)) && l->n < PR_MAX) {
        if (e->d_name[0] == '.' || !ends_mdr(e->d_name)) continue;
        size_t nl = strlen(e->d_name) - 4;
        if (nl == 0 || nl > PR_NAME_MAX) continue;
        pr_entry_t *p = &l->e[l->n];
        if (snprintf(p->path, sizeof p->path, "%s/%s", dir, e->d_name) >= (int)sizeof p->path || !is_file(p->path)) continue;
        memcpy(p->name, e->d_name, nl); p->name[nl] = 0;
        p->factory = factory;
        l->n++;
    }
    closedir(d);
    qsort(l->e + from, (size_t)(l->n - from), sizeof *l->e, cmp_entry);
}
void pr_scan(pr_list_t *l, const char *factory_dir, const char *user_dir) {
    l->n = 0;
    scan_dir(l, factory_dir, 1);
    scan_dir(l, user_dir, 0);
}
int pr_find(const pr_list_t *l, const char *name) {
    int f = -1;
    for (int i = 0; i < l->n; i++) if (!strcasecmp(l->e[i].name, name)) { if (!l->e[i].factory) return i; if (f < 0) f = i; }
    return f;
}

void pr_clean_name(const char *in, char *out) {
    int n = 0;
    for (const char *s = in; *s && n < PR_NAME_MAX; s++) {
        char c = *s;
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        int ok = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.';
        if (c == ' ' || c == '_') { if (n && out[n - 1] != ' ') out[n++] = ' '; continue; }
        if (ok) out[n++] = c;
    }
    while (n && out[n - 1] == ' ') n--;
    out[n] = 0;
    while (out[0] == '.') memmove(out, out + 1, strlen(out));   /* no hidden files */
}
void pr_user_path(const char *user_dir, const char *name, char *out, int n) { snprintf(out, (size_t)n, "%s/%s.mdr", user_dir, name); }

static int user_has(const char *user_dir, const char *name) {
    DIR *d = opendir(user_dir); if (!d) return 0;
    struct dirent *e; int found = 0; size_t nl = strlen(name);
    while ((e = readdir(d)) && !found)
        if (ends_mdr(e->d_name) && strlen(e->d_name) == nl + 4 && !strncasecmp(e->d_name, name, nl)) found = 1;
    closedir(d);
    return found;
}
void pr_unique_name(const char *user_dir, const char *name, char *out) {
    char base[PR_NAME_MAX + 1]; pr_clean_name(name, base);
    if (!*base) snprintf(base, sizeof base, "PRESET");
    if (!user_has(user_dir, base)) { snprintf(out, PR_NAME_MAX + 1, "%s", base); return; }
    for (int k = 2; k < 1000; k++) {
        char suf[8]; int sl = snprintf(suf, sizeof suf, " %d", k);
        char cand[PR_NAME_MAX + 1]; int bl = (int)strlen(base);
        if (bl + sl > PR_NAME_MAX) bl = PR_NAME_MAX - sl;
        while (bl > 0 && base[bl - 1] == ' ') bl--;
        snprintf(cand, sizeof cand, "%.*s%s", bl, base, suf);
        if (!user_has(user_dir, cand)) { snprintf(out, PR_NAME_MAX + 1, "%s", cand); return; }
    }
    snprintf(out, PR_NAME_MAX + 1, "%s", base);
}
void pr_default_name(const char *loop_path, char *out) {
    const char *b = loop_path ? strrchr(loop_path, '/') : NULL;
    b = b ? b + 1 : loop_path ? loop_path : "";
    char t[256]; snprintf(t, sizeof t, "%s", b);
    char *dot = strrchr(t, '.'); if (dot) *dot = 0;
    pr_clean_name(t, out);
    if (!*out) snprintf(out, PR_NAME_MAX + 1, "PRESET");
}

static int mkdirs(const char *dir) {
    char p[1024]; snprintf(p, sizeof p, "%s", dir);
    for (char *s = p + 1; *s; s++) if (*s == '/') { *s = 0; if (mkdir(p, 0755) && errno != EEXIST) return -1; *s = '/'; }
    return mkdir(p, 0755) && errno != EEXIST ? -1 : 0;
}
int pr_write(const char *path, const char *text) {
    char dir[1024]; snprintf(dir, sizeof dir, "%s", path);
    char *sl = strrchr(dir, '/'); if (!sl) return -1;
    *sl = 0;
    if (*dir && mkdirs(dir)) return -1;
    char tmp[1100]; snprintf(tmp, sizeof tmp, "%s/.mdr-save-%d.tmp", dir, (int)getpid());
    FILE *f = fopen(tmp, "w"); if (!f) return -1;
    size_t len = strlen(text);
    int ok = fwrite(text, 1, len, f) == len;
    ok = !fflush(f) && ok;
    ok = !fsync(fileno(f)) && ok;
    ok = !fclose(f) && ok;
    if (!ok || rename(tmp, path)) { unlink(tmp); return -1; }
    return 0;
}
int pr_read(const char *path, char *buf, int n) {
    FILE *f = fopen(path, "r"); if (!f) return -1;
    int len = (int)fread(buf, 1, (size_t)(n - 1), f);
    int more = fgetc(f) != EOF;
    fclose(f);
    if (len < 0 || more) return -1;
    buf[len] = 0;
    if (strncmp(buf, "MDR 1\n", 6) && strncmp(buf, "MDR 2\n", 6)) return -1;
    return len;
}
int pr_delete(const char *path) { return unlink(path); }
int pr_rename(const char *user_dir, const char *old_path, const char *new_name) {
    char nm[PR_NAME_MAX + 1]; pr_clean_name(new_name, nm);
    if (!*nm) return -1;
    char np[1100]; pr_user_path(user_dir, nm, np, sizeof np);
    if (!strcmp(np, old_path)) return 0;
    const char *ob = strrchr(old_path, '/'); ob = ob ? ob + 1 : old_path;
    int case_only = !strncasecmp(ob, nm, strlen(nm)) && strlen(ob) == strlen(nm) + 4;
    if (!case_only && user_has(user_dir, nm)) return -1;
    return rename(old_path, np) ? -1 : 0;
}

void pr_state_loop(const char *text, char *out, int n) {
    out[0] = 0;
    for (const char *l = text; l && *l;) {
        const char *e = strchr(l, '\n'); size_t len = e ? (size_t)(e - l) : strlen(l);
        if (len > 9 && !strncmp(l, "src_path=", 9)) { size_t k = len - 9; if (k >= (size_t)n) k = (size_t)n - 1; memcpy(out, l + 9, k); out[k] = 0; }
        l = e ? e + 1 : NULL;
    }
}
void pr_state_set_loop(const char *text, const char *path, char *out, int n) {
    int o = 0, done = 0; out[0] = 0;
    for (const char *l = text; l && *l && o < n;) {
        const char *e = strchr(l, '\n'); int len = e ? (int)(e - l) : (int)strlen(l);
        if (len >= 9 && !strncmp(l, "src_path=", 9)) { o += snprintf(out + o, (size_t)(n - o), "src_path=%s\n", path); done = 1; }
        else o += snprintf(out + o, (size_t)(n - o), "%.*s\n", len, l);
        l = e ? e + 1 : NULL;
    }
    if (!done && o < n) snprintf(out + o, (size_t)(n - o), "src_path=%s\n", path);
}

static int find_named(const char *dir, const char *name, int depth, char *out, int n) {
    DIR *d = opendir(dir); if (!d) return 0;
    struct dirent *e; int found = 0;
    char sub[64][256]; int ns = 0;   /* files first, then the subfolders */
    while ((e = readdir(d)) && !found) {
        if (e->d_name[0] == '.') continue;
        char p[1024]; if (snprintf(p, sizeof p, "%s/%s", dir, e->d_name) >= (int)sizeof p) continue;
        struct stat st; if (stat(p, &st)) continue;
        if (S_ISREG(st.st_mode) && !strcasecmp(e->d_name, name)) { snprintf(out, (size_t)n, "%s", p); found = 1; }
        else if (S_ISDIR(st.st_mode) && depth < 3 && ns < 64) snprintf(sub[ns++], sizeof sub[0], "%s", e->d_name);
    }
    closedir(d);
    for (int i = 0; i < ns && !found; i++) {
        char p[1024]; snprintf(p, sizeof p, "%s/%s", dir, sub[i]);
        found = find_named(p, name, depth + 1, out, n);
    }
    return found;
}
int pr_resolve_loop(const char *stored, const char *plug_dir, char dirs[][512], int ndirs, char *out, int n) {
    out[0] = 0;
    if (!stored || !*stored) return 0;
    char p[1100];
    if (stored[0] == '/') snprintf(p, sizeof p, "%s", stored); else snprintf(p, sizeof p, "%s/%s", plug_dir, stored);
    if (is_file(p)) { snprintf(out, (size_t)n, "%s", p); return 1; }
    const char *b = strrchr(stored, '/'); b = b ? b + 1 : stored;
    for (int i = 0; i < ndirs; i++) if (find_named(dirs[i], b, 0, out, n)) return 1;
    out[0] = 0;
    return 0;
}
void pr_store_loop(const char *path, const char *plug_dir, char *out, int n) {
    size_t pl = strlen(plug_dir);
    if (pl && !strncmp(path, plug_dir, pl) && path[pl] == '/') snprintf(out, (size_t)n, "%s", path + pl + 1);
    else snprintf(out, (size_t)n, "%s", path);
}
