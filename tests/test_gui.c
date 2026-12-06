/* test_gui.c - drives the real main window and every dialog from code and
 * checks the results. Run with:  make test-gui   (windows flash on screen briefly)
 * Any GTK/GLib critical or warning printed during the run counts as a failure. */
#include <gtk/gtk.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <string.h>

#include "../src/dialogs.h"
#include "../src/theme.h"
#include "../src/util.h"
#include "../src/window.h"

static int failures = 0;
static GtkWidget *named(GtkWidget *root, const char *name);
static gboolean wait_label(GtkWidget *label, const char *word);
static int problems_logged = 0;
static char *config; /* temporary settings / data folders for the run */
static char *data;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (cond) {                                                          \
            g_print("  ok    %s\n", #cond);                                  \
        } else {                                                             \
            g_print("  FAIL  %s  (line %d)\n", #cond, __LINE__);             \
            failures++;                                                      \
        }                                                                    \
    } while (0)

static GLogWriterOutput count_problems(GLogLevelFlags level, const GLogField *fields, gsize n, gpointer data)
{
    (void)data;
    if (level & (G_LOG_LEVEL_CRITICAL | G_LOG_LEVEL_WARNING | G_LOG_LEVEL_ERROR)) {
        problems_logged++;
        g_print("  LOGGED: %s\n", g_log_writer_format_fields(level, fields, n, FALSE));
    }
    return G_LOG_WRITER_HANDLED;
}

/* Runs the main loop for `ms` milliseconds so windows draw and signals fire. */
static void spin(int ms)
{
    gint64 end = g_get_monotonic_time() + (gint64)ms * 1000;
    while (g_get_monotonic_time() < end)
        if (!g_main_context_iteration(NULL, FALSE))
            g_usleep(2000);
}

static gboolean wait_idle(FmWindow *win)
{
    gint64 end = g_get_monotonic_time() + 10 * G_USEC_PER_SEC;
    spin(50);
    while (win->busy && g_get_monotonic_time() < end)
        spin(20);
    spin(50);
    return !win->busy;
}

static void act(FmWindow *win, const char *name)
{
    g_action_group_activate_action(G_ACTION_GROUP(win->window), name, NULL);
    spin(150);
}

/* The open window whose title contains `part`, or NULL. */
static GtkWindow *find_window(const char *part)
{
    GListModel *tops = gtk_window_get_toplevels();
    GtkWindow *found = NULL;
    for (guint i = 0; i < g_list_model_get_n_items(tops) && !found; i++) {
        GtkWindow *w = g_list_model_get_item(tops, i);
        const char *title = gtk_window_get_title(w);
        if (title && strstr(title, part) && gtk_widget_get_visible(GTK_WIDGET(w)))
            found = w;
        g_object_unref(w);
    }
    return found;
}

/* Closes every window except the main one (dialogs, alerts). */
static void close_others(FmWindow *win)
{
    GListModel *tops = gtk_window_get_toplevels();
    for (guint i = g_list_model_get_n_items(tops); i-- > 0;) {
        GtkWindow *w = g_list_model_get_item(tops, i);
        if (w != win->window)
            gtk_window_destroy(w);
        g_object_unref(w);
    }
    spin(150);
}

static int visible_windows(void)
{
    GListModel *tops = gtk_window_get_toplevels();
    int n = 0;
    for (guint i = 0; i < g_list_model_get_n_items(tops); i++) {
        GtkWindow *w = g_list_model_get_item(tops, i);
        n += gtk_widget_get_visible(GTK_WIDGET(w));
        g_object_unref(w);
    }
    return n;
}

static gboolean exists_in(const char *folder, const char *name)
{
    char *p = g_build_filename(folder, name, NULL);
    gboolean e = g_file_test(p, G_FILE_TEST_EXISTS);
    g_free(p);
    return e;
}

static guint selected_count(FmWindow *win)
{
    GPtrArray *sel = fm_window_selected(win);
    guint n = sel->len;
    g_ptr_array_unref(sel);
    return n;
}

/* Saves a picture of a window to $FM_SHOTS/<name>.png (only when FM_SHOTS is set).
 * Used to make the screenshots in docs/screenshots. */
static void shot(GtkWindow *w, const char *name)
{
    const char *dir = g_getenv("FM_SHOTS");
    GtkWidget *widget = GTK_WIDGET(w);
    GdkPaintable *paintable;
    GtkSnapshot *snap;
    GskRenderNode *node;
    GdkTexture *texture;
    char *path;
    int width, height;

    if (dir == NULL || w == NULL)
        return;
    spin(500);
    width = gtk_widget_get_width(widget);
    height = gtk_widget_get_height(widget);
    paintable = gtk_widget_paintable_new(widget);
    snap = gtk_snapshot_new();
    gdk_paintable_snapshot(paintable, snap, width, height);
    node = gtk_snapshot_free_to_node(snap);
    texture = gsk_renderer_render_texture(gtk_native_get_renderer(GTK_NATIVE(w)), node,
                                          &GRAPHENE_RECT_INIT(0, 0, width, height));
    path = g_strdup_printf("%s/%s.png", dir, name);
    gdk_texture_save_to_png(texture, path);
    g_print("  saved %s\n", path);
    g_free(path);
    g_object_unref(texture);
    gsk_render_node_unref(node);
    g_object_unref(paintable);
}

/* The widget called `name` (gtk_widget_set_name) inside root, or NULL. */
static GtkWidget *named(GtkWidget *root, const char *name)
{
    if (root == NULL)
        return NULL;
    if (g_strcmp0(gtk_widget_get_name(root), name) == 0)
        return root;
    for (GtkWidget *c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
        GtkWidget *hit = named(c, name);
        if (hit)
            return hit;
    }
    return NULL;
}

/* Waits (up to 10 s) until a label's text contains `word`. */
static gboolean wait_label(GtkWidget *label, const char *word)
{
    gint64 end = g_get_monotonic_time() + 10 * G_USEC_PER_SEC;
    while (label && g_get_monotonic_time() < end) {
        if (strstr(gtk_label_get_text(GTK_LABEL(label)), word))
            return TRUE;
        spin(30);
    }
    return FALSE;
}

/* Types into the Search window and presses Search. */
static void search_for(FmWindow *win, const char *name, const char *text)
{
    GtkWidget *sw = GTK_WIDGET(win->search_window);
    gtk_editable_set_text(GTK_EDITABLE(named(sw, "search-name")), name);
    gtk_editable_set_text(GTK_EDITABLE(named(sw, "search-text")), text);
    g_signal_emit_by_name(named(sw, "search-button"), "clicked");
}

/* Fills a folder with a few believable files and takes the screenshots. */
static void take_screenshots(FmWindow *win, const char *tmp)
{
    static const char *files[] = {"Project Plan.docx", "budget-2026.xlsx", "notes.txt", "holiday.jpg",
                                  "report.pdf", "song.mp3", "setup.zip", "main.c", "todo.txt"};
    static const char *folders[] = {"Photos", "Music", "College", "Downloads"};
    char *demo = g_build_filename(tmp, "Documents", NULL), *path;

    for (guint i = 0; i < G_N_ELEMENTS(folders); i++) {
        path = g_build_filename(demo, folders[i], NULL);
        g_mkdir_with_parents(path, 0755);
        for (int k = 0; k < 3 + (int)i * 2; k++) {
            char *name = g_strdup_printf("file%02d.%s", k, i % 2 ? "mp3" : "jpg");
            char *f = g_build_filename(path, name, NULL);
            char *body = g_strnfill(2000 * (k + 1) * (i + 1), 'x');
            g_file_set_contents(f, body, -1, NULL);
            g_free(body);
            g_free(f);
            g_free(name);
        }
        g_free(path);
    }
    for (guint i = 0; i < G_N_ELEMENTS(files); i++) {
        char *body = g_strnfill(1500 * (i + 1) * (i + 1), 'x');
        path = g_build_filename(demo, files[i], NULL);
        g_file_set_contents(path, body, -1, NULL);
        g_free(body);
        g_free(path);
    }
    fm_window_navigate(win, demo, TRUE, NULL);
    path = g_build_filename(demo, "notes.txt", NULL);
    fm_window_show_path(win, path);
    g_free(path);
    gtk_label_set_text(win->busy_label, ""); /* no leftover message from the tests in the picture */
    shot(win->window, "main-window");

    act(win, "search");
    shot(GTK_WINDOW(win->search_window), "search");
    gtk_window_destroy(win->search_window);

    act(win, "tree-view");
    spin(800);
    shot(find_window("Tree View"), "tree-view");
    close_others(win);

    act(win, "recycle-bin");
    shot(find_window("Recycle Bin"), "recycle-bin");
    close_others(win);

    path = g_build_filename(demo, "Photos", NULL);
    fm_properties_open(win, path);
    spin(600);
    shot(find_window("Properties"), "properties");
    close_others(win);
    g_free(path);

    /* the three algorithm features */
    {
        static const char *old_text =
            "Shopping list\n- milk\n- bread\n- eggs\n- apples\n\nMeeting notes\n"
            "Talk to the bank about the invoice\nCall the plumber on Monday\nBook train tickets\n"
            "Pay the electricity bill\nReturn library books\n";
        static const char *new_text =
            "Shopping list\n- milk\n- brown bread\n- eggs\n- bananas\n- apples\n\nMeeting notes\n"
            "Talk to the bank about the invoice\nCall the plumber on Tuesday\n"
            "Pay the electricity bill\nReturn library books\nWater the plants\n";
        char *a = g_build_filename(demo, "notes.txt", NULL), *b = g_build_filename(demo, "notes-new.txt", NULL);
        GString *big = g_string_new(NULL);
        for (int i = 0; i < 300; i++)
            g_string_append(big, new_text);
        g_file_set_contents(a, old_text, -1, NULL);
        g_file_set_contents(b, new_text, -1, NULL);
        fm_compare_open(win, a, b);
        wait_label(named(GTK_WIDGET(find_window("Compare")), "compare-summary"), "removed");
        shot(find_window("Compare"), "compare");
        close_others(win);

        path = g_build_filename(demo, "todo.txt", NULL);
        g_file_set_contents(path, big->str, (gssize)big->len, NULL);
        fm_window_navigate(win, demo, FALSE, NULL);
        fm_window_show_path(win, path);
        act(win, "compress");
        wait_idle(win);
        shot(find_window("Compressed"), "compress");
        close_others(win);
        g_free(path);

        act(win, "search");
        search_for(win, "", "invoice");
        wait_label(named(GTK_WIDGET(win->search_window), "search-status"), "Found");
        shot(GTK_WINDOW(win->search_window), "search-text");
        gtk_window_destroy(win->search_window);
        g_string_free(big, TRUE);
        g_free(a);
        g_free(b);
    }
    g_free(demo);
}

static void run_tests(GtkApplication *app, gpointer user_data)
{
    char *tmp = g_dir_make_tmp("fmgui-XXXXXX", NULL);
    char *work = g_build_filename(tmp, "work", NULL);
    char *sub = g_build_filename(work, "sub", NULL);
    char *a_txt = g_build_filename(work, "a.txt", NULL);
    char *b_dat = g_build_filename(work, "b.dat", NULL);
    char *bin_dir = g_build_filename(tmp, "bin", NULL);
    FmRecycleBin *bin;
    FmOps *ops;
    FmWindow *win;
    (void)user_data;

    g_mkdir_with_parents(sub, 0755);
    g_file_set_contents(a_txt, "hello", -1, NULL);
    g_file_set_contents(b_dat, "a\0b", 3, NULL);
    {
        char *inner = g_build_filename(sub, "inner.txt", NULL);
        g_file_set_contents(inner, "inside", -1, NULL);
        g_free(inner);
    }

    fm_theme_apply();
    g_print("opening window\n");
    bin = fm_bin_open(bin_dir, NULL);
    ops = fm_ops_new(bin);
    win = fm_window_new(app, ops, work);
    gtk_window_present(win->window);
    spin(400);

    g_print("main window\n");
    CHECK(g_list_model_get_n_items(G_LIST_MODEL(win->store)) == 3);
    CHECK(fm_same_path(win->history->current, work));
    CHECK(!g_action_group_get_action_enabled(G_ACTION_GROUP(win->window), "back"));
    CHECK(!g_action_group_get_action_enabled(G_ACTION_GROUP(win->window), "rename"));

    g_print("filter box\n");
    gtk_editable_set_text(GTK_EDITABLE(win->filter_entry), "a.");
    spin(400); /* search entries wait a moment before reporting a change */
    CHECK(g_list_model_get_n_items(G_LIST_MODEL(win->filtered)) == 1);
    gtk_editable_set_text(GTK_EDITABLE(win->filter_entry), "");
    spin(400);
    CHECK(g_list_model_get_n_items(G_LIST_MODEL(win->filtered)) == 3);

    g_print("navigation\n");
    fm_window_navigate(win, sub, TRUE, NULL);
    spin(100);
    CHECK(fm_same_path(win->history->current, sub));
    CHECK(g_list_model_get_n_items(G_LIST_MODEL(win->store)) == 1);
    act(win, "back");
    CHECK(fm_same_path(win->history->current, work));
    act(win, "forward");
    CHECK(fm_same_path(win->history->current, sub));
    act(win, "up");
    CHECK(fm_same_path(win->history->current, work));
    CHECK(selected_count(win) == 1); /* Up selects the folder you came from */
    gtk_editable_set_text(GTK_EDITABLE(win->address), sub);
    g_signal_emit_by_name(win->address, "activate");
    spin(100);
    CHECK(fm_same_path(win->history->current, sub));
    fm_window_navigate(win, work, TRUE, NULL);

    g_print("selection and buttons\n");
    fm_window_show_path(win, a_txt);
    spin(100);
    CHECK(selected_count(win) == 1);
    CHECK(g_action_group_get_action_enabled(G_ACTION_GROUP(win->window), "rename"));
    CHECK(g_action_group_get_action_enabled(G_ACTION_GROUP(win->window), "edit"));
    act(win, "select-all");
    CHECK(selected_count(win) == 3);
    CHECK(!g_action_group_get_action_enabled(G_ACTION_GROUP(win->window), "rename"));

    g_print("copy, paste, undo\n");
    fm_window_show_path(win, a_txt);
    act(win, "copy");
    CHECK(g_action_group_get_action_enabled(G_ACTION_GROUP(win->window), "paste"));
    act(win, "paste");
    CHECK(wait_idle(win));
    CHECK(exists_in(work, "a (2).txt"));
    CHECK(selected_count(win) == 1); /* the new copy is selected */
    act(win, "undo");
    CHECK(wait_idle(win));
    CHECK(!exists_in(work, "a (2).txt"));
    CHECK(fm_bin_count(bin) == 1); /* undo of a copy goes to the bin, not gone for good */

    g_print("cut and paste into a folder\n");
    fm_window_show_path(win, b_dat);
    act(win, "cut");
    fm_window_navigate(win, sub, TRUE, NULL);
    act(win, "paste");
    CHECK(wait_idle(win));
    CHECK(exists_in(sub, "b.dat"));
    CHECK(!exists_in(work, "b.dat"));
    CHECK(!g_action_group_get_action_enabled(G_ACTION_GROUP(win->window), "paste")); /* a cut pastes once */
    act(win, "undo");
    CHECK(wait_idle(win));
    CHECK(exists_in(work, "b.dat"));
    fm_window_navigate(win, work, TRUE, NULL);

    g_print("name boxes\n");
    act(win, "new-folder");
    CHECK(find_window("New Folder") != NULL);
    close_others(win);
    act(win, "new-file");
    CHECK(find_window("New File") != NULL);
    close_others(win);
    fm_window_show_path(win, a_txt);
    act(win, "rename");
    CHECK(find_window("Rename") != NULL);
    close_others(win);

    g_print("delete asks first\n");
    fm_window_show_path(win, a_txt);
    act(win, "delete");
    CHECK(visible_windows() == 2); /* the question */
    CHECK(exists_in(work, "a.txt"));
    close_others(win);

    g_print("editor\n");
    fm_editor_open(win, a_txt);
    spin(200);
    CHECK(find_window("a.txt - Text Editor") != NULL);
    close_others(win);
    fm_editor_open(win, b_dat); /* binary: asks to open with the default app instead */
    spin(200);
    CHECK(find_window("Text Editor") == NULL);
    CHECK(visible_windows() == 2);
    close_others(win);

    g_print("properties\n");
    fm_window_show_path(win, a_txt);
    act(win, "properties");
    CHECK(find_window("Properties of a.txt") != NULL);
    close_others(win);
    fm_properties_open(win, sub);
    spin(500); /* folder size is counted in the background */
    CHECK(find_window("Properties of sub") != NULL);
    close_others(win);
    fm_properties_open(win, sub); /* closing while it still counts must not crash */
    close_others(win);
    spin(300);

    g_print("search\n");
    act(win, "search");
    CHECK(win->search_window != NULL);
    act(win, "search"); /* second time brings the same window forward */
    CHECK(visible_windows() == 2);
    gtk_window_destroy(win->search_window);
    spin(100);
    CHECK(win->search_window == NULL);

    g_print("tree view\n");
    act(win, "tree-view");
    spin(600);
    CHECK(win->tree_windows != NULL);
    CHECK(find_window("Tree View of work") != NULL);
    fm_window_show_path(win, sub);
    act(win, "tree-view-selected");
    spin(400);
    CHECK(find_window("Tree View of sub") != NULL);
    CHECK(g_list_length(win->tree_windows) == 2);
    close_others(win);
    CHECK(win->tree_windows == NULL);

    g_print("recycle bin\n");
    act(win, "recycle-bin");
    CHECK(find_window("Recycle Bin") != NULL);
    close_others(win);

    g_print("compress and extract\n");
    {
        char *packed = g_build_filename(work, "a.txt.huf", NULL), *back = g_build_filename(work, "a (2).txt", NULL);
        char *text = NULL;
        fm_window_show_path(win, a_txt);
        CHECK(g_action_group_get_action_enabled(G_ACTION_GROUP(win->window), "compress"));
        CHECK(!g_action_group_get_action_enabled(G_ACTION_GROUP(win->window), "extract"));
        act(win, "compress");
        CHECK(wait_idle(win));
        CHECK(exists_in(work, "a.txt.huf"));
        CHECK(find_window("Compressed a.txt") != NULL); /* the result window with the code table */
        close_others(win);
        fm_window_show_path(win, packed);
        CHECK(g_action_group_get_action_enabled(G_ACTION_GROUP(win->window), "extract"));
        act(win, "extract");
        CHECK(wait_idle(win));
        CHECK(g_file_get_contents(back, &text, NULL, NULL) && g_strcmp0(text, "hello") == 0);
        act(win, "undo"); /* the extracted copy goes to the bin */
        CHECK(wait_idle(win));
        CHECK(!exists_in(work, "a (2).txt"));
        act(win, "undo"); /* and the .huf file */
        CHECK(wait_idle(win));
        CHECK(!exists_in(work, "a.txt.huf"));
        fm_window_show_path(win, sub);
        CHECK(!g_action_group_get_action_enabled(G_ACTION_GROUP(win->window), "compress")); /* not for folders */
        g_free(text);
        g_free(packed);
        g_free(back);
    }

    g_print("compare\n");
    {
        char *one = g_build_filename(tmp, "one.txt", NULL), *two = g_build_filename(tmp, "two.txt", NULL);
        GtkWindow *cw;
        g_file_set_contents(one, "alpha\nbeta\ngamma\n", -1, NULL);
        g_file_set_contents(two, "alpha\ngamma\ndelta\n", -1, NULL);
        fm_compare_open(win, one, two);
        cw = find_window("Compare one.txt and two.txt");
        CHECK(cw != NULL);
        CHECK(wait_label(named(GTK_WIDGET(cw), "compare-summary"), "1 line(s) removed"));
        CHECK(strstr(gtk_label_get_text(GTK_LABEL(named(GTK_WIDGET(cw), "compare-summary"))), "1 added") != NULL);
        close_others(win);
        fm_compare_open(win, one, one);
        CHECK(wait_label(named(GTK_WIDGET(find_window("Compare")), "compare-summary"), "the same"));
        close_others(win);
        fm_compare_open(win, one, two); /* closing while it still compares must not crash */
        close_others(win);
        spin(200);
        fm_window_show_path(win, a_txt);
        CHECK(g_action_group_get_action_enabled(G_ACTION_GROUP(win->window), "compare"));
        fm_window_show_path(win, sub);
        CHECK(!g_action_group_get_action_enabled(G_ACTION_GROUP(win->window), "compare"));
        g_free(one);
        g_free(two);
    }

    g_print("search names and text inside files\n");
    act(win, "search");
    search_for(win, "inner", "");
    CHECK(wait_label(named(GTK_WIDGET(win->search_window), "search-status"), "Found 1 item(s)"));
    search_for(win, "", "INSIDE"); /* sub/inner.txt says "inside"; case does not matter */
    CHECK(wait_label(named(GTK_WIDGET(win->search_window), "search-status"), "Found the text in 1 file(s)"));
    search_for(win, "", "no such words anywhere");
    CHECK(wait_label(named(GTK_WIDGET(win->search_window), "search-status"), "No file contains"));
    gtk_window_destroy(win->search_window);
    spin(100);

    g_print("hidden files\n");
    g_action_group_change_action_state(G_ACTION_GROUP(win->window), "toggle-hidden", g_variant_new_boolean(TRUE));
    spin(100);
    CHECK(win->show_hidden);
    g_action_group_change_action_state(G_ACTION_GROUP(win->window), "toggle-hidden", g_variant_new_boolean(FALSE));
    spin(100);

    g_print("watcher picks up outside changes\n");
    {
        char *outside = g_build_filename(work, "from-outside.txt", NULL);
        g_file_set_contents(outside, "x", -1, NULL);
        spin(1500);
        CHECK(g_list_model_get_n_items(G_LIST_MODEL(win->store)) == 4);
        g_free(outside);
    }

    g_print("help\n");
    act(win, "shortcuts");
    CHECK(visible_windows() == 2);
    close_others(win);
    act(win, "about");
    CHECK(visible_windows() == 2);
    close_others(win);

    if (g_getenv("FM_SHOTS")) {
        g_print("screenshots\n");
        take_screenshots(win, tmp);
    }

    g_print("closing\n");
    act(win, "search");
    act(win, "tree-view");
    spin(300);
    gtk_window_close(win->window);
    spin(300);
    CHECK(visible_windows() == 0); /* Search and Tree View close with the main window */
    {
        char *settings = g_build_filename(config, "FileManagerC", "settings.ini", NULL);
        CHECK(g_file_test(settings, G_FILE_TEST_EXISTS));
        g_free(settings);
    }

    fm_ops_free(ops);
    fm_bin_free(bin);
    fm_remove_tree(tmp, NULL);
    g_free(tmp);
    g_free(work);
    g_free(sub);
    g_free(a_txt);
    g_free(b_dat);
    g_free(bin_dir);
}

int main(int argc, char **argv)
{
    /* The checks run once the app is up, the same way the real program starts. */
    GtkApplication *app = gtk_application_new("com.example.FileManagerProTest", G_APPLICATION_NON_UNIQUE);
    int status;

    setvbuf(stdout, NULL, _IONBF, 0); /* show progress even if the run is killed */
    /* keep settings away from the real user profile (must be set before GTK starts) */
    config = g_build_filename(g_get_tmp_dir(), "fmgui-config", NULL);
    data = g_build_filename(g_get_tmp_dir(), "fmgui-data", NULL);
    /* Draw text through fontconfig instead of the Windows font backend: the Windows one
     * cannot find a font for the emoji icons ("All font fallbacks failed"). */
    g_setenv("PANGOCAIRO_BACKEND", "fc", FALSE);
    g_setenv("XDG_CONFIG_HOME", config, TRUE);
    g_setenv("XDG_DATA_HOME", data, TRUE);
    g_log_set_writer_func(count_problems, NULL, NULL);
    g_signal_connect(app, "activate", G_CALLBACK(run_tests), NULL);
    status = g_application_run(G_APPLICATION(app), argc, argv);
    g_object_unref(app);
    fm_remove_tree(config, NULL);
    fm_remove_tree(data, NULL);

    CHECK(status == 0);
    CHECK(problems_logged == 0);
    g_print("\n%s (%d failed)\n", failures ? "FAILED" : "ALL PASSED", failures);
    return failures ? 1 : 0;
}
