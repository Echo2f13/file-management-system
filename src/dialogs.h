/* dialogs.h - every window besides the main one. */
#ifndef FM_DIALOGS_H
#define FM_DIALOGS_H

#include <gtk/gtk.h>

#include "huffman.h"
#include "window.h"

/* A message with an OK button. */
void fm_alert(GtkWindow *parent, const char *message, const char *detail);

/* Asks a yes/no question; on_yes(data) runs only if the user agrees. */
void fm_confirm(GtkWindow *parent, const char *message, const char *detail, const char *yes_label,
                void (*on_yes)(gpointer data), gpointer data, GDestroyNotify destroy);

/* Asks for a name. apply(name, &why, data) is tried on OK: if it fails the
 * reason is shown under the box and the window stays open with the typed
 * text, so the user can fix it instead of starting over. */
typedef gboolean (*FmNameApply)(const char *name, char **why, gpointer data);
void fm_ask_name(GtkWindow *parent, const char *title, const char *label, const char *initial,
                 gboolean select_stem, FmNameApply apply, gpointer data, GDestroyNotify destroy);

void fm_editor_open(FmWindow *win, const char *path);
void fm_properties_open(FmWindow *win, const char *path);
void fm_search_open(FmWindow *win);
void fm_tree_view_open(FmWindow *win, const char *root);
void fm_recycle_bin_open(FmWindow *win);
void fm_shortcuts_show(GtkWindow *parent);

/* Compress result: sizes and the Huffman code table. Takes ownership of stats. */
void fm_huffman_result_show(GtkWindow *parent, FmHuffStats *stats);

/* Side-by-side comparison of two text files (LCS, see textdiff.h). */
void fm_compare_open(FmWindow *win, const char *path_a, const char *path_b);
void fm_about_show(GtkWindow *parent);

#endif
