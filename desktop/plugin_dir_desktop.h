/* Replaces the framework's wrapper/plugin_dir.h (which reads /proc, and on Windows uses the ANSI code page) in the VST3
 * wrapper's build: the plugin's folder is the bundle's Contents/Resources, which holds Loops/ and Presets/. Force-included,
 * so the guard keeps the original out. */
#ifndef MPC_PLUGIN_DIR_H
#define MPC_PLUGIN_DIR_H
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <stdio.h>
#include <string.h>
#ifndef _WIN32
#include <dlfcn.h>
#endif
static inline int mpc_plugin_dir(char *buf, size_t n) {
    char p[1024];
    if (n) buf[0] = 0;
#ifdef _WIN32
    if (!mdr_win_module(p, sizeof p)) return 0;
#else
    Dl_info i;
    if (!dladdr((const void *)&mpc_plugin_dir, &i) || !i.dli_fname) return 0;
    snprintf(p, sizeof p, "%s", i.dli_fname);
#endif
    for (int k = 0; k < 2; k++) { char *s = strrchr(p, '/'); if (!s) return 0; *s = 0; }   /* .../Contents/<system>/<file> */
    return snprintf(buf, n, "%s/Resources", p) < (int)n;
}
#endif
