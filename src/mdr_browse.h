/* MDR Resynth: the loop browser's listing (written for this project). Pure file-system reading, no drawing and no device
 * access, so it runs and is tested anywhere (tests/test_overlay.c). The overlay owns one browser; mdr_ui.c draws it.
 *
 * The browser shows the real folder tree: a folder's subfolders, then its .wav / .flac files, each group sorted by name
 * (case ignored). UP goes to the real parent, up to "/". Hidden entries (".name") are left out, and at "/" so are the
 * system's virtual folders (proc, sys, dev, run), which never hold audio. */
#pragma once

#define BR_MAX 4000        /* entries listed per folder (the rest are not shown) */
#define BR_ROW_H 56        /* page pixels per list row (mdr_ui.c draws, the overlay scrolls with it) */

typedef struct { char *name, *path; int dir; } br_entry_t;
typedef struct {
    char dir[1024];        /* the folder listed (a real path; "/" at the top) */
    br_entry_t *e; int n, cap;
    int truncated;         /* the folder had more than BR_MAX entries */
    int scroll;            /* list scroll, page pixels */
} br_t;

/* list a folder; 0 on success (a folder that cannot be read: its nearest readable parent is listed, -1) */
int br_open(br_t *b, const char *dir);
/* the folder that holds `path`, listed, scrolled so the file is in view (rows_visible rows) */
void br_open_at(br_t *b, const char *path, int rows_visible);
/* up one folder (nothing at "/") */
void br_up(br_t *b);
int br_at_top(const br_t *b);
void br_free(br_t *b);
/* is this an audio file the plugin loads */
int br_is_audio(const char *name);
/* the scroll range for rows_visible rows */
int br_max_scroll(const br_t *b, int rows_visible);
