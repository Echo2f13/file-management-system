/* item.h - FmItem, the GObject that GTK lists hold (one per row), and a
 * helper that makes text columns for GtkColumnView. */
#ifndef FM_ITEM_H
#define FM_ITEM_H

#include <gtk/gtk.h>

#include "fsops.h"
#include "recyclebin.h"
#include "scan.h"

#define FM_TYPE_ITEM (fm_item_get_type())
G_DECLARE_FINAL_TYPE(FmItem, fm_item, FM, ITEM, GObject)

/* Exactly one of these is set, depending on which list the row is in. */
struct _FmItem {
    GObject parent_instance;
    FmFileInfo *info;  /* main file list, folder tree (owned) */
    FmDirNode *node;   /* search results, tree view (owned by an FmScan) */
    FmBinEntry *entry; /* recycle bin (owned) */
    FmTypeTotal *type; /* space by type (owned by its array) */
    char *note;        /* extra text for a row, e.g. where Search found the words (owned) */
};

FmItem *fm_item_new_info(FmFileInfo *info); /* takes ownership */
FmItem *fm_item_new_node(FmDirNode *node);
FmItem *fm_item_new_entry(FmBinEntry *entry); /* takes ownership */
FmItem *fm_item_new_type(FmTypeTotal *type);

const char *fm_item_name(FmItem *item);
const char *fm_item_path(FmItem *item);
gboolean fm_item_is_dir(FmItem *item);

/* A goofy little emoji for the kind of file. */
const char *fm_emoji_for(const char *name, gboolean is_dir);

/* Returns the text of a cell (g_free'd by the caller). */
typedef char *(*FmCellText)(FmItem *item);

/* A text column. `expander` adds the tree arrow (for GtkTreeListModel rows).
 * xalign 0 = left, 1 = right. The cell remembers its item, see fm_cell_item(). */
GtkColumnViewColumn *fm_column(const char *title, FmCellText text, gboolean expander, float xalign);

/* The item shown by a cell widget (or one of its children), or NULL. */
FmItem *fm_cell_item(GtkWidget *widget);

/* FmItem from a list position, unwrapping GtkTreeListRow if needed. New reference. */
FmItem *fm_item_from_object(gpointer object);

#endif
