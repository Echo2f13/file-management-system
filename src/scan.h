/* scan.h - reads a whole folder tree once, then answers Search and Tree View
 * questions from memory (no disk access per query). */
#ifndef FM_SCAN_H
#define FM_SCAN_H

#include <gio/gio.h>

#include "ds.h"

typedef enum { FM_MATCH_CONTAINS, FM_MATCH_STARTS_WITH, FM_MATCH_EXACT } FmMatch;
typedef enum { FM_KIND_ALL, FM_KIND_FILES, FM_KIND_FOLDERS } FmKind;

typedef struct {
    const char *name;  /* NULL or "" = any name */
    FmMatch match;
    char **extensions; /* NULL = any; else ".txt"-style, lower case */
    FmKind kind;
    gint64 min_size;   /* -1 = no limit (files only) */
    gint64 max_size;
    gint64 modified_after;  /* unix seconds, 0 = no limit */
    gint64 modified_before;
} FmCriteria;

typedef struct {
    FmDirNode *root;
    GPtrArray *all;  /* every node except the root, in scan order (not owned) */
    int n_files;
    int n_dirs;
    gboolean truncated; /* stopped at the item limit */
    /* built on first use */
    FmTrie *name_trie;   /* "starts with" */
    GHashTable *by_name; /* case-folded name -> GPtrArray of nodes, "exact" */
} FmScan;

typedef struct {
    char *ext; /* ".txt", or "(no extension)" */
    gint64 size;
    int count;
} FmTypeTotal;

/* report(count, user_data) is called every few thousand items (from the scanning thread). */
FmScan *fm_scan(const char *root, gboolean show_hidden, int limit, GCancellable *cancel,
                void (*report)(int count, gpointer user_data), gpointer user_data);
void fm_scan_free(FmScan *scan);

GPtrArray *fm_scan_search(FmScan *scan, const FmCriteria *c); /* FmDirNode*, not owned */
GPtrArray *fm_scan_largest(FmScan *scan, guint n);           /* files, biggest first */
GPtrArray *fm_scan_by_type(FmScan *scan);                    /* FmTypeTotal*, owned, biggest first */

/* "txt, .PDF  docx" -> {".txt", ".pdf", ".docx", NULL}; empty text -> NULL. */
char **fm_parse_extensions(const char *text);

#endif
