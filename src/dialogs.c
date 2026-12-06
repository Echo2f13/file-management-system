/* dialogs.c - every window besides the main one (see dialogs.h). */
#include "dialogs.h"

#include <stdio.h>
#include <string.h>

#include "item.h"
#include "scan.h"
#include "strsearch.h"
#include "textdiff.h"
#include "util.h"

#define SCAN_LIMIT 1000000 /* items; stops runaway scans of a whole huge disk */
#define LARGEST_COUNT 50

/* ===== shared helpers ======================================================== */

static void close_on_escape(GtkWindow *window)
{
    GtkEventController *keys = gtk_shortcut_controller_new();
    gtk_shortcut_controller_add_shortcut(GTK_SHORTCUT_CONTROLLER(keys),
                                         gtk_shortcut_new(gtk_shortcut_trigger_parse_string("Escape"),
                                                          gtk_named_action_new("window.close")));
    gtk_widget_add_controller(GTK_WIDGET(window), keys);
}

/* A new window. With a parent it stays on top of it; modal blocks the parent. */
static GtkWindow *new_window(GtkWindow *parent, const char *title, int width, int height, gboolean modal)
{
    GtkWindow *w = GTK_WINDOW(gtk_window_new());
    gtk_window_set_title(w, title);
    gtk_window_set_default_size(w, width, height);
    if (parent)
        gtk_window_set_transient_for(w, parent);
    gtk_window_set_modal(w, modal);
    gtk_window_set_destroy_with_parent(w, parent != NULL);
    close_on_escape(w);
    return w;
}

static GtkWidget *vbox(int spacing, int margin)
{
    GtkWidget *b = gtk_box_new(GTK_ORIENTATION_VERTICAL, spacing);
    gtk_widget_set_margin_start(b, margin);
    gtk_widget_set_margin_end(b, margin);
    gtk_widget_set_margin_top(b, margin);
    gtk_widget_set_margin_bottom(b, margin);
    return b;
}

static GtkWidget *hbox(int spacing)
{
    return gtk_box_new(GTK_ORIENTATION_HORIZONTAL, spacing);
}

static GtkWidget *button(const char *label, const char *css)
{
    GtkWidget *b = gtk_button_new_with_label(label);
    if (css)
        gtk_widget_add_css_class(b, css);
    return b;
}

static GtkWidget *label_left(const char *text, const char *css)
{
    GtkWidget *l = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_label_set_wrap(GTK_LABEL(l), TRUE);
    if (css)
        gtk_widget_add_css_class(l, css);
    return l;
}

/* A spacer that pushes the next buttons to the right. */
static GtkWidget *spring(void)
{
    GtkWidget *s = gtk_label_new(NULL);
    gtk_widget_set_hexpand(s, TRUE);
    return s;
}

static GtkWidget *scrolled(GtkWidget *child)
{
    GtkWidget *s = gtk_scrolled_window_new();
    gtk_scrolled_window_set_has_frame(GTK_SCROLLED_WINDOW(s), TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(s), child);
    gtk_widget_set_vexpand(s, TRUE);
    return s;
}

/* ===== alerts ================================================================== */

void fm_alert(GtkWindow *parent, const char *message, const char *detail)
{
    GtkAlertDialog *d = gtk_alert_dialog_new("%s", message);
    if (detail)
        gtk_alert_dialog_set_detail(d, detail);
    gtk_alert_dialog_set_buttons(d, (const char *[]){"OK!", NULL});
    gtk_alert_dialog_show(d, parent);
    g_object_unref(d);
}

typedef struct {
    void (*on_yes)(gpointer);
    gpointer data;
    GDestroyNotify destroy;
} ConfirmJob;

static void confirm_done(GObject *src, GAsyncResult *res, gpointer user_data)
{
    ConfirmJob *job = user_data;
    int choice = gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(src), res, NULL);
    if (choice == 1)
        job->on_yes(job->data);
    if (job->destroy)
        job->destroy(job->data);
    g_free(job);
}

void fm_confirm(GtkWindow *parent, const char *message, const char *detail, const char *yes_label,
                void (*on_yes)(gpointer data), gpointer data, GDestroyNotify destroy)
{
    GtkAlertDialog *d = gtk_alert_dialog_new("%s", message);
    ConfirmJob *job = g_new0(ConfirmJob, 1);
    job->on_yes = on_yes;
    job->data = data;
    job->destroy = destroy;
    if (detail)
        gtk_alert_dialog_set_detail(d, detail);
    gtk_alert_dialog_set_buttons(d, (const char *[]){"Nope", yes_label, NULL});
    gtk_alert_dialog_set_cancel_button(d, 0);
    gtk_alert_dialog_set_default_button(d, 1);
    gtk_alert_dialog_choose(d, parent, NULL, confirm_done, job);
    g_object_unref(d);
}

/* ===== name box ================================================================= */

typedef struct {
    GtkWindow *window;
    GtkWidget *entry;
    GtkWidget *error;
    FmNameApply apply;
    gpointer data;
    GDestroyNotify destroy;
    int select_chars; /* how much to pre-select: the name without its extension */
    guint select_idle;
} NameBox;

static void name_box_free(NameBox *box)
{
    if (box->select_idle) /* closed before the text got selected */
        g_source_remove(box->select_idle);
    if (box->destroy)
        box->destroy(box->data);
    g_free(box);
}

static void name_ok(GtkWidget *w, NameBox *box)
{
    char *why = NULL;
    (void)w;
    if (box->apply(gtk_editable_get_text(GTK_EDITABLE(box->entry)), &why, box->data)) {
        gtk_window_destroy(box->window);
        return;
    }
    /* keep the window and what was typed; just say what's wrong */
    gtk_label_set_text(GTK_LABEL(box->error), why);
    gtk_widget_set_visible(box->error, TRUE);
    gtk_widget_grab_focus(box->entry);
    g_free(why);
}

static gboolean name_select(gpointer data)
{
    NameBox *box = data;
    box->select_idle = 0;
    gtk_editable_select_region(GTK_EDITABLE(box->entry), 0, box->select_chars);
    return G_SOURCE_REMOVE;
}

void fm_ask_name(GtkWindow *parent, const char *title, const char *label, const char *initial,
                 gboolean select_stem, FmNameApply apply, gpointer data, GDestroyNotify destroy)
{
    NameBox *box = g_new0(NameBox, 1);
    GtkWidget *content = vbox(8, 14), *buttons = hbox(8), *ok, *cancel;
    const char *dot = strrchr(initial, '.');

    box->window = new_window(parent, title, 460, -1, TRUE);
    gtk_window_set_resizable(box->window, FALSE);
    box->apply = apply;
    box->data = data;
    box->destroy = destroy;
    box->select_chars = (select_stem && dot && dot != initial) ? (int)g_utf8_strlen(initial, dot - initial) : -1;
    g_object_set_data_full(G_OBJECT(box->window), "box", box, (GDestroyNotify)name_box_free);

    gtk_box_append(GTK_BOX(content), label_left(label, "heading"));
    box->entry = gtk_entry_new();
    gtk_editable_set_text(GTK_EDITABLE(box->entry), initial);
    g_signal_connect(box->entry, "activate", G_CALLBACK(name_ok), box);
    gtk_box_append(GTK_BOX(content), box->entry);
    box->error = label_left("", "error-text");
    gtk_widget_set_visible(box->error, FALSE);
    gtk_box_append(GTK_BOX(content), box->error);

    ok = button("OK", "fancy");
    cancel = button("Cancel", NULL);
    g_signal_connect(ok, "clicked", G_CALLBACK(name_ok), box);
    g_signal_connect_swapped(cancel, "clicked", G_CALLBACK(gtk_window_destroy), box->window);
    gtk_box_append(GTK_BOX(buttons), spring());
    gtk_box_append(GTK_BOX(buttons), ok);
    gtk_box_append(GTK_BOX(buttons), cancel);
    gtk_box_append(GTK_BOX(content), buttons);
    gtk_window_set_child(box->window, content);
    gtk_window_present(box->window);
    gtk_widget_grab_focus(box->entry);
    box->select_idle = g_idle_add(name_select, box);
}

/* ===== text editor ================================================================ */

typedef struct {
    FmWindow *win;
    GtkWindow *window;
    GtkTextBuffer *buffer;
    GtkLabel *info;
    char *path;
    char *name;
} Editor;

static void editor_free(Editor *ed)
{
    fm_window_refresh(ed->win); /* the file's size / date changed */
    g_free(ed->path);
    g_free(ed->name);
    g_free(ed);
}

static void editor_update_title(Editor *ed)
{
    gboolean dirty = gtk_text_buffer_get_modified(ed->buffer);
    char *title = g_strdup_printf("%s%s - Text Editor", dirty ? "*" : "", ed->name);
    char *info = g_strdup_printf("%d lines  |  %d characters%s", gtk_text_buffer_get_line_count(ed->buffer),
                                 gtk_text_buffer_get_char_count(ed->buffer), dirty ? "  |  not saved" : "");
    gtk_window_set_title(ed->window, title);
    gtk_label_set_text(ed->info, info);
    g_free(title);
    g_free(info);
}

static gboolean editor_save(Editor *ed)
{
    GtkTextIter start, end;
    GError *err = NULL;
    char *text;
    gboolean ok;

    gtk_text_buffer_get_bounds(ed->buffer, &start, &end);
    text = gtk_text_buffer_get_text(ed->buffer, &start, &end, FALSE);
    ok = fm_write_text(ed->path, text, &err);
    g_free(text);
    if (!ok) {
        /* e.g. read-only: the editor stays open with the text, nothing is lost */
        fm_alert(ed->window, "Could not save", err->message);
        g_error_free(err);
        return FALSE;
    }
    gtk_text_buffer_set_modified(ed->buffer, FALSE);
    editor_update_title(ed);
    return TRUE;
}

static void editor_close_answer(GObject *src, GAsyncResult *res, gpointer data)
{
    Editor *ed = data;
    int choice = gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(src), res, NULL);
    if (choice == 2) { /* Save */
        if (editor_save(ed))
            gtk_window_destroy(ed->window);
    } else if (choice == 1) { /* Don't save */
        gtk_window_destroy(ed->window);
    }
}

static gboolean editor_close_request(GtkWindow *w, Editor *ed)
{
    GtkAlertDialog *d;
    (void)w;
    if (!gtk_text_buffer_get_modified(ed->buffer))
        return FALSE;
    d = gtk_alert_dialog_new("Save your changes to '%s'?", ed->name);
    gtk_alert_dialog_set_detail(d, "Your changes will be lost if you don't save them.");
    gtk_alert_dialog_set_buttons(d, (const char *[]){"Cancel", "Don't save", "Save", NULL});
    gtk_alert_dialog_set_cancel_button(d, 0);
    gtk_alert_dialog_set_default_button(d, 2);
    gtk_alert_dialog_choose(d, ed->window, NULL, editor_close_answer, ed);
    g_object_unref(d);
    return TRUE; /* wait for the answer */
}

static gboolean editor_save_shortcut(GtkWidget *w, GVariant *args, gpointer data)
{
    (void)w;
    (void)args;
    editor_save(data);
    return TRUE;
}

typedef struct {
    FmWindow *win;
    char *path;
} OpenInstead;

static void open_instead(gpointer data)
{
    OpenInstead *o = data;
    fm_window_open_default(o->win, o->path);
}

static void open_instead_free(gpointer data)
{
    OpenInstead *o = data;
    g_free(o->path);
    g_free(o);
}

void fm_editor_open(FmWindow *win, const char *path)
{
    GError *err = NULL;
    char *text = fm_read_text(path, &err);
    Editor *ed;
    GtkWidget *content, *bar, *view, *save, *close;
    GtkEventController *keys;

    if (text == NULL) {
        OpenInstead *o = g_new0(OpenInstead, 1);
        char *detail = g_strdup_printf("%s\n\nOpen it with its default app instead?", err->message);
        o->win = win;
        o->path = g_strdup(path);
        fm_confirm(win->window, "The text editor can't open this file", detail, "Open with default app",
                   open_instead, o, open_instead_free);
        g_free(detail);
        g_error_free(err);
        return;
    }
    ed = g_new0(Editor, 1);
    ed->win = win;
    ed->path = g_strdup(path);
    ed->name = g_path_get_basename(path);
    ed->window = new_window(win->window, ed->name, 820, 600, FALSE);
    g_object_set_data_full(G_OBJECT(ed->window), "editor", ed, (GDestroyNotify)editor_free);

    content = vbox(6, 10);
    bar = hbox(8);
    save = button("\xF0\x9F\x92\xBE Save (Ctrl+S)", "fancy");
    close = button("Close", NULL);
    ed->info = GTK_LABEL(label_left("", "muted"));
    gtk_box_append(GTK_BOX(bar), save);
    gtk_box_append(GTK_BOX(bar), close);
    gtk_box_append(GTK_BOX(bar), GTK_WIDGET(ed->info));
    gtk_box_append(GTK_BOX(content), bar);

    view = gtk_text_view_new();
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(view), TRUE);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(view), 6);
    ed->buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
    gtk_text_buffer_set_text(ed->buffer, text, -1);
    gtk_text_buffer_set_modified(ed->buffer, FALSE);
    {
        GtkTextIter start;
        gtk_text_buffer_get_start_iter(ed->buffer, &start);
        gtk_text_buffer_place_cursor(ed->buffer, &start);
    }
    g_free(text);
    gtk_box_append(GTK_BOX(content), scrolled(view));
    gtk_window_set_child(ed->window, content);

    g_signal_connect_swapped(ed->buffer, "modified-changed", G_CALLBACK(editor_update_title), ed);
    g_signal_connect_swapped(ed->buffer, "changed", G_CALLBACK(editor_update_title), ed);
    g_signal_connect_swapped(save, "clicked", G_CALLBACK(editor_save), ed);
    g_signal_connect_swapped(close, "clicked", G_CALLBACK(gtk_window_close), ed->window);
    g_signal_connect(ed->window, "close-request", G_CALLBACK(editor_close_request), ed);
    keys = gtk_shortcut_controller_new();
    gtk_shortcut_controller_set_scope(GTK_SHORTCUT_CONTROLLER(keys), GTK_SHORTCUT_SCOPE_MANAGED);
    gtk_shortcut_controller_add_shortcut(GTK_SHORTCUT_CONTROLLER(keys),
                                         gtk_shortcut_new(gtk_shortcut_trigger_parse_string("<Control>s"),
                                                          gtk_callback_action_new(editor_save_shortcut, ed, NULL)));
    gtk_widget_add_controller(GTK_WIDGET(ed->window), keys);
    editor_update_title(ed);
    gtk_window_present(ed->window);
    gtk_widget_grab_focus(view);
}

/* ===== properties ================================================================== */

typedef struct {
    FmWindow *win;
    GtkWindow *window;
    char *path;
    gboolean was_readonly, was_hidden;
    GtkWidget *readonly, *hidden, *size_label;
    GCancellable *cancel;
    gboolean destroyed, counting;
} Props;

static void props_free(Props *p)
{
    g_object_unref(p->cancel);
    g_free(p->path);
    g_free(p);
}

static void props_destroyed(GtkWidget *w, Props *p)
{
    (void)w;
    p->destroyed = TRUE;
    g_cancellable_cancel(p->cancel);
    if (!p->counting)
        props_free(p);
}

static void count_thread(GTask *task, gpointer src, gpointer data, GCancellable *cancel)
{
    Props *p = data;
    (void)src;
    g_task_return_pointer(task, fm_scan(p->path, TRUE, 0, cancel, NULL, NULL), (GDestroyNotify)fm_scan_free);
}

static void count_done(GObject *src, GAsyncResult *res, gpointer data)
{
    Props *p = data;
    FmScan *scan = g_task_propagate_pointer(G_TASK(res), NULL);
    (void)src;
    p->counting = FALSE;
    if (p->destroyed) {
        fm_scan_free(scan);
        props_free(p);
        return;
    }
    if (scan) {
        char *size = fm_format_size(scan->root->size);
        char *text = g_strdup_printf("%s  (%d files, %d folders inside)", size, scan->n_files, scan->n_dirs);
        gtk_label_set_text(GTK_LABEL(p->size_label), text);
        g_free(text);
        g_free(size);
        fm_scan_free(scan);
    }
}

static void props_ok(GtkWidget *w, Props *p)
{
    gboolean ro = gtk_check_button_get_active(GTK_CHECK_BUTTON(p->readonly));
    gboolean hid = gtk_check_button_get_active(GTK_CHECK_BUTTON(p->hidden));
    GError *err = NULL;
    (void)w;
    if (ro != p->was_readonly || hid != p->was_hidden) {
        if (!fm_set_attributes(p->path, ro, hid, &err)) {
            fm_alert(p->window, "Could not change the attributes", err->message);
            g_error_free(err);
            return;
        }
        fm_window_refresh(p->win);
    }
    gtk_window_destroy(p->window);
}

static void grid_row(GtkGrid *grid, int row, const char *name, GtkWidget *value)
{
    GtkWidget *l = gtk_label_new(name);
    gtk_label_set_xalign(GTK_LABEL(l), 1);
    gtk_widget_add_css_class(l, "heading");
    gtk_grid_attach(grid, l, 0, row, 1, 1);
    gtk_widget_set_hexpand(value, TRUE);
    gtk_grid_attach(grid, value, 1, row, 1, 1);
}

static GtkWidget *value_label(const char *text)
{
    GtkWidget *l = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_label_set_selectable(GTK_LABEL(l), TRUE);
    gtk_label_set_wrap(GTK_LABEL(l), TRUE);
    return l;
}

void fm_properties_open(FmWindow *win, const char *path)
{
    GError *err = NULL;
    FmFileInfo *info = fm_file_info_new(path, &err);
    Props *p;
    GtkWidget *content, *grid, *location, *buttons, *ok, *cancel, *attrs;
    char *title, *text, *folder;
    int row = 0;

    if (info == NULL) {
        fm_alert(win->window, "Could not read this item", err->message);
        g_error_free(err);
        return;
    }
    p = g_new0(Props, 1);
    p->win = win;
    p->path = g_strdup(path);
    p->cancel = g_cancellable_new();
    p->was_readonly = info->readonly;
    p->was_hidden = info->hidden;
    title = g_strdup_printf("\xE2\x84\xB9 Properties of %s", fm_is_root(path) ? path : info->name);
    p->window = new_window(win->window, title, 520, -1, TRUE);
    g_free(title);
    g_signal_connect(p->window, "destroy", G_CALLBACK(props_destroyed), p);

    content = vbox(10, 14);
    grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    text = g_strdup_printf("%s %s", fm_emoji_for(info->name, info->is_dir), fm_is_root(path) ? path : info->name);
    grid_row(GTK_GRID(grid), row++, "Name:", value_label(text));
    g_free(text);
    grid_row(GTK_GRID(grid), row++, "Type:", value_label(info->type_name));
    /* the full folder path in a read-only box, so a long one is never cut off */
    folder = g_path_get_dirname(path);
    location = gtk_entry_new();
    gtk_editable_set_text(GTK_EDITABLE(location), fm_is_root(path) ? path : folder);
    gtk_editable_set_editable(GTK_EDITABLE(location), FALSE);
    gtk_widget_set_size_request(location, 360, -1);
    grid_row(GTK_GRID(grid), row++, "Location:", location);
    g_free(folder);
    if (info->is_dir) {
        p->size_label = value_label("Calculating...");
        p->counting = TRUE;
        {
            GTask *task = g_task_new(NULL, p->cancel, count_done, p);
            g_task_set_task_data(task, p, NULL);
            g_task_run_in_thread(task, count_thread);
            g_object_unref(task);
        }
    } else {
        char *size = fm_format_size(info->size);
        text = g_strdup_printf("%s  (%" G_GINT64_FORMAT " bytes)", size, info->size);
        p->size_label = value_label(text);
        g_free(text);
        g_free(size);
    }
    grid_row(GTK_GRID(grid), row++, "Size:", p->size_label);
    text = fm_format_time(info->created);
    grid_row(GTK_GRID(grid), row++, "Created:", value_label(text));
    g_free(text);
    text = fm_format_time(info->modified);
    grid_row(GTK_GRID(grid), row++, "Modified:", value_label(text));
    g_free(text);
    text = fm_format_time(info->accessed);
    grid_row(GTK_GRID(grid), row++, "Opened:", value_label(text));
    g_free(text);
    attrs = hbox(14);
    p->readonly = gtk_check_button_new_with_label("Read-only \xF0\x9F\x94\x92");
    p->hidden = gtk_check_button_new_with_label("Hidden \xF0\x9F\x91\xBB");
    gtk_check_button_set_active(GTK_CHECK_BUTTON(p->readonly), info->readonly);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(p->hidden), info->hidden);
    gtk_box_append(GTK_BOX(attrs), p->readonly);
    gtk_box_append(GTK_BOX(attrs), p->hidden);
    grid_row(GTK_GRID(grid), row++, "Attributes:", attrs);
    gtk_box_append(GTK_BOX(content), grid);

    buttons = hbox(8);
    ok = button("OK", "fancy");
    cancel = button("Cancel", NULL);
    g_signal_connect(ok, "clicked", G_CALLBACK(props_ok), p);
    g_signal_connect_swapped(cancel, "clicked", G_CALLBACK(gtk_window_destroy), p->window);
    gtk_box_append(GTK_BOX(buttons), spring());
    gtk_box_append(GTK_BOX(buttons), ok);
    gtk_box_append(GTK_BOX(buttons), cancel);
    gtk_box_append(GTK_BOX(content), buttons);
    gtk_window_set_child(p->window, content);
    gtk_window_set_default_widget(p->window, ok);
    fm_file_info_free(info);
    gtk_window_present(p->window);
}

/* ===== columns for scan results =================================================== */

static char *node_name(FmItem *i)
{
    return g_strdup_printf("%s  %s", fm_emoji_for(i->node->name, i->node->is_dir), i->node->name);
}

static char *node_size(FmItem *i)
{
    return fm_format_size(i->node->size);
}

static char *node_folder(FmItem *i)
{
    return g_path_get_dirname(i->node->path);
}

static char *node_modified(FmItem *i)
{
    return fm_format_time(i->node->modified);
}

static char *node_percent(FmItem *i)
{
    const FmDirNode *parent = i->node->parent;
    if (parent == NULL)
        return g_strdup("100.0 %");
    return g_strdup_printf("%.1f %%", parent->size ? 100.0 * (double)i->node->size / (double)parent->size : 0.0);
}

static char *note_text(FmItem *i)
{
    return g_strdup(i->note ? i->note : "");
}

static char *node_items(FmItem *i)
{
    if (!i->node->is_dir)
        return g_strdup("");
    return g_strdup_printf("%d folders, %d files", i->node->n_dirs, i->node->n_files);
}

static void add_column(GtkColumnView *view, const char *title, FmCellText text, gboolean expander, float xalign,
                       int width, gboolean expand)
{
    GtkColumnViewColumn *col = fm_column(title, text, expander, xalign);
    if (width > 0)
        gtk_column_view_column_set_fixed_width(col, width);
    gtk_column_view_column_set_expand(col, expand);
    gtk_column_view_append_column(view, col);
    g_object_unref(col);
}

static GtkColumnView *new_column_view(GListModel *model)
{
    GtkColumnView *view = GTK_COLUMN_VIEW(gtk_column_view_new(GTK_SELECTION_MODEL(gtk_single_selection_new(model))));
    gtk_column_view_set_show_row_separators(view, FALSE);
    return view;
}

/* Jump to a double-clicked result in the main window. */
static void result_activated(GtkColumnView *view, guint pos, FmWindow *win)
{
    gpointer object = g_list_model_get_item(G_LIST_MODEL(gtk_column_view_get_model(view)), pos);
    FmItem *item = fm_item_from_object(object);
    if (item && fm_item_path(item))
        fm_window_show_path(win, fm_item_path(item));
    if (item)
        g_object_unref(item);
    g_object_unref(object);
}

/* ===== search ======================================================================= */

typedef struct {
    FmWindow *win;
    GtkWindow *window;
    GtkWidget *root, *name, *match, *exts, *kind, *text;
    GtkWidget *min_on, *min_value, *min_unit, *max_on, *max_value, *max_unit;
    GtkWidget *after_on, *after, *before_on, *before;
    GtkWidget *status, *search_btn, *stop_btn, *rescan_btn;
    GListStore *results;
    GtkColumnViewColumn *found_col; /* "Found text", only shown for text searches */
    GtkColumnViewColumn *folder_col; /* made narrower to leave room for "Found text" */
    FmScan *scan;     /* the folder read into memory; searches reuse it */
    char *scan_root;
    gboolean scan_hidden;
    GCancellable *cancel;
    gboolean scanning, grepping, destroyed, search_after_scan;
    volatile gint progress;
    int grep_total;
    guint progress_timer;
} Search;

static void search_free(Search *s)
{
    fm_scan_free(s->scan);
    g_free(s->scan_root);
    g_clear_object(&s->cancel);
    g_object_unref(s->results);
    g_free(s);
}

static void search_set_busy(Search *s, gboolean busy)
{
    gtk_widget_set_sensitive(s->search_btn, !busy);
    gtk_widget_set_sensitive(s->rescan_btn, !busy);
    gtk_widget_set_sensitive(s->stop_btn, busy);
}

static gint64 size_value(GtkWidget *spin, GtkWidget *unit)
{
    static const gint64 mult[] = {1, 1024, 1024 * 1024, (gint64)1024 * 1024 * 1024};
    return (gint64)(gtk_spin_button_get_value(GTK_SPIN_BUTTON(spin)) *
                    (double)mult[gtk_drop_down_get_selected(GTK_DROP_DOWN(unit))]);
}

/* "2026-12-06" -> unix seconds (start of the day, or end of it). 0 if it does not parse. */
static gint64 parse_date(const char *text, gboolean end_of_day)
{
    int y, m, d;
    GDateTime *dt;
    gint64 t;
    if (sscanf(text, "%d-%d-%d", &y, &m, &d) != 3)
        return 0;
    dt = g_date_time_new_local(y, m, d, end_of_day ? 23 : 0, end_of_day ? 59 : 0, end_of_day ? 59.0 : 0.0);
    if (dt == NULL)
        return 0;
    t = g_date_time_to_unix(dt);
    g_date_time_unref(dt);
    return t;
}

/* Puts FmItems in the results list (takes the array). */
static void show_results(Search *s, GPtrArray *items, gboolean with_text)
{
    gtk_column_view_column_set_visible(s->found_col, with_text);
    gtk_column_view_column_set_fixed_width(s->folder_col, with_text ? 170 : 360);
    g_list_store_splice(s->results, 0, g_list_model_get_n_items(G_LIST_MODEL(s->results)), items->pdata, items->len);
    g_ptr_array_unref(items);
}

static void start_grep(Search *s, GPtrArray *nodes, const char *pattern);

static void run_search(Search *s)
{
    FmCriteria c = {0};
    GPtrArray *found, *items;
    char **exts = fm_parse_extensions(gtk_editable_get_text(GTK_EDITABLE(s->exts)));
    const char *want = gtk_editable_get_text(GTK_EDITABLE(s->text));
    gint64 started;
    double ms;
    char *msg;

    c.name = gtk_editable_get_text(GTK_EDITABLE(s->name));
    c.match = (FmMatch)gtk_drop_down_get_selected(GTK_DROP_DOWN(s->match));
    c.kind = (FmKind)gtk_drop_down_get_selected(GTK_DROP_DOWN(s->kind));
    c.extensions = exts;
    c.min_size = gtk_check_button_get_active(GTK_CHECK_BUTTON(s->min_on)) ? size_value(s->min_value, s->min_unit) : -1;
    c.max_size = gtk_check_button_get_active(GTK_CHECK_BUTTON(s->max_on)) ? size_value(s->max_value, s->max_unit) : -1;
    if (gtk_check_button_get_active(GTK_CHECK_BUTTON(s->after_on))) {
        c.modified_after = parse_date(gtk_editable_get_text(GTK_EDITABLE(s->after)), FALSE);
        if (c.modified_after == 0) {
            fm_alert(s->window, "Invalid date", "Write dates like 2026-12-06 (year-month-day).");
            g_strfreev(exts);
            return;
        }
    }
    if (gtk_check_button_get_active(GTK_CHECK_BUTTON(s->before_on))) {
        c.modified_before = parse_date(gtk_editable_get_text(GTK_EDITABLE(s->before)), TRUE);
        if (c.modified_before == 0) {
            fm_alert(s->window, "Invalid date", "Write dates like 2026-12-06 (year-month-day).");
            g_strfreev(exts);
            return;
        }
    }
    if (*want)
        c.kind = FM_KIND_FILES; /* only files have text inside */
    started = g_get_monotonic_time();
    found = fm_scan_search(s->scan, &c);
    ms = (double)(g_get_monotonic_time() - started) / 1000.0;
    g_strfreev(exts);
    if (*want) {
        start_grep(s, found, want); /* the names only narrowed it down; now look inside */
        return;
    }
    items = g_ptr_array_new_with_free_func(g_object_unref);
    for (guint i = 0; i < found->len; i++)
        g_ptr_array_add(items, fm_item_new_node(g_ptr_array_index(found, i)));
    show_results(s, items, FALSE);
    msg = g_strdup_printf("Found %u item(s) in %.2f ms  (searched %d files and %d folders%s).  "
                          "Double-click one to go there.",
                          found->len, ms, s->scan->n_files, s->scan->n_dirs,
                          s->scan->truncated ? ", stopped at the limit" : "");
    gtk_label_set_text(GTK_LABEL(s->status), found->len ? msg : "No matches. Try different filters.");
    g_free(msg);
    g_ptr_array_unref(found);
}

/* ----- looking inside files (in a thread) ----- */

typedef struct {
    Search *s;
    GPtrArray *nodes; /* files whose names passed the filters (owned by s->scan) */
    char *pattern;
    GPtrArray *items; /* FmItem* for every file that contains the text */
    gint64 started;
} Grep;

static void grep_free(Grep *g)
{
    g_ptr_array_unref(g->nodes);
    g_free(g->pattern);
    g_ptr_array_unref(g->items);
    g_free(g);
}

static void grep_thread(GTask *task, gpointer src, gpointer data, GCancellable *cancel)
{
    Grep *g = data;
    FmFinder *finder = fm_finder_new(g->pattern, TRUE); /* Two-Way + rare-byte skip */
    (void)src;
    for (guint i = 0; i < g->nodes->len && !g_cancellable_is_cancelled(cancel); i++) {
        FmDirNode *n = g_ptr_array_index(g->nodes, i);
        FmTextHit hit;
        if (fm_file_find_text(finder, n->path, &hit, NULL)) {
            FmItem *item = fm_item_new_node(n);
            item->note = hit.count > 1
                             ? g_strdup_printf("line %" G_GINT64_FORMAT ":  %s   (%d times)", hit.line, hit.preview, hit.count)
                             : g_strdup_printf("line %" G_GINT64_FORMAT ":  %s", hit.line, hit.preview);
            g_ptr_array_add(g->items, item);
            g_free(hit.preview);
        }
        g_atomic_int_set(&g->s->progress, (gint)i + 1);
    }
    fm_finder_free(finder);
    g_task_return_boolean(task, TRUE);
}

static gboolean grep_progress(gpointer data)
{
    Search *s = data;
    char *msg = g_strdup_printf("Looking inside files... %d of %d", g_atomic_int_get(&s->progress), s->grep_total);
    gtk_label_set_text(GTK_LABEL(s->status), msg);
    g_free(msg);
    return G_SOURCE_CONTINUE;
}

static void search_set_busy(Search *s, gboolean busy);

static void grep_done(GObject *src, GAsyncResult *res, gpointer data)
{
    Grep *g = data;
    Search *s = g->s;
    gboolean stopped = g_cancellable_is_cancelled(s->cancel);
    double ms = (double)(g_get_monotonic_time() - g->started) / 1000.0;
    guint looked = (guint)g_atomic_int_get(&s->progress), found = g->items->len;
    char *msg;
    (void)src;
    (void)res;

    s->grepping = FALSE;
    g_clear_handle_id(&s->progress_timer, g_source_remove);
    if (s->destroyed) {
        grep_free(g);
        search_free(s);
        return;
    }
    search_set_busy(s, FALSE);
    show_results(s, g_ptr_array_ref(g->items), TRUE);
    msg = g_strdup_printf("%sFound the text in %u file(s), looked inside %u in %.0f ms.  Double-click one to go there.",
                          stopped ? "Stopped. " : "", found, looked, ms);
    gtk_label_set_text(GTK_LABEL(s->status), found || stopped ? msg : "No file contains that text.");
    g_free(msg);
    grep_free(g);
}

static void start_grep(Search *s, GPtrArray *nodes, const char *pattern)
{
    Grep *g = g_new0(Grep, 1);
    GTask *task;
    g->s = s;
    g->nodes = nodes;
    g->pattern = g_strdup(pattern);
    g->items = g_ptr_array_new_with_free_func(g_object_unref);
    g->started = g_get_monotonic_time();
    g_list_store_remove_all(s->results);
    g_clear_object(&s->cancel);
    s->cancel = g_cancellable_new();
    s->grepping = TRUE;
    s->grep_total = (int)nodes->len;
    g_atomic_int_set(&s->progress, 0);
    search_set_busy(s, TRUE);
    grep_progress(s);
    s->progress_timer = g_timeout_add(200, grep_progress, s);
    task = g_task_new(NULL, s->cancel, grep_done, g);
    g_task_set_task_data(task, g, NULL);
    g_task_run_in_thread(task, grep_thread);
    g_object_unref(task);
}

static gboolean search_progress(gpointer data)
{
    Search *s = data;
    char *msg = g_strdup_printf("Scanning the folder... %d items so far", g_atomic_int_get(&s->progress));
    gtk_label_set_text(GTK_LABEL(s->status), msg);
    g_free(msg);
    return G_SOURCE_CONTINUE;
}

static void search_report(int count, gpointer data)
{
    Search *s = data;
    g_atomic_int_set(&s->progress, count); /* called from the scanning thread */
}

static void search_scan_thread(GTask *task, gpointer src, gpointer data, GCancellable *cancel)
{
    Search *s = data;
    FmScan *scan = fm_scan(s->scan_root, s->scan_hidden, SCAN_LIMIT, cancel, search_report, s);
    (void)src;
    if (!g_cancellable_is_cancelled(cancel))
        fm_scan_prepare_search(scan); /* trie, name table and suffix array, off the main thread */
    g_task_return_pointer(task, scan, (GDestroyNotify)fm_scan_free);
}

static void search_scan_done(GObject *src, GAsyncResult *res, gpointer data)
{
    Search *s = data;
    FmScan *scan = g_task_propagate_pointer(G_TASK(res), NULL);
    gboolean cancelled = g_cancellable_is_cancelled(s->cancel);
    (void)src;

    s->scanning = FALSE;
    g_clear_handle_id(&s->progress_timer, g_source_remove);
    if (s->destroyed) {
        fm_scan_free(scan);
        search_free(s);
        return;
    }
    search_set_busy(s, FALSE);
    if (cancelled) {
        fm_scan_free(scan);
        gtk_label_set_text(GTK_LABEL(s->status), "Search stopped.");
        return;
    }
    s->scan = scan;
    if (s->search_after_scan)
        run_search(s);
    else
        gtk_label_set_text(GTK_LABEL(s->status), "Folder scanned. Press Search.");
}

static void start_scan(Search *s, gboolean then_search)
{
    GTask *task;
    char *root = fm_normalize(gtk_editable_get_text(GTK_EDITABLE(s->root)));

    if (!g_file_test(root, G_FILE_TEST_IS_DIR)) {
        fm_alert(s->window, "That is not a folder", root);
        g_free(root);
        return;
    }
    /* the old results point into the old scan: clear them first */
    g_list_store_remove_all(s->results);
    g_clear_pointer(&s->scan, fm_scan_free);
    g_free(s->scan_root);
    s->scan_root = root;
    s->scan_hidden = s->win->show_hidden;
    g_clear_object(&s->cancel);
    s->cancel = g_cancellable_new();
    s->scanning = TRUE;
    s->search_after_scan = then_search;
    g_atomic_int_set(&s->progress, 0);
    search_set_busy(s, TRUE);
    search_progress(s);
    s->progress_timer = g_timeout_add(250, search_progress, s);
    task = g_task_new(NULL, s->cancel, search_scan_done, s);
    g_task_set_task_data(task, s, NULL);
    g_task_run_in_thread(task, search_scan_thread);
    g_object_unref(task);
}

static void search_clicked(Search *s)
{
    char *root = fm_normalize(gtk_editable_get_text(GTK_EDITABLE(s->root)));
    gboolean reuse = s->scan && s->scan_root && fm_same_path(root, s->scan_root) && s->scan_hidden == s->win->show_hidden;
    g_free(root);
    if (s->scanning || s->grepping)
        return;
    if (reuse)
        run_search(s); /* the folder is already in memory: instant */
    else
        start_scan(s, TRUE);
}

static void search_rescan(Search *s)
{
    if (!s->scanning && !s->grepping)
        start_scan(s, FALSE);
}

static void search_stop(Search *s)
{
    if (s->cancel)
        g_cancellable_cancel(s->cancel);
}

static void search_clear(Search *s)
{
    gtk_editable_set_text(GTK_EDITABLE(s->name), "");
    gtk_editable_set_text(GTK_EDITABLE(s->exts), "");
    gtk_editable_set_text(GTK_EDITABLE(s->text), "");
    gtk_drop_down_set_selected(GTK_DROP_DOWN(s->match), 0);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(s->kind), 0);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(s->min_on), FALSE);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(s->max_on), FALSE);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(s->after_on), FALSE);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(s->before_on), FALSE);
}

static void browse_done(GObject *src, GAsyncResult *res, gpointer data)
{
    Search *s = data;
    GFile *folder = gtk_file_dialog_select_folder_finish(GTK_FILE_DIALOG(src), res, NULL);
    if (folder) {
        char *path = g_file_get_path(folder);
        if (path && !s->destroyed)
            gtk_editable_set_text(GTK_EDITABLE(s->root), path);
        g_free(path);
        g_object_unref(folder);
    }
}

static void search_browse(Search *s)
{
    GtkFileDialog *d = gtk_file_dialog_new();
    GFile *start = g_file_new_for_path(gtk_editable_get_text(GTK_EDITABLE(s->root)));
    gtk_file_dialog_set_title(d, "Pick a folder to search");
    gtk_file_dialog_set_initial_folder(d, start);
    gtk_file_dialog_select_folder(d, s->window, NULL, browse_done, s);
    g_object_unref(start);
    g_object_unref(d);
}

static void search_destroyed(GtkWidget *w, Search *s)
{
    (void)w;
    s->destroyed = TRUE;
    s->win->search_window = NULL;
    g_clear_handle_id(&s->progress_timer, g_source_remove);
    if (s->scanning || s->grepping)
        g_cancellable_cancel(s->cancel); /* search_scan_done / grep_done frees s */
    else
        search_free(s);
}

static GtkWidget *size_row(GtkWidget **on, GtkWidget **value, GtkWidget **unit, const char *label)
{
    GtkWidget *row = hbox(6);
    *on = gtk_check_button_new_with_label(label);
    *value = gtk_spin_button_new_with_range(0, 1000000, 1);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(*value), 1);
    *unit = gtk_drop_down_new_from_strings((const char *[]){"bytes", "KB", "MB", "GB", NULL});
    gtk_drop_down_set_selected(GTK_DROP_DOWN(*unit), 2);
    gtk_box_append(GTK_BOX(row), *on);
    gtk_box_append(GTK_BOX(row), *value);
    gtk_box_append(GTK_BOX(row), *unit);
    return row;
}

static GtkWidget *date_row(GtkWidget **on, GtkWidget **entry, const char *label, int days_ago)
{
    GtkWidget *row = hbox(6);
    GDateTime *now = g_date_time_new_now_local(), *then = g_date_time_add_days(now, -days_ago);
    char *text = g_date_time_format(then, "%Y-%m-%d");
    *on = gtk_check_button_new_with_label(label);
    *entry = gtk_entry_new();
    gtk_editable_set_text(GTK_EDITABLE(*entry), text);
    gtk_editable_set_width_chars(GTK_EDITABLE(*entry), 11);
    gtk_widget_set_tooltip_text(*entry, "year-month-day, like 2026-12-06");
    gtk_box_append(GTK_BOX(row), *on);
    gtk_box_append(GTK_BOX(row), *entry);
    g_free(text);
    g_date_time_unref(then);
    g_date_time_unref(now);
    return row;
}

void fm_search_open(FmWindow *win)
{
    Search *s;
    GtkWidget *content, *grid, *row, *browse, *buttons, *clear;
    GtkColumnView *view;

    if (win->search_window) {
        s = g_object_get_data(G_OBJECT(win->search_window), "search");
        if (!s->scanning && !s->grepping)
            gtk_editable_set_text(GTK_EDITABLE(s->root), win->history->current);
        gtk_window_present(win->search_window);
        gtk_widget_grab_focus(s->name);
        return;
    }
    s = g_new0(Search, 1);
    s->win = win;
    s->results = g_list_store_new(FM_TYPE_ITEM);
    /* no parent: a window of its own that the main window can sit in front of */
    s->window = new_window(NULL, "\xF0\x9F\x94\x8D Search Files and Folders", 980, 680, FALSE);
    gtk_window_set_application(s->window, win->app);
    win->search_window = s->window;
    g_object_set_data(G_OBJECT(s->window), "search", s);
    g_signal_connect(s->window, "destroy", G_CALLBACK(search_destroyed), s);

    content = vbox(8, 12);
    grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 10);

    row = hbox(6);
    s->root = gtk_entry_new();
    gtk_editable_set_text(GTK_EDITABLE(s->root), win->history->current);
    gtk_widget_set_hexpand(s->root, TRUE);
    browse = button("\xF0\x9F\x93\x82 Browse...", NULL);
    g_signal_connect_swapped(browse, "clicked", G_CALLBACK(search_browse), s);
    gtk_box_append(GTK_BOX(row), s->root);
    gtk_box_append(GTK_BOX(row), browse);
    grid_row(GTK_GRID(grid), 0, "Look in:", row);

    row = hbox(6);
    s->name = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(s->name), "part of the name, like report");
    gtk_widget_set_hexpand(s->name, TRUE);
    s->match = gtk_drop_down_new_from_strings((const char *[]){"Contains", "Starts with", "Is exactly", NULL});
    gtk_widget_set_name(s->name, "search-name");
    gtk_box_append(GTK_BOX(row), s->name);
    gtk_box_append(GTK_BOX(row), s->match);
    grid_row(GTK_GRID(grid), 1, "Name:", row);

    row = hbox(6);
    s->exts = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(s->exts), "txt, pdf, docx  (empty = anything)");
    gtk_widget_set_hexpand(s->exts, TRUE);
    s->kind = gtk_drop_down_new_from_strings((const char *[]){"Files and folders", "Files only", "Folders only", NULL});
    gtk_box_append(GTK_BOX(row), s->exts);
    gtk_box_append(GTK_BOX(row), s->kind);
    grid_row(GTK_GRID(grid), 2, "Extensions:", row);

    s->text = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(s->text), "words inside the files, like invoice  (empty = don't look inside)");
    gtk_widget_set_tooltip_text(s->text, "Looks inside every file that matches the other filters. "
                                         "Upper/lower case does not matter. Binary files are skipped.");
    gtk_widget_set_name(s->text, "search-text");
    grid_row(GTK_GRID(grid), 3, "Containing:", s->text);

    row = hbox(20);
    gtk_box_append(GTK_BOX(row), size_row(&s->min_on, &s->min_value, &s->min_unit, "At least"));
    gtk_box_append(GTK_BOX(row), size_row(&s->max_on, &s->max_value, &s->max_unit, "At most"));
    grid_row(GTK_GRID(grid), 4, "Size:", row);

    row = hbox(20);
    gtk_box_append(GTK_BOX(row), date_row(&s->after_on, &s->after, "After", 30));
    gtk_box_append(GTK_BOX(row), date_row(&s->before_on, &s->before, "Before", 0));
    grid_row(GTK_GRID(grid), 5, "Modified:", row);
    gtk_box_append(GTK_BOX(content), grid);

    buttons = hbox(8);
    clear = button("\xF0\x9F\xA7\xB9 Clear filters", NULL);
    s->stop_btn = button("\xE2\x9C\x8B Stop", "danger");
    s->rescan_btn = button("\xF0\x9F\x94\x84 Rescan folder", NULL);
    s->search_btn = button("\xF0\x9F\x94\x8D Search", "fancy");
    gtk_widget_set_name(s->search_btn, "search-button");
    g_signal_connect_swapped(clear, "clicked", G_CALLBACK(search_clear), s);
    g_signal_connect_swapped(s->stop_btn, "clicked", G_CALLBACK(search_stop), s);
    g_signal_connect_swapped(s->rescan_btn, "clicked", G_CALLBACK(search_rescan), s);
    g_signal_connect_swapped(s->search_btn, "clicked", G_CALLBACK(search_clicked), s);
    /* Enter in any box searches */
    g_signal_connect_swapped(s->name, "activate", G_CALLBACK(search_clicked), s);
    g_signal_connect_swapped(s->exts, "activate", G_CALLBACK(search_clicked), s);
    g_signal_connect_swapped(s->text, "activate", G_CALLBACK(search_clicked), s);
    g_signal_connect_swapped(s->root, "activate", G_CALLBACK(search_clicked), s);
    gtk_box_append(GTK_BOX(buttons), clear);
    gtk_box_append(GTK_BOX(buttons), spring());
    gtk_box_append(GTK_BOX(buttons), s->stop_btn);
    gtk_box_append(GTK_BOX(buttons), s->rescan_btn);
    gtk_box_append(GTK_BOX(buttons), s->search_btn);
    gtk_box_append(GTK_BOX(content), buttons);
    search_set_busy(s, FALSE);

    s->status = label_left("Fill in any of the filters and press Search.", "muted");
    gtk_widget_set_name(s->status, "search-status");
    gtk_box_append(GTK_BOX(content), s->status);

    view = new_column_view(G_LIST_MODEL(g_object_ref(s->results)));
    add_column(view, "Name", node_name, FALSE, 0, 250, FALSE);
    s->folder_col = fm_column("Folder", node_folder, FALSE, 0);
    gtk_column_view_column_set_fixed_width(s->folder_col, 360);
    gtk_column_view_column_set_expand(s->folder_col, TRUE);
    gtk_column_view_column_set_resizable(s->folder_col, TRUE);
    gtk_column_view_append_column(view, s->folder_col);
    g_object_unref(s->folder_col);
    add_column(view, "Size", node_size, FALSE, 1, 90, FALSE);
    add_column(view, "Date modified", node_modified, FALSE, 0, 150, FALSE);
    s->found_col = fm_column("Found text", note_text, FALSE, 0);
    gtk_column_view_column_set_expand(s->found_col, TRUE);
    gtk_column_view_column_set_resizable(s->found_col, TRUE);
    gtk_column_view_column_set_visible(s->found_col, FALSE);
    gtk_column_view_append_column(view, s->found_col);
    g_object_unref(s->found_col); /* the view keeps it */
    g_signal_connect(view, "activate", G_CALLBACK(result_activated), win);
    gtk_box_append(GTK_BOX(content), scrolled(GTK_WIDGET(view)));

    gtk_window_set_child(s->window, content);
    gtk_window_present(s->window);
    gtk_widget_grab_focus(s->name);
}

/* ===== tree view ============================================================================ */

typedef struct {
    FmWindow *win;
    GtkWindow *window;
    char *root;
    FmScan *scan;
    GCancellable *cancel;
    gboolean scanning, destroyed;
    volatile gint progress;
    guint progress_timer;
    GtkWidget *header, *rescan;
    GListStore *top_store;     /* the tree's single root row */
    GListStore *largest_store;
    GListStore *types_store;
    GPtrArray *types;          /* FmTypeTotal*, owned */
    GtkColumnView *tree_view;
} TreeView;

static void tree_clear(TreeView *t)
{
    g_list_store_remove_all(t->top_store);
    g_list_store_remove_all(t->largest_store);
    g_list_store_remove_all(t->types_store);
    g_clear_pointer(&t->types, g_ptr_array_unref);
    g_clear_pointer(&t->scan, fm_scan_free);
}

static void tree_free(TreeView *t)
{
    tree_clear(t);
    g_object_unref(t->top_store);
    g_object_unref(t->largest_store);
    g_object_unref(t->types_store);
    g_clear_object(&t->cancel);
    g_free(t->root);
    g_free(t);
}

static GListModel *node_children(gpointer object, gpointer data)
{
    FmItem *item = object;
    GListStore *store;
    (void)data;
    if (!item->node->is_dir || item->node->children->len == 0)
        return NULL;
    store = g_list_store_new(FM_TYPE_ITEM);
    for (guint i = 0; i < item->node->children->len; i++) {
        FmItem *child = fm_item_new_node(g_ptr_array_index(item->node->children, i));
        g_list_store_append(store, child);
        g_object_unref(child);
    }
    return G_LIST_MODEL(store);
}

static char *type_name(FmItem *i)
{
    return g_strdup(i->type->ext);
}

static char *type_count(FmItem *i)
{
    return g_strdup_printf("%d", i->type->count);
}

static char *type_size(FmItem *i)
{
    return fm_format_size(i->type->size);
}

static char *type_percent(FmItem *i)
{
    gint64 *total = g_object_get_data(G_OBJECT(i), "total"); /* stashed on the item by tree_scan_done */
    return g_strdup_printf("%.1f %%", total && *total ? 100.0 * (double)i->type->size / (double)*total : 0.0);
}

static gboolean tree_progress(gpointer data)
{
    TreeView *t = data;
    char *msg = g_strdup_printf("\xE2\x8F\xB3 Scanning %s ... %d items so far", t->root, g_atomic_int_get(&t->progress));
    gtk_label_set_text(GTK_LABEL(t->header), msg);
    g_free(msg);
    return G_SOURCE_CONTINUE;
}

static void tree_report(int count, gpointer data)
{
    TreeView *t = data;
    g_atomic_int_set(&t->progress, count);
}

static void tree_scan_thread(GTask *task, gpointer src, gpointer data, GCancellable *cancel)
{
    TreeView *t = data;
    (void)src;
    g_task_return_pointer(task, fm_scan(t->root, t->win->show_hidden, SCAN_LIMIT, cancel, tree_report, t),
                          (GDestroyNotify)fm_scan_free);
}

static void tree_scan_done(GObject *src, GAsyncResult *res, gpointer data)
{
    TreeView *t = data;
    FmScan *scan = g_task_propagate_pointer(G_TASK(res), NULL);
    GPtrArray *largest;
    FmItem *item;
    GtkTreeListRow *row;
    char *size, *msg;
    gint64 *total;
    (void)src;

    t->scanning = FALSE;
    g_clear_handle_id(&t->progress_timer, g_source_remove);
    if (t->destroyed) {
        fm_scan_free(scan);
        tree_free(t);
        return;
    }
    gtk_widget_set_sensitive(t->rescan, TRUE);
    if (scan == NULL)
        return;
    t->scan = scan;

    size = fm_format_size(scan->root->size);
    msg = g_strdup_printf("\xF0\x9F\x93\x8A %s  \xE2\x80\x94  %s  \xC2\xB7  %d folders  \xC2\xB7  %d files%s", t->root, size,
                          scan->n_dirs, scan->n_files, scan->truncated ? "  (stopped at the limit!)" : "");
    gtk_label_set_text(GTK_LABEL(t->header), msg);
    g_free(msg);
    g_free(size);

    item = fm_item_new_node(scan->root);
    g_list_store_append(t->top_store, item);
    g_object_unref(item);
    row = g_list_model_get_item(G_LIST_MODEL(gtk_column_view_get_model(t->tree_view)), 0);
    if (row) {
        gtk_tree_list_row_set_expanded(row, TRUE); /* show the first level right away */
        g_object_unref(row);
    }

    largest = fm_scan_largest(scan, LARGEST_COUNT);
    for (guint i = 0; i < largest->len; i++) {
        item = fm_item_new_node(g_ptr_array_index(largest, i));
        g_list_store_append(t->largest_store, item);
        g_object_unref(item);
    }
    g_ptr_array_unref(largest);

    t->types = fm_scan_by_type(scan);
    total = g_new(gint64, 1);
    *total = scan->root->size;
    for (guint i = 0; i < t->types->len; i++) {
        item = fm_item_new_type(g_ptr_array_index(t->types, i));
        g_object_set_data_full(G_OBJECT(item), "total", g_memdup2(total, sizeof *total), g_free);
        g_list_store_append(t->types_store, item);
        g_object_unref(item);
    }
    g_free(total);
}

static void tree_start(TreeView *t)
{
    GTask *task;
    if (t->scanning)
        return;
    tree_clear(t);
    g_clear_object(&t->cancel);
    t->cancel = g_cancellable_new();
    t->scanning = TRUE;
    g_atomic_int_set(&t->progress, 0);
    gtk_widget_set_sensitive(t->rescan, FALSE);
    tree_progress(t);
    t->progress_timer = g_timeout_add(250, tree_progress, t);
    task = g_task_new(NULL, t->cancel, tree_scan_done, t);
    g_task_set_task_data(task, t, NULL);
    g_task_run_in_thread(task, tree_scan_thread);
    g_object_unref(task);
}

static void tree_destroyed(GtkWidget *w, TreeView *t)
{
    (void)w;
    t->destroyed = TRUE;
    t->win->tree_windows = g_list_remove(t->win->tree_windows, t->window);
    g_clear_handle_id(&t->progress_timer, g_source_remove);
    if (t->scanning)
        g_cancellable_cancel(t->cancel); /* tree_scan_done frees t */
    else
        tree_free(t);
}

void fm_tree_view_open(FmWindow *win, const char *root)
{
    TreeView *t = g_new0(TreeView, 1);
    GtkWidget *content, *notebook, *buttons, *close;
    GtkColumnView *largest, *types;
    GtkTreeListModel *tree;
    char *title, *base;

    t->win = win;
    t->root = fm_normalize(root);
    t->top_store = g_list_store_new(FM_TYPE_ITEM);
    t->largest_store = g_list_store_new(FM_TYPE_ITEM);
    t->types_store = g_list_store_new(FM_TYPE_ITEM);
    base = fm_is_root(t->root) ? g_strdup(t->root) : g_path_get_basename(t->root);
    title = g_strdup_printf("\xF0\x9F\x8C\xB3 Tree View of %s", base);
    t->window = new_window(NULL, title, 900, 640, FALSE); /* own window, like Search */
    gtk_window_set_application(t->window, win->app);
    g_free(title);
    g_free(base);
    win->tree_windows = g_list_prepend(win->tree_windows, t->window);
    g_signal_connect(t->window, "destroy", G_CALLBACK(tree_destroyed), t);

    content = vbox(8, 12);
    t->header = label_left("", "heading");
    gtk_box_append(GTK_BOX(content), t->header);

    notebook = gtk_notebook_new();
    gtk_widget_set_vexpand(notebook, TRUE);

    tree = gtk_tree_list_model_new(G_LIST_MODEL(g_object_ref(t->top_store)), FALSE, FALSE, node_children, NULL, NULL);
    t->tree_view = new_column_view(G_LIST_MODEL(tree));
    add_column(t->tree_view, "Name", node_name, TRUE, 0, 340, TRUE);
    add_column(t->tree_view, "Size", node_size, FALSE, 1, 100, FALSE);
    add_column(t->tree_view, "% of parent", node_percent, FALSE, 1, 100, FALSE);
    add_column(t->tree_view, "Inside", node_items, FALSE, 0, 190, FALSE);
    g_signal_connect(t->tree_view, "activate", G_CALLBACK(result_activated), win);
    gtk_notebook_append_page(GTK_NOTEBOOK(notebook), scrolled(GTK_WIDGET(t->tree_view)),
                             gtk_label_new("\xF0\x9F\x8C\xB3 Folder tree"));

    largest = new_column_view(G_LIST_MODEL(g_object_ref(t->largest_store)));
    add_column(largest, "Name", node_name, FALSE, 0, 260, FALSE);
    add_column(largest, "Size", node_size, FALSE, 1, 100, FALSE);
    add_column(largest, "Folder", node_folder, FALSE, 0, 400, TRUE);
    g_signal_connect(largest, "activate", G_CALLBACK(result_activated), win);
    gtk_notebook_append_page(GTK_NOTEBOOK(notebook), scrolled(GTK_WIDGET(largest)),
                             gtk_label_new("\xF0\x9F\x93\x8F Largest files"));

    types = new_column_view(G_LIST_MODEL(g_object_ref(t->types_store)));
    add_column(types, "Type", type_name, FALSE, 0, 200, FALSE);
    add_column(types, "Files", type_count, FALSE, 1, 90, FALSE);
    add_column(types, "Total size", type_size, FALSE, 1, 120, FALSE);
    add_column(types, "% of everything", type_percent, FALSE, 1, 130, TRUE);
    gtk_notebook_append_page(GTK_NOTEBOOK(notebook), scrolled(GTK_WIDGET(types)),
                             gtk_label_new("\xF0\x9F\x8D\x95 Space by type"));
    gtk_box_append(GTK_BOX(content), notebook);

    buttons = hbox(8);
    gtk_box_append(GTK_BOX(buttons),
                   label_left("Double-click an item to show it in the main window.", "muted"));
    gtk_box_append(GTK_BOX(buttons), spring());
    t->rescan = button("\xF0\x9F\x94\x84 Rescan", NULL);
    close = button("Close", NULL);
    g_signal_connect_swapped(t->rescan, "clicked", G_CALLBACK(tree_start), t);
    g_signal_connect_swapped(close, "clicked", G_CALLBACK(gtk_window_destroy), t->window);
    gtk_box_append(GTK_BOX(buttons), t->rescan);
    gtk_box_append(GTK_BOX(buttons), close);
    gtk_box_append(GTK_BOX(content), buttons);

    gtk_window_set_child(t->window, content);
    gtk_window_present(t->window);
    tree_start(t);
}

/* ===== recycle bin ============================================================================= */

typedef struct {
    FmWindow *win;
    GtkWindow *window;
    GListStore *store;
    GtkMultiSelection *selection;
    GtkWidget *summary, *restore, *purge, *empty;
} BinWindow;

static void bin_free(BinWindow *b)
{
    g_object_unref(b->store);
    g_free(b);
}

static char *entry_name(FmItem *i)
{
    return g_strdup_printf("%s  %s", fm_emoji_for(i->entry->name, i->entry->is_dir), i->entry->name);
}

static char *entry_location(FmItem *i)
{
    return g_path_get_dirname(i->entry->original_path);
}

static char *entry_date(FmItem *i)
{
    return fm_format_time(i->entry->deleted_at);
}

static char *entry_size(FmItem *i)
{
    return fm_format_size(i->entry->size);
}

static GPtrArray *bin_selected(BinWindow *b) /* FmBinEntry*, not owned */
{
    GPtrArray *out = g_ptr_array_new();
    GtkBitset *set = gtk_selection_model_get_selection(GTK_SELECTION_MODEL(b->selection));
    GtkBitsetIter it;
    guint pos;
    if (gtk_bitset_iter_init_first(&it, set, &pos)) {
        do {
            FmItem *item = g_list_model_get_item(G_LIST_MODEL(b->selection), pos);
            g_ptr_array_add(out, item->entry);
            g_object_unref(item);
        } while (gtk_bitset_iter_next(&it, &pos));
    }
    gtk_bitset_unref(set);
    return out;
}

static void bin_update_buttons(BinWindow *b)
{
    GPtrArray *sel = bin_selected(b);
    guint n = g_list_model_get_n_items(G_LIST_MODEL(b->store));
    gtk_widget_set_sensitive(b->restore, sel->len > 0);
    gtk_widget_set_sensitive(b->purge, sel->len > 0);
    gtk_widget_set_sensitive(b->empty, n > 0);
    g_ptr_array_unref(sel);
}

static void bin_reload(BinWindow *b)
{
    GPtrArray *list = fm_bin_list(b->win->ops->bin);
    gpointer *rows = g_new(gpointer, list->len);
    char *size = fm_format_size(fm_bin_total_size(b->win->ops->bin)), *text;

    for (guint i = 0; i < list->len; i++)
        rows[i] = fm_item_new_entry(g_ptr_array_index(list, i)); /* items take the entries */
    g_ptr_array_set_free_func(list, NULL);
    g_list_store_splice(b->store, 0, g_list_model_get_n_items(G_LIST_MODEL(b->store)), rows, list->len);
    for (guint i = 0; i < list->len; i++)
        g_object_unref(rows[i]);
    gtk_selection_model_unselect_all(GTK_SELECTION_MODEL(b->selection)); /* nothing stale stays selected */
    text = list->len ? g_strdup_printf("%u item(s), %s", list->len, size)
                     : g_strdup("The Recycle Bin is empty.");
    gtk_label_set_text(GTK_LABEL(b->summary), text);
    g_free(text);
    g_free(size);
    g_free(rows);
    g_ptr_array_unref(list);
    bin_update_buttons(b);
}

static void bin_changed(BinWindow *b)
{
    bin_reload(b);
    fm_window_refresh(b->win);
}

static void bin_restore(BinWindow *b)
{
    GPtrArray *sel = bin_selected(b);
    GString *errors = g_string_new(NULL);
    char **ids = g_new0(char *, sel->len + 1);
    char *last = NULL;

    for (guint i = 0; i < sel->len; i++)
        ids[i] = g_strdup(((FmBinEntry *)g_ptr_array_index(sel, i))->id);
    g_ptr_array_unref(sel);
    for (char **id = ids; *id; id++) {
        GError *err = NULL;
        char *restored = fm_bin_restore(b->win->ops->bin, *id, &err);
        if (restored) {
            g_free(last);
            last = restored;
        } else {
            g_string_append_printf(errors, "%s\n", err->message);
            g_error_free(err);
        }
    }
    g_strfreev(ids);
    bin_changed(b);
    if (errors->len)
        fm_alert(b->window, "Some items could not be restored", errors->str);
    g_string_free(errors, TRUE);
    g_free(last);
}

typedef struct {
    BinWindow *bin;
    char **ids; /* NULL = empty everything */
} PurgeJob;

static void purge_job_free(PurgeJob *job)
{
    g_strfreev(job->ids);
    g_free(job);
}

static void purge_confirmed(gpointer data)
{
    PurgeJob *job = data;
    GError *err = NULL;
    if (job->ids == NULL) {
        fm_bin_empty(job->bin->win->ops->bin, &err);
    } else {
        for (char **id = job->ids; *id && err == NULL; id++)
            fm_bin_purge(job->bin->win->ops->bin, *id, &err);
    }
    bin_changed(job->bin);
    if (err) {
        fm_alert(job->bin->window, "Some items could not be deleted", err->message);
        g_error_free(err);
    }
}

static void bin_purge(BinWindow *b)
{
    GPtrArray *sel = bin_selected(b);
    PurgeJob *job;
    char *msg;
    if (sel->len == 0) {
        g_ptr_array_unref(sel);
        return;
    }
    job = g_new0(PurgeJob, 1);
    job->bin = b;
    job->ids = g_new0(char *, sel->len + 1);
    for (guint i = 0; i < sel->len; i++)
        job->ids[i] = g_strdup(((FmBinEntry *)g_ptr_array_index(sel, i))->id);
    msg = sel->len == 1 ? g_strdup_printf("Delete '%s' forever?", ((FmBinEntry *)g_ptr_array_index(sel, 0))->name)
                        : g_strdup_printf("Delete these %u items forever?", sel->len);
    fm_confirm(b->window, msg, "This cannot be undone.", "Delete permanently", purge_confirmed, job,
               (GDestroyNotify)purge_job_free);
    g_free(msg);
    g_ptr_array_unref(sel);
}

static void bin_empty(BinWindow *b)
{
    PurgeJob *job = g_new0(PurgeJob, 1);
    char *msg = g_strdup_printf("Empty the Recycle Bin? (%u items)", g_list_model_get_n_items(G_LIST_MODEL(b->store)));
    job->bin = b;
    fm_confirm(b->window, msg, "Everything in it will be deleted permanently.", "Empty it",
               purge_confirmed, job, (GDestroyNotify)purge_job_free);
    g_free(msg);
}

static void bin_selection_changed(GtkSelectionModel *m, guint p, guint n, BinWindow *b)
{
    (void)m;
    (void)p;
    (void)n;
    bin_update_buttons(b);
}

void fm_recycle_bin_open(FmWindow *win)
{
    BinWindow *b = g_new0(BinWindow, 1);
    GtkWidget *content, *buttons, *close;
    GtkColumnView *view;

    b->win = win;
    b->store = g_list_store_new(FM_TYPE_ITEM);
    b->window = new_window(win->window, "\xE2\x99\xBB\xEF\xB8\x8F Recycle Bin", 860, 500, TRUE);
    g_object_set_data_full(G_OBJECT(b->window), "bin", b, (GDestroyNotify)bin_free);

    content = vbox(8, 12);
    gtk_box_append(GTK_BOX(content),
                   label_left("Deleted items stay here until you empty the Recycle Bin.",
                              "muted"));
    b->selection = gtk_multi_selection_new(G_LIST_MODEL(g_object_ref(b->store)));
    view = GTK_COLUMN_VIEW(gtk_column_view_new(GTK_SELECTION_MODEL(b->selection)));
    add_column(view, "Name", entry_name, FALSE, 0, 220, FALSE);
    add_column(view, "Was in", entry_location, FALSE, 0, 330, TRUE);
    add_column(view, "Deleted on", entry_date, FALSE, 0, 150, FALSE);
    add_column(view, "Size", entry_size, FALSE, 1, 90, FALSE);
    g_signal_connect(b->selection, "selection-changed", G_CALLBACK(bin_selection_changed), b);
    gtk_box_append(GTK_BOX(content), scrolled(GTK_WIDGET(view)));

    buttons = hbox(8);
    b->summary = label_left("", "heading");
    b->empty = button("\xF0\x9F\xA7\xB9 Empty Recycle Bin", "danger");
    b->purge = button("Delete permanently", "danger");
    b->restore = button("\xE2\x86\xA9\xEF\xB8\x8F Restore", "fancy");
    close = button("Close", NULL);
    g_signal_connect_swapped(b->empty, "clicked", G_CALLBACK(bin_empty), b);
    g_signal_connect_swapped(b->purge, "clicked", G_CALLBACK(bin_purge), b);
    g_signal_connect_swapped(b->restore, "clicked", G_CALLBACK(bin_restore), b);
    g_signal_connect_swapped(close, "clicked", G_CALLBACK(gtk_window_destroy), b->window);
    gtk_box_append(GTK_BOX(buttons), b->summary);
    gtk_box_append(GTK_BOX(buttons), spring());
    gtk_box_append(GTK_BOX(buttons), b->empty);
    gtk_box_append(GTK_BOX(buttons), b->purge);
    gtk_box_append(GTK_BOX(buttons), b->restore);
    gtk_box_append(GTK_BOX(buttons), close);
    gtk_box_append(GTK_BOX(content), buttons);

    gtk_window_set_child(b->window, content);
    bin_reload(b);
    g_signal_connect_swapped(b->window, "destroy", G_CALLBACK(fm_window_update_state), win);
    gtk_window_present(b->window);
    gtk_widget_grab_focus(close);
}

/* ===== help ==================================================================================== */

/* ===== compress result ====================================================================== */

static char *byte_name(int b)
{
    switch (b) {
    case ' ':
        return g_strdup("space");
    case '\n':
        return g_strdup("new line");
    case '\r':
        return g_strdup("return");
    case '\t':
        return g_strdup("tab");
    default:
        return b > 32 && b < 127 ? g_strdup_printf("'%c'", b) : g_strdup_printf("0x%02X", b);
    }
}

void fm_huffman_result_show(GtkWindow *parent, FmHuffStats *stats)
{
    GtkWindow *w;
    GtkWidget *content, *view, *buttons, *close;
    GString *table = g_string_new(NULL);
    char *orig = fm_format_size(stats->original_size), *packed = fm_format_size(stats->packed_size), *text;
    double change = stats->original_size
                        ? 100.0 * (1.0 - (double)stats->packed_size / (double)stats->original_size)
                        : 0.0;

    text = g_strdup_printf("\xF0\x9F\x97\x9C\xEF\xB8\x8F Compressed %s", stats->name);
    w = new_window(parent, text, 600, 600, FALSE);
    g_free(text);
    content = vbox(8, 14);

    text = g_strdup_printf("%s  \xE2\x86\x92  %s", orig, packed);
    gtk_box_append(GTK_BOX(content), label_left(text, "big-number"));
    g_free(text);
    if (change >= 0)
        text = g_strdup_printf("%.1f %% smaller \xF0\x9F\x8E\x89", change);
    else
        text = g_strdup_printf("%.1f %% bigger \xF0\x9F\x98\x85  This file was already packed tight "
                               "(photos, videos and zip files usually are).", -change);
    gtk_box_append(GTK_BOX(content), label_left(text, change >= 0 ? "heading" : "error-text"));
    g_free(text);
    text = g_strdup_printf("Each byte now takes %.2f bits on average instead of 8. The file uses %d different byte values.\n"
                           "How it works (Huffman coding): bytes that appear a lot get short codes, rare bytes get "
                           "long ones. The codes come from a tree built by always joining the two rarest groups.",
                           stats->bits_per_byte, stats->distinct);
    gtk_box_append(GTK_BOX(content), label_left(text, "muted"));
    g_free(text);

    g_string_append_printf(table, "%-12s %14s   %s\n", "Byte", "Times", "Code");
    for (guint i = 0; i < stats->codes->len; i++) {
        FmHuffCode *c = g_ptr_array_index(stats->codes, i);
        char *name = byte_name(c->byte);
        g_string_append_printf(table, "%-12s %14" G_GUINT64_FORMAT "   %s\n", name, c->count, c->code);
        g_free(name);
    }
    if (stats->codes->len == 0)
        g_string_append(table, "(the file is empty)\n");
    view = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(view), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(view), FALSE);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(view), 6);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(view)), table->str, -1);
    gtk_box_append(GTK_BOX(content), label_left("The code of every byte, most common first:", "heading"));
    gtk_box_append(GTK_BOX(content), scrolled(view));

    buttons = hbox(8);
    close = button("OK", "fancy");
    g_signal_connect_swapped(close, "clicked", G_CALLBACK(gtk_window_destroy), w);
    gtk_box_append(GTK_BOX(buttons), spring());
    gtk_box_append(GTK_BOX(buttons), close);
    gtk_box_append(GTK_BOX(content), buttons);
    gtk_window_set_child(w, content);
    gtk_window_set_default_widget(w, close);
    gtk_window_present(w);

    g_string_free(table, TRUE);
    g_free(orig);
    g_free(packed);
    fm_huff_stats_free(stats);
}

/* ===== compare two text files ================================================================ */

typedef struct {
    FmWindow *win;
    GtkWindow *window;
    GtkWidget *summary, *left, *right, *left_title, *right_title, *prev, *next, *swap;
    char *a, *b;
    GArray *change_rows; /* row where each block of changes starts */
    int current;         /* index into change_rows, -1 = none yet */
    GCancellable *cancel;
    gboolean running, destroyed;
    gint64 started;
} Compare;

static void compare_free(Compare *c)
{
    g_free(c->a);
    g_free(c->b);
    g_array_unref(c->change_rows);
    g_object_unref(c->cancel);
    g_free(c);
}

static void compare_thread(GTask *task, gpointer src, gpointer data, GCancellable *cancel)
{
    Compare *c = data;
    GError *err = NULL;
    FmDiff *diff = fm_diff_files(c->a, c->b, cancel, &err);
    (void)src;
    if (diff)
        g_task_return_pointer(task, diff, (GDestroyNotify)fm_diff_free);
    else
        g_task_return_error(task, err);
}

static void add_tags(GtkTextBuffer *buf)
{
    gtk_text_buffer_create_tag(buf, "removed", "paragraph-background", "#fde4e4", NULL);
    gtk_text_buffer_create_tag(buf, "added", "paragraph-background", "#ddf3dd", NULL);
    gtk_text_buffer_create_tag(buf, "blank", "paragraph-background", "#eef0f4", NULL);
    gtk_text_buffer_create_tag(buf, "number", "foreground", "#9aa1b0", NULL);
}

/* One row: line number (or nothing) and the text, coloured by `tag`. */
static void put_row(GtkTextBuffer *buf, gint32 number, const char *text, const char *tag)
{
    GtkTextIter end;
    char *num = number >= 0 ? g_strdup_printf("%5d  ", number + 1) : g_strdup("       ");
    gtk_text_buffer_get_end_iter(buf, &end);
    gtk_text_buffer_insert_with_tags_by_name(buf, &end, num, -1, "number", tag, NULL);
    gtk_text_buffer_get_end_iter(buf, &end);
    gtk_text_buffer_insert_with_tags_by_name(buf, &end, text, -1, tag, NULL);
    gtk_text_buffer_get_end_iter(buf, &end);
    gtk_text_buffer_insert_with_tags_by_name(buf, &end, "\n", -1, tag, NULL);
    g_free(num);
}

/* Fills both sides. A block of removed lines is shown next to the block of added
 * lines that replaced it; the shorter side gets grey filler rows so both stay aligned. */
static void compare_fill(Compare *c, FmDiff *d)
{
    GtkTextBuffer *lb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(c->left));
    GtkTextBuffer *rb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(c->right));
    guint i = 0;
    int row = 0;

    gtk_text_buffer_set_text(lb, "", -1);
    gtk_text_buffer_set_text(rb, "", -1);
    g_array_set_size(c->change_rows, 0);
    c->current = -1;
    while (i < d->lines->len) {
        FmDiffLine l = g_array_index(d->lines, FmDiffLine, i);
        if (l.kind == FM_DIFF_SAME) {
            put_row(lb, l.a, d->a[l.a], NULL);
            put_row(rb, l.b, d->b[l.b], NULL);
            row++;
            i++;
            continue;
        }
        {
            guint r0 = i, r1, a1;
            while (i < d->lines->len && g_array_index(d->lines, FmDiffLine, i).kind == FM_DIFF_REMOVED)
                i++;
            r1 = i;
            while (i < d->lines->len && g_array_index(d->lines, FmDiffLine, i).kind == FM_DIFF_ADDED)
                i++;
            a1 = i;
            g_array_append_val(c->change_rows, row);
            for (guint k = 0; k < MAX(r1 - r0, a1 - r1); k++, row++) {
                if (r0 + k < r1) {
                    FmDiffLine x = g_array_index(d->lines, FmDiffLine, r0 + k);
                    put_row(lb, x.a, d->a[x.a], "removed");
                } else {
                    put_row(lb, -1, "", "blank");
                }
                if (r1 + k < a1) {
                    FmDiffLine x = g_array_index(d->lines, FmDiffLine, r1 + k);
                    put_row(rb, x.b, d->b[x.b], "added");
                } else {
                    put_row(rb, -1, "", "blank");
                }
            }
        }
    }
    gtk_widget_set_sensitive(c->prev, c->change_rows->len > 0);
    gtk_widget_set_sensitive(c->next, c->change_rows->len > 0);
}

static void compare_done(GObject *src, GAsyncResult *res, gpointer data)
{
    Compare *c = data;
    GError *err = NULL;
    FmDiff *d = g_task_propagate_pointer(G_TASK(res), &err);
    double ms = (double)(g_get_monotonic_time() - c->started) / 1000.0;
    char *text;
    (void)src;

    c->running = FALSE;
    if (c->destroyed) {
        fm_diff_free(d);
        g_clear_error(&err);
        compare_free(c);
        return;
    }
    gtk_widget_set_sensitive(c->swap, TRUE);
    if (d == NULL) {
        gtk_label_set_text(GTK_LABEL(c->summary), err ? err->message : "Could not compare the files.");
        gtk_widget_add_css_class(c->summary, "error-text");
        g_clear_error(&err);
        return;
    }
    compare_fill(c, d);
    if (d->added == 0 && d->removed == 0)
        text = g_strdup_printf("\xE2\x9C\x85 The files are the same (%d lines).", d->same);
    else
        text = g_strdup_printf("\xE2\x9E\x96 %d line(s) removed     \xE2\x9E\x95 %d added     = %d the same"
                               "     (%u change(s), compared in %.0f ms)",
                               d->removed, d->added, d->same, c->change_rows->len, ms);
    gtk_label_set_text(GTK_LABEL(c->summary), text);
    g_free(text);
    fm_diff_free(d);
}

static void compare_start(Compare *c)
{
    GTask *task;
    char *na = g_path_get_basename(c->a), *nb = g_path_get_basename(c->b), *t;
    t = g_strdup_printf("\xF0\x9F\x93\x84 %s  (first)", na);
    gtk_label_set_text(GTK_LABEL(c->left_title), t);
    g_free(t);
    t = g_strdup_printf("\xF0\x9F\x93\x84 %s  (second)", nb);
    gtk_label_set_text(GTK_LABEL(c->right_title), t);
    g_free(t);
    t = g_strdup_printf("\xF0\x9F\x86\x9A Compare %s and %s", na, nb);
    gtk_window_set_title(c->window, t);
    g_free(t);
    g_free(na);
    g_free(nb);

    gtk_label_set_text(GTK_LABEL(c->summary), "\xE2\x8F\xB3 Comparing...");
    gtk_widget_remove_css_class(c->summary, "error-text");
    gtk_widget_set_sensitive(c->swap, FALSE);
    gtk_widget_set_sensitive(c->prev, FALSE);
    gtk_widget_set_sensitive(c->next, FALSE);
    c->running = TRUE;
    c->started = g_get_monotonic_time();
    task = g_task_new(NULL, c->cancel, compare_done, c);
    g_task_set_task_data(task, c, NULL);
    g_task_run_in_thread(task, compare_thread);
    g_object_unref(task);
}

static void compare_swap(Compare *c)
{
    char *t = c->a;
    if (c->running)
        return;
    c->a = c->b;
    c->b = t;
    compare_start(c);
}

/* Scrolls to the next (step 1) or previous (step -1) block of changes. */
static void compare_jump(Compare *c, int step)
{
    GtkTextIter it;
    int n = (int)c->change_rows->len;
    if (n == 0)
        return;
    c->current = c->current < 0 ? (step > 0 ? 0 : n - 1) : (c->current + step + n) % n;
    gtk_text_buffer_get_iter_at_line(gtk_text_view_get_buffer(GTK_TEXT_VIEW(c->left)), &it,
                                     g_array_index(c->change_rows, int, c->current));
    gtk_text_view_scroll_to_iter(GTK_TEXT_VIEW(c->left), &it, 0.0, TRUE, 0.0, 0.3);
}

static void compare_next(Compare *c)
{
    compare_jump(c, 1);
}

static void compare_prev(Compare *c)
{
    compare_jump(c, -1);
}

static void compare_destroyed(GtkWidget *w, Compare *c)
{
    (void)w;
    c->destroyed = TRUE;
    if (c->running)
        g_cancellable_cancel(c->cancel); /* compare_done frees c */
    else
        compare_free(c);
}

static GtkWidget *diff_view(void)
{
    GtkWidget *v = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(v), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(v), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(v), TRUE);
    gtk_widget_set_hexpand(v, TRUE);
    add_tags(gtk_text_view_get_buffer(GTK_TEXT_VIEW(v)));
    return v;
}

void fm_compare_open(FmWindow *win, const char *path_a, const char *path_b)
{
    Compare *c = g_new0(Compare, 1);
    GtkWidget *content, *titles, *sides, *buttons, *close;

    c->win = win;
    c->a = g_strdup(path_a);
    c->b = g_strdup(path_b);
    c->change_rows = g_array_new(FALSE, FALSE, sizeof(int));
    c->current = -1;
    c->cancel = g_cancellable_new();
    c->window = new_window(NULL, "Compare", 1100, 700, FALSE);
    gtk_window_set_application(c->window, win->app);
    g_object_set_data(G_OBJECT(c->window), "compare", c);
    g_signal_connect(c->window, "destroy", G_CALLBACK(compare_destroyed), c);

    content = vbox(8, 12);
    c->summary = label_left("", "heading");
    gtk_widget_set_name(c->summary, "compare-summary");
    gtk_box_append(GTK_BOX(content), c->summary);

    titles = hbox(8);
    gtk_box_set_homogeneous(GTK_BOX(titles), TRUE);
    c->left_title = label_left("", "muted");
    c->right_title = label_left("", "muted");
    gtk_box_append(GTK_BOX(titles), c->left_title);
    gtk_box_append(GTK_BOX(titles), c->right_title);
    gtk_box_append(GTK_BOX(content), titles);

    /* both sides in one scrolled box, so they always scroll together */
    sides = hbox(2);
    gtk_box_set_homogeneous(GTK_BOX(sides), TRUE);
    c->left = diff_view();
    c->right = diff_view();
    gtk_box_append(GTK_BOX(sides), c->left);
    gtk_box_append(GTK_BOX(sides), c->right);
    gtk_box_append(GTK_BOX(content), scrolled(sides));

    buttons = hbox(8);
    c->prev = button("\xE2\xAC\x86 Previous change", NULL);
    c->next = button("\xE2\xAC\x87 Next change", NULL);
    c->swap = button("\xE2\x87\x84 Swap sides", NULL);
    close = button("Close", "fancy");
    g_signal_connect_swapped(c->prev, "clicked", G_CALLBACK(compare_prev), c);
    g_signal_connect_swapped(c->next, "clicked", G_CALLBACK(compare_next), c);
    g_signal_connect_swapped(c->swap, "clicked", G_CALLBACK(compare_swap), c);
    g_signal_connect_swapped(close, "clicked", G_CALLBACK(gtk_window_destroy), c->window);
    gtk_box_append(GTK_BOX(buttons), label_left("\xF0\x9F\x9F\xA5 only in the first file    "
                                                "\xF0\x9F\x9F\xA9 only in the second file", "muted"));
    gtk_box_append(GTK_BOX(buttons), spring());
    gtk_box_append(GTK_BOX(buttons), c->prev);
    gtk_box_append(GTK_BOX(buttons), c->next);
    gtk_box_append(GTK_BOX(buttons), c->swap);
    gtk_box_append(GTK_BOX(buttons), close);
    gtk_box_append(GTK_BOX(content), buttons);

    gtk_window_set_child(c->window, content);
    gtk_window_present(c->window);
    compare_start(c);
}

void fm_shortcuts_show(GtkWindow *parent)
{
    fm_alert(parent, "\xE2\x8C\xA8\xEF\xB8\x8F Keyboard shortcuts",
             "Back / Forward / Up\tAlt+Left / Alt+Right / Alt+Up (or Backspace)\n"
             "Refresh\t\t\tF5\n"
             "New file / New folder\tCtrl+N / Ctrl+Shift+N\n"
             "Open\t\t\tDouble-click or Enter\n"
             "Rename\t\t\tF2\n"
             "Copy / Cut / Paste\tCtrl+C / Ctrl+X / Ctrl+V\n"
             "Delete (to Recycle Bin)\tDelete\n"
             "Delete forever\t\tShift+Delete\n"
             "Undo\t\t\tCtrl+Z\n"
             "Select all\t\tCtrl+A\n"
             "Properties\t\tAlt+Enter\n"
             "Search\t\t\tCtrl+F\n"
             "Tree view (folder sizes)\tCtrl+T\n"
             "Recycle Bin\t\tCtrl+B\n"
             "Compare two files\tCtrl+D\n"
             "Show hidden files\tCtrl+H\n"
             "Address bar / Filter\tCtrl+L / Ctrl+E\n"
             "Save (in the editor)\tCtrl+S\n"
             "This list\t\tF1\n"
             "Quit\t\t\tCtrl+Q");
}

void fm_about_show(GtkWindow *parent)
{
    fm_alert(parent, "\xF0\x9F\x93\x82 File Manager Pro v1.0",
             "File System Directories and File Management.\n\n"
             "Create, open, edit, rename, copy, move, delete and restore files and folders, "
             "search by name, type, size and date, and see where your disk space goes.\n\n"
             "Written in C with GTK 4.");
}
