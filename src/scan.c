/* scan.c - reads a whole folder tree once (see scan.h). */
#include "scan.h"

#include <string.h>

#include "fsops.h"
#include "strsearch.h"
#include "util.h"

#define SCAN_ATTRS "standard::name,standard::type,standard::size,standard::is-hidden,time::modified"

FmScan *fm_scan(const char *root, gboolean show_hidden, int limit, GCancellable *cancel,
                void (*report)(int count, gpointer user_data), gpointer user_data)
{
    FmScan *scan = g_new0(FmScan, 1);
    GPtrArray *stack = g_ptr_array_new(); /* folders still to read: iterative DFS */
    char *name = g_path_get_basename(root);

    scan->root = fm_dir_node_new(name, root, TRUE, NULL);
    scan->all = g_ptr_array_new();
    g_free(name);
    g_ptr_array_add(stack, scan->root);

    while (stack->len && !g_cancellable_is_cancelled(cancel)) {
        FmDirNode *dir = g_ptr_array_steal_index(stack, stack->len - 1);
        GFile *df = g_file_new_for_path(dir->path);
        GFileEnumerator *en = g_file_enumerate_children(df, SCAN_ATTRS, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, cancel, NULL);
        GFileInfo *gi;

        g_object_unref(df);
        if (en == NULL)
            continue; /* no permission to look inside: skip it */
        while ((gi = g_file_enumerator_next_file(en, cancel, NULL)) != NULL) {
            const char *child_name = g_file_info_get_name(gi);
            gboolean is_dir = fm_info_type(gi) == G_FILE_TYPE_DIRECTORY;
            gboolean hidden = fm_info_hidden(gi);
            FmDirNode *node;
            char *path;

            if (hidden && !show_hidden) {
                g_object_unref(gi);
                continue;
            }
            path = g_build_filename(dir->path, child_name, NULL);
            node = fm_dir_node_new(child_name, path, is_dir, dir);
            g_free(path);
            node->hidden = hidden;
            node->size = is_dir ? 0 : fm_info_size(gi);
            node->modified = fm_info_mtime(gi);
            g_ptr_array_add(scan->all, node);
            if (is_dir) {
                scan->n_dirs++;
                g_ptr_array_add(stack, node);
            } else {
                scan->n_files++;
            }
            g_object_unref(gi);
            if (report && scan->all->len % 2000 == 0)
                report((int)scan->all->len, user_data);
            if (limit > 0 && (int)scan->all->len >= limit) {
                scan->truncated = TRUE;
                break;
            }
        }
        g_object_unref(en);
        if (scan->truncated)
            break;
    }
    g_ptr_array_unref(stack);

    /* Sizes bottom-up. Every node comes after its parent in `all`, so walking
     * it backwards finishes each folder's total before it is added to its
     * own parent - the same result as a post-order traversal, without recursion. */
    for (guint i = scan->all->len; i-- > 0;) {
        FmDirNode *n = g_ptr_array_index(scan->all, i), *p = n->parent;
        p->size += n->size;
        if (n->is_dir) {
            p->n_dirs += 1 + n->n_dirs;
            p->n_files += n->n_files;
        } else {
            p->n_files += 1;
        }
    }
    fm_dir_node_sort_by_size(scan->root);
    return scan;
}

void fm_scan_free(FmScan *scan)
{
    if (scan == NULL)
        return;
    if (scan->name_trie)
        fm_trie_free(scan->name_trie);
    if (scan->by_name)
        g_hash_table_destroy(scan->by_name);
    g_free(scan->sa_text);
    g_free(scan->sa);
    g_free(scan->sa_starts);
    g_ptr_array_unref(scan->all);
    fm_dir_node_free(scan->root);
    g_free(scan);
}

/* ----- search ------------------------------------------------------------------ */

static void build_name_indexes(FmScan *scan)
{
    if (scan->name_trie)
        return;
    scan->name_trie = fm_trie_new();
    scan->by_name = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)g_ptr_array_unref);
    for (guint i = 0; i < scan->all->len; i++) {
        FmDirNode *n = g_ptr_array_index(scan->all, i);
        char *key = g_utf8_casefold(n->name, -1);
        GPtrArray *same = g_hash_table_lookup(scan->by_name, key);
        fm_trie_insert(scan->name_trie, n->name, n);
        if (same == NULL) {
            same = g_ptr_array_new();
            g_hash_table_insert(scan->by_name, g_strdup(key), same);
        }
        g_ptr_array_add(same, n);
        g_free(key);
    }
}

/* The suffix array index for "contains". \x01 between names means a match can never
 * run from one name into the next (Windows names cannot contain that character). */
static void build_suffix_index(FmScan *scan)
{
    GString *text;
    if (scan->sa)
        return;
    text = g_string_new(NULL);
    scan->sa_starts = g_new(gint32, scan->all->len + 1);
    for (guint i = 0; i < scan->all->len; i++) {
        FmDirNode *n = g_ptr_array_index(scan->all, i);
        char *key = g_utf8_casefold(n->name, -1);
        scan->sa_starts[i] = (gint32)text->len;
        g_string_append(text, key);
        g_string_append_c(text, '\x01');
        g_free(key);
    }
    scan->sa_starts[scan->all->len] = (gint32)text->len;
    scan->sa_len = (gint32)text->len + 1; /* the 0 at the end is part of the text */
    scan->sa_text = (guint8 *)g_string_free(text, FALSE);
    scan->sa = fm_suffix_array(scan->sa_text, scan->sa_len);
}

void fm_scan_prepare_search(FmScan *scan)
{
    build_name_indexes(scan);
    build_suffix_index(scan);
}

/* Which name a text position belongs to: binary search in sa_starts. */
static guint name_at(const FmScan *scan, gint32 pos)
{
    guint lo = 0, hi = scan->all->len; /* answer in [lo, hi) */
    while (hi - lo > 1) {
        guint mid = lo + (hi - lo) / 2;
        if (scan->sa_starts[mid] <= pos)
            lo = mid;
        else
            hi = mid;
    }
    return lo;
}

static int cmp_uint(gconstpointer a, gconstpointer b)
{
    guint x = *(const guint *)a, y = *(const guint *)b;
    return x < y ? -1 : x > y;
}

/* Every node whose name contains `needle` (already case-folded), in scan order.
 * O(m log n) to find the block of matching suffixes, then O(k log k) for the k hits. */
static GPtrArray *contains_lookup(FmScan *scan, const char *needle)
{
    gint32 lo, hi;
    GPtrArray *out = g_ptr_array_new();
    GArray *hits;
    guint8 *seen;

    build_suffix_index(scan);
    if (scan->all->len == 0 || fm_suffix_range(scan->sa_text, scan->sa, scan->sa_len, needle, &lo, &hi) == 0)
        return out;
    hits = g_array_new(FALSE, FALSE, sizeof(guint));
    seen = g_malloc0(scan->all->len); /* a name can contain the needle more than once */
    for (gint32 k = lo; k < hi; k++) {
        guint idx = name_at(scan, scan->sa[k]);
        if (!seen[idx]) {
            seen[idx] = 1;
            g_array_append_val(hits, idx);
        }
    }
    g_array_sort(hits, cmp_uint);
    for (guint k = 0; k < hits->len; k++)
        g_ptr_array_add(out, g_ptr_array_index(scan->all, g_array_index(hits, guint, k)));
    g_array_unref(hits);
    g_free(seen);
    return out;
}

static gboolean has_extension(const FmDirNode *n, char **exts)
{
    char *ext;
    gboolean found = FALSE;
    if (exts == NULL)
        return TRUE;
    if (n->is_dir)
        return FALSE;
    ext = fm_extension(n->name);
    for (char **e = exts; *e && !found; e++)
        found = strcmp(*e, ext) == 0;
    g_free(ext);
    return found;
}

static gboolean passes_filters(const FmDirNode *n, const FmCriteria *c)
{
    if (c->kind == FM_KIND_FILES && n->is_dir)
        return FALSE;
    if (c->kind == FM_KIND_FOLDERS && !n->is_dir)
        return FALSE;
    if (!has_extension(n, c->extensions))
        return FALSE;
    /* size limits only make sense for files */
    if (c->min_size >= 0 && (n->is_dir || n->size < c->min_size))
        return FALSE;
    if (c->max_size >= 0 && (n->is_dir || n->size > c->max_size))
        return FALSE;
    if (c->modified_after > 0 && n->modified < c->modified_after)
        return FALSE;
    if (c->modified_before > 0 && n->modified > c->modified_before)
        return FALSE;
    return TRUE;
}

GPtrArray *fm_scan_search(FmScan *scan, const FmCriteria *c)
{
    GPtrArray *candidates, *found = g_ptr_array_new();
    gboolean owned = FALSE;

    /* 1. narrow down by name using the best index for the match mode */
    if (c->name == NULL || *c->name == '\0') {
        candidates = scan->all;
    } else if (c->match == FM_MATCH_STARTS_WITH) {
        build_name_indexes(scan);
        candidates = fm_trie_starts_with(scan->name_trie, c->name); /* O(prefix) to find the branch */
        owned = TRUE;
    } else if (c->match == FM_MATCH_EXACT) {
        char *key = g_utf8_casefold(c->name, -1);
        build_name_indexes(scan);
        candidates = g_hash_table_lookup(scan->by_name, key); /* O(1) */
        g_free(key);
        if (candidates == NULL)
            return found;
    } else {
        char *needle = g_utf8_casefold(c->name, -1);
        candidates = contains_lookup(scan, needle); /* suffix array: no need to read every name */
        owned = TRUE;
        g_free(needle);
    }

    /* 2. apply the other filters */
    for (guint i = 0; i < candidates->len; i++) {
        FmDirNode *n = g_ptr_array_index(candidates, i);
        if (passes_filters(n, c))
            g_ptr_array_add(found, n);
    }
    if (owned)
        g_ptr_array_unref(candidates);
    return found;
}

static gint64 node_size(gconstpointer item)
{
    return ((const FmDirNode *)item)->size;
}

GPtrArray *fm_scan_largest(FmScan *scan, guint n)
{
    FmHeap *heap = fm_heap_new(n, node_size); /* O(items x log n) instead of sorting everything */
    for (guint i = 0; i < scan->all->len; i++) {
        FmDirNode *node = g_ptr_array_index(scan->all, i);
        if (!node->is_dir)
            fm_heap_offer(heap, node);
    }
    return fm_heap_take_sorted(heap);
}

static void type_total_free(FmTypeTotal *t)
{
    g_free(t->ext);
    g_free(t);
}

static int type_desc(gconstpointer a, gconstpointer b)
{
    const FmTypeTotal *x = *(FmTypeTotal *const *)a, *y = *(FmTypeTotal *const *)b;
    return x->size < y->size ? 1 : x->size > y->size ? -1 : 0;
}

GPtrArray *fm_scan_by_type(FmScan *scan)
{
    GHashTable *totals = g_hash_table_new(g_str_hash, g_str_equal); /* ext -> FmTypeTotal */
    GPtrArray *list = g_ptr_array_new_with_free_func((GDestroyNotify)type_total_free);
    GHashTableIter it;
    gpointer value;

    for (guint i = 0; i < scan->all->len; i++) {
        FmDirNode *n = g_ptr_array_index(scan->all, i);
        char *ext;
        FmTypeTotal *t;
        if (n->is_dir)
            continue;
        ext = fm_extension(n->name);
        if (*ext == '\0') {
            g_free(ext);
            ext = g_strdup("(no extension)");
        }
        t = g_hash_table_lookup(totals, ext);
        if (t == NULL) {
            t = g_new0(FmTypeTotal, 1);
            t->ext = ext;
            g_hash_table_insert(totals, t->ext, t);
        } else {
            g_free(ext);
        }
        t->size += n->size;
        t->count++;
    }
    g_hash_table_iter_init(&it, totals);
    while (g_hash_table_iter_next(&it, NULL, &value))
        g_ptr_array_add(list, value);
    g_hash_table_destroy(totals);
    g_ptr_array_sort(list, type_desc);
    return list;
}

char **fm_parse_extensions(const char *text)
{
    GPtrArray *out;
    char **parts;

    if (text == NULL)
        return NULL;
    out = g_ptr_array_new();
    parts = g_regex_split_simple("[,;\\s]+", text, 0, 0);
    for (char **p = parts; *p; p++) {
        char *e = g_strstrip(*p);
        if (*e == '\0')
            continue;
        if (*e == '*')
            e++; /* "*.txt" */
        g_ptr_array_add(out, *e == '.' ? g_utf8_strdown(e, -1) : g_strconcat(".", e, NULL));
        if (*e != '.') {
            /* lower-case the one we just built */
            char *lower = g_utf8_strdown(g_ptr_array_index(out, out->len - 1), -1);
            g_free(g_ptr_array_index(out, out->len - 1));
            out->pdata[out->len - 1] = lower;
        }
    }
    g_strfreev(parts);
    if (out->len == 0) {
        g_ptr_array_unref(out);
        return NULL;
    }
    g_ptr_array_add(out, NULL);
    return (char **)g_ptr_array_free(out, FALSE);
}
