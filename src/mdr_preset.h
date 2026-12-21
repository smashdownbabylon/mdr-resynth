/* MDR Resynth presets (written for this project). Pure file-system code, no drawing and no device access, so it runs
 * and is tested anywhere (tests/test_overlay.c).
 *
 * A preset is a text file "<NAME>.mdr" holding exactly what MDR hands MPC when a project is saved ("MDR 2", then
 * key=value lines and src_path=): loading a preset goes through the same code as reopening a project. The file name is
 * the preset's name. Names are typed on the screen's keyboard: A-Z, 0-9, space, '-' and '.', up to PR_NAME_MAX.
 * Factory presets live in the plugin folder's Presets/ (read only); user presets in the user folder (default
 * /nvme/MPC Documents/MDR Resynth/Presets, or presets=<folder> in mdr_paths.conf), so reinstalling MDR keeps them.
 * A loop inside the plugin folder is stored relative to it ("Loops/..."), so factory presets work wherever MDR is. */
#pragma once

#define PR_NAME_MAX 24
#define PR_MAX 500           /* presets listed (factory + user) */
#define PR_TEXT_MAX 8192     /* a preset file's size limit */

typedef struct { char name[PR_NAME_MAX + 1]; char path[1024]; int factory; } pr_entry_t;
typedef struct { pr_entry_t e[PR_MAX]; int n; } pr_list_t;

/* factory presets (sorted by name), then user presets (sorted by name, case ignored) */
void pr_scan(pr_list_t *l, const char *factory_dir, const char *user_dir);
/* the list position of a user preset by name, or a factory one if no user one has it; -1 none */
int pr_find(const pr_list_t *l, const char *name);
/* a typed name made safe: upper case, only the allowed characters, single spaces, trimmed; "" if nothing is left */
void pr_clean_name(const char *in, char *out);
/* name, or "name 2", "name 3" ... : the first that no user preset has (case ignored) */
void pr_unique_name(const char *user_dir, const char *name, char *out);
/* the default name for a new preset: the loop's name (without its extension), cleaned, else "PRESET" */
void pr_default_name(const char *loop_path, char *out);
void pr_user_path(const char *user_dir, const char *name, char *out, int n);

/* write text as a preset file (folders made as needed; written to a temporary file and renamed, so a cut-off write
 * never leaves half a preset); 0 on success */
int pr_write(const char *path, const char *text);
/* read a preset file into buf (at most n-1 bytes, NUL ended); its length, -1 on failure or if it is not an MDR state */
int pr_read(const char *path, char *buf, int n);
int pr_delete(const char *path);
/* rename a user preset; 0 on success, -1 if the new name is taken or the rename fails */
int pr_rename(const char *user_dir, const char *old_path, const char *new_name);

/* the src_path= value of a state text into out ("" none) */
void pr_state_loop(const char *text, char *out, int n);
/* a copy of the state text with its src_path= replaced by path */
void pr_state_set_loop(const char *text, const char *path, char *out, int n);
/* where a stored loop is now: a relative path is taken from plug_dir; if the file is not there, a file of the same name
 * (case ignored) in the loop folders (searched 3 folders deep). 1 found (out = its path), 0 missing (out = "") */
int pr_resolve_loop(const char *stored, const char *plug_dir, char dirs[][512], int ndirs, char *out, int n);
/* the path to store: relative to plug_dir when the loop is inside it, else as is */
void pr_store_loop(const char *path, const char *plug_dir, char *out, int n);
