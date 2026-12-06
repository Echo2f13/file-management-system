/* recyclebin.h - the app's own recycle bin.
 *
 * Deleted items are moved into  %LOCALAPPDATA%\FileManagerC\RecycleBin\<id>
 * and listed in index.ini there, so they survive closing the app and can be
 * put back where they came from. */
#ifndef FM_RECYCLEBIN_H
#define FM_RECYCLEBIN_H

#include <glib.h>

typedef struct {
    char *id;
    char *name;          /* original name, e.g. "notes.txt" */
    char *original_path; /* where it was deleted from */
    gint64 deleted_at;   /* unix seconds */
    gint64 size;
    gboolean is_dir;
} FmBinEntry;

typedef struct {
    char *location;
    GHashTable *entries; /* id -> FmBinEntry* (hash map: O(1) lookup by id) */
    GMutex lock;         /* deletes run on a worker thread */
} FmRecycleBin;

char *fm_bin_default_location(void);

/* location NULL = the default location. */
FmRecycleBin *fm_bin_open(const char *location, GError **error);
void fm_bin_free(FmRecycleBin *bin);

/* Moves `path` into the bin. Returns the new entry's id (free with g_free). */
char *fm_bin_delete(FmRecycleBin *bin, const char *path, GError **error);

/* Puts an item back. If its old place is taken, "name (2)" is used.
 * Returns the restored path (free with g_free). */
char *fm_bin_restore(FmRecycleBin *bin, const char *id, GError **error);

gboolean fm_bin_purge(FmRecycleBin *bin, const char *id, GError **error);
gboolean fm_bin_empty(FmRecycleBin *bin, GError **error);

/* Copies of the entries, newest first. Free with g_ptr_array_unref. */
GPtrArray *fm_bin_list(FmRecycleBin *bin);
gboolean fm_bin_contains(FmRecycleBin *bin, const char *id);
guint fm_bin_count(FmRecycleBin *bin);
gint64 fm_bin_total_size(FmRecycleBin *bin);

FmBinEntry *fm_bin_entry_copy(const FmBinEntry *e);
void fm_bin_entry_free(FmBinEntry *e);

#endif
