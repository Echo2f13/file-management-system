/* fsops.c - everything that touches real files (see fsops.h). */
#include "fsops.h"

#include <errno.h>
#include <fcntl.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <string.h>
#include <unistd.h>

#include "util.h"

#ifdef G_OS_WIN32
#include <windows.h>
#endif

#ifndef O_BINARY
#define O_BINARY 0 /* only Windows distinguishes text and binary mode */
#endif

#define UNDO_LIMIT 50
#define MAX_TEXT_SIZE (5 * 1024 * 1024)
#define WALK_ATTRS "standard::name,standard::type,standard::size"

/* ===== error messages ========================================================= */

/* "Could not <verb> 'name': <reason>" with the reason from errno. */
static void set_errno_error(GError **error, int errsv, const char *verb, const char *path)
{
    char *base = g_path_get_basename(path);
    const char *reason = errsv == EACCES || errsv == EPERM
                             ? "Access is denied. It may be read-only, open in another program, or protected."
                             : g_strerror(errsv);
    g_set_error(error, FM_ERROR, 0, "Could not %s '%s': %s", verb, base, reason);
    g_free(base);
}

/* Same for a GIO error, which already has a readable message. */
static void wrap_gio_error(GError **error, GError *gio, const char *verb, const char *path)
{
    char *base = g_path_get_basename(path);
    const char *reason = g_error_matches(gio, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED)
                             ? "Access is denied. It may be read-only, open in another program, or protected."
                             : gio->message;
    g_set_error(error, FM_ERROR, 0, "Could not %s '%s': %s", verb, base, reason);
    g_free(base);
    g_error_free(gio);
}

static void add_error(GPtrArray *errors, GError *err)
{
    g_ptr_array_add(errors, g_strdup(err->message));
    g_error_free(err);
}

/* ===== attributes =================================================================== */

static void read_attributes(const char *path, gboolean *hidden, gboolean *readonly)
{
#ifdef G_OS_WIN32
    wchar_t *wpath = g_utf8_to_utf16(path, -1, NULL, NULL, NULL);
    DWORD attrs = wpath ? GetFileAttributesW(wpath) : INVALID_FILE_ATTRIBUTES;
    g_free(wpath);
    if (attrs != INVALID_FILE_ATTRIBUTES) {
        *hidden = (attrs & FILE_ATTRIBUTE_HIDDEN) != 0;
        *readonly = (attrs & FILE_ATTRIBUTE_READONLY) != 0;
        return;
    }
#endif
    {
        char *base = g_path_get_basename(path);
        *hidden = base[0] == '.';
        *readonly = g_access(path, W_OK) != 0;
        g_free(base);
    }
}

gboolean fm_set_attributes(const char *path, gboolean readonly, gboolean hidden, GError **error)
{
#ifdef G_OS_WIN32
    wchar_t *wpath = g_utf8_to_utf16(path, -1, NULL, NULL, NULL);
    DWORD attrs = wpath ? GetFileAttributesW(wpath) : INVALID_FILE_ATTRIBUTES;
    gboolean ok = FALSE;

    if (attrs != INVALID_FILE_ATTRIBUTES) {
        attrs = readonly ? (attrs | FILE_ATTRIBUTE_READONLY) : (attrs & ~FILE_ATTRIBUTE_READONLY);
        attrs = hidden ? (attrs | FILE_ATTRIBUTE_HIDDEN) : (attrs & ~FILE_ATTRIBUTE_HIDDEN);
        ok = SetFileAttributesW(wpath, attrs) != 0;
    }
    g_free(wpath);
    if (!ok)
        set_errno_error(error, EACCES, "change the attributes of", path);
    return ok;
#else
    GStatBuf st;
    (void)hidden; /* only Windows has a hidden attribute */
    if (g_stat(path, &st) != 0 || g_chmod(path, readonly ? (st.st_mode & ~0222) : (st.st_mode | 0200)) != 0) {
        set_errno_error(error, errno, "change the attributes of", path);
        return FALSE;
    }
    return TRUE;
#endif
}

/* Clears read-only so the item can be deleted. */
static void make_writable(const char *path)
{
    gboolean hidden, readonly;
    read_attributes(path, &hidden, &readonly);
    if (readonly)
        fm_set_attributes(path, FALSE, hidden, NULL);
}

/* ===== file info ===================================================================== */

static gint64 unix_time(GDateTime *dt)
{
    gint64 t = dt ? g_date_time_to_unix(dt) : 0;
    if (dt)
        g_date_time_unref(dt);
    return t;
}

static FmFileInfo *info_from_gfileinfo(const char *path, GFileInfo *gi)
{
    FmFileInfo *info = g_new0(FmFileInfo, 1);
    GFileType type = fm_info_type(gi);

    info->path = g_strdup(path);
    info->name = g_path_get_basename(path);
    info->is_dir = type == G_FILE_TYPE_DIRECTORY;
    info->size = info->is_dir ? 0 : fm_info_size(gi);
    info->modified = fm_info_mtime(gi);
    info->created = g_file_info_has_attribute(gi, G_FILE_ATTRIBUTE_TIME_CREATED)
                        ? unix_time(g_file_info_get_creation_date_time(gi))
                        : info->modified;
    info->accessed = g_file_info_has_attribute(gi, G_FILE_ATTRIBUTE_TIME_ACCESS)
                         ? unix_time(g_file_info_get_access_date_time(gi))
                         : 0;
    info->ext = info->is_dir ? g_strdup("") : fm_extension(info->name);
    if (info->is_dir) {
        info->type_name = g_strdup("Folder");
    } else if (*info->ext) {
        char *upper = g_utf8_strup(info->ext + 1, -1);
        info->type_name = g_strdup_printf("%s File", upper);
        g_free(upper);
    } else {
        info->type_name = g_strdup("File");
    }
    read_attributes(path, &info->hidden, &info->readonly);
    return info;
}

#define INFO_ATTRS "standard::type,standard::size,time::modified,time::created,time::access"

FmFileInfo *fm_file_info_new(const char *path, GError **error)
{
    GFile *file = g_file_new_for_path(path);
    GError *gio = NULL;
    GFileInfo *gi = g_file_query_info(file, INFO_ATTRS, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, &gio);
    FmFileInfo *info = NULL;

    if (gi) {
        info = info_from_gfileinfo(path, gi);
        g_object_unref(gi);
    } else {
        wrap_gio_error(error, gio, "read", path);
    }
    g_object_unref(file);
    return info;
}

FmFileInfo *fm_file_info_copy(const FmFileInfo *info)
{
    FmFileInfo *c = g_new0(FmFileInfo, 1);
    *c = *info;
    c->name = g_strdup(info->name);
    c->path = g_strdup(info->path);
    c->type_name = g_strdup(info->type_name);
    c->ext = g_strdup(info->ext);
    return c;
}

void fm_file_info_free(FmFileInfo *info)
{
    if (info == NULL)
        return;
    g_free(info->name);
    g_free(info->path);
    g_free(info->type_name);
    g_free(info->ext);
    g_free(info);
}

gboolean fm_file_info_equal(const FmFileInfo *a, const FmFileInfo *b)
{
    return strcmp(a->path, b->path) == 0 && a->is_dir == b->is_dir && a->size == b->size &&
           a->modified == b->modified && a->hidden == b->hidden && a->readonly == b->readonly;
}

GPtrArray *fm_list_dir(const char *path, gboolean show_hidden, GError **error)
{
    GFile *dir = g_file_new_for_path(path);
    GError *gio = NULL;
    GFileEnumerator *en = g_file_enumerate_children(dir, "standard::name," INFO_ATTRS,
                                                    G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, &gio);
    GPtrArray *items;
    GFileInfo *gi;

    if (en == NULL) {
        wrap_gio_error(error, gio, "open", path);
        g_object_unref(dir);
        return NULL;
    }
    items = g_ptr_array_new_with_free_func((GDestroyNotify)fm_file_info_free);
    while ((gi = g_file_enumerator_next_file(en, NULL, NULL)) != NULL) {
        char *child = g_build_filename(path, g_file_info_get_name(gi), NULL);
        FmFileInfo *info = info_from_gfileinfo(child, gi);
        if (show_hidden || !info->hidden)
            g_ptr_array_add(items, info);
        else
            fm_file_info_free(info);
        g_free(child);
        g_object_unref(gi);
    }
    g_object_unref(en);
    g_object_unref(dir);
    return items;
}

/* ===== low-level helpers ================================================================ */

/* Calls fn(path, is_dir) for `root` and everything inside it, parents before
 * children (iterative DFS with an explicit stack). Symlinks/junctions are not followed. */
static void walk(const char *root, void (*fn)(const char *path, gboolean is_dir, gint64 size, gpointer data),
                 gpointer data)
{
    GPtrArray *stack = g_ptr_array_new_with_free_func(g_free);
    GFile *rootf = g_file_new_for_path(root);
    GFileInfo *ri = g_file_query_info(rootf, WALK_ATTRS, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
    g_object_unref(rootf);
    if (ri == NULL) {
        g_ptr_array_unref(stack);
        return;
    }
    if (fm_info_type(ri) != G_FILE_TYPE_DIRECTORY) {
        fn(root, FALSE, fm_info_size(ri), data);
        g_object_unref(ri);
        g_ptr_array_unref(stack);
        return;
    }
    g_object_unref(ri);
    fn(root, TRUE, 0, data);
    g_ptr_array_add(stack, g_strdup(root));
    while (stack->len) {
        char *dir = g_ptr_array_steal_index(stack, stack->len - 1);
        GFile *df = g_file_new_for_path(dir);
        GFileEnumerator *en = g_file_enumerate_children(df, WALK_ATTRS, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
        GFileInfo *gi;
        if (en) {
            while ((gi = g_file_enumerator_next_file(en, NULL, NULL)) != NULL) {
                char *child = g_build_filename(dir, g_file_info_get_name(gi), NULL);
                gboolean is_dir = fm_info_type(gi) == G_FILE_TYPE_DIRECTORY;
                fn(child, is_dir, is_dir ? 0 : fm_info_size(gi), data);
                if (is_dir)
                    g_ptr_array_add(stack, child);
                else
                    g_free(child);
                g_object_unref(gi);
            }
            g_object_unref(en);
        }
        g_object_unref(df);
        g_free(dir);
    }
    g_ptr_array_unref(stack);
}

static void add_size(const char *path, gboolean is_dir, gint64 size, gpointer data)
{
    (void)path;
    (void)is_dir;
    *(gint64 *)data += size;
}

gint64 fm_path_size(const char *path)
{
    gint64 total = 0;
    walk(path, add_size, &total);
    return total;
}

typedef struct {
    const char *src_root;
    const char *dst_root;
    GError **error;
    gboolean failed;
} CopyJob;

static void copy_one(const char *path, gboolean is_dir, gint64 size, gpointer data)
{
    CopyJob *job = data;
    const char *rel = path + strlen(job->src_root);
    char *target = g_strconcat(job->dst_root, rel, NULL);
    (void)size;

    if (job->failed) {
        g_free(target);
        return;
    }
    if (is_dir) {
        if (g_mkdir(target, 0755) != 0 && errno != EEXIST) {
            set_errno_error(job->error, errno, "create the folder", target);
            job->failed = TRUE;
        }
    } else {
        GFile *from = g_file_new_for_path(path), *to = g_file_new_for_path(target);
        GError *gio = NULL;
        if (!g_file_copy(from, to, G_FILE_COPY_NOFOLLOW_SYMLINKS, NULL, NULL, NULL, &gio)) {
            wrap_gio_error(job->error, gio, "copy", path);
            job->failed = TRUE;
        }
        g_object_unref(from);
        g_object_unref(to);
    }
    g_free(target);
}

gboolean fm_copy_tree(const char *src, const char *dst, GError **error)
{
    CopyJob job = {src, dst, error, FALSE};
    walk(src, copy_one, &job);
    return !job.failed;
}

static void collect(const char *path, gboolean is_dir, gint64 size, gpointer data)
{
    (void)is_dir;
    (void)size;
    g_ptr_array_add(data, g_strdup(path));
}

gboolean fm_remove_tree(const char *path, GError **error)
{
    GPtrArray *all = g_ptr_array_new_with_free_func(g_free);
    gboolean ok = TRUE;

    walk(path, collect, all);
    if (all->len == 0 && !g_file_test(path, G_FILE_TEST_IS_SYMLINK))
        g_ptr_array_add(all, g_strdup(path));
    /* Parents were listed before their children, so going backwards
     * deletes every folder only after its contents (post-order). */
    for (guint i = all->len; i-- > 0 && ok;) {
        const char *p = g_ptr_array_index(all, i);
        make_writable(p);
        if (g_remove(p) != 0) {
            set_errno_error(error, errno, "delete", p);
            ok = FALSE;
        }
    }
    g_ptr_array_unref(all);
    return ok;
}

gboolean fm_move_path(const char *src, const char *dst, GError **error)
{
    if (g_rename(src, dst) == 0)
        return TRUE;
    if (errno != EXDEV) {
        set_errno_error(error, errno, "move", src);
        return FALSE;
    }
    /* Different drive: a rename is impossible, so copy then delete the original. */
    if (!fm_copy_tree(src, dst, error)) {
        fm_remove_tree(dst, NULL);
        return FALSE;
    }
    return fm_remove_tree(src, error);
}

/* ===== undo history ========================================================================= */

typedef enum { UNDO_RENAME, UNDO_CREATE, UNDO_COPY, UNDO_MOVE, UNDO_DELETE } UndoKind;

/* One reversible change.
 *   RENAME: a = [new path], b = [old path]
 *   CREATE / COPY: a = paths that were created
 *   MOVE: a = where things are now, b = where they came from
 *   DELETE: a = recycle bin ids */
typedef struct {
    UndoKind kind;
    char *description;
    GPtrArray *a;
    GPtrArray *b;
} FmAction;

static void action_free(FmAction *act)
{
    g_free(act->description);
    if (act->a)
        g_ptr_array_unref(act->a);
    if (act->b)
        g_ptr_array_unref(act->b);
    g_free(act);
}

static void record(FmOps *ops, UndoKind kind, char *description, GPtrArray *a, GPtrArray *b)
{
    FmAction *act = g_new0(FmAction, 1);
    act->kind = kind;
    act->description = description;
    act->a = a;
    act->b = b;
    fm_ring_push(ops->undo, act);
}

static GPtrArray *strv_array(void)
{
    return g_ptr_array_new_with_free_func(g_free);
}

void fm_ops_record_created(FmOps *ops, GPtrArray *paths, const char *description)
{
    GPtrArray *copy;
    if (paths == NULL || paths->len == 0)
        return;
    copy = strv_array();
    for (guint i = 0; i < paths->len; i++)
        g_ptr_array_add(copy, g_strdup(g_ptr_array_index(paths, i)));
    record(ops, UNDO_CREATE, g_strdup(description), copy, NULL);
}

FmOps *fm_ops_new(FmRecycleBin *bin)
{
    FmOps *ops = g_new0(FmOps, 1);
    ops->bin = bin;
    ops->undo = fm_ring_new(UNDO_LIMIT, (GDestroyNotify)action_free);
    return ops;
}

void fm_ops_free(FmOps *ops)
{
    fm_ring_free(ops->undo);
    g_free(ops);
}

gboolean fm_can_undo(FmOps *ops)
{
    return fm_ring_count(ops->undo) > 0;
}

const char *fm_undo_description(FmOps *ops)
{
    FmAction *act = fm_ring_peek(ops->undo);
    return act ? act->description : NULL;
}

char *fm_undo(FmOps *ops, GError **error)
{
    FmAction *act = fm_ring_pop(ops->undo);
    GError *err = NULL;
    char *description;
    guint done = 0;

    if (act == NULL) {
        g_set_error(error, FM_ERROR, 0, "There is nothing to undo.");
        return NULL;
    }
    switch (act->kind) {
    case UNDO_RENAME: {
        const char *now = g_ptr_array_index(act->a, 0), *before = g_ptr_array_index(act->b, 0);
        if (g_file_test(before, G_FILE_TEST_EXISTS) && !fm_same_path(now, before))
            g_set_error(&err, FM_ERROR, 0, "Something named '%s' is already back in that folder.", before);
        else if (g_rename(now, before) != 0)
            set_errno_error(&err, errno, "rename back", now);
        break;
    }
    case UNDO_CREATE:
    case UNDO_COPY:
        /* new things go to the recycle bin rather than vanish, in case they were edited since */
        for (guint i = 0; i < act->a->len && err == NULL; i++) {
            const char *p = g_ptr_array_index(act->a, i);
            char *id;
            if (!g_file_test(p, G_FILE_TEST_EXISTS))
                continue;
            id = fm_bin_delete(ops->bin, p, &err);
            g_free(id);
        }
        break;
    case UNDO_MOVE:
        for (guint i = 0; i < act->a->len; i++) {
            const char *now = g_ptr_array_index(act->a, i), *before = g_ptr_array_index(act->b, i);
            char *folder, *name, *target;
            GError *one = NULL;
            if (!g_file_test(now, G_FILE_TEST_EXISTS))
                continue;
            folder = g_path_get_dirname(before);
            name = g_path_get_basename(before);
            target = fm_unique_path(folder, name);
            if (!fm_move_path(now, target, &one)) {
                if (err == NULL)
                    err = one;
                else
                    g_error_free(one);
            }
            g_free(folder);
            g_free(name);
            g_free(target);
        }
        break;
    case UNDO_DELETE:
        /* Some items may have been restored or purged from the Recycle Bin window since. */
        for (guint i = 0; i < act->a->len; i++) {
            const char *id = g_ptr_array_index(act->a, i);
            char *restored;
            if (!fm_bin_contains(ops->bin, id))
                continue;
            restored = fm_bin_restore(ops->bin, id, err ? NULL : &err);
            if (restored)
                done++;
            g_free(restored);
        }
        if (done == 0 && err == NULL)
            g_set_error(&err, FM_ERROR, 0, "The deleted items are no longer in the Recycle Bin.");
        break;
    }
    if (err) {
        g_propagate_error(error, err);
        action_free(act);
        return NULL;
    }
    description = g_strdup(act->description);
    action_free(act);
    return description;
}

/* ===== single items ============================================================================ */

static gboolean check_name(const char *name, GError **error)
{
    char *why = NULL;
    if (fm_validate_name(name, &why))
        return TRUE;
    g_set_error(error, FM_ERROR, 0, "%s", why);
    g_free(why);
    return FALSE;
}

static gboolean check_free(const char *path, const char *name, GError **error)
{
    if (!g_file_test(path, G_FILE_TEST_EXISTS))
        return TRUE;
    g_set_error(error, FM_ERROR, 0, "'%s' already exists in this folder.", name);
    return FALSE;
}

char *fm_create_file(FmOps *ops, const char *folder, const char *name, const char *content, GError **error)
{
    char *clean = g_strstrip(g_strdup(name));
    char *path = g_build_filename(folder, clean, NULL);
    GPtrArray *undo;
    int fd;

    if (!check_name(clean, error) || !check_free(path, clean, error))
        goto fail;
    /* O_EXCL: fail instead of overwriting if it appeared in the meantime */
    fd = g_open(path, O_WRONLY | O_CREAT | O_EXCL | O_BINARY, 0644);
    if (fd < 0) {
        set_errno_error(error, errno, "create", path);
        goto fail;
    }
    if (content && *content) {
        size_t len = strlen(content);
        if (write(fd, content, (unsigned)len) != (int)len) {
            set_errno_error(error, errno, "write", path);
            close(fd);
            goto fail;
        }
    }
    close(fd);
    undo = strv_array();
    g_ptr_array_add(undo, g_strdup(path));
    record(ops, UNDO_CREATE, g_strdup_printf("New file '%s'", clean), undo, NULL);
    g_free(clean);
    return path;

fail:
    g_free(clean);
    g_free(path);
    return NULL;
}

char *fm_create_folder(FmOps *ops, const char *folder, const char *name, GError **error)
{
    char *clean = g_strstrip(g_strdup(name));
    char *path = g_build_filename(folder, clean, NULL);
    GPtrArray *undo;

    if (!check_name(clean, error) || !check_free(path, clean, error) ) {
        g_free(clean);
        g_free(path);
        return NULL;
    }
    if (g_mkdir(path, 0755) != 0) {
        set_errno_error(error, errno, "create the folder", path);
        g_free(clean);
        g_free(path);
        return NULL;
    }
    undo = strv_array();
    g_ptr_array_add(undo, g_strdup(path));
    record(ops, UNDO_CREATE, g_strdup_printf("New folder '%s'", clean), undo, NULL);
    g_free(clean);
    return path;
}

char *fm_rename(FmOps *ops, const char *path, const char *new_name, GError **error)
{
    char *clean = g_strstrip(g_strdup(new_name));
    char *old_name = g_path_get_basename(path);
    char *folder = g_path_get_dirname(path);
    char *target = g_build_filename(folder, clean, NULL);
    GPtrArray *a, *b;

    if (!check_name(clean, error))
        goto fail;
    if (strcmp(clean, old_name) == 0) { /* nothing changed */
        g_free(clean);
        g_free(old_name);
        g_free(folder);
        return target;
    }
    /* "notes.txt" -> "Notes.txt" is the same file on Windows and is allowed */
    if (!fm_same_path(path, target) && !check_free(target, clean, error))
        goto fail;
    if (g_rename(path, target) != 0) {
        set_errno_error(error, errno, "rename", path);
        goto fail;
    }
    a = strv_array();
    b = strv_array();
    g_ptr_array_add(a, g_strdup(target));
    g_ptr_array_add(b, g_strdup(path));
    record(ops, UNDO_RENAME, g_strdup_printf("Rename '%s' to '%s'", old_name, clean), a, b);
    g_free(clean);
    g_free(old_name);
    g_free(folder);
    return target;

fail:
    g_free(clean);
    g_free(old_name);
    g_free(folder);
    g_free(target);
    return NULL;
}

/* ===== many items =================================================================================== */

/* Folders cannot go into themselves (or below themselves). */
static gboolean into_itself(const char *src, const char *dest_folder, GPtrArray *errors)
{
    char *base;
    if (!g_file_test(src, G_FILE_TEST_IS_DIR) || !fm_path_is_inside(dest_folder, src))
        return FALSE;
    base = g_path_get_basename(src);
    g_ptr_array_add(errors, g_strdup_printf("'%s' cannot be put inside itself.", base));
    g_free(base);
    return TRUE;
}

GPtrArray *fm_copy(FmOps *ops, char **sources, const char *dest_folder, GPtrArray *errors)
{
    GPtrArray *made = strv_array();

    for (char **s = sources; *s; s++) {
        char *base, *target;
        GError *err = NULL;
        if (into_itself(*s, dest_folder, errors))
            continue;
        base = g_path_get_basename(*s);
        /* copying into the same folder makes "name (2).ext" */
        target = fm_unique_path(dest_folder, base);
        if (fm_copy_tree(*s, target, &err)) {
            g_ptr_array_add(made, target);
        } else {
            fm_remove_tree(target, NULL); /* do not leave half a copy behind */
            add_error(errors, err);
            g_free(target);
        }
        g_free(base);
    }
    if (made->len) {
        GPtrArray *undo = strv_array();
        for (guint i = 0; i < made->len; i++)
            g_ptr_array_add(undo, g_strdup(g_ptr_array_index(made, i)));
        record(ops, UNDO_COPY, g_strdup_printf("Copy %u item(s)", made->len), undo, NULL);
    }
    return made;
}

GPtrArray *fm_move(FmOps *ops, char **sources, const char *dest_folder, GPtrArray *errors)
{
    GPtrArray *made = strv_array(), *from = strv_array();

    for (char **s = sources; *s; s++) {
        char *parent = g_path_get_dirname(*s), *base, *target;
        GError *err = NULL;
        gboolean same_folder = fm_same_path(parent, dest_folder);
        g_free(parent);
        if (same_folder) { /* already there: nothing to do */
            g_ptr_array_add(made, g_strdup(*s));
            continue;
        }
        if (into_itself(*s, dest_folder, errors))
            continue;
        base = g_path_get_basename(*s);
        target = fm_unique_path(dest_folder, base);
        if (fm_move_path(*s, target, &err)) {
            g_ptr_array_add(made, target);
            g_ptr_array_add(from, g_strdup(*s));
        } else {
            add_error(errors, err);
            g_free(target);
        }
        g_free(base);
    }
    if (from->len) {
        GPtrArray *now = strv_array();
        /* only the items that actually moved are in `from`; they are the last ones in `made` */
        for (guint i = made->len - from->len; i < made->len; i++)
            g_ptr_array_add(now, g_strdup(g_ptr_array_index(made, i)));
        record(ops, UNDO_MOVE, g_strdup_printf("Move %u item(s)", from->len), now, from);
    } else {
        g_ptr_array_unref(from);
    }
    return made;
}

int fm_delete(FmOps *ops, char **paths, GPtrArray *errors)
{
    GPtrArray *ids = strv_array();
    int count;

    for (char **p = paths; *p; p++) {
        GError *err = NULL;
        char *id = fm_bin_delete(ops->bin, *p, &err);
        if (id)
            g_ptr_array_add(ids, id);
        else
            add_error(errors, err);
    }
    count = (int)ids->len;
    if (count)
        record(ops, UNDO_DELETE, g_strdup_printf("Delete %d item(s)", count), ids, NULL);
    else
        g_ptr_array_unref(ids);
    return count;
}

void fm_delete_permanently(char **paths, GPtrArray *errors)
{
    for (char **p = paths; *p; p++) {
        GError *err = NULL;
        if (!fm_remove_tree(*p, &err))
            add_error(errors, err);
    }
}

/* ===== text ========================================================================================== */

char *fm_read_text(const char *path, GError **error)
{
    FmFileInfo *info = fm_file_info_new(path, error);
    char *data = NULL;
    gsize len = 0;
    char *base;

    if (info == NULL)
        return NULL;
    base = g_path_get_basename(path);
    if (info->size > MAX_TEXT_SIZE) {
        g_set_error(error, FM_ERROR, 0, "'%s' is too big for the text editor (over 5 MB).", base);
    } else if (!g_file_get_contents(path, &data, &len, NULL)) {
        set_errno_error(error, EACCES, "open", path);
    } else if (memchr(data, '\0', len) != NULL || !g_utf8_validate(data, (gssize)len, NULL)) {
        g_set_error(error, FM_ERROR, 0, "'%s' does not look like a text file.", base);
        g_clear_pointer(&data, g_free);
    }
    g_free(base);
    fm_file_info_free(info);
    return data;
}

gboolean fm_write_text(const char *path, const char *text, GError **error)
{
    /* Write in place (not temp file + rename) so the file keeps its
     * attributes, and a read-only file fails instead of being replaced. */
    FILE *f = g_fopen(path, "wb");
    size_t len = strlen(text);

    if (f == NULL) {
        set_errno_error(error, errno, "save", path);
        return FALSE;
    }
    if (fwrite(text, 1, len, f) != len) {
        set_errno_error(error, errno, "save", path);
        fclose(f);
        return FALSE;
    }
    if (fclose(f) != 0) {
        set_errno_error(error, errno, "save", path);
        return FALSE;
    }
    return TRUE;
}
