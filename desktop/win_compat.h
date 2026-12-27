/* Windows only, force-included in every source: the POSIX file calls MDR uses, taking UTF-8 paths. Inside MDR a Windows path
 * is written "/C:/Music/loop.wav": "/" is then the list of drives, and every path is absolute and splits at "/" as on the
 * other systems. "C:\Music\loop.wav" is understood too. No windows.h here (its macros would leak into the sources). */
#pragma once
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

typedef struct { int d_type; char d_name[1024]; } mdr_dirent_t;
typedef struct mdr_dir mdr_dir_t;
FILE *mdr_fopen(const char *path, const char *mode);   /* always binary: preset files are the same on every system */
mdr_dir_t *mdr_opendir(const char *path);
mdr_dirent_t *mdr_readdir(mdr_dir_t *d);
int mdr_closedir(mdr_dir_t *d);
int mdr_stat(const char *path, struct stat *st);
int mdr_mkdir(const char *path);
int mdr_unlink(const char *path);
int mdr_rename(const char *from, const char *to);      /* replaces, as on POSIX */
int mdr_access(const char *path, int mode);
void mdr_win_path(const char *in, char *out, size_t n); /* any form -> "/C:/..." */
int mdr_win_folder(int which, char *out, size_t n);     /* 0 the user's Music folder, 1 local app data */
int mdr_win_module(char *out, size_t n);                /* this DLL's own path */

#define dirent mdr_dirent_s
struct mdr_dirent_s { int d_type; char d_name[1024]; };
#define DIR mdr_dir_t
#define opendir(p) mdr_opendir(p)
#define readdir(d) ((struct mdr_dirent_s *)mdr_readdir(d))
#define closedir(d) mdr_closedir(d)
#ifndef DT_DIR
#define DT_UNKNOWN 0
#define DT_DIR 4
#define DT_REG 8
#define DT_LNK 10
#endif
#define fopen(p, m) mdr_fopen(p, m)
#define stat(p, s) mdr_stat(p, s)
#define mkdir(p, m) mdr_mkdir(p)
#define unlink(p) mdr_unlink(p)
#define rename(a, b) mdr_rename(a, b)
#define access(p, m) mdr_access(p, m)
#define fsync(f) _commit(f)
#ifndef gmtime_r
#define gmtime_r(t, r) (gmtime_s(r, t) ? NULL : (r))
#endif
