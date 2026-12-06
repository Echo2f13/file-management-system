/* strsearch.h - the fast string searching behind Search.
 *
 * 1. Suffix array, built with SA-IS (Nong, Zhang & Chan, 2009) in O(n) time.
 *    All file names are glued into one long text; after that, "every name that
 *    contains X" is two binary searches, O(m log n), instead of reading every name.
 *
 * 2. Two-Way string matching (Crochemore & Perrin, 1991) for text inside files.
 *    O(n + m) time even in the worst case and O(1) extra memory. In front of it
 *    sits a "rare byte" skip, the trick ripgrep and glibc's memmem use: memchr
 *    (vectorised in the C library) jumps straight to the next place where the
 *    rarest letter of the pattern appears, so most of the file is never compared. */
#ifndef FM_STRSEARCH_H
#define FM_STRSEARCH_H

#include <glib.h>

/* ----- suffix array ----- */

/* Suffix array of text[0..n-1]: the start positions of all suffixes in sorted order.
 * text[n-1] must be 0 and 0 must not appear anywhere else. n >= 2. g_free the result. */
gint32 *fm_suffix_array(const guint8 *text, gint32 n);

/* Finds the block of `sa` whose suffixes start with `pattern` (which must not contain 0).
 * Sets [*lo, *hi) and returns how many there are. */
gint32 fm_suffix_range(const guint8 *text, const gint32 *sa, gint32 n, const char *pattern, gint32 *lo, gint32 *hi);

/* ----- Two-Way finder ----- */

typedef struct FmFinder FmFinder;

/* ignore_case folds A-Z to a-z (other letters are compared as they are). */
FmFinder *fm_finder_new(const char *pattern, gboolean ignore_case);
void fm_finder_free(FmFinder *f);
gsize fm_finder_length(const FmFinder *f);

/* Position of the first match at or after `from`, or -1. */
gssize fm_finder_find(const FmFinder *f, const guint8 *text, gsize n, gsize from);

/* What was found inside one file. */
typedef struct {
    gint64 line;   /* line number of the first match, from 1 */
    char *preview; /* that line, shortened (g_free) */
    int count;     /* matches in the file (stops counting at 9999) */
} FmTextHit;

/* Looks for the pattern inside a file. Returns TRUE and fills `hit` if found.
 * Files that look binary (a 0 byte near the start) are skipped. */
gboolean fm_file_find_text(const FmFinder *f, const char *path, FmTextHit *hit, GError **error);

#endif
