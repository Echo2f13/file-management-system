/* fsops.h - everything that touches real files: listing, creating, renaming,
 * copying, moving, deleting, reading/writing text, attributes and undo.
 *
 * Functions report problems as GError with a message meant for the user
 * ("'a.txt' already exists in this folder."), never a raw errno. */
#ifndef FM_FSOPS_H
#define FM_FSOPS_H

#include <gio/gio.h>
#include <glib.h>

#include "ds.h"
#include "recyclebin.h"

/* What the file list shows about one file or folder. */
typedef struct {
    char *name;
    char *path;
    char *type_name; /* "Folder", "TXT File", ... */
    char *ext;       /* ".txt" or "" */
    gboolean is_dir;
    gboolean hidden;
    gboolean readonly;
    gint64 size;
    gint64 modified; /* unix seconds */
    gint64 created;
    gint64 accessed;
} FmFileInfo;

FmFileInfo *fm_file_info_new(const char *path, GError **error);
FmFileInfo *fm_file_info_copy(const FmFileInfo *info);
void fm_file_info_free(FmFileInfo *info);
gboolean fm_file_info_equal(const FmFileInfo *a, const FmFileInfo *b);

/* Contents of a folder (FmFileInfo*, freed by the array). */
GPtrArray *fm_list_dir(const char *path, gboolean show_hidden, GError **error);

/* Holds the recycle bin and the undo history. */
typedef struct {
    FmRecycleBin *bin;
    FmRing *undo; /* FmAction*, the last 50 */
} FmOps;

FmOps *fm_ops_new(FmRecycleBin *bin);
void fm_ops_free(FmOps *ops);

/* Single items. Each returns the new path (g_free) or NULL with error set. */
char *fm_create_file(FmOps *ops, const char *folder, const char *name, const char *content, GError **error);
char *fm_create_folder(FmOps *ops, const char *folder, const char *name, GError **error);
char *fm_rename(FmOps *ops, const char *path, const char *new_name, GError **error);

/* Many items. Return the new paths (char*, freed by the array); every
 * problem is added to `errors` as a message and the rest carry on. */
GPtrArray *fm_copy(FmOps *ops, char **sources, const char *dest_folder, GPtrArray *errors);
GPtrArray *fm_move(FmOps *ops, char **sources, const char *dest_folder, GPtrArray *errors);
int fm_delete(FmOps *ops, char **paths, GPtrArray *errors); /* to the recycle bin; returns how many */
void fm_delete_permanently(char **paths, GPtrArray *errors);

/* Text editing. Refuses binary files and files over 5 MB. */
char *fm_read_text(const char *path, GError **error);
gboolean fm_write_text(const char *path, const char *text, GError **error);

gboolean fm_set_attributes(const char *path, gboolean readonly, gboolean hidden, GError **error);

/* Undo */
/* Remembers files made by something else (Compress / Extract), so Undo sends them to the bin. */
void fm_ops_record_created(FmOps *ops, GPtrArray *paths, const char *description);
gboolean fm_can_undo(FmOps *ops);
const char *fm_undo_description(FmOps *ops); /* NULL if nothing to undo */
char *fm_undo(FmOps *ops, GError **error);   /* returns the description of what was undone */

/* Low-level helpers (also used by the recycle bin). */
gboolean fm_copy_tree(const char *src, const char *dst, GError **error);
gboolean fm_remove_tree(const char *path, GError **error);
gboolean fm_move_path(const char *src, const char *dst, GError **error);
gint64 fm_path_size(const char *path);

/* Safe readers for GFileInfo: locked system files (pagefile.sys...) come back
 * without most attributes, and asking for a missing one is a GLib error. */
static inline GFileType fm_info_type(GFileInfo *gi)
{
    return g_file_info_has_attribute(gi, G_FILE_ATTRIBUTE_STANDARD_TYPE) ? g_file_info_get_file_type(gi)
                                                                         : G_FILE_TYPE_UNKNOWN;
}

static inline gint64 fm_info_size(GFileInfo *gi)
{
    return g_file_info_has_attribute(gi, G_FILE_ATTRIBUTE_STANDARD_SIZE) ? g_file_info_get_size(gi) : 0;
}

static inline gboolean fm_info_hidden(GFileInfo *gi)
{
    return g_file_info_has_attribute(gi, G_FILE_ATTRIBUTE_STANDARD_IS_HIDDEN) && g_file_info_get_is_hidden(gi);
}

static inline gint64 fm_info_mtime(GFileInfo *gi)
{
    return g_file_info_has_attribute(gi, G_FILE_ATTRIBUTE_TIME_MODIFIED)
               ? (gint64)g_file_info_get_attribute_uint64(gi, G_FILE_ATTRIBUTE_TIME_MODIFIED)
               : 0;
}

#endif
