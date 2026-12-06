/* test_core.c - tests for everything below the UI. Run with:  make test */
#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>

#include "../src/ds.h"
#include "../src/fsops.h"
#include "../src/history.h"
#include "../src/huffman.h"
#include "../src/recyclebin.h"
#include "../src/scan.h"
#include "../src/strsearch.h"
#include "../src/textdiff.h"
#include "../src/util.h"

/* Every test gets a fresh temp folder with a "work" folder and its own recycle bin. */
typedef struct {
    char *tmp;
    char *work;
    FmRecycleBin *bin;
    FmOps *ops;
} Fixture;

static void setup(Fixture *f, gconstpointer data)
{
    char *bin_dir;
    (void)data;
    f->tmp = g_dir_make_tmp("fmtest-XXXXXX", NULL);
    f->work = g_build_filename(f->tmp, "work", NULL);
    g_mkdir(f->work, 0755);
    bin_dir = g_build_filename(f->tmp, "bin", NULL);
    f->bin = fm_bin_open(bin_dir, NULL);
    f->ops = fm_ops_new(f->bin);
    g_free(bin_dir);
}

static void teardown(Fixture *f, gconstpointer data)
{
    (void)data;
    fm_ops_free(f->ops);
    fm_bin_free(f->bin);
    fm_remove_tree(f->tmp, NULL);
    g_free(f->work);
    g_free(f->tmp);
}

static gboolean exists(const char *folder, const char *name)
{
    char *p = g_build_filename(folder, name, NULL);
    gboolean e = g_file_test(p, G_FILE_TEST_EXISTS);
    g_free(p);
    return e;
}

/* ----- data structures ------------------------------------------------------- */

static void test_stack(void)
{
    FmStack s;
    char *top;
    fm_stack_init(&s);
    fm_stack_push(&s, "a");
    fm_stack_push(&s, "b");
    g_assert_cmpstr(fm_stack_peek(&s), ==, "b");
    top = fm_stack_pop(&s);
    g_assert_cmpstr(top, ==, "b");
    g_free(top);
    g_assert_cmpuint(fm_stack_size(&s), ==, 1);
    fm_stack_free(&s);
}

static void test_ring_drops_oldest(void)
{
    FmRing *r = fm_ring_new(3, NULL);
    for (gintptr i = 1; i <= 5; i++)
        fm_ring_push(r, GINT_TO_POINTER(i));
    g_assert_cmpint(fm_ring_count(r), ==, 3);
    g_assert_cmpint(GPOINTER_TO_INT(fm_ring_pop(r)), ==, 5);
    g_assert_cmpint(GPOINTER_TO_INT(fm_ring_pop(r)), ==, 4);
    g_assert_cmpint(GPOINTER_TO_INT(fm_ring_pop(r)), ==, 3);
    g_assert_null(fm_ring_pop(r));
    fm_ring_free(r);
}

static void test_trie_prefix(void)
{
    FmTrie *t = fm_trie_new();
    GPtrArray *hits;
    fm_trie_insert(t, "Report.pdf", "1");
    fm_trie_insert(t, "report-2.txt", "2");
    fm_trie_insert(t, "notes.txt", "3");
    hits = fm_trie_starts_with(t, "REP");
    g_assert_cmpuint(hits->len, ==, 2);
    g_ptr_array_unref(hits);
    hits = fm_trie_starts_with(t, "x");
    g_assert_cmpuint(hits->len, ==, 0);
    g_ptr_array_unref(hits);
    fm_trie_free(t);
}

static void test_lru(void)
{
    FmLru *lru = fm_lru_new(2);
    GPtrArray *items;
    fm_lru_touch(lru, "a");
    fm_lru_touch(lru, "b");
    fm_lru_touch(lru, "a"); /* a is now the most recent */
    fm_lru_touch(lru, "c"); /* b is evicted */
    items = fm_lru_items(lru);
    g_assert_cmpuint(items->len, ==, 2);
    g_assert_cmpstr(g_ptr_array_index(items, 0), ==, "c");
    g_assert_cmpstr(g_ptr_array_index(items, 1), ==, "a");
    g_ptr_array_unref(items);
    fm_lru_free(lru);
}

static gint64 int_key(gconstpointer p)
{
    return GPOINTER_TO_INT(p);
}

static void test_heap_keeps_largest(void)
{
    FmHeap *h = fm_heap_new(3, int_key);
    int values[] = {5, 1, 9, 3, 7, 2, 8};
    GPtrArray *top;
    for (guint i = 0; i < G_N_ELEMENTS(values); i++)
        fm_heap_offer(h, GINT_TO_POINTER(values[i]));
    top = fm_heap_take_sorted(h);
    g_assert_cmpuint(top->len, ==, 3);
    g_assert_cmpint(GPOINTER_TO_INT(g_ptr_array_index(top, 0)), ==, 9);
    g_assert_cmpint(GPOINTER_TO_INT(g_ptr_array_index(top, 2)), ==, 7);
    g_ptr_array_unref(top);
}

static void test_history(void)
{
    FmHistory *h = fm_history_new("C:\\a");
    fm_history_visit(h, "C:\\b");
    fm_history_visit(h, "C:\\c");
    g_assert_cmpstr(fm_history_back(h), ==, "C:\\b");
    g_assert_cmpstr(fm_history_back(h), ==, "C:\\a");
    g_assert_false(fm_history_can_back(h));
    g_assert_cmpstr(fm_history_forward(h), ==, "C:\\b");
    fm_history_visit(h, "C:\\d"); /* new branch clears Forward */
    g_assert_false(fm_history_can_forward(h));
    fm_history_free(h);
}

/* ----- helpers --------------------------------------------------------------- */

static void test_validate_name(void)
{
    const char *bad[] = {"", "   ", "a<b", "what?", "con", "LPT1.txt", "dot.", "..", NULL};
    char *why = NULL;
    g_assert_true(fm_validate_name("notes.txt", &why));
    for (int i = 0; bad[i]; i++) {
        g_assert_false(fm_validate_name(bad[i], &why));
        g_assert_nonnull(why);
        g_clear_pointer(&why, g_free);
    }
}

static void test_format_size(void)
{
    char *s = fm_format_size(512);
    g_assert_cmpstr(s, ==, "512 B");
    g_free(s);
    s = fm_format_size(1536);
    g_assert_cmpstr(s, ==, "1.5 KB");
    g_free(s);
}

static void test_unique_path(Fixture *f, gconstpointer d)
{
    char *p;
    (void)d;
    g_free(fm_create_file(f->ops, f->work, "a.txt", NULL, NULL));
    p = fm_unique_path(f->work, "a.txt");
    g_assert_true(g_str_has_suffix(p, "a (2).txt"));
    g_free(p);
}

/* ----- file operations ------------------------------------------------------- */

static void test_create_write_read(Fixture *f, gconstpointer d)
{
    char *path, *text;
    (void)d;
    path = fm_create_file(f->ops, f->work, "n.txt", "hello", NULL);
    g_assert_nonnull(path);
    g_assert_true(fm_write_text(path, "bye", NULL));
    text = fm_read_text(path, NULL);
    g_assert_cmpstr(text, ==, "bye");
    g_free(text);
    g_free(path);
}

static void test_create_rejects_bad_and_duplicate(Fixture *f, gconstpointer d)
{
    GError *err = NULL;
    (void)d;
    g_assert_null(fm_create_file(f->ops, f->work, "a|b", NULL, &err));
    g_clear_error(&err);
    g_free(fm_create_folder(f->ops, f->work, "dir", NULL));
    g_assert_null(fm_create_folder(f->ops, f->work, "dir", &err));
    g_assert_nonnull(strstr(err->message, "already exists"));
    g_clear_error(&err);
}

static void test_rename_and_undo(Fixture *f, gconstpointer d)
{
    char *p, *q, *what;
    (void)d;
    p = fm_create_file(f->ops, f->work, "old.txt", NULL, NULL);
    q = fm_rename(f->ops, p, "new.txt", NULL);
    g_assert_true(exists(f->work, "new.txt"));
    what = fm_undo(f->ops, NULL);
    g_assert_nonnull(what);
    g_assert_true(exists(f->work, "old.txt"));
    g_assert_false(exists(f->work, "new.txt"));
    g_free(what);
    g_free(p);
    g_free(q);
}

static void test_copy_same_folder_numbers(Fixture *f, gconstpointer d)
{
    char *p = fm_create_file(f->ops, f->work, "a.txt", "x", NULL);
    char *src[] = {p, NULL};
    GPtrArray *errors = g_ptr_array_new_with_free_func(g_free);
    GPtrArray *made = fm_copy(f->ops, src, f->work, errors);
    (void)d;
    g_assert_cmpuint(errors->len, ==, 0);
    g_assert_cmpuint(made->len, ==, 1);
    g_assert_true(exists(f->work, "a (2).txt"));
    g_ptr_array_unref(made);
    g_ptr_array_unref(errors);
    g_free(p);
}

static void test_copy_folder_into_itself_refused(Fixture *f, gconstpointer d)
{
    char *dir = fm_create_folder(f->ops, f->work, "box", NULL);
    char *src[] = {dir, NULL};
    GPtrArray *errors = g_ptr_array_new_with_free_func(g_free);
    GPtrArray *made = fm_copy(f->ops, src, dir, errors);
    (void)d;
    g_assert_cmpuint(made->len, ==, 0);
    g_assert_cmpuint(errors->len, ==, 1);
    g_ptr_array_unref(made);
    g_ptr_array_unref(errors);
    g_free(dir);
}

static void test_move_and_undo(Fixture *f, gconstpointer d)
{
    char *dir = fm_create_folder(f->ops, f->work, "dest", NULL);
    char *p = fm_create_file(f->ops, f->work, "m.txt", "data", NULL);
    char *src[] = {p, NULL};
    GPtrArray *errors = g_ptr_array_new_with_free_func(g_free);
    GPtrArray *made = fm_move(f->ops, src, dir, errors);
    char *what;
    (void)d;
    g_assert_true(exists(dir, "m.txt"));
    g_assert_false(exists(f->work, "m.txt"));
    what = fm_undo(f->ops, NULL);
    g_assert_true(exists(f->work, "m.txt"));
    g_free(what);
    g_ptr_array_unref(made);
    g_ptr_array_unref(errors);
    g_free(p);
    g_free(dir);
}

static void test_delete_to_bin_and_undo(Fixture *f, gconstpointer d)
{
    char *dir = fm_create_folder(f->ops, f->work, "f", NULL);
    char *inner = fm_create_file(f->ops, dir, "inner.txt", "data", NULL);
    char *paths[] = {dir, NULL};
    GPtrArray *errors = g_ptr_array_new_with_free_func(g_free);
    GPtrArray *list;
    char *what;
    (void)d;
    g_assert_cmpint(fm_delete(f->ops, paths, errors), ==, 1);
    g_assert_false(g_file_test(dir, G_FILE_TEST_EXISTS));
    list = fm_bin_list(f->bin);
    g_assert_cmpuint(list->len, ==, 1);
    g_assert_cmpint(((FmBinEntry *)g_ptr_array_index(list, 0))->size, ==, 4);
    g_ptr_array_unref(list);
    what = fm_undo(f->ops, NULL);
    g_assert_true(g_file_test(inner, G_FILE_TEST_EXISTS));
    g_assert_cmpuint(fm_bin_count(f->bin), ==, 0);
    g_free(what);
    g_ptr_array_unref(errors);
    g_free(inner);
    g_free(dir);
}

static void test_undo_delete_after_items_left_bin(Fixture *f, gconstpointer d)
{
    char *a = fm_create_file(f->ops, f->work, "a.txt", NULL, NULL);
    char *paths[] = {a, NULL};
    GPtrArray *errors = g_ptr_array_new_with_free_func(g_free);
    GPtrArray *list;
    GError *err = NULL;
    (void)d;
    fm_delete(f->ops, paths, errors);
    list = fm_bin_list(f->bin);
    fm_bin_purge(f->bin, ((FmBinEntry *)g_ptr_array_index(list, 0))->id, NULL);
    g_ptr_array_unref(list);
    g_assert_null(fm_undo(f->ops, &err));
    g_assert_nonnull(strstr(err->message, "no longer in the Recycle Bin"));
    g_clear_error(&err);
    g_ptr_array_unref(errors);
    g_free(a);
}

static void test_bin_restore_does_not_overwrite(Fixture *f, gconstpointer d)
{
    char *a = fm_create_file(f->ops, f->work, "a.txt", "old", NULL);
    char *paths[] = {a, NULL};
    GPtrArray *errors = g_ptr_array_new_with_free_func(g_free);
    GPtrArray *list;
    char *restored;
    (void)d;
    fm_delete(f->ops, paths, errors);
    g_free(fm_create_file(f->ops, f->work, "a.txt", "new", NULL));
    list = fm_bin_list(f->bin);
    restored = fm_bin_restore(f->bin, ((FmBinEntry *)g_ptr_array_index(list, 0))->id, NULL);
    g_assert_true(g_str_has_suffix(restored, "a (2).txt"));
    g_free(restored);
    g_ptr_array_unref(list);
    g_ptr_array_unref(errors);
    g_free(a);
}

static void test_bin_survives_reopen(Fixture *f, gconstpointer d)
{
    char *a = fm_create_file(f->ops, f->work, "a.txt", NULL, NULL);
    char *paths[] = {a, NULL};
    GPtrArray *errors = g_ptr_array_new_with_free_func(g_free);
    FmRecycleBin *again;
    (void)d;
    fm_delete(f->ops, paths, errors);
    again = fm_bin_open(f->bin->location, NULL);
    g_assert_cmpuint(fm_bin_count(again), ==, 1);
    g_assert_true(fm_bin_empty(again, NULL));
    g_assert_cmpuint(fm_bin_count(again), ==, 0);
    fm_bin_free(again);
    g_ptr_array_unref(errors);
    g_free(a);
}

static void test_delete_permanently_readonly(Fixture *f, gconstpointer d)
{
    char *p = fm_create_file(f->ops, f->work, "ro.txt", "x", NULL);
    char *paths[] = {p, NULL};
    GPtrArray *errors = g_ptr_array_new_with_free_func(g_free);
    FmFileInfo *info;
    (void)d;
    g_assert_true(fm_set_attributes(p, TRUE, FALSE, NULL));
    info = fm_file_info_new(p, NULL);
    g_assert_true(info->readonly);
    fm_file_info_free(info);
    g_assert_false(fm_write_text(p, "nope", NULL)); /* read-only cannot be saved */
    fm_delete_permanently(paths, errors);
    g_assert_cmpuint(errors->len, ==, 0);
    g_assert_false(g_file_test(p, G_FILE_TEST_EXISTS));
    g_ptr_array_unref(errors);
    g_free(p);
}

static void test_read_text_refuses_binary(Fixture *f, gconstpointer d)
{
    char *p = g_build_filename(f->work, "bin.dat", NULL);
    GError *err = NULL;
    (void)d;
    g_file_set_contents(p, "ab\0cd", 5, NULL);
    g_assert_null(fm_read_text(p, &err));
    g_assert_nonnull(err);
    g_clear_error(&err);
    g_free(p);
}

static void test_undo_nothing(Fixture *f, gconstpointer d)
{
    GError *err = NULL;
    (void)d;
    g_assert_false(fm_can_undo(f->ops));
    g_assert_null(fm_undo(f->ops, &err));
    g_clear_error(&err);
}

static void test_list_dir(Fixture *f, gconstpointer d)
{
    GPtrArray *items;
    (void)d;
    g_free(fm_create_folder(f->ops, f->work, "zdir", NULL));
    g_free(fm_create_file(f->ops, f->work, "a.txt", "12345", NULL));
    items = fm_list_dir(f->work, TRUE, NULL);
    g_assert_cmpuint(items->len, ==, 2);
    for (guint i = 0; i < items->len; i++) {
        FmFileInfo *info = g_ptr_array_index(items, i);
        if (!info->is_dir) {
            g_assert_cmpint(info->size, ==, 5);
            g_assert_cmpstr(info->type_name, ==, "TXT File");
        }
    }
    g_ptr_array_unref(items);
}

/* ----- scanning and search ---------------------------------------------------- */

static FmScan *make_tree(Fixture *f)
{
    char *docs = fm_create_folder(f->ops, f->work, "docs", NULL);
    char *deep = fm_create_folder(f->ops, docs, "deep", NULL);
    g_free(fm_create_file(f->ops, f->work, "readme.md", "12", NULL));
    g_free(fm_create_file(f->ops, docs, "report.pdf", "1234567890", NULL));
    g_free(fm_create_file(f->ops, deep, "Report-old.txt", "12345", NULL));
    g_free(docs);
    g_free(deep);
    return fm_scan(f->work, TRUE, 0, NULL, NULL, NULL);
}

static void test_scan_sizes(Fixture *f, gconstpointer d)
{
    FmScan *scan = make_tree(f);
    (void)d;
    g_assert_cmpint(scan->root->size, ==, 17);
    g_assert_cmpint(scan->root->n_files, ==, 3);
    g_assert_cmpint(scan->root->n_dirs, ==, 2);
    fm_scan_free(scan);
}

static void test_search_modes(Fixture *f, gconstpointer d)
{
    FmScan *scan = make_tree(f);
    FmCriteria c = {0};
    GPtrArray *r;
    char *txt[] = {".txt", NULL};
    (void)d;
    c.min_size = c.max_size = -1;

    c.name = "rep";
    c.match = FM_MATCH_STARTS_WITH;
    r = fm_scan_search(scan, &c);
    g_assert_cmpuint(r->len, ==, 2);
    g_ptr_array_unref(r);

    c.match = FM_MATCH_CONTAINS;
    c.name = "old";
    r = fm_scan_search(scan, &c);
    g_assert_cmpuint(r->len, ==, 1);
    g_ptr_array_unref(r);

    c.match = FM_MATCH_EXACT;
    c.name = "README.MD";
    r = fm_scan_search(scan, &c);
    g_assert_cmpuint(r->len, ==, 1);
    g_ptr_array_unref(r);

    c.name = NULL;
    c.extensions = txt;
    r = fm_scan_search(scan, &c);
    g_assert_cmpuint(r->len, ==, 1);
    g_ptr_array_unref(r);

    c.extensions = NULL;
    c.min_size = 6;
    r = fm_scan_search(scan, &c);
    g_assert_cmpuint(r->len, ==, 1);
    g_ptr_array_unref(r);

    c.min_size = -1;
    c.kind = FM_KIND_FOLDERS;
    r = fm_scan_search(scan, &c);
    g_assert_cmpuint(r->len, ==, 2);
    g_ptr_array_unref(r);
    fm_scan_free(scan);
}

static void test_largest_and_types(Fixture *f, gconstpointer d)
{
    FmScan *scan = make_tree(f);
    GPtrArray *top = fm_scan_largest(scan, 2), *types;
    (void)d;
    g_assert_cmpuint(top->len, ==, 2);
    g_assert_cmpstr(((FmDirNode *)g_ptr_array_index(top, 0))->name, ==, "report.pdf");
    g_ptr_array_unref(top);
    types = fm_scan_by_type(scan);
    g_assert_cmpuint(types->len, ==, 3);
    g_assert_cmpstr(((FmTypeTotal *)g_ptr_array_index(types, 0))->ext, ==, ".pdf");
    g_ptr_array_unref(types);
    fm_scan_free(scan);
}

static void test_scan_limit(Fixture *f, gconstpointer d)
{
    FmScan *scan;
    (void)d;
    fm_scan_free(make_tree(f));
    scan = fm_scan(f->work, TRUE, 2, NULL, NULL, NULL);
    g_assert_true(scan->truncated);
    fm_scan_free(scan);
}

static void test_parse_extensions(void)
{
    char **e = fm_parse_extensions("txt, .PDF  *.docx");
    g_assert_cmpuint(g_strv_length(e), ==, 3);
    g_assert_cmpstr(e[0], ==, ".txt");
    g_assert_cmpstr(e[1], ==, ".pdf");
    g_assert_cmpstr(e[2], ==, ".docx");
    g_strfreev(e);
    g_assert_null(fm_parse_extensions("  "));
}

/* ----- string search ------------------------------------------------------------ */

static const guint8 *sort_text; /* for the simple suffix sort below */

static int cmp_suffix(gconstpointer a, gconstpointer b)
{
    return strcmp((const char *)sort_text + *(const gint32 *)a, (const char *)sort_text + *(const gint32 *)b);
}

/* Random text from a tiny alphabet (lots of repeats = the hard cases), ending in 0. */
static guint8 *random_text(GRand *r, gint32 n, const char *alphabet)
{
    guint8 *t = g_malloc(n);
    gint32 k = (gint32)strlen(alphabet);
    for (gint32 i = 0; i < n - 1; i++)
        t[i] = (guint8)alphabet[g_rand_int_range(r, 0, k)];
    t[n - 1] = 0;
    return t;
}

static void test_suffix_array_matches_sorting(void)
{
    GRand *r = g_rand_new_with_seed(7);
    for (int round = 0; round < 300; round++) {
        gint32 n = g_rand_int_range(r, 1, 400);
        guint8 *text = random_text(r, n, round % 2 ? "ab" : "abc\x01");
        gint32 *sa = fm_suffix_array(text, n), *expect = g_new(gint32, n);
        for (gint32 i = 0; i < n; i++)
            expect[i] = i;
        sort_text = text;
        qsort(expect, (gsize)n, sizeof(gint32), (int (*)(const void *, const void *))cmp_suffix);
        g_assert_cmpmem(sa, sizeof(gint32) * (gsize)n, expect, sizeof(gint32) * (gsize)n);
        g_free(sa);
        g_free(expect);
        g_free(text);
    }
    g_rand_free(r);
}

static void test_suffix_range_counts(void)
{
    GRand *r = g_rand_new_with_seed(11);
    for (int round = 0; round < 200; round++) {
        gint32 n = g_rand_int_range(r, 2, 500), lo, hi, expect = 0;
        guint8 *text = random_text(r, n, "abc");
        gint32 *sa = fm_suffix_array(text, n);
        char pattern[5];
        int m = g_rand_int_range(r, 1, 5);
        for (int i = 0; i < m; i++)
            pattern[i] = "abc"[g_rand_int_range(r, 0, 3)];
        pattern[m] = '\0';
        for (gint32 i = 0; i + m < n; i++)
            expect += memcmp(text + i, pattern, (gsize)m) == 0;
        g_assert_cmpint(fm_suffix_range(text, sa, n, pattern, &lo, &hi), ==, expect);
        for (gint32 k = lo; k < hi; k++)
            g_assert_true(memcmp(text + sa[k], pattern, (gsize)m) == 0);
        g_free(sa);
        g_free(text);
    }
    g_rand_free(r);
}

static gssize naive_find(const char *y, gsize n, const char *x, gsize from, gboolean fold)
{
    gsize m = strlen(x);
    for (gsize j = from; j + m <= n; j++) {
        gsize i = 0;
        while (i < m && (fold ? g_ascii_tolower(y[j + i]) == g_ascii_tolower(x[i]) : y[j + i] == x[i]))
            i++;
        if (i == m)
            return (gssize)j;
    }
    return -1;
}

static void test_two_way_matches_naive(void)
{
    GRand *r = g_rand_new_with_seed(3);
    const char *alphabets[] = {"ab", "aAbB", "abcdefgh xyz", "aaaab"};
    for (int round = 0; round < 3000; round++) {
        const char *alpha = alphabets[round % 4];
        gsize n = (gsize)g_rand_int_range(r, 0, 300), m = (gsize)g_rand_int_range(r, 1, 12);
        char *y = (char *)random_text(r, (gint32)n + 1, alpha), *x = g_malloc(m + 1);
        gboolean fold = round % 3 == 0;
        FmFinder *f;
        /* half the time the pattern is cut out of the text, so there is a match */
        if (n >= m && round % 2) {
            memcpy(x, y + g_rand_int_range(r, 0, (gint32)(n - m + 1)), m);
        } else {
            for (gsize i = 0; i < m; i++)
                x[i] = alpha[g_rand_int_range(r, 0, (gint32)strlen(alpha))];
        }
        x[m] = '\0';
        f = fm_finder_new(x, fold);
        for (gsize from = 0; from <= n; from += 1 + n / 7)
            g_assert_cmpint(fm_finder_find(f, (const guint8 *)y, n, from), ==, naive_find(y, n, x, from, fold));
        fm_finder_free(f);
        g_free(x);
        g_free(y);
    }
    g_rand_free(r);
}

static void test_find_text_in_file(Fixture *f, gconstpointer d)
{
    char *a = g_build_filename(f->work, "notes.txt", NULL), *bin = g_build_filename(f->work, "data.bin", NULL);
    FmFinder *finder = fm_finder_new("Invoice", TRUE);
    FmTextHit hit;
    (void)d;
    g_file_set_contents(a, "first line\nsecond line\n  the INVOICE number 42  \nand another invoice\n", -1, NULL);
    g_file_set_contents(bin, "invoice\0\1\2", 10, NULL);
    g_assert_true(fm_file_find_text(finder, a, &hit, NULL));
    g_assert_cmpint(hit.line, ==, 3);
    g_assert_cmpstr(hit.preview, ==, "the INVOICE number 42");
    g_assert_cmpint(hit.count, ==, 2);
    g_free(hit.preview);
    g_assert_false(fm_file_find_text(finder, bin, &hit, NULL)); /* binary files are skipped */
    fm_finder_free(finder);
    g_free(a);
    g_free(bin);
}

static void test_contains_uses_index_correctly(Fixture *f, gconstpointer d)
{
    GRand *r = g_rand_new_with_seed(5);
    FmScan *scan;
    (void)d;
    for (int i = 0; i < 150; i++) {
        char name[16], *p;
        int len = g_rand_int_range(r, 1, 9);
        for (int k = 0; k < len; k++)
            name[k] = "abAB-"[g_rand_int_range(r, 0, 5)];
        g_snprintf(name + len, sizeof name - (gsize)len, "%d", i); /* unique */
        p = g_build_filename(f->work, name, NULL);
        g_file_set_contents(p, "x", -1, NULL);
        g_free(p);
    }
    scan = fm_scan(f->work, TRUE, 0, NULL, NULL, NULL);
    for (int round = 0; round < 200; round++) {
        char needle[4];
        int m = g_rand_int_range(r, 1, 4);
        FmCriteria c = {0};
        GPtrArray *got;
        guint expect = 0;
        for (int k = 0; k < m; k++)
            needle[k] = "abAB-1"[g_rand_int_range(r, 0, 6)];
        needle[m] = '\0';
        for (guint i = 0; i < scan->all->len; i++) {
            FmDirNode *n = g_ptr_array_index(scan->all, i);
            char *hay = g_utf8_casefold(n->name, -1), *nd = g_utf8_casefold(needle, -1);
            expect += strstr(hay, nd) != NULL;
            g_free(hay);
            g_free(nd);
        }
        c.name = needle;
        c.match = FM_MATCH_CONTAINS;
        c.min_size = c.max_size = -1;
        got = fm_scan_search(scan, &c);
        g_assert_cmpuint(got->len, ==, expect);
        g_ptr_array_unref(got);
    }
    fm_scan_free(scan);
    g_rand_free(r);
}

/* ----- Huffman --------------------------------------------------------------------- */

static void roundtrip(Fixture *f, const char *name, const char *data, gsize len)
{
    char *src = g_build_filename(f->work, name, NULL), *packed = g_strconcat(src, ".huf", NULL);
    char *back = g_strconcat(src, ".back", NULL), *got;
    gsize got_len;
    FmHuffStats *stats = NULL;
    GError *err = NULL;

    g_file_set_contents(src, data, (gssize)len, NULL);
    g_assert_true(fm_huffman_compress_file(src, packed, &stats, NULL, &err));
    g_assert_no_error(err);
    g_assert_cmpint(stats->original_size, ==, (gint64)len);
    g_assert_true(fm_huffman_extract_file(packed, back, NULL, &err));
    g_assert_no_error(err);
    g_assert_true(g_file_get_contents(back, &got, &got_len, NULL));
    g_assert_cmpmem(got, got_len, data, len);
    g_free(got);
    fm_huff_stats_free(stats);
    g_free(src);
    g_free(packed);
    g_free(back);
}

static void test_huffman_roundtrip(Fixture *f, gconstpointer d)
{
    GRand *r = g_rand_new_with_seed(1);
    GString *text = g_string_new(NULL);
    char *random = g_malloc(300000);
    (void)d;
    roundtrip(f, "empty.txt", "", 0);
    roundtrip(f, "one.txt", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaa", 29);
    roundtrip(f, "two.txt", "ab", 2);
    for (int i = 0; i < 300000; i++)
        random[i] = (char)g_rand_int_range(r, 0, 256);
    roundtrip(f, "random.bin", random, 300000);
    /* skewed counts give very long codes */
    for (int k = 0; k < 20; k++)
        for (int i = 0; i < (1 << (k / 2)); i++)
            g_string_append_c(text, (char)('a' + k));
    roundtrip(f, "skewed.txt", text->str, text->len);
    g_string_free(text, TRUE);
    g_free(random);
    g_rand_free(r);
}

static void test_huffman_shrinks_text(Fixture *f, gconstpointer d)
{
    char *src = g_build_filename(f->work, "story.txt", NULL), *packed, *back;
    GString *text = g_string_new(NULL);
    FmHuffStats *stats = NULL;
    (void)d;
    for (int i = 0; i < 2000; i++)
        g_string_append(text, "the quick brown fox jumps over the lazy dog. ");
    g_file_set_contents(src, text->str, (gssize)text->len, NULL);
    packed = fm_huffman_compress(src, &stats, NULL, NULL);
    g_assert_nonnull(packed);
    g_assert_true(g_str_has_suffix(packed, "story.txt.huf"));
    g_assert_cmpint(stats->packed_size, <, stats->original_size * 6 / 10);
    g_assert_cmpfloat(stats->bits_per_byte, <, 5.0);
    g_assert_cmpstr(((FmHuffCode *)g_ptr_array_index(stats->codes, 0))->code, !=, NULL);
    /* the original is still there, so Extract picks a new name */
    back = fm_huffman_extract(packed, NULL, NULL);
    g_assert_true(g_str_has_suffix(back, "story (2).txt"));
    fm_huff_stats_free(stats);
    g_string_free(text, TRUE);
    g_free(src);
    g_free(packed);
    g_free(back);
}

static void test_huffman_rejects_bad_files(Fixture *f, gconstpointer d)
{
    char *plain = g_build_filename(f->work, "plain.txt", NULL), *packed = g_build_filename(f->work, "x.huf", NULL);
    char *out = g_build_filename(f->work, "out", NULL), *data;
    gsize len;
    GError *err = NULL;
    (void)d;
    g_file_set_contents(plain, "hello there, general kenobi", -1, NULL);
    g_assert_false(fm_huffman_extract_file(plain, out, NULL, &err));
    g_assert_nonnull(strstr(err->message, "not a file made with Compress"));
    g_clear_error(&err);
    g_assert_true(fm_huffman_compress_file(plain, packed, NULL, NULL, NULL));
    g_file_get_contents(packed, &data, &len, NULL);
    g_file_set_contents(packed, data, (gssize)len - 3, NULL); /* cut off the end */
    g_assert_false(fm_huffman_extract_file(packed, out, NULL, &err));
    g_assert_nonnull(strstr(err->message, "damaged"));
    g_assert_false(g_file_test(out, G_FILE_TEST_EXISTS)); /* no half file left */
    g_clear_error(&err);
    g_free(data);
    g_free(plain);
    g_free(packed);
    g_free(out);
}

/* ----- text compare --------------------------------------------------------------------- */

static void test_diff_known(void)
{
    char *a[] = {"a", "b", "c", "d", NULL}, *b[] = {"a", "c", "d", "e", NULL};
    const FmDiffKind want[] = {FM_DIFF_SAME, FM_DIFF_REMOVED, FM_DIFF_SAME, FM_DIFF_SAME, FM_DIFF_ADDED};
    GArray *d = fm_diff_lines(a, 4, b, 4, NULL, NULL);
    g_assert_cmpuint(d->len, ==, 5);
    for (guint i = 0; i < d->len; i++)
        g_assert_cmpint(g_array_index(d, FmDiffLine, i).kind, ==, want[i]);
    g_array_unref(d);
}

static void test_diff_is_a_longest_common_subsequence(void)
{
    GRand *r = g_rand_new_with_seed(9);
    const char *words[] = {"apple", "pear", "fig", "kiwi"};
    for (int round = 0; round < 400; round++) {
        gint32 n = g_rand_int_range(r, 0, 40), m = g_rand_int_range(r, 0, 40), same = 0, ia = 0, ib = 0;
        char **a = g_new0(char *, n + 1), **b = g_new0(char *, m + 1);
        GArray *d;
        for (gint32 i = 0; i < n; i++)
            a[i] = g_strdup(words[g_rand_int_range(r, 0, 4)]);
        for (gint32 i = 0; i < m; i++)
            b[i] = g_strdup(words[g_rand_int_range(r, 0, 4)]);
        d = fm_diff_lines(a, n, b, m, NULL, NULL);
        /* every line of both files appears once, in order, and "same" lines really are equal */
        for (guint i = 0; i < d->len; i++) {
            FmDiffLine l = g_array_index(d, FmDiffLine, i);
            if (l.kind != FM_DIFF_ADDED)
                g_assert_cmpint(l.a, ==, ia++);
            if (l.kind != FM_DIFF_REMOVED)
                g_assert_cmpint(l.b, ==, ib++);
            if (l.kind == FM_DIFF_SAME) {
                g_assert_cmpstr(a[l.a], ==, b[l.b]);
                same++;
            }
        }
        g_assert_cmpint(ia, ==, n);
        g_assert_cmpint(ib, ==, m);
        g_assert_cmpint(same, ==, fm_lcs_length_simple(a, n, b, m)); /* and it is the longest */
        g_array_unref(d);
        g_strfreev(a);
        g_strfreev(b);
    }
    g_rand_free(r);
}

static void test_diff_files(Fixture *f, gconstpointer d)
{
    char *a = g_build_filename(f->work, "a.txt", NULL), *b = g_build_filename(f->work, "b.txt", NULL);
    FmDiff *diff;
    (void)d;
    g_file_set_contents(a, "one\r\ntwo\r\nthree\r\n", -1, NULL);
    g_file_set_contents(b, "one\nthree\nfour\n", -1, NULL);
    diff = fm_diff_files(a, b, NULL, NULL);
    g_assert_cmpint(diff->na, ==, 3);
    g_assert_cmpint(diff->same, ==, 2);
    g_assert_cmpint(diff->removed, ==, 1);
    g_assert_cmpint(diff->added, ==, 1);
    fm_diff_free(diff);
    g_free(a);
    g_free(b);
}

#define FIX(name, fn) g_test_add(name, Fixture, NULL, setup, fn, teardown)

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/ds/stack", test_stack);
    g_test_add_func("/ds/ring-drops-oldest", test_ring_drops_oldest);
    g_test_add_func("/ds/trie-prefix", test_trie_prefix);
    g_test_add_func("/ds/lru", test_lru);
    g_test_add_func("/ds/heap-keeps-largest", test_heap_keeps_largest);
    g_test_add_func("/history/back-forward", test_history);
    g_test_add_func("/util/validate-name", test_validate_name);
    g_test_add_func("/util/format-size", test_format_size);
    g_test_add_func("/scan/parse-extensions", test_parse_extensions);
    FIX("/util/unique-path", test_unique_path);
    FIX("/ops/create-write-read", test_create_write_read);
    FIX("/ops/create-rejects-bad-and-duplicate", test_create_rejects_bad_and_duplicate);
    FIX("/ops/rename-and-undo", test_rename_and_undo);
    FIX("/ops/copy-same-folder-numbers", test_copy_same_folder_numbers);
    FIX("/ops/copy-folder-into-itself-refused", test_copy_folder_into_itself_refused);
    FIX("/ops/move-and-undo", test_move_and_undo);
    FIX("/ops/delete-to-bin-and-undo", test_delete_to_bin_and_undo);
    FIX("/ops/undo-delete-after-items-left-bin", test_undo_delete_after_items_left_bin);
    FIX("/bin/restore-does-not-overwrite", test_bin_restore_does_not_overwrite);
    FIX("/bin/survives-reopen", test_bin_survives_reopen);
    FIX("/ops/delete-permanently-readonly", test_delete_permanently_readonly);
    FIX("/ops/read-text-refuses-binary", test_read_text_refuses_binary);
    FIX("/ops/undo-nothing", test_undo_nothing);
    FIX("/ops/list-dir", test_list_dir);
    FIX("/scan/sizes", test_scan_sizes);
    FIX("/scan/search-modes", test_search_modes);
    FIX("/scan/largest-and-types", test_largest_and_types);
    FIX("/scan/limit", test_scan_limit);
    g_test_add_func("/strsearch/suffix-array-matches-sorting", test_suffix_array_matches_sorting);
    g_test_add_func("/strsearch/suffix-range-counts", test_suffix_range_counts);
    g_test_add_func("/strsearch/two-way-matches-naive", test_two_way_matches_naive);
    FIX("/strsearch/find-text-in-file", test_find_text_in_file);
    FIX("/scan/contains-uses-index-correctly", test_contains_uses_index_correctly);
    FIX("/huffman/roundtrip", test_huffman_roundtrip);
    FIX("/huffman/shrinks-text", test_huffman_shrinks_text);
    FIX("/huffman/rejects-bad-files", test_huffman_rejects_bad_files);
    g_test_add_func("/diff/known", test_diff_known);
    g_test_add_func("/diff/is-a-longest-common-subsequence", test_diff_is_a_longest_common_subsequence);
    FIX("/diff/files", test_diff_files);
    return g_test_run();
}
