/* window.c - the main window (see window.h). */
#include "window.h"

#include <string.h>

#include "dialogs.h"
#include "item.h"
#include "util.h"

#ifdef G_OS_WIN32
#include <windows.h>
#endif

/* Opened in the built-in editor on double-click; everything else opens in its Windows default app. */
#define TEXT_EXTENSIONS                                                                               \
    " .txt .md .log .csv .json .xml .yaml .yml .ini .cfg .conf .py .c .h .cpp .java .js .ts .html " \
    ".css .sql .bat .ps1 .sh .toml "

#define REFRESH_DELAY_MS 400

static void fill_quick_access(FmWindow *win);
static GtkSorter *column_sorter(GCompareDataFunc cmp);

/* ===== settings (remembered between runs) ======================================= */

static void load_settings(FmWindow *win)
{
    char *dir = g_build_filename(g_get_user_config_dir(), "FileManagerC", NULL);
    g_mkdir_with_parents(dir, 0700);
    win->settings_path = g_build_filename(dir, "settings.ini", NULL);
    win->settings = g_key_file_new();
    g_key_file_load_from_file(win->settings, win->settings_path, G_KEY_FILE_NONE, NULL);
    win->show_hidden = g_key_file_get_boolean(win->settings, "main", "show_hidden", NULL);
    g_free(dir);
}

static void save_settings(FmWindow *win)
{
    int w, h;
    gtk_window_get_default_size(win->window, &w, &h);
    g_key_file_set_string(win->settings, "main", "last_folder", win->history->current);
    g_key_file_set_boolean(win->settings, "main", "show_hidden", win->show_hidden);
    g_key_file_set_integer(win->settings, "main", "width", w);
    g_key_file_set_integer(win->settings, "main", "height", h);
    g_key_file_set_boolean(win->settings, "main", "maximized", gtk_window_is_maximized(win->window));
    g_key_file_save_to_file(win->settings, win->settings_path, NULL);
}

/* ===== small helpers =========================================================== */

static GAction *find_action(FmWindow *win, const char *name)
{
    return g_action_map_lookup_action(G_ACTION_MAP(win->window), name);
}

static void enable(FmWindow *win, const char *name, gboolean on)
{
    GAction *a = find_action(win, name);
    if (a)
        g_simple_action_set_enabled(G_SIMPLE_ACTION(a), on);
}

static guint list_count(gpointer model)
{
    return g_list_model_get_n_items(G_LIST_MODEL(model));
}

/* Shows a short message in the status bar for a few seconds. */
static gboolean clear_toast(gpointer data)
{
    FmWindow *win = data;
    if (!win->busy)
        gtk_label_set_text(win->busy_label, "");
    return G_SOURCE_REMOVE;
}

static void toast(FmWindow *win, const char *text)
{
    gtk_label_set_text(win->busy_label, text);
    g_timeout_add_seconds(5, clear_toast, win);
}

/* ===== columns ================================================================== */

static char *col_name(FmItem *i)
{
    return g_strdup_printf("%s  %s", fm_emoji_for(i->info->name, i->info->is_dir), i->info->name);
}

static char *col_size(FmItem *i)
{
    return i->info->is_dir ? g_strdup("") : fm_format_size(i->info->size);
}

static char *col_type(FmItem *i)
{
    return g_strdup(i->info->type_name);
}

static char *col_modified(FmItem *i)
{
    return fm_format_time(i->info->modified);
}

static char *col_created(FmItem *i)
{
    return fm_format_time(i->info->created);
}

#define CMP(a, b) ((a) < (b) ? -1 : (a) > (b) ? 1 : 0)

static int cmp_name(gconstpointer a, gconstpointer b, gpointer d)
{
    char *ka = g_utf8_collate_key_for_filename(FM_ITEM((gpointer)a)->info->name, -1); /* "file2" < "file10" */
    char *kb = g_utf8_collate_key_for_filename(FM_ITEM((gpointer)b)->info->name, -1);
    int r = strcmp(ka, kb);
    (void)d;
    g_free(ka);
    g_free(kb);
    return r;
}

static int cmp_size(gconstpointer a, gconstpointer b, gpointer d)
{
    int r = CMP(FM_ITEM((gpointer)a)->info->size, FM_ITEM((gpointer)b)->info->size);
    return r ? r : cmp_name(a, b, d);
}

static int cmp_type(gconstpointer a, gconstpointer b, gpointer d)
{
    int r = g_utf8_collate(FM_ITEM((gpointer)a)->info->type_name, FM_ITEM((gpointer)b)->info->type_name);
    return r ? r : cmp_name(a, b, d);
}

static int cmp_modified(gconstpointer a, gconstpointer b, gpointer d)
{
    int r = CMP(FM_ITEM((gpointer)a)->info->modified, FM_ITEM((gpointer)b)->info->modified);
    return r ? r : cmp_name(a, b, d);
}

static int cmp_created(gconstpointer a, gconstpointer b, gpointer d)
{
    int r = CMP(FM_ITEM((gpointer)a)->info->created, FM_ITEM((gpointer)b)->info->created);
    return r ? r : cmp_name(a, b, d);
}

/* Folders above files whichever column / direction is used. */
static int cmp_folders_first(gconstpointer a, gconstpointer b, gpointer d)
{
    (void)d;
    return CMP(!FM_ITEM((gpointer)a)->info->is_dir, !FM_ITEM((gpointer)b)->info->is_dir);
}

static GtkSorter *column_sorter(GCompareDataFunc cmp)
{
    return GTK_SORTER(gtk_custom_sorter_new(cmp, NULL, NULL));
}

/* Quick filter: rows whose name contains the text in the filter box. */
static gboolean filter_func(gpointer object, gpointer data)
{
    FmWindow *win = data;
    const char *text = gtk_editable_get_text(GTK_EDITABLE(win->filter_entry));
    char *needle, *hay;
    gboolean hit;

    if (text == NULL || *text == '\0')
        return TRUE;
    needle = g_utf8_casefold(text, -1);
    hay = g_utf8_casefold(FM_ITEM(object)->info->name, -1);
    hit = strstr(hay, needle) != NULL;
    g_free(needle);
    g_free(hay);
    return hit;
}

static void filter_changed(GtkEditable *e, FmWindow *win)
{
    (void)e;
    gtk_filter_changed(GTK_FILTER(win->filter), GTK_FILTER_CHANGE_DIFFERENT);
    fm_window_update_state(win);
}

/* ===== selection ================================================================= */

GPtrArray *fm_window_selected(FmWindow *win)
{
    GPtrArray *out = g_ptr_array_new();
    GtkBitset *set = gtk_selection_model_get_selection(GTK_SELECTION_MODEL(win->selection));
    GtkBitsetIter it;
    guint pos;

    if (gtk_bitset_iter_init_first(&it, set, &pos)) {
        do {
            FmItem *item = g_list_model_get_item(G_LIST_MODEL(win->selection), pos);
            if (item) {
                g_ptr_array_add(out, item->info);
                g_object_unref(item); /* still held by the store */
            }
        } while (gtk_bitset_iter_next(&it, &pos));
    }
    gtk_bitset_unref(set);
    return out;
}

static void select_paths(FmWindow *win, char **paths)
{
    GtkSelectionModel *sel = GTK_SELECTION_MODEL(win->selection);
    guint n = list_count(win->selection);
    gint first = -1;

    if (paths == NULL || *paths == NULL)
        return;
    gtk_selection_model_unselect_all(sel);
    for (guint pos = 0; pos < n; pos++) {
        FmItem *item = g_list_model_get_item(G_LIST_MODEL(win->selection), pos);
        for (char **p = paths; *p; p++)
            if (fm_same_path(item->info->path, *p)) {
                gtk_selection_model_select_item(sel, pos, FALSE);
                if (first < 0)
                    first = (gint)pos;
                break;
            }
        g_object_unref(item);
    }
    if (first >= 0)
        gtk_column_view_scroll_to(win->view, (guint)first, NULL, GTK_LIST_SCROLL_FOCUS, NULL);
}

static void selection_changed(GtkSelectionModel *m, guint pos, guint n, FmWindow *win)
{
    (void)m;
    (void)pos;
    (void)n;
    fm_window_update_state(win);
}

void fm_window_update_state(FmWindow *win)
{
    GPtrArray *sel = fm_window_selected(win);
    gboolean one = sel->len == 1, any = sel->len > 0, busy = win->busy;
    gboolean one_file = one && !((FmFileInfo *)g_ptr_array_index(sel, 0))->is_dir;
    gboolean one_dir = one && !one_file;
    guint total = list_count(win->store), shown = list_count(win->filtered), folders = 0;
    char *text;

    enable(win, "back", fm_history_can_back(win->history));
    enable(win, "forward", fm_history_can_forward(win->history));
    enable(win, "up", !fm_is_root(win->history->current));
    enable(win, "cut", any && !busy);
    enable(win, "copy", any && !busy);
    enable(win, "delete", any && !busy);
    enable(win, "delete-permanently", any && !busy);
    enable(win, "rename", one && !busy);
    enable(win, "open", one);
    enable(win, "edit", one_file);
    enable(win, "open-default", one);
    enable(win, "tree-view-selected", one_dir);
    {
        /* Compress: files only. Extract: only .huf files. Compare: one or two files. */
        gboolean all_files = any, all_packed = any;
        for (guint i = 0; i < sel->len; i++) {
            FmFileInfo *info = g_ptr_array_index(sel, i);
            all_files = all_files && !info->is_dir;
            all_packed = all_packed && !info->is_dir && fm_huffman_is_packed(info->name);
        }
        enable(win, "compress", all_files && !busy);
        enable(win, "extract", all_packed && !busy);
        enable(win, "compare", all_files && sel->len <= 2);
    }
    enable(win, "paste", win->clipboard != NULL && !busy);
    enable(win, "new-file", !busy);
    enable(win, "new-folder", !busy);
    if (!busy) {
        /* the undo history is only touched by the worker thread while busy */
        const char *what = fm_undo_description(win->ops);
        enable(win, "undo", what != NULL);
        text = what ? g_strdup_printf("Undo: %s (Ctrl+Z)", what) : g_strdup("Nothing to undo");
        gtk_widget_set_tooltip_text(g_object_get_data(G_OBJECT(win->window), "undo-button"), text);
        g_free(text);
    } else {
        enable(win, "undo", FALSE);
    }

    for (guint i = 0; i < total; i++) {
        FmItem *item = g_list_model_get_item(G_LIST_MODEL(win->store), i);
        folders += item->info->is_dir;
        g_object_unref(item);
    }
    if (shown != total)
        text = g_strdup_printf("%u items (%u folders, %u files)  -  %u match the filter", total, folders,
                               total - folders, shown);
    else
        text = g_strdup_printf("%u items (%u folders, %u files)", total, folders, total - folders);
    gtk_label_set_text(win->status_items, text);
    g_free(text);

    if (any) {
        gint64 size = 0;
        char *sz;
        for (guint i = 0; i < sel->len; i++) {
            FmFileInfo *info = g_ptr_array_index(sel, i);
            if (!info->is_dir)
                size += info->size;
        }
        sz = fm_format_size(size);
        text = size ? g_strdup_printf("%u selected  (%s)", sel->len, sz) : g_strdup_printf("%u selected", sel->len);
        gtk_label_set_text(win->status_selection, text);
        g_free(text);
        g_free(sz);
    } else {
        gtk_label_set_text(win->status_selection, "");
    }
    text = g_strdup_printf("\xE2\x99\xBB Bin: %u item(s)", fm_bin_count(win->ops->bin));
    gtk_label_set_text(win->status_bin, text);
    g_free(text);
    gtk_widget_set_visible(win->empty_label, total == 0);
    g_ptr_array_unref(sel);
}

/* ===== navigation ================================================================ */

static gboolean refresh_timeout_cb(gpointer data)
{
    FmWindow *win = data;
    win->refresh_timeout = 0;
    if (!win->busy)
        fm_window_refresh(win);
    return G_SOURCE_REMOVE;
}

static void folder_changed(GFileMonitor *m, GFile *f, GFile *other, GFileMonitorEvent ev, FmWindow *win)
{
    (void)m;
    (void)f;
    (void)other;
    (void)ev;
    /* many events arrive in a burst (e.g. copying 100 files): refresh once after they settle */
    if (win->refresh_timeout == 0)
        win->refresh_timeout = g_timeout_add(REFRESH_DELAY_MS, refresh_timeout_cb, win);
}

static void watch_folder(FmWindow *win, const char *path)
{
    GFile *file;
    if (win->monitor) {
        g_file_monitor_cancel(win->monitor);
        g_clear_object(&win->monitor);
    }
    file = g_file_new_for_path(path);
    win->monitor = g_file_monitor_directory(file, G_FILE_MONITOR_WATCH_MOVES, NULL, NULL);
    if (win->monitor)
        g_signal_connect(win->monitor, "changed", G_CALLBACK(folder_changed), win);
    g_object_unref(file);
}

/* TRUE if the store already shows exactly these items (nothing to redraw). */
static gboolean same_listing(FmWindow *win, GPtrArray *items)
{
    guint n = list_count(win->store);
    gboolean same = n == items->len;
    for (guint i = 0; same && i < n; i++) {
        FmItem *item = g_list_model_get_item(G_LIST_MODEL(win->store), i);
        same = fm_file_info_equal(item->info, g_ptr_array_index(items, i));
        g_object_unref(item);
    }
    return same;
}

gboolean fm_window_navigate(FmWindow *win, const char *path, gboolean record, char **select)
{
    char *norm = fm_normalize(path);
    GError *err = NULL;
    GPtrArray *items;
    char *title, *base;
    gboolean other_folder = win->shown_path == NULL || strcmp(win->shown_path, norm) != 0;

    if (!g_file_test(norm, G_FILE_TEST_IS_DIR)) {
        char *msg = g_strdup_printf("The folder '%s' does not exist \xF0\x9F\xA4\x94", norm);
        fm_alert(win->window, "Folder not found", msg);
        gtk_editable_set_text(GTK_EDITABLE(win->address), win->history->current);
        g_free(msg);
        g_free(norm);
        return FALSE;
    }
    items = fm_list_dir(norm, win->show_hidden, &err);
    if (items == NULL) {
        fm_alert(win->window, "Can't open that folder", err->message);
        gtk_editable_set_text(GTK_EDITABLE(win->address), win->history->current);
        g_error_free(err);
        g_free(norm);
        return FALSE;
    }
    if (record)
        fm_history_visit(win->history, norm);
    else
        fm_history_set_current(win->history, norm);

    if (other_folder || !same_listing(win, items)) {
        /* A watcher refresh that finds nothing changed leaves the list alone (scroll, focus, selection). */
        gpointer *rows = g_new(gpointer, items->len);
        for (guint i = 0; i < items->len; i++)
            rows[i] = fm_item_new_info(g_ptr_array_index(items, i)); /* the item takes the info */
        g_ptr_array_set_free_func(items, NULL);
        g_list_store_splice(win->store, 0, list_count(win->store), rows, items->len);
        for (guint i = 0; i < items->len; i++)
            g_object_unref(rows[i]);
        g_free(rows);
        g_free(win->shown_path);
        win->shown_path = g_strdup(norm);
    }
    g_ptr_array_unref(items);
    if (other_folder)
        watch_folder(win, norm);

    gtk_editable_set_text(GTK_EDITABLE(win->address), norm);
    base = fm_is_root(norm) ? g_strdup(norm) : g_path_get_basename(norm);
    title = g_strdup_printf("%s - File Manager Pro", base);
    gtk_window_set_title(win->window, title);
    g_free(title);
    g_free(base);
    fill_quick_access(win);
    select_paths(win, select);
    fm_window_update_state(win);
    g_free(norm);
    return TRUE;
}

void fm_window_refresh(FmWindow *win)
{
    GPtrArray *sel = fm_window_selected(win);
    char **keep = g_new0(char *, sel->len + 1);
    char *path = g_strdup(win->history->current);

    for (guint i = 0; i < sel->len; i++)
        keep[i] = g_strdup(((FmFileInfo *)g_ptr_array_index(sel, i))->path);
    g_ptr_array_unref(sel);

    /* The open folder was deleted or renamed elsewhere: climb to the nearest one that exists. */
    while (!g_file_test(path, G_FILE_TEST_IS_DIR)) {
        char *parent = g_path_get_dirname(path);
        if (strcmp(parent, path) == 0) {
            g_free(parent);
            parent = g_strdup(g_get_home_dir());
            g_free(path);
            path = parent;
            break;
        }
        g_free(path);
        path = parent;
    }
    fm_window_navigate(win, path, FALSE, keep);
    g_strfreev(keep);
    g_free(path);
}

void fm_window_show_path(FmWindow *win, const char *path)
{
    char *parent = g_path_get_dirname(path);
    char *select[] = {(char *)path, NULL};

    if (fm_is_root(path) || strcmp(parent, path) == 0)
        fm_window_navigate(win, path, TRUE, NULL);
    else
        fm_window_navigate(win, parent, TRUE, select);
    g_free(parent);
    gtk_window_present(win->window);
}

static void go_up(FmWindow *win)
{
    char *parent;
    char *select[] = {win->history->current, NULL};
    if (fm_is_root(win->history->current))
        return;
    parent = g_path_get_dirname(win->history->current);
    select[0] = g_strdup(win->history->current);
    fm_window_navigate(win, parent, TRUE, select);
    g_free(select[0]);
    g_free(parent);
}

static char *expand_text(const char *text)
{
    char *t = g_strstrip(g_strdup(text));
    size_t len = strlen(t);

    if (len >= 2 && t[0] == '"' && t[len - 1] == '"') { /* "C:\some path" pasted with quotes */
        memmove(t, t + 1, len - 2);
        t[len - 2] = '\0';
    }
    if (t[0] == '~') {
        char *h = g_strconcat(g_get_home_dir(), t + 1, NULL);
        g_free(t);
        t = h;
    }
#ifdef G_OS_WIN32
    {
        /* %TEMP%, %USERPROFILE%... */
        wchar_t *w = g_utf8_to_utf16(t, -1, NULL, NULL, NULL), buf[32768];
        if (w && ExpandEnvironmentStringsW(w, buf, G_N_ELEMENTS(buf)) > 0) {
            char *e = g_utf16_to_utf8(buf, -1, NULL, NULL, NULL);
            if (e) {
                g_free(t);
                t = e;
            }
        }
        g_free(w);
    }
#endif
    return t;
}

static void address_activated(GtkEntry *entry, FmWindow *win)
{
    char *path = expand_text(gtk_editable_get_text(GTK_EDITABLE(entry)));
    if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
        fm_window_show_path(win, path);
    else
        fm_window_navigate(win, path, TRUE, NULL);
    g_free(path);
}

/* ===== left side: quick access and folder tree ================================== */

static GPtrArray *drive_roots(void)
{
    GPtrArray *drives = g_ptr_array_new_with_free_func(g_free);
#ifdef G_OS_WIN32
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; i++)
        if (mask & (1u << i))
            g_ptr_array_add(drives, g_strdup_printf("%c:\\", 'A' + i));
#else
    g_ptr_array_add(drives, g_strdup("/"));
#endif
    return drives;
}

static void add_place(FmWindow *win, const char *label, const char *path)
{
    GtkWidget *row_label = gtk_label_new(label);
    gtk_label_set_xalign(GTK_LABEL(row_label), 0);
    gtk_widget_set_tooltip_text(row_label, path);
    gtk_list_box_append(win->quick, row_label);
    g_object_set_data_full(G_OBJECT(gtk_widget_get_parent(row_label)), "path", g_strdup(path), g_free);
}

static void fill_quick_access(FmWindow *win)
{
    static const struct {
        const char *emoji;
        const char *name;
        GUserDirectory dir;
    } places[] = {
        {"\xF0\x9F\x96\xA5\xEF\xB8\x8F", "Desktop", G_USER_DIRECTORY_DESKTOP},
        {"\xF0\x9F\x93\x84", "Documents", G_USER_DIRECTORY_DOCUMENTS},
        {"\xE2\xAC\x87\xEF\xB8\x8F", "Downloads", G_USER_DIRECTORY_DOWNLOAD},
        {"\xF0\x9F\x96\xBC\xEF\xB8\x8F", "Pictures", G_USER_DIRECTORY_PICTURES},
        {"\xF0\x9F\x8E\xB5", "Music", G_USER_DIRECTORY_MUSIC},
        {"\xF0\x9F\x8E\xAC", "Videos", G_USER_DIRECTORY_VIDEOS},
    };
    GHashTable *seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    GPtrArray *drives = drive_roots(), *recent;
    char *label;
    int added = 0;

    gtk_list_box_remove_all(win->quick);
    add_place(win, "\xF0\x9F\x8F\xA0 Home", g_get_home_dir());
    g_hash_table_add(seen, g_utf8_casefold(g_get_home_dir(), -1));
    for (guint i = 0; i < G_N_ELEMENTS(places); i++) {
        const char *p = g_get_user_special_dir(places[i].dir);
        if (p && g_file_test(p, G_FILE_TEST_IS_DIR)) {
            label = g_strdup_printf("%s %s", places[i].emoji, places[i].name);
            add_place(win, label, p);
            g_hash_table_add(seen, g_utf8_casefold(p, -1));
            g_free(label);
        }
    }
    for (guint i = 0; i < drives->len; i++) {
        const char *d = g_ptr_array_index(drives, i);
        label = g_strdup_printf("\xF0\x9F\x92\xBE Drive %.2s", d);
        add_place(win, label, d);
        g_hash_table_add(seen, g_utf8_casefold(d, -1));
        g_free(label);
    }
    /* recently visited (LRU cache), skipping the current folder and the places above */
    recent = fm_history_recent(win->history);
    for (guint i = 1; i < recent->len && added < 5; i++) {
        const char *p = g_ptr_array_index(recent, i);
        char *key = g_utf8_casefold(p, -1), *base;
        if (!g_hash_table_contains(seen, key) && g_file_test(p, G_FILE_TEST_IS_DIR)) {
            base = g_path_get_basename(p);
            label = g_strdup_printf("\xF0\x9F\x95\x98 Recent: %s", base);
            add_place(win, label, p);
            g_free(label);
            g_free(base);
            added++;
        }
        g_free(key);
    }
    g_ptr_array_unref(recent);
    g_ptr_array_unref(drives);
    g_hash_table_destroy(seen);
}

static void quick_activated(GtkListBox *box, GtkListBoxRow *row, FmWindow *win)
{
    const char *path = g_object_get_data(G_OBJECT(row), "path");
    (void)box;
    if (path)
        fm_window_navigate(win, path, TRUE, NULL);
}

/* Sub-folders of a folder in the tree; NULL means "no arrow". Lists folders
 * only and only when the tree needs them, so big disks stay fast. */
static GListModel *tree_children(gpointer object, gpointer data)
{
    FmItem *item = object;
    GFile *dir = g_file_new_for_path(item->info->path);
    GFileEnumerator *en = g_file_enumerate_children(dir, "standard::name,standard::type,standard::is-hidden",
                                                    G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
    GPtrArray *names;
    GListStore *store;
    GFileInfo *gi;
    (void)data;

    g_object_unref(dir);
    if (en == NULL)
        return NULL;
    names = g_ptr_array_new_with_free_func(g_free);
    while ((gi = g_file_enumerator_next_file(en, NULL, NULL)) != NULL) {
        if (fm_info_type(gi) == G_FILE_TYPE_DIRECTORY && !fm_info_hidden(gi))
            g_ptr_array_add(names, g_strdup(g_file_info_get_name(gi)));
        g_object_unref(gi);
    }
    g_object_unref(en);
    if (names->len == 0) {
        g_ptr_array_unref(names);
        return NULL;
    }
    g_ptr_array_sort_values(names, (GCompareFunc)g_ascii_strcasecmp);
    store = g_list_store_new(FM_TYPE_ITEM);
    for (guint i = 0; i < names->len; i++) {
        FmFileInfo *info = g_new0(FmFileInfo, 1);
        info->name = g_strdup(g_ptr_array_index(names, i));
        info->path = g_build_filename(item->info->path, info->name, NULL);
        info->is_dir = TRUE;
        info->type_name = g_strdup("Folder");
        info->ext = g_strdup("");
        FmItem *child = fm_item_new_info(info);
        g_list_store_append(store, child);
        g_object_unref(child);
    }
    g_ptr_array_unref(names);
    return G_LIST_MODEL(store);
}

static char *tree_label(FmItem *i)
{
    if (fm_is_root(i->info->path))
        return g_strdup_printf("\xF0\x9F\x92\xBE %s", i->info->path);
    return g_strdup_printf("\xF0\x9F\x93\x81 %s", i->info->name);
}

static void tree_setup(GtkSignalListItemFactory *f, GtkListItem *li, gpointer d)
{
    GtkWidget *exp = gtk_tree_expander_new(), *label = gtk_label_new(NULL);
    (void)f;
    (void)d;
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_tree_expander_set_child(GTK_TREE_EXPANDER(exp), label);
    gtk_tree_expander_set_indent_for_icon(GTK_TREE_EXPANDER(exp), TRUE);
    gtk_list_item_set_child(li, exp);
}

static void tree_bind(GtkSignalListItemFactory *f, GtkListItem *li, gpointer d)
{
    GtkWidget *exp = gtk_list_item_get_child(li);
    GtkTreeListRow *row = gtk_list_item_get_item(li);
    FmItem *item = gtk_tree_list_row_get_item(row);
    char *text = tree_label(item);
    (void)f;
    (void)d;
    gtk_tree_expander_set_list_row(GTK_TREE_EXPANDER(exp), row);
    gtk_label_set_text(GTK_LABEL(gtk_tree_expander_get_child(GTK_TREE_EXPANDER(exp))), text);
    gtk_widget_set_tooltip_text(exp, item->info->path);
    g_free(text);
    g_object_unref(item);
}

static void tree_activated(GtkListView *view, guint pos, FmWindow *win)
{
    GtkTreeListRow *row = g_list_model_get_item(G_LIST_MODEL(gtk_list_view_get_model(view)), pos);
    FmItem *item = gtk_tree_list_row_get_item(row);
    fm_window_navigate(win, item->info->path, TRUE, NULL);
    gtk_tree_list_row_set_expanded(row, TRUE);
    g_object_unref(item);
    g_object_unref(row);
}

static GtkWidget *build_folder_tree(FmWindow *win)
{
    GListStore *roots = g_list_store_new(FM_TYPE_ITEM);
    GPtrArray *drives = drive_roots();
    GtkTreeListModel *tree;
    GtkSingleSelection *sel;
    GtkListItemFactory *factory = gtk_signal_list_item_factory_new();

    for (guint i = 0; i < drives->len; i++) {
        FmFileInfo *info = g_new0(FmFileInfo, 1);
        info->path = g_strdup(g_ptr_array_index(drives, i));
        info->name = g_strdup(info->path);
        info->is_dir = TRUE;
        info->type_name = g_strdup("Drive");
        info->ext = g_strdup("");
        FmItem *item = fm_item_new_info(info);
        g_list_store_append(roots, item);
        g_object_unref(item);
    }
    g_ptr_array_unref(drives);
    tree = gtk_tree_list_model_new(G_LIST_MODEL(roots), FALSE, FALSE, tree_children, win, NULL);
    sel = gtk_single_selection_new(G_LIST_MODEL(tree));
    gtk_single_selection_set_autoselect(sel, FALSE);
    gtk_single_selection_set_can_unselect(sel, TRUE);
    g_signal_connect(factory, "setup", G_CALLBACK(tree_setup), NULL);
    g_signal_connect(factory, "bind", G_CALLBACK(tree_bind), NULL);
    win->folder_tree = GTK_LIST_VIEW(gtk_list_view_new(GTK_SELECTION_MODEL(sel), factory));
    gtk_list_view_set_single_click_activate(win->folder_tree, TRUE);
    g_signal_connect(win->folder_tree, "activate", G_CALLBACK(tree_activated), win);
    gtk_widget_add_css_class(GTK_WIDGET(win->folder_tree), "side-list");
    return GTK_WIDGET(win->folder_tree);
}

/* ===== opening ===================================================================== */

void fm_window_open_default(FmWindow *win, const char *path)
{
    GFile *file = g_file_new_for_path(path);
    char *uri = g_file_get_uri(file);
    GError *err = NULL;

    if (!g_app_info_launch_default_for_uri(uri, NULL, &err)) {
        fm_alert(win->window, "No app found to open this file", err->message);
        g_error_free(err);
    }
    g_free(uri);
    g_object_unref(file);
}

static gboolean is_text_file(const FmFileInfo *info)
{
    char *key;
    gboolean yes;
    if (info->is_dir || *info->ext == '\0')
        return FALSE;
    key = g_strdup_printf(" %s ", info->ext);
    yes = strstr(TEXT_EXTENSIONS, key) != NULL;
    g_free(key);
    return yes;
}

static void open_info(FmWindow *win, const FmFileInfo *info)
{
    char *path = g_strdup(info->path); /* the navigate below frees `info` */
    if (info->is_dir)
        fm_window_navigate(win, path, TRUE, NULL);
    else if (is_text_file(info))
        fm_editor_open(win, path);
    else
        fm_window_open_default(win, path);
    g_free(path);
}

static void row_activated(GtkColumnView *view, guint pos, FmWindow *win)
{
    FmItem *item = g_list_model_get_item(G_LIST_MODEL(win->selection), pos);
    (void)view;
    if (item) {
        FmFileInfo *copy = fm_file_info_copy(item->info);
        g_object_unref(item);
        open_info(win, copy);
        fm_file_info_free(copy);
    }
}

/* Runs fn(win, info) for the single selected item, if there is exactly one. */
static FmFileInfo *single_selected(FmWindow *win)
{
    GPtrArray *sel = fm_window_selected(win);
    FmFileInfo *info = sel->len == 1 ? fm_file_info_copy(g_ptr_array_index(sel, 0)) : NULL;
    g_ptr_array_unref(sel);
    return info;
}

/* ===== background file operations ================================================ */

typedef enum { OP_COPY, OP_MOVE, OP_DELETE, OP_DELETE_FOREVER, OP_UNDO, OP_COMPRESS, OP_EXTRACT } OpKind;

typedef struct {
    OpKind kind;
    FmOps *ops;
    char **paths;
    char *dest;
    GPtrArray *made;   /* new paths to select afterwards */
    GPtrArray *errors; /* messages */
    char *undone;      /* description of what was undone */
    FmHuffStats *stats; /* Compress of a single file: shown afterwards */
} OpJob;

static void op_job_free(OpJob *job)
{
    g_strfreev(job->paths);
    g_free(job->dest);
    if (job->made)
        g_ptr_array_unref(job->made);
    g_ptr_array_unref(job->errors);
    g_free(job->undone);
    fm_huff_stats_free(job->stats);
    g_free(job);
}

static void op_thread(GTask *task, gpointer src, gpointer data, GCancellable *c)
{
    OpJob *job = data;
    GError *err = NULL;
    (void)src;
    (void)c;

    switch (job->kind) {
    case OP_COPY:
        job->made = fm_copy(job->ops, job->paths, job->dest, job->errors);
        break;
    case OP_MOVE:
        job->made = fm_move(job->ops, job->paths, job->dest, job->errors);
        break;
    case OP_DELETE:
        fm_delete(job->ops, job->paths, job->errors);
        break;
    case OP_DELETE_FOREVER:
        fm_delete_permanently(job->paths, job->errors);
        break;
    case OP_UNDO:
        job->undone = fm_undo(job->ops, &err);
        if (err) {
            g_ptr_array_add(job->errors, g_strdup(err->message));
            g_error_free(err);
        }
        break;
    case OP_COMPRESS:
    case OP_EXTRACT: {
        gboolean single = job->paths[0] && !job->paths[1];
        char *what;
        job->made = g_ptr_array_new_with_free_func(g_free);
        for (char **p = job->paths; *p; p++) {
            char *made = job->kind == OP_COMPRESS ? fm_huffman_compress(*p, single ? &job->stats : NULL, NULL, &err)
                                                  : fm_huffman_extract(*p, NULL, &err);
            if (made)
                g_ptr_array_add(job->made, made);
            if (err) {
                g_ptr_array_add(job->errors, g_strdup(err->message));
                g_clear_error(&err);
            }
        }
        /* Undo sends the new files to the Recycle Bin */
        what = g_strdup_printf("%s %u file(s)", job->kind == OP_COMPRESS ? "Compress" : "Extract", job->made->len);
        fm_ops_record_created(job->ops, job->made, what);
        g_free(what);
        break;
    }
    }
    g_task_return_boolean(task, TRUE);
}

static void op_done(GObject *src, GAsyncResult *res, gpointer data)
{
    FmWindow *win = data;
    OpJob *job = g_task_get_task_data(G_TASK(res));
    (void)src;

    win->busy = FALSE;
    gtk_label_set_text(win->busy_label, "");
    gtk_widget_remove_css_class(GTK_WIDGET(win->busy_label), "blink");
    fm_window_refresh(win);
    if (job->made && job->made->len) {
        g_ptr_array_add(job->made, NULL);
        select_paths(win, (char **)job->made->pdata);
        g_ptr_array_remove_index(job->made, job->made->len - 1);
    }
    if (job->undone) {
        char *msg = g_strdup_printf("Undone: %s \xE2\x9C\x94", job->undone);
        toast(win, msg);
        g_free(msg);
    }
    if (job->stats) {
        fm_huffman_result_show(win->window, job->stats); /* takes it */
        job->stats = NULL;
    } else if ((job->kind == OP_COMPRESS || job->kind == OP_EXTRACT) && job->made->len) {
        char *msg = g_strdup_printf("%s %u file(s) \xE2\x9C\x94", job->kind == OP_COMPRESS ? "Compressed" : "Extracted",
                                    job->made->len);
        toast(win, msg);
        g_free(msg);
    }
    if (job->errors->len) {
        GString *text = g_string_new(NULL);
        for (guint i = 0; i < job->errors->len && i < 15; i++)
            g_string_append_printf(text, "%s\n", (char *)g_ptr_array_index(job->errors, i));
        fm_alert(win->window, job->kind == OP_UNDO ? "Could not undo"
                                                   : "Some items could not be processed",
                 text->str);
        g_string_free(text, TRUE);
    }
    fm_window_update_state(win);
}

static void run_op(FmWindow *win, OpKind kind, char **paths, const char *dest, const char *busy_text)
{
    OpJob *job;
    GTask *task;

    if (win->busy) {
        g_strfreev(paths);
        return;
    }
    job = g_new0(OpJob, 1);
    job->kind = kind;
    job->ops = win->ops;
    job->paths = paths;
    job->dest = g_strdup(dest);
    job->errors = g_ptr_array_new_with_free_func(g_free);
    win->busy = TRUE;
    gtk_label_set_text(win->busy_label, busy_text);
    gtk_widget_add_css_class(GTK_WIDGET(win->busy_label), "blink");
    fm_window_update_state(win);
    task = g_task_new(NULL, NULL, op_done, win);
    g_task_set_task_data(task, job, (GDestroyNotify)op_job_free);
    g_task_run_in_thread(task, op_thread);
    g_object_unref(task);
}

static char **selected_paths(FmWindow *win)
{
    GPtrArray *sel = fm_window_selected(win);
    char **paths = g_new0(char *, sel->len + 1);
    for (guint i = 0; i < sel->len; i++)
        paths[i] = g_strdup(((FmFileInfo *)g_ptr_array_index(sel, i))->path);
    g_ptr_array_unref(sel);
    return paths;
}

/* ===== actions ======================================================================= */

#define ACTION(name) static void act_##name(GSimpleAction *a, GVariant *p, gpointer data)
#define WIN FmWindow *win = data; (void)a; (void)p

ACTION(back)
{
    WIN;
    const char *path = fm_history_back(win->history);
    if (path) {
        char *copy = g_strdup(path);
        fm_window_navigate(win, copy, FALSE, NULL);
        g_free(copy);
    }
}

ACTION(forward)
{
    WIN;
    const char *path = fm_history_forward(win->history);
    if (path) {
        char *copy = g_strdup(path);
        fm_window_navigate(win, copy, FALSE, NULL);
        g_free(copy);
    }
}

ACTION(up)
{
    WIN;
    go_up(win);
}

ACTION(refresh)
{
    WIN;
    fm_window_refresh(win);
}

/* --- new file / new folder / rename: the name box stays open until a name works --- */

typedef struct {
    FmWindow *win;
    char *folder;
    char *path; /* for rename */
    int kind;   /* 0 file, 1 folder, 2 rename */
} NameJob;

static void name_job_free(NameJob *job)
{
    g_free(job->folder);
    g_free(job->path);
    g_free(job);
}

static gboolean apply_name(const char *name, char **why, gpointer data)
{
    NameJob *job = data;
    GError *err = NULL;
    char *made = NULL;
    char *select[2] = {NULL, NULL};

    if (job->kind == 0)
        made = fm_create_file(job->win->ops, job->folder, name, NULL, &err);
    else if (job->kind == 1)
        made = fm_create_folder(job->win->ops, job->folder, name, &err);
    else
        made = fm_rename(job->win->ops, job->path, name, &err);
    if (made == NULL) {
        *why = g_strdup(err->message);
        g_error_free(err);
        return FALSE;
    }
    select[0] = made;
    fm_window_navigate(job->win, job->win->history->current, FALSE, select);
    g_free(made);
    return TRUE;
}

static void ask_new(FmWindow *win, int kind)
{
    NameJob *job = g_new0(NameJob, 1);
    char *suggest = fm_unique_path(win->history->current, kind == 0 ? "New Text Document.txt" : "New folder");
    char *base = g_path_get_basename(suggest);

    job->win = win;
    job->folder = g_strdup(win->history->current);
    job->kind = kind;
    if (kind == 0)
        fm_ask_name(win->window, "New File",
                    "Name of the new file (include the extension, e.g. notes.txt):", base, TRUE, apply_name, job,
                    (GDestroyNotify)name_job_free);
    else
        fm_ask_name(win->window, "New Folder", "Name for the new folder:", base, FALSE,
                    apply_name, job, (GDestroyNotify)name_job_free);
    g_free(suggest);
    g_free(base);
}

ACTION(new_file)
{
    WIN;
    ask_new(win, 0);
}

ACTION(new_folder)
{
    WIN;
    ask_new(win, 1);
}

ACTION(rename)
{
    WIN;
    FmFileInfo *info = single_selected(win);
    NameJob *job;
    char *label;
    if (info == NULL)
        return;
    job = g_new0(NameJob, 1);
    job->win = win;
    job->path = g_strdup(info->path);
    job->kind = 2;
    label = g_strdup_printf("New name for '%s':", info->name);
    fm_ask_name(win->window, "Rename", label, info->name, !info->is_dir, apply_name, job,
                (GDestroyNotify)name_job_free);
    g_free(label);
    fm_file_info_free(info);
}

/* --- opening --- */

ACTION(open)
{
    WIN;
    FmFileInfo *info = single_selected(win);
    if (info) {
        open_info(win, info);
        fm_file_info_free(info);
    }
}

ACTION(edit)
{
    WIN;
    FmFileInfo *info = single_selected(win);
    if (info && !info->is_dir)
        fm_editor_open(win, info->path);
    fm_file_info_free(info);
}

ACTION(open_default)
{
    WIN;
    FmFileInfo *info = single_selected(win);
    if (info)
        fm_window_open_default(win, info->path);
    fm_file_info_free(info);
}

ACTION(show_in_explorer)
{
    WIN;
    FmFileInfo *info = single_selected(win);
    if (info) {
#ifdef G_OS_WIN32
        /* opens the containing folder with the item highlighted */
        char *argv[] = {"explorer.exe", "/select,", info->path, NULL};
        g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
#else
        char *parent = g_path_get_dirname(info->path);
        fm_window_open_default(win, parent);
        g_free(parent);
#endif
        fm_file_info_free(info);
    } else {
        fm_window_open_default(win, win->history->current);
    }
}

/* --- clipboard (inside the app) --- */

static void set_clipboard(FmWindow *win, gboolean cut)
{
    char **paths = selected_paths(win);
    char *msg;
    if (*paths == NULL) {
        g_strfreev(paths);
        return;
    }
    g_strfreev(win->clipboard);
    win->clipboard = paths;
    win->clipboard_cut = cut;
    msg = g_strdup_printf("%s %u item(s). Open a folder and press Ctrl+V to paste.", cut ? "Cut" : "Copied",
                          g_strv_length(paths));
    toast(win, msg);
    g_free(msg);
    fm_window_update_state(win);
}

ACTION(copy)
{
    WIN;
    set_clipboard(win, FALSE);
}

ACTION(cut)
{
    WIN;
    set_clipboard(win, TRUE);
}

ACTION(paste)
{
    WIN;
    GPtrArray *still = g_ptr_array_new();
    char **sources;

    if (win->clipboard == NULL)
        return;
    for (char **p = win->clipboard; *p; p++)
        if (g_file_test(*p, G_FILE_TEST_EXISTS))
            g_ptr_array_add(still, g_strdup(*p));
    g_ptr_array_add(still, NULL);
    sources = (char **)g_ptr_array_free(still, FALSE);
    if (*sources == NULL) {
        g_strfreev(sources);
        g_clear_pointer(&win->clipboard, g_strfreev);
        fm_window_update_state(win);
        return;
    }
    if (win->clipboard_cut) {
        g_clear_pointer(&win->clipboard, g_strfreev); /* a cut can be pasted once */
        run_op(win, OP_MOVE, sources, win->history->current, "\xE2\x8F\xB3 Moving...");
    } else {
        run_op(win, OP_COPY, sources, win->history->current, "\xE2\x8F\xB3 Copying...");
    }
}

/* --- deleting and undo --- */

typedef struct {
    FmWindow *win;
    char **paths;
    OpKind kind;
} DeleteJob;

static void delete_job_free(DeleteJob *job)
{
    g_strfreev(job->paths);
    g_free(job);
}

static void delete_confirmed(gpointer data)
{
    DeleteJob *job = data;
    run_op(job->win, job->kind, job->paths, NULL, "\xE2\x8F\xB3 Deleting...");
    job->paths = NULL; /* run_op owns them now */
}

static void ask_delete(FmWindow *win, OpKind kind)
{
    GPtrArray *sel = fm_window_selected(win);
    DeleteJob *job;
    char *what, *msg;

    if (sel->len == 0) {
        g_ptr_array_unref(sel);
        return;
    }
    what = sel->len == 1 ? g_strdup_printf("'%s'", ((FmFileInfo *)g_ptr_array_index(sel, 0))->name)
                         : g_strdup_printf("these %u items", sel->len);
    g_ptr_array_unref(sel);
    job = g_new0(DeleteJob, 1);
    job->win = win;
    job->kind = kind;
    job->paths = selected_paths(win);
    if (kind == OP_DELETE) {
        msg = g_strdup_printf("Move %s to the Recycle Bin?", what);
        fm_confirm(win->window, msg, "You can restore it from the Recycle Bin later.",
                   "Delete", delete_confirmed, job, (GDestroyNotify)delete_job_free);
    } else {
        msg = g_strdup_printf("Permanently delete %s?", what);
        fm_confirm(win->window, msg, "This skips the Recycle Bin and cannot be undone.",
                   "Delete permanently", delete_confirmed, job, (GDestroyNotify)delete_job_free);
    }
    g_free(msg);
    g_free(what);
}

ACTION(delete)
{
    WIN;
    ask_delete(win, OP_DELETE);
}

ACTION(delete_permanently)
{
    WIN;
    ask_delete(win, OP_DELETE_FOREVER);
}

ACTION(undo)
{
    WIN;
    if (fm_can_undo(win->ops))
        run_op(win, OP_UNDO, g_new0(char *, 1), NULL, "\xE2\x8F\xB3 Undoing...");
}

ACTION(select_all)
{
    WIN;
    GtkWidget *focus = gtk_root_get_focus(GTK_ROOT(win->window));
    if (focus && (gtk_widget_is_ancestor(focus, GTK_WIDGET(win->address)) ||
                  gtk_widget_is_ancestor(focus, GTK_WIDGET(win->filter_entry)))) {
        gtk_editable_select_region(GTK_EDITABLE(gtk_widget_is_ancestor(focus, GTK_WIDGET(win->address))
                                                    ? win->address
                                                    : win->filter_entry),
                                   0, -1);
        return;
    }
    gtk_selection_model_select_all(GTK_SELECTION_MODEL(win->selection));
}

/* --- tools --- */

ACTION(properties)
{
    WIN;
    FmFileInfo *info = single_selected(win);
    fm_properties_open(win, info ? info->path : win->history->current);
    fm_file_info_free(info);
}

ACTION(search)
{
    WIN;
    fm_search_open(win);
}

ACTION(tree_view)
{
    WIN;
    fm_tree_view_open(win, win->history->current);
}

ACTION(tree_view_selected)
{
    WIN;
    FmFileInfo *info = single_selected(win);
    if (info && info->is_dir)
        fm_tree_view_open(win, info->path);
    fm_file_info_free(info);
}

ACTION(compress)
{
    WIN;
    run_op(win, OP_COMPRESS, selected_paths(win), NULL, "\xE2\x8F\xB3 Compressing...");
}

ACTION(extract)
{
    WIN;
    run_op(win, OP_EXTRACT, selected_paths(win), NULL, "\xE2\x8F\xB3 Extracting...");
}

typedef struct {
    FmWindow *win;
    char *first;
} PickSecond;

static void second_picked(GObject *src, GAsyncResult *res, gpointer data)
{
    PickSecond *p = data;
    GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(src), res, NULL);
    if (file) {
        char *path = g_file_get_path(file);
        if (path)
            fm_compare_open(p->win, p->first, path);
        g_free(path);
        g_object_unref(file);
    }
    g_free(p->first);
    g_free(p);
}

ACTION(compare)
{
    WIN;
    char **paths = selected_paths(win);
    if (paths[0] && paths[1]) {
        fm_compare_open(win, paths[0], paths[1]);
    } else if (paths[0]) {
        /* one file selected: ask for the other one */
        GtkFileDialog *d = gtk_file_dialog_new();
        GFile *folder = g_file_new_for_path(win->history->current);
        PickSecond *p = g_new0(PickSecond, 1);
        char *base = g_path_get_basename(paths[0]), *title = g_strdup_printf("Compare %s with...", base);
        p->win = win;
        p->first = g_strdup(paths[0]);
        gtk_file_dialog_set_title(d, title);
        gtk_file_dialog_set_initial_folder(d, folder);
        gtk_file_dialog_open(d, win->window, NULL, second_picked, p);
        g_object_unref(folder);
        g_object_unref(d);
        g_free(base);
        g_free(title);
    }
    g_strfreev(paths);
}

ACTION(recycle_bin)
{
    WIN;
    fm_recycle_bin_open(win);
}

static void act_toggle_hidden(GSimpleAction *a, GVariant *value, gpointer data)
{
    FmWindow *win = data;
    win->show_hidden = g_variant_get_boolean(value);
    g_simple_action_set_state(a, value);
    fm_window_refresh(win);
}

ACTION(focus_address)
{
    WIN;
    gtk_widget_grab_focus(GTK_WIDGET(win->address));
    gtk_editable_select_region(GTK_EDITABLE(win->address), 0, -1);
}

ACTION(focus_filter)
{
    WIN;
    gtk_widget_grab_focus(GTK_WIDGET(win->filter_entry));
}

ACTION(shortcuts)
{
    WIN;
    fm_shortcuts_show(win->window);
}

ACTION(about)
{
    WIN;
    fm_about_show(win->window);
}

ACTION(quit)
{
    WIN;
    gtk_window_close(win->window);
}

static const GActionEntry ACTIONS[] = {
    {"back", act_back, NULL, NULL, NULL, {0}},
    {"forward", act_forward, NULL, NULL, NULL, {0}},
    {"up", act_up, NULL, NULL, NULL, {0}},
    {"refresh", act_refresh, NULL, NULL, NULL, {0}},
    {"new-file", act_new_file, NULL, NULL, NULL, {0}},
    {"new-folder", act_new_folder, NULL, NULL, NULL, {0}},
    {"open", act_open, NULL, NULL, NULL, {0}},
    {"edit", act_edit, NULL, NULL, NULL, {0}},
    {"open-default", act_open_default, NULL, NULL, NULL, {0}},
    {"show-in-explorer", act_show_in_explorer, NULL, NULL, NULL, {0}},
    {"cut", act_cut, NULL, NULL, NULL, {0}},
    {"copy", act_copy, NULL, NULL, NULL, {0}},
    {"paste", act_paste, NULL, NULL, NULL, {0}},
    {"rename", act_rename, NULL, NULL, NULL, {0}},
    {"delete", act_delete, NULL, NULL, NULL, {0}},
    {"delete-permanently", act_delete_permanently, NULL, NULL, NULL, {0}},
    {"undo", act_undo, NULL, NULL, NULL, {0}},
    {"select-all", act_select_all, NULL, NULL, NULL, {0}},
    {"properties", act_properties, NULL, NULL, NULL, {0}},
    {"search", act_search, NULL, NULL, NULL, {0}},
    {"tree-view", act_tree_view, NULL, NULL, NULL, {0}},
    {"tree-view-selected", act_tree_view_selected, NULL, NULL, NULL, {0}},
    {"recycle-bin", act_recycle_bin, NULL, NULL, NULL, {0}},
    {"compress", act_compress, NULL, NULL, NULL, {0}},
    {"extract", act_extract, NULL, NULL, NULL, {0}},
    {"compare", act_compare, NULL, NULL, NULL, {0}},
    {"toggle-hidden", NULL, NULL, "false", act_toggle_hidden, {0}},
    {"focus-address", act_focus_address, NULL, NULL, NULL, {0}},
    {"focus-filter", act_focus_filter, NULL, NULL, NULL, {0}},
    {"shortcuts", act_shortcuts, NULL, NULL, NULL, {0}},
    {"about", act_about, NULL, NULL, NULL, {0}},
    {"quit", act_quit, NULL, NULL, NULL, {0}},
};

static void set_accels(GtkApplication *app)
{
    static const struct {
        const char *action;
        const char *keys[3];
    } accels[] = {
        {"win.back", {"<Alt>Left", NULL}},
        {"win.forward", {"<Alt>Right", NULL}},
        {"win.up", {"<Alt>Up", "BackSpace", NULL}},
        {"win.refresh", {"F5", NULL}},
        {"win.new-file", {"<Control>n", NULL}},
        {"win.new-folder", {"<Control><Shift>n", NULL}},
        {"win.cut", {"<Control>x", NULL}},
        {"win.copy", {"<Control>c", NULL}},
        {"win.paste", {"<Control>v", NULL}},
        {"win.rename", {"F2", NULL}},
        {"win.delete", {"Delete", NULL}},
        {"win.delete-permanently", {"<Shift>Delete", NULL}},
        {"win.undo", {"<Control>z", NULL}},
        {"win.select-all", {"<Control>a", NULL}},
        {"win.properties", {"<Alt>Return", NULL}},
        {"win.search", {"<Control>f", NULL}},
        {"win.tree-view", {"<Control>t", NULL}},
        {"win.recycle-bin", {"<Control>b", NULL}},
        {"win.compare", {"<Control>d", NULL}},
        {"win.toggle-hidden", {"<Control>h", NULL}},
        {"win.focus-address", {"<Control>l", NULL}},
        {"win.focus-filter", {"<Control>e", NULL}},
        {"win.shortcuts", {"F1", NULL}},
        {"win.quit", {"<Control>q", NULL}},
    };
    for (guint i = 0; i < G_N_ELEMENTS(accels); i++)
        gtk_application_set_accels_for_action(app, accels[i].action, accels[i].keys);
}

/* ===== menus ============================================================================ */

static GMenu *section(GMenu *menu)
{
    GMenu *s = g_menu_new();
    g_menu_append_section(menu, NULL, G_MENU_MODEL(s));
    g_object_unref(s);
    return s;
}

static GMenuModel *build_menubar(void)
{
    GMenu *bar = g_menu_new(), *m, *s;

    m = g_menu_new();
    s = section(m);
    g_menu_append(s, "\xE2\x9C\xA8 New File", "win.new-file");
    g_menu_append(s, "\xF0\x9F\x93\x81 New Folder", "win.new-folder");
    s = section(m);
    g_menu_append(s, "Open", "win.open");
    g_menu_append(s, "Edit as Text", "win.edit");
    g_menu_append(s, "Open with Default App", "win.open-default");
    g_menu_append(s, "Show in Windows Explorer", "win.show-in-explorer");
    s = section(m);
    g_menu_append(s, "Properties", "win.properties");
    s = section(m);
    g_menu_append(s, "Exit", "win.quit");
    g_menu_append_submenu(bar, "\xF0\x9F\x93\x82 File", G_MENU_MODEL(m));
    g_object_unref(m);

    m = g_menu_new();
    s = section(m);
    g_menu_append(s, "\xE2\x86\xA9 Undo", "win.undo");
    s = section(m);
    g_menu_append(s, "Cut", "win.cut");
    g_menu_append(s, "Copy", "win.copy");
    g_menu_append(s, "Paste", "win.paste");
    s = section(m);
    g_menu_append(s, "Rename", "win.rename");
    g_menu_append(s, "Delete (to Recycle Bin)", "win.delete");
    g_menu_append(s, "Delete Permanently", "win.delete-permanently");
    s = section(m);
    g_menu_append(s, "Select All", "win.select-all");
    g_menu_append_submenu(bar, "\xE2\x9C\x8F\xEF\xB8\x8F Edit", G_MENU_MODEL(m));
    g_object_unref(m);

    m = g_menu_new();
    s = section(m);
    g_menu_append(s, "Refresh", "win.refresh");
    g_menu_append(s, "Show Hidden Files \xF0\x9F\x91\xBB", "win.toggle-hidden");
    s = section(m);
    g_menu_append(s, "Back", "win.back");
    g_menu_append(s, "Forward", "win.forward");
    g_menu_append(s, "Up", "win.up");
    s = section(m);
    g_menu_append(s, "Go to Address Bar", "win.focus-address");
    g_menu_append(s, "Filter", "win.focus-filter");
    g_menu_append_submenu(bar, "\xF0\x9F\x91\x80 View", G_MENU_MODEL(m));
    g_object_unref(m);

    m = g_menu_new();
    g_menu_append(m, "\xF0\x9F\x94\x8D Search", "win.search");
    g_menu_append(m, "\xF0\x9F\x8C\xB3 Tree View", "win.tree-view");
    g_menu_append(m, "\xE2\x99\xBB Recycle Bin", "win.recycle-bin");
    s = section(m);
    g_menu_append(s, "\xF0\x9F\x97\x9C Compress (Huffman)", "win.compress");
    g_menu_append(s, "\xF0\x9F\x93\xA6 Extract", "win.extract");
    g_menu_append(s, "\xF0\x9F\x86\x9A Compare Two Text Files", "win.compare");
    g_menu_append_submenu(bar, "\xF0\x9F\xA7\xB0 Tools", G_MENU_MODEL(m));
    g_object_unref(m);

    m = g_menu_new();
    g_menu_append(m, "Keyboard Shortcuts", "win.shortcuts");
    g_menu_append(m, "About", "win.about");
    g_menu_append_submenu(bar, "\xE2\x9D\x93 Help", G_MENU_MODEL(m));
    g_object_unref(m);
    return G_MENU_MODEL(bar);
}

/* Right-click menu, built for what is selected. */
static GMenuModel *context_menu(FmWindow *win)
{
    GMenu *menu = g_menu_new(), *s;
    GPtrArray *sel = fm_window_selected(win);

    if (sel->len) {
        FmFileInfo *first = g_ptr_array_index(sel, 0);
        if (sel->len == 1) {
            s = section(menu);
            g_menu_append(s, "Open", "win.open");
            if (!first->is_dir)
                g_menu_append(s, "Edit as Text", "win.edit");
            g_menu_append(s, "Open with Default App", "win.open-default");
        }
        s = section(menu);
        g_menu_append(s, "\xE2\x9C\x82 Cut", "win.cut");
        g_menu_append(s, "\xF0\x9F\x93\x8B Copy", "win.copy");
        if (win->clipboard)
            g_menu_append(s, "\xF0\x9F\x93\x8C Paste", "win.paste");
        s = section(menu);
        if (sel->len == 1)
            g_menu_append(s, "\xE2\x9C\x8F Rename", "win.rename");
        g_menu_append(s, "\xF0\x9F\x97\x91 Delete", "win.delete");
        g_menu_append(s, "Delete Permanently", "win.delete-permanently");
        {
            gboolean files = TRUE, packed = TRUE;
            for (guint i = 0; i < sel->len; i++) {
                FmFileInfo *info = g_ptr_array_index(sel, i);
                files = files && !info->is_dir;
                packed = packed && !info->is_dir && fm_huffman_is_packed(info->name);
            }
            if (files) {
                s = section(menu);
                if (packed)
                    g_menu_append(s, "\xF0\x9F\x93\xA6 Extract", "win.extract");
                else
                    g_menu_append(s, "\xF0\x9F\x97\x9C Compress", "win.compress");
                if (sel->len == 2)
                    g_menu_append(s, "\xF0\x9F\x86\x9A Compare These Two", "win.compare");
                else if (sel->len == 1)
                    g_menu_append(s, "\xF0\x9F\x86\x9A Compare With...", "win.compare");
            }
        }
        s = section(menu);
        if (sel->len == 1 && first->is_dir)
            g_menu_append(s, "\xF0\x9F\x8C\xB3 Tree View of This Folder", "win.tree-view-selected");
        g_menu_append(s, "Show in Windows Explorer", "win.show-in-explorer");
        g_menu_append(s, "\xE2\x84\xB9 Properties", "win.properties");
    } else {
        s = section(menu);
        g_menu_append(s, "\xE2\x9C\xA8 New File", "win.new-file");
        g_menu_append(s, "\xF0\x9F\x93\x81 New Folder", "win.new-folder");
        s = section(menu);
        g_menu_append(s, "\xF0\x9F\x93\x8C Paste", "win.paste");
        if (fm_can_undo(win->ops) && !win->busy)
            g_menu_append(s, "\xE2\x86\xA9 Undo", "win.undo");
        s = section(menu);
        g_menu_append(s, "\xF0\x9F\x94\x84 Refresh", "win.refresh");
        g_menu_append(s, "\xF0\x9F\x94\x8D Search", "win.search");
        g_menu_append(s, "\xF0\x9F\x8C\xB3 Tree View", "win.tree-view");
        g_menu_append(s, "\xE2\x84\xB9 Properties", "win.properties");
    }
    g_ptr_array_unref(sel);
    return G_MENU_MODEL(menu);
}

static void right_clicked(GtkGestureClick *g, int n, double x, double y, FmWindow *win)
{
    GtkWidget *picked = gtk_widget_pick(GTK_WIDGET(win->view), x, y, GTK_PICK_DEFAULT);
    FmItem *item = picked ? fm_cell_item(picked) : NULL;
    GtkSelectionModel *sel = GTK_SELECTION_MODEL(win->selection);
    GMenuModel *menu;
    graphene_point_t pt;
    GdkRectangle rect;
    (void)n;

    if (item) {
        /* right-clicking an unselected row selects just that row, like Explorer */
        guint count = list_count(win->selection);
        for (guint pos = 0; pos < count; pos++) {
            FmItem *it = g_list_model_get_item(G_LIST_MODEL(win->selection), pos);
            gboolean hit = it == item;
            g_object_unref(it);
            if (hit) {
                if (!gtk_selection_model_is_selected(sel, pos))
                    gtk_selection_model_select_item(sel, pos, TRUE);
                break;
            }
        }
    } else {
        gtk_selection_model_unselect_all(sel);
    }
    menu = context_menu(win);
    gtk_popover_menu_set_menu_model(GTK_POPOVER_MENU(win->popover), menu);
    g_object_unref(menu);
    if (!gtk_widget_compute_point(GTK_WIDGET(win->view), win->view_scroller, &GRAPHENE_POINT_INIT((float)x, (float)y),
                                  &pt))
        pt = GRAPHENE_POINT_INIT((float)x, (float)y);
    rect = (GdkRectangle){(int)pt.x, (int)pt.y, 1, 1};
    gtk_popover_set_pointing_to(GTK_POPOVER(win->popover), &rect);
    gtk_popover_popup(GTK_POPOVER(win->popover));
    gtk_gesture_set_state(GTK_GESTURE(g), GTK_EVENT_SEQUENCE_CLAIMED);
}

/* ===== building the window ================================================================ */

static GtkWidget *tool_button(const char *label, const char *action, const char *tip, const char *css)
{
    GtkWidget *b = gtk_button_new_with_label(label);
    gtk_actionable_set_action_name(GTK_ACTIONABLE(b), action);
    gtk_widget_set_tooltip_text(b, tip);
    gtk_widget_set_focus_on_click(b, FALSE);
    if (css)
        gtk_widget_add_css_class(b, css);
    return b;
}

static GtkWidget *heading(const char *text)
{
    GtkWidget *l = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_widget_add_css_class(l, "heading");
    return l;
}

static GtkWidget *build_toolbar(FmWindow *win)
{
    GtkWidget *rows = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    GtkWidget *r1 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6), *r2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *undo;

    gtk_widget_set_margin_start(rows, 8);
    gtk_widget_set_margin_end(rows, 8);
    gtk_widget_set_margin_top(rows, 6);
    gtk_box_append(GTK_BOX(r1), tool_button("\xE2\xAC\x85", "win.back", "Go back (Alt+Left)", "nav"));
    gtk_box_append(GTK_BOX(r1), tool_button("\xE2\x9E\xA1", "win.forward", "Go forward (Alt+Right)", "nav"));
    gtk_box_append(GTK_BOX(r1), tool_button("\xE2\xAC\x86", "win.up", "Up one folder (Alt+Up / Backspace)", "nav"));
    gtk_box_append(GTK_BOX(r1), tool_button("\xF0\x9F\x94\x84", "win.refresh", "Refresh (F5)", "nav"));
    gtk_box_append(GTK_BOX(r1), gtk_separator_new(GTK_ORIENTATION_VERTICAL));
    gtk_box_append(GTK_BOX(r1), tool_button("\xE2\x9C\xA8 New File", "win.new-file", "Make a new file (Ctrl+N)", "fancy"));
    gtk_box_append(GTK_BOX(r1), tool_button("\xF0\x9F\x93\x81 New Folder", "win.new-folder", "Make a new folder (Ctrl+Shift+N)", "fancy"));
    gtk_box_append(GTK_BOX(r1), gtk_separator_new(GTK_ORIENTATION_VERTICAL));
    gtk_box_append(GTK_BOX(r1), tool_button("\xF0\x9F\x93\x8B Copy", "win.copy", "Copy (Ctrl+C)", NULL));
    gtk_box_append(GTK_BOX(r1), tool_button("\xE2\x9C\x82\xEF\xB8\x8F Cut", "win.cut", "Cut (Ctrl+X)", NULL));
    gtk_box_append(GTK_BOX(r1), tool_button("\xF0\x9F\x93\x8C Paste", "win.paste", "Paste (Ctrl+V)", NULL));
    gtk_box_append(GTK_BOX(r1), tool_button("Rename", "win.rename", "Rename (F2)", NULL));
    gtk_box_append(GTK_BOX(r1), tool_button("\xF0\x9F\x97\x91\xEF\xB8\x8F Delete", "win.delete", "Move to the Recycle Bin (Delete)", "danger"));
    undo = tool_button("\xE2\x86\xA9\xEF\xB8\x8F Undo", "win.undo", "Undo (Ctrl+Z)", NULL);
    g_object_set_data(G_OBJECT(win->window), "undo-button", undo);
    gtk_box_append(GTK_BOX(r1), undo);

    gtk_box_append(GTK_BOX(r2), tool_button("\xF0\x9F\x94\x8D Search", "win.search", "Search this folder and everything inside (Ctrl+F)", "fancy"));
    gtk_box_append(GTK_BOX(r2), tool_button("\xF0\x9F\x8C\xB3 Tree View", "win.tree-view", "Folder tree with sizes, biggest files, space by type (Ctrl+T)", "fancy"));
    gtk_box_append(GTK_BOX(r2), tool_button("\xE2\x99\xBB\xEF\xB8\x8F Recycle Bin", "win.recycle-bin", "Deleted items (Ctrl+B)", "fancy"));
    gtk_box_append(GTK_BOX(r2), tool_button("\xF0\x9F\x97\x9C\xEF\xB8\x8F Compress", "win.compress", "Make the selected files smaller (.huf, Huffman coding)", NULL));
    gtk_box_append(GTK_BOX(r2), tool_button("\xF0\x9F\x93\xA6 Extract", "win.extract", "Get the original back from a .huf file", NULL));
    gtk_box_append(GTK_BOX(r2), tool_button("\xF0\x9F\x86\x9A Compare", "win.compare", "Compare two text files line by line (Ctrl+D)", NULL));
    gtk_box_append(GTK_BOX(r2), tool_button("\xE2\x84\xB9\xEF\xB8\x8F Properties", "win.properties", "Details (Alt+Enter)", NULL));
    gtk_box_append(GTK_BOX(r2), tool_button("\xF0\x9F\x91\xBB Hidden files", "win.toggle-hidden", "Show / hide hidden files (Ctrl+H)", NULL));
    gtk_box_append(GTK_BOX(r2), tool_button("\xE2\x9D\x93 Help", "win.shortcuts", "Keyboard shortcuts (F1)", NULL));

    gtk_box_append(GTK_BOX(rows), r1);
    gtk_box_append(GTK_BOX(rows), r2);
    return rows;
}

static GtkWidget *build_file_list(FmWindow *win)
{
    GtkSorter *view_sorter;
    GtkMultiSorter *sorter;
    GtkColumnViewColumn *col, *name_col;
    GtkGesture *rc;
    GtkWidget *overlay;
    struct {
        const char *title;
        FmCellText text;
        GCompareDataFunc cmp;
        float xalign;
        int width;
    } cols[] = {
        {"Name", col_name, cmp_name, 0, 360},
        {"Size", col_size, cmp_size, 1, 90},
        {"Type", col_type, cmp_type, 0, 110},
        {"Date modified", col_modified, cmp_modified, 0, 150},
        {"Date created", col_created, cmp_created, 0, 150},
    };

    win->store = g_list_store_new(FM_TYPE_ITEM);
    win->filter = gtk_custom_filter_new(filter_func, win, NULL);
    win->filtered = gtk_filter_list_model_new(G_LIST_MODEL(g_object_ref(win->store)), GTK_FILTER(g_object_ref(win->filter)));
    win->view = GTK_COLUMN_VIEW(gtk_column_view_new(NULL));
    gtk_column_view_set_show_row_separators(win->view, FALSE);
    gtk_column_view_set_reorderable(win->view, FALSE);
    name_col = NULL;
    for (guint i = 0; i < G_N_ELEMENTS(cols); i++) {
        GtkSorter *col_sorter = column_sorter(cols[i].cmp);
        col = fm_column(cols[i].title, cols[i].text, FALSE, cols[i].xalign);
        gtk_column_view_column_set_sorter(col, col_sorter);
        g_object_unref(col_sorter);
        gtk_column_view_column_set_fixed_width(col, cols[i].width);
        if (i == G_N_ELEMENTS(cols) - 1)
            gtk_column_view_column_set_expand(col, TRUE);
        gtk_column_view_append_column(win->view, col);
        if (i == 0)
            name_col = col;
        g_object_unref(col);
    }
    /* folders first, then whatever column the user clicked */
    view_sorter = gtk_column_view_get_sorter(win->view);
    sorter = gtk_multi_sorter_new();
    gtk_multi_sorter_append(sorter, column_sorter(cmp_folders_first));
    gtk_multi_sorter_append(sorter, g_object_ref(view_sorter));
    win->sorted = gtk_sort_list_model_new(G_LIST_MODEL(win->filtered), GTK_SORTER(sorter));
    win->selection = gtk_multi_selection_new(G_LIST_MODEL(win->sorted));
    gtk_column_view_set_model(win->view, GTK_SELECTION_MODEL(win->selection));
    gtk_column_view_sort_by_column(win->view, name_col, GTK_SORT_ASCENDING);
    g_signal_connect(win->selection, "selection-changed", G_CALLBACK(selection_changed), win);
    g_signal_connect(win->view, "activate", G_CALLBACK(row_activated), win);

    rc = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(rc), GDK_BUTTON_SECONDARY);
    g_signal_connect(rc, "pressed", G_CALLBACK(right_clicked), win);
    gtk_widget_add_controller(GTK_WIDGET(win->view), GTK_EVENT_CONTROLLER(rc));

    win->view_scroller = gtk_scrolled_window_new();
    gtk_scrolled_window_set_has_frame(GTK_SCROLLED_WINDOW(win->view_scroller), TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(win->view_scroller), GTK_WIDGET(win->view));
    gtk_widget_set_vexpand(win->view_scroller, TRUE);
    gtk_widget_set_hexpand(win->view_scroller, TRUE);

    win->popover = gtk_popover_menu_new_from_model(NULL);
    gtk_popover_set_has_arrow(GTK_POPOVER(win->popover), FALSE);
    gtk_widget_set_halign(win->popover, GTK_ALIGN_START);
    gtk_widget_set_parent(win->popover, win->view_scroller);
    /* the menu is not a real child of the scroller, so take it off before the scroller goes */
    g_signal_connect_swapped(win->view_scroller, "destroy", G_CALLBACK(gtk_widget_unparent), win->popover);

    win->empty_label = gtk_label_new("This folder is empty.");
    gtk_widget_add_css_class(win->empty_label, "empty-label");
    gtk_widget_set_can_target(win->empty_label, FALSE);
    overlay = gtk_overlay_new();
    gtk_overlay_set_child(GTK_OVERLAY(overlay), win->view_scroller);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), win->empty_label);
    return overlay;
}

static gboolean close_request(GtkWindow *window, FmWindow *win)
{
    (void)window;
    if (win->busy) {
        fm_alert(win->window, "Please wait", "Please wait for the current operation to finish.");
        return TRUE; /* keep the window open */
    }
    save_settings(win);
    /* Search and Tree View are separate windows; close them with the app. */
    if (win->search_window)
        gtk_window_destroy(win->search_window);
    while (win->tree_windows)
        gtk_window_destroy(GTK_WINDOW(win->tree_windows->data)); /* their destroy handler unlinks them */
    return FALSE;
}

static void window_destroyed(GtkWidget *w, FmWindow *win)
{
    (void)w;
    if (win->refresh_timeout)
        g_source_remove(win->refresh_timeout);
    if (win->monitor) {
        g_file_monitor_cancel(win->monitor);
        g_object_unref(win->monitor);
    }
    fm_history_free(win->history);
    g_strfreev(win->clipboard);
    g_key_file_free(win->settings);
    g_free(win->settings_path);
    g_free(win->shown_path);
    g_object_unref(win->store);
    g_object_unref(win->filter);
    g_free(win);
}

FmWindow *fm_window_new(GtkApplication *app, FmOps *ops, const char *start)
{
    FmWindow *win = g_new0(FmWindow, 1);
    GtkWidget *main_box, *banner_box, *banner, *tagline, *menubar, *addr_row, *paned, *left, *quick_scroll,
        *tree_scroll, *right, *status, *footer, *go;
    GMenuModel *bar_model;
    const char *last;
    char *start_path = NULL;
    int w, h;

    win->app = app;
    win->ops = ops;
    load_settings(win);

    last = g_key_file_get_string(win->settings, "main", "last_folder", NULL);
    start_path = g_strdup(start ? start : last ? last : g_get_home_dir());
    g_free((char *)last);
    if (!g_file_test(start_path, G_FILE_TEST_IS_DIR)) {
        g_free(start_path);
        start_path = g_strdup(g_get_home_dir());
    }
    {
        char *norm = fm_normalize(start_path);
        win->history = fm_history_new(norm);
        g_free(norm);
    }
    g_free(start_path);

    win->window = GTK_WINDOW(gtk_application_window_new(app));
    w = g_key_file_get_integer(win->settings, "main", "width", NULL);
    h = g_key_file_get_integer(win->settings, "main", "height", NULL);
    gtk_window_set_default_size(win->window, w > 300 ? w : 1250, h > 300 ? h : 800);
    if (g_key_file_get_boolean(win->settings, "main", "maximized", NULL))
        gtk_window_maximize(win->window);
    g_action_map_add_action_entries(G_ACTION_MAP(win->window), ACTIONS, G_N_ELEMENTS(ACTIONS), win);
    g_simple_action_set_state(G_SIMPLE_ACTION(find_action(win, "toggle-hidden")),
                              g_variant_new_boolean(win->show_hidden));
    set_accels(app);

    main_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(main_box, "main-box");

    /* header bar */
    banner_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_add_css_class(banner_box, "banner");
    banner = gtk_label_new("\xF0\x9F\x93\x82 File Manager Pro");
    tagline = gtk_label_new("v1.0  -  files, folders, search & recycle bin");
    gtk_widget_add_css_class(tagline, "tagline");
    gtk_widget_set_valign(tagline, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(banner_box), banner);
    gtk_box_append(GTK_BOX(banner_box), tagline);
    gtk_box_append(GTK_BOX(main_box), banner_box);

    bar_model = build_menubar();
    menubar = gtk_popover_menu_bar_new_from_model(bar_model);
    g_object_unref(bar_model);
    gtk_box_append(GTK_BOX(main_box), menubar);
    gtk_box_append(GTK_BOX(main_box), build_toolbar(win));

    /* address bar and quick filter */
    addr_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_margin_start(addr_row, 8);
    gtk_widget_set_margin_end(addr_row, 8);
    gtk_widget_set_margin_top(addr_row, 6);
    gtk_widget_set_margin_bottom(addr_row, 4);
    gtk_box_append(GTK_BOX(addr_row), gtk_label_new("\xF0\x9F\x93\x8D Path:"));
    win->address = GTK_ENTRY(gtk_entry_new());
    gtk_entry_set_placeholder_text(win->address, "type a folder path and press Enter");
    gtk_widget_set_hexpand(GTK_WIDGET(win->address), TRUE);
    g_signal_connect(win->address, "activate", G_CALLBACK(address_activated), win);
    gtk_box_append(GTK_BOX(addr_row), GTK_WIDGET(win->address));
    go = gtk_button_new_with_label("Go");
    g_signal_connect_swapped(go, "clicked", G_CALLBACK(gtk_widget_activate), win->address);
    gtk_box_append(GTK_BOX(addr_row), go);
    gtk_box_append(GTK_BOX(addr_row), gtk_label_new("\xF0\x9F\x94\x8E Filter:"));
    win->filter_entry = GTK_ENTRY(gtk_search_entry_new());
    gtk_widget_set_size_request(GTK_WIDGET(win->filter_entry), 220, -1);
    g_signal_connect(win->filter_entry, "search-changed", G_CALLBACK(filter_changed), win);
    gtk_box_append(GTK_BOX(addr_row), GTK_WIDGET(win->filter_entry));
    gtk_box_append(GTK_BOX(main_box), addr_row);

    /* left: quick access + folder tree */
    left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_set_margin_start(left, 8);
    gtk_widget_set_margin_bottom(left, 6);
    gtk_box_append(GTK_BOX(left), heading("\xE2\xAD\x90 Quick access"));
    win->quick = GTK_LIST_BOX(gtk_list_box_new());
    gtk_widget_add_css_class(GTK_WIDGET(win->quick), "side-list");
    gtk_list_box_set_activate_on_single_click(win->quick, TRUE);
    g_signal_connect(win->quick, "row-activated", G_CALLBACK(quick_activated), win);
    quick_scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_has_frame(GTK_SCROLLED_WINDOW(quick_scroll), TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(quick_scroll), GTK_WIDGET(win->quick));
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(quick_scroll), 200);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(quick_scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_box_append(GTK_BOX(left), quick_scroll);
    gtk_box_append(GTK_BOX(left), heading("\xF0\x9F\x8C\xB2 Folders"));
    tree_scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_has_frame(GTK_SCROLLED_WINDOW(tree_scroll), TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(tree_scroll), build_folder_tree(win));
    gtk_widget_set_vexpand(tree_scroll, TRUE);
    gtk_box_append(GTK_BOX(left), tree_scroll);

    right = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_margin_end(right, 8);
    gtk_widget_set_margin_bottom(right, 6);
    gtk_box_append(GTK_BOX(right), build_file_list(win));
    gtk_widget_set_vexpand(gtk_widget_get_first_child(right), TRUE);

    paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_paned_set_start_child(GTK_PANED(paned), left);
    gtk_paned_set_end_child(GTK_PANED(paned), right);
    gtk_paned_set_resize_start_child(GTK_PANED(paned), FALSE);
    gtk_paned_set_shrink_start_child(GTK_PANED(paned), FALSE);
    gtk_paned_set_position(GTK_PANED(paned), 270);
    gtk_widget_set_vexpand(paned, TRUE);
    gtk_box_append(GTK_BOX(main_box), paned);

    /* status bar */
    status = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 18);
    gtk_widget_add_css_class(status, "statusbar");
    win->status_items = GTK_LABEL(gtk_label_new(""));
    win->status_selection = GTK_LABEL(gtk_label_new(""));
    win->busy_label = GTK_LABEL(gtk_label_new(""));
    win->status_bin = GTK_LABEL(gtk_label_new(""));
    gtk_widget_set_hexpand(GTK_WIDGET(win->busy_label), TRUE);
    gtk_label_set_xalign(win->busy_label, 0.5f);
    gtk_box_append(GTK_BOX(status), GTK_WIDGET(win->status_items));
    gtk_box_append(GTK_BOX(status), GTK_WIDGET(win->status_selection));
    gtk_box_append(GTK_BOX(status), GTK_WIDGET(win->busy_label));
    gtk_box_append(GTK_BOX(status), GTK_WIDGET(win->status_bin));
    gtk_box_append(GTK_BOX(main_box), status);
    footer = gtk_label_new("File Manager Pro v1.0  |  made with C and GTK 4");
    gtk_widget_add_css_class(footer, "footer");
    gtk_label_set_xalign(GTK_LABEL(footer), 1);
    gtk_box_append(GTK_BOX(main_box), footer);

    gtk_window_set_child(win->window, main_box);
    g_signal_connect(win->window, "close-request", G_CALLBACK(close_request), win);
    g_signal_connect(win->window, "destroy", G_CALLBACK(window_destroyed), win);

    fm_window_navigate(win, win->history->current, FALSE, NULL);
    gtk_widget_grab_focus(GTK_WIDGET(win->view));
    return win;
}
