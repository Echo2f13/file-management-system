/* window.h - the main window: folder tree on the left, file list on the
 * right, toolbar and menus on top. */
#ifndef FM_WINDOW_H
#define FM_WINDOW_H

#include <gtk/gtk.h>

#include "fsops.h"
#include "history.h"

typedef struct {
    GtkApplication *app;
    GtkWindow *window;
    FmOps *ops;
    FmHistory *history;
    gboolean show_hidden;

    /* the file list: store -> filter -> sort -> selection -> view */
    GListStore *store;
    GtkCustomFilter *filter;
    GtkFilterListModel *filtered;
    GtkSortListModel *sorted;
    GtkMultiSelection *selection;
    GtkColumnView *view;
    GtkWidget *view_scroller;
    GtkWidget *empty_label;
    char *shown_path; /* folder whose listing is in the store */

    GtkEntry *address;
    GtkEntry *filter_entry;
    GtkListBox *quick;
    GtkListView *folder_tree;
    GtkLabel *status_items;
    GtkLabel *status_selection;
    GtkLabel *status_bin;
    GtkLabel *busy_label;
    GtkWidget *popover; /* right-click menu */
    GMenuModel *item_menu;
    GMenuModel *background_menu;

    char **clipboard; /* paths copied or cut inside the app */
    gboolean clipboard_cut;
    gboolean busy;    /* a background file operation is running */

    GFileMonitor *monitor; /* refresh when something else changes the folder */
    guint refresh_timeout;

    GtkWindow *search_window; /* separate windows, closed with the app */
    GList *tree_windows;

    GKeyFile *settings;
    char *settings_path;
} FmWindow;

FmWindow *fm_window_new(GtkApplication *app, FmOps *ops, const char *start);

gboolean fm_window_navigate(FmWindow *win, const char *path, gboolean record, char **select);
void fm_window_refresh(FmWindow *win);
/* Opens the folder holding `path` and selects it (search / tree view results). */
void fm_window_show_path(FmWindow *win, const char *path);
/* The selected rows (FmFileInfo*, not owned). Free the array. */
GPtrArray *fm_window_selected(FmWindow *win);
void fm_window_update_state(FmWindow *win);
void fm_window_open_default(FmWindow *win, const char *path);

#endif
