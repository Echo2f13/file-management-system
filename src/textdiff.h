/* textdiff.h - Compare two text files, line by line (dynamic programming).
 *
 * The lines both files share, in order, are their Longest Common Subsequence (LCS).
 * Everything else was removed (only in the first file) or added (only in the second).
 *
 * The textbook LCS table needs n x m cells, far too much memory for big files.
 * Hirschberg's algorithm (1975) finds the same answer with only two rows of the table:
 * it finds where the best path crosses the middle line of the first file (one pass
 * forwards over the top half, one backwards over the bottom half), then solves the two
 * smaller halves the same way (divide and conquer). O(n x m) time, O(n + m) memory.
 * Lines are first turned into numbers with a hash table, so comparing two lines is O(1). */
#ifndef FM_TEXTDIFF_H
#define FM_TEXTDIFF_H

#include <gio/gio.h>

typedef enum { FM_DIFF_SAME, FM_DIFF_REMOVED, FM_DIFF_ADDED } FmDiffKind;

typedef struct {
    FmDiffKind kind;
    gint32 a; /* line number in the first file (from 0), or -1 */
    gint32 b; /* line number in the second file, or -1 */
} FmDiffLine;

/* Splits text into lines ("\r\n" or "\n"). Sets *count. g_strfreev the result. */
char **fm_split_lines(const char *text, gint32 *count);

/* The differences between two lists of lines (FmDiffLine, in order). */
GArray *fm_diff_lines(char **a, gint32 n, char **b, gint32 m, GCancellable *cancel, GError **error);

/* Length of the longest common subsequence, for checking (O(n x m) memory). */
gint32 fm_lcs_length_simple(char **a, gint32 n, char **b, gint32 m);

/* Two files compared. */
typedef struct {
    char **a, **b;
    gint32 na, nb;
    GArray *lines; /* FmDiffLine */
    gint32 same, removed, added;
} FmDiff;

FmDiff *fm_diff_files(const char *path_a, const char *path_b, GCancellable *cancel, GError **error);
void fm_diff_free(FmDiff *diff);

#endif
