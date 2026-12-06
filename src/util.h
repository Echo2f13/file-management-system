/* util.h - small helpers used everywhere: sizes, dates, names, paths. */
#ifndef FM_UTIL_H
#define FM_UTIL_H

#include <glib.h>

#define FM_ERROR (fm_error_quark())
GQuark fm_error_quark(void);

/* "4.9 KB", "1.2 GB". Free with g_free. */
char *fm_format_size(gint64 bytes);

/* "06-12-2026 16:03" in local time, or "" for 0. Free with g_free. */
char *fm_format_time(gint64 unix_seconds);

/* Checks a file/folder name against the Windows rules.
 * Returns TRUE if it is fine, otherwise FALSE and sets *why (free with g_free). */
gboolean fm_validate_name(const char *name, char **why);

/* "folder\name" if free, otherwise "folder\name (2).ext", "(3)"... Free with g_free. */
char *fm_unique_path(const char *folder, const char *name);

/* Cleans up a path: absolute, no "..", no trailing slash (except "C:\"). */
char *fm_normalize(const char *path);

/* TRUE if `path` is `parent` itself or somewhere inside it (case-insensitive like Windows). */
gboolean fm_path_is_inside(const char *path, const char *parent);

/* TRUE if two paths name the same place (case-insensitive). */
gboolean fm_same_path(const char *a, const char *b);

/* ".txt" style lower-case extension of a name, or "" (never NULL). Free with g_free. */
char *fm_extension(const char *name);

/* TRUE for "C:\" and other drive roots. */
gboolean fm_is_root(const char *path);

#endif
