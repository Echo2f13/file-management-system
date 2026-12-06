/* recyclebin.c - the app's own recycle bin (see recyclebin.h). */
#include "recyclebin.h"

#include <glib/gstdio.h>

#include "fsops.h"
#include "util.h"

#define INDEX_NAME "index.ini"

char *fm_bin_default_location(void)
{
    /* g_get_user_data_dir() is %LOCALAPPDATA% on Windows */
    return g_build_filename(g_get_user_data_dir(), "FileManagerC", "RecycleBin", NULL);
}

FmBinEntry *fm_bin_entry_copy(const FmBinEntry *e)
{
    FmBinEntry *c = g_new0(FmBinEntry, 1);
    *c = *e;
    c->id = g_strdup(e->id);
    c->name = g_strdup(e->name);
    c->original_path = g_strdup(e->original_path);
    return c;
}

void fm_bin_entry_free(FmBinEntry *e)
{
    if (e == NULL)
        return;
    g_free(e->id);
    g_free(e->name);
    g_free(e->original_path);
    g_free(e);
}

static char *stored_path(FmRecycleBin *bin, const char *id)
{
    return g_build_filename(bin->location, id, NULL);
}

/* Writes index.ini. Called with the lock held. Writes to a temp file first
 * so a crash halfway never leaves a broken index. */
static gboolean save_index(FmRecycleBin *bin, GError **error)
{
    GKeyFile *kf = g_key_file_new();
    GHashTableIter it;
    gpointer value;
    char *path = g_build_filename(bin->location, INDEX_NAME, NULL);
    gboolean ok;

    g_hash_table_iter_init(&it, bin->entries);
    while (g_hash_table_iter_next(&it, NULL, &value)) {
        FmBinEntry *e = value;
        g_key_file_set_string(kf, e->id, "name", e->name);
        g_key_file_set_string(kf, e->id, "original_path", e->original_path);
        g_key_file_set_int64(kf, e->id, "deleted_at", e->deleted_at);
        g_key_file_set_int64(kf, e->id, "size", e->size);
        g_key_file_set_boolean(kf, e->id, "is_dir", e->is_dir);
    }
    ok = g_key_file_save_to_file(kf, path, error); /* g_file_set_contents: temp file + rename */
    g_key_file_free(kf);
    g_free(path);
    return ok;
}

static void load_index(FmRecycleBin *bin)
{
    GKeyFile *kf = g_key_file_new();
    char *path = g_build_filename(bin->location, INDEX_NAME, NULL);
    char **groups;

    if (g_key_file_load_from_file(kf, path, G_KEY_FILE_NONE, NULL)) {
        groups = g_key_file_get_groups(kf, NULL);
        for (char **g = groups; *g; g++) {
            FmBinEntry *e = g_new0(FmBinEntry, 1);
            char *item = stored_path(bin, *g);
            e->id = g_strdup(*g);
            e->name = g_key_file_get_string(kf, *g, "name", NULL);
            e->original_path = g_key_file_get_string(kf, *g, "original_path", NULL);
            e->deleted_at = g_key_file_get_int64(kf, *g, "deleted_at", NULL);
            e->size = g_key_file_get_int64(kf, *g, "size", NULL);
            e->is_dir = g_key_file_get_boolean(kf, *g, "is_dir", NULL);
            /* skip broken rows and items someone removed from the folder by hand */
            if (e->name && e->original_path && g_file_test(item, G_FILE_TEST_EXISTS))
                g_hash_table_insert(bin->entries, e->id, e);
            else
                fm_bin_entry_free(e);
            g_free(item);
        }
        g_strfreev(groups);
    }
    g_key_file_free(kf);
    g_free(path);
}

FmRecycleBin *fm_bin_open(const char *location, GError **error)
{
    FmRecycleBin *bin;
    char *where = location ? g_strdup(location) : fm_bin_default_location();

    if (g_mkdir_with_parents(where, 0700) != 0) {
        g_set_error(error, FM_ERROR, 0, "Could not create the Recycle Bin folder '%s'.", where);
        g_free(where);
        return NULL;
    }
    bin = g_new0(FmRecycleBin, 1);
    bin->location = where;
    bin->entries = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, (GDestroyNotify)fm_bin_entry_free);
    g_mutex_init(&bin->lock);
    load_index(bin);
    return bin;
}

void fm_bin_free(FmRecycleBin *bin)
{
    if (bin == NULL)
        return;
    g_hash_table_destroy(bin->entries);
    g_mutex_clear(&bin->lock);
    g_free(bin->location);
    g_free(bin);
}

static char *new_id(void)
{
    return g_strdup_printf("%" G_GINT64_MODIFIER "x%08x", g_get_real_time(), g_random_int());
}

char *fm_bin_delete(FmRecycleBin *bin, const char *path, GError **error)
{
    FmBinEntry *e;
    char *id, *target, *base;
    gint64 size;
    gboolean is_dir;

    if (!g_file_test(path, G_FILE_TEST_EXISTS)) {
        base = g_path_get_basename(path);
        g_set_error(error, FM_ERROR, 0, "'%s' no longer exists.", base);
        g_free(base);
        return NULL;
    }
    is_dir = g_file_test(path, G_FILE_TEST_IS_DIR);
    size = fm_path_size(path);
    id = new_id();
    target = stored_path(bin, id);
    if (!fm_move_path(path, target, error)) {
        g_free(id);
        g_free(target);
        return NULL;
    }
    e = g_new0(FmBinEntry, 1);
    e->id = id;
    e->name = g_path_get_basename(path);
    e->original_path = fm_normalize(path);
    e->deleted_at = g_get_real_time() / G_USEC_PER_SEC;
    e->size = size;
    e->is_dir = is_dir;

    g_mutex_lock(&bin->lock);
    g_hash_table_insert(bin->entries, e->id, e);
    save_index(bin, NULL);
    g_mutex_unlock(&bin->lock);
    g_free(target);
    return g_strdup(id);
}

char *fm_bin_restore(FmRecycleBin *bin, const char *id, GError **error)
{
    FmBinEntry *e;
    char *from, *folder, *dest = NULL;

    g_mutex_lock(&bin->lock);
    e = g_hash_table_lookup(bin->entries, id);
    if (e == NULL) {
        g_mutex_unlock(&bin->lock);
        g_set_error(error, FM_ERROR, 0, "That item is no longer in the Recycle Bin.");
        return NULL;
    }
    from = stored_path(bin, id);
    folder = g_path_get_dirname(e->original_path);
    if (g_mkdir_with_parents(folder, 0755) != 0) {
        g_set_error(error, FM_ERROR, 0, "Could not re-create the folder '%s'.", folder);
    } else {
        /* never overwrite something that took its place in the meantime */
        dest = fm_unique_path(folder, e->name);
        if (fm_move_path(from, dest, error)) {
            g_hash_table_remove(bin->entries, id);
            save_index(bin, NULL);
        } else {
            g_clear_pointer(&dest, g_free);
        }
    }
    g_mutex_unlock(&bin->lock);
    g_free(from);
    g_free(folder);
    return dest;
}

gboolean fm_bin_purge(FmRecycleBin *bin, const char *id, GError **error)
{
    char *item;
    gboolean ok;

    g_mutex_lock(&bin->lock);
    if (!g_hash_table_contains(bin->entries, id)) {
        g_mutex_unlock(&bin->lock);
        return TRUE; /* already gone */
    }
    item = stored_path(bin, id);
    ok = !g_file_test(item, G_FILE_TEST_EXISTS) || fm_remove_tree(item, error);
    if (ok) {
        g_hash_table_remove(bin->entries, id);
        save_index(bin, NULL);
    }
    g_mutex_unlock(&bin->lock);
    g_free(item);
    return ok;
}

gboolean fm_bin_empty(FmRecycleBin *bin, GError **error)
{
    GPtrArray *ids = g_ptr_array_new_with_free_func(g_free);
    GHashTableIter it;
    gpointer key;
    gboolean ok = TRUE;

    g_mutex_lock(&bin->lock);
    g_hash_table_iter_init(&it, bin->entries);
    while (g_hash_table_iter_next(&it, &key, NULL))
        g_ptr_array_add(ids, g_strdup(key));
    g_mutex_unlock(&bin->lock);

    for (guint i = 0; i < ids->len && ok; i++)
        ok = fm_bin_purge(bin, g_ptr_array_index(ids, i), error);
    g_ptr_array_unref(ids);
    return ok;
}

static int newest_first(gconstpointer a, gconstpointer b)
{
    const FmBinEntry *x = *(FmBinEntry *const *)a, *y = *(FmBinEntry *const *)b;
    return x->deleted_at < y->deleted_at ? 1 : x->deleted_at > y->deleted_at ? -1 : 0;
}

GPtrArray *fm_bin_list(FmRecycleBin *bin)
{
    GPtrArray *list = g_ptr_array_new_with_free_func((GDestroyNotify)fm_bin_entry_free);
    GHashTableIter it;
    gpointer value;

    g_mutex_lock(&bin->lock);
    g_hash_table_iter_init(&it, bin->entries);
    while (g_hash_table_iter_next(&it, NULL, &value))
        g_ptr_array_add(list, fm_bin_entry_copy(value));
    g_mutex_unlock(&bin->lock);
    g_ptr_array_sort(list, newest_first);
    return list;
}

gboolean fm_bin_contains(FmRecycleBin *bin, const char *id)
{
    gboolean found;
    g_mutex_lock(&bin->lock);
    found = g_hash_table_contains(bin->entries, id);
    g_mutex_unlock(&bin->lock);
    return found;
}

guint fm_bin_count(FmRecycleBin *bin)
{
    guint n;
    g_mutex_lock(&bin->lock);
    n = g_hash_table_size(bin->entries);
    g_mutex_unlock(&bin->lock);
    return n;
}

gint64 fm_bin_total_size(FmRecycleBin *bin)
{
    GHashTableIter it;
    gpointer value;
    gint64 total = 0;

    g_mutex_lock(&bin->lock);
    g_hash_table_iter_init(&it, bin->entries);
    while (g_hash_table_iter_next(&it, NULL, &value))
        total += ((FmBinEntry *)value)->size;
    g_mutex_unlock(&bin->lock);
    return total;
}
