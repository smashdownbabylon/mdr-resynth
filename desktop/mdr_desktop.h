/* MDR Resynth on a computer (the VST3 in desktop/): where the user's files live.
 *   <Music>/MDR Resynth/Loops, .../Presets, .../mdr_paths.conf (optional, as on the MPC). <Music> is ~/Music, or the user's
 *   Music folder on Windows. MDR_HOME (tests) replaces <Music>/MDR Resynth, the log and the settings. */
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifndef _WIN32
#include <pwd.h>
static inline const char *mdr_desktop_home(void) {
    const char *h = getenv("HOME");
    if (h && *h) return h;
    struct passwd *pw = getpwuid(getuid());
    return pw && pw->pw_dir ? pw->pw_dir : "/tmp";
}
#endif
static inline void mdr_desktop_music(char *out, size_t n) {
#ifdef _WIN32
    if (!mdr_win_folder(0, out, n)) snprintf(out, n, "/C:/Users/Public/Music");
#else
    snprintf(out, n, "%s/Music", mdr_desktop_home());
#endif
}
static inline void mdr_desktop_folder(const char *name, char *out, size_t n) {
    const char *t = getenv("MDR_HOME"); char m[512];
    if (t && *t) {
#ifdef _WIN32
        mdr_win_path(t, m, sizeof m);
#else
        snprintf(m, sizeof m, "%s", t);
#endif
        snprintf(out, n, "%s/%s", m, name);
    } else { mdr_desktop_music(m, sizeof m); snprintf(out, n, "%s/MDR Resynth/%s", m, name); }
}
static inline void mdr_desktop_log(char *out, size_t n) {
    const char *t = getenv("MDR_HOME");
    if (t && *t) { mdr_desktop_folder("mdr.log", out, n); return; }
#if defined(_WIN32)
    char m[512]; if (!mdr_win_folder(1, m, sizeof m)) snprintf(m, sizeof m, "/C:/Windows/Temp");
    snprintf(out, n, "%s/MDR Resynth.log", m);
#elif defined(__APPLE__)
    snprintf(out, n, "%s/Library/Logs/MDR Resynth.log", mdr_desktop_home());
#else
    snprintf(out, n, "%s/.cache/mdr-resynth.log", mdr_desktop_home());
#endif
}
/* make the MDR folder and its Loops folder, so there is a place to drop loops (when the window first opens) */
static inline void mdr_desktop_make_folders(void) {
    char p[600];
    if (!getenv("MDR_HOME")) { mdr_desktop_music(p, sizeof p); mkdir(p, 0755); }
    mdr_desktop_folder("", p, sizeof p); p[strlen(p) - 1] = 0; mkdir(p, 0755);
    mdr_desktop_folder("Loops", p, sizeof p); mkdir(p, 0755);
}
