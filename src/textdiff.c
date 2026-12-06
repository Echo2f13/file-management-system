/* textdiff.c - line comparison with Hirschberg's LCS (see textdiff.h). */
#include "textdiff.h"

#include <string.h>

#include "fsops.h"
#include "util.h"

/* Above this many table cells (after trimming the common start and end) the
 * comparison would take more than a few seconds, so it is refused. */
#define MAX_CELLS ((gint64)2000000000)

char **fm_split_lines(const char *text, gint32 *count)
{
    char **lines = g_strsplit(text, "\n", -1);
    gint32 n = (gint32)g_strv_length(lines);
    for (gint32 i = 0; i < n; i++) {
        gsize len = strlen(lines[i]);
        if (len && lines[i][len - 1] == '\r')
            lines[i][len - 1] = '\0';
    }
    /* "a\nb\n" is two lines, not three */
    if (n > 0 && lines[n - 1][0] == '\0') {
        g_free(lines[n - 1]);
        lines[n - 1] = NULL;
        n--;
    }
    *count = n;
    return lines;
}

/* ----- Hirschberg ------------------------------------------------------------------ */

typedef struct {
    const gint32 *A, *B;    /* the lines as numbers */
    gint32 *fwd, *bwd, *tmp; /* rows of the LCS table, length m + 1 */
    GArray *pairs;          /* matched (i, j) pairs, in order */
    GCancellable *cancel;
    gboolean cancelled;
} Hb;

/* out[j] = LCS length of A[a0..a1) and B[b0..b0+j), for j = 0..b1-b0. Two rows only. */
static void row_forward(Hb *h, gint32 a0, gint32 a1, gint32 b0, gint32 b1, gint32 *out)
{
    gint32 len = b1 - b0, *prev = out, *cur = h->tmp;
    memset(prev, 0, sizeof(gint32) * (gsize)(len + 1));
    for (gint32 i = a0; i < a1; i++) {
        cur[0] = 0;
        for (gint32 j = 1; j <= len; j++)
            cur[j] = h->A[i] == h->B[b0 + j - 1] ? prev[j - 1] + 1 : MAX(prev[j], cur[j - 1]);
        {
            gint32 *t = prev;
            prev = cur;
            cur = t;
        }
        if ((i & 255) == 0 && g_cancellable_is_cancelled(h->cancel))
            h->cancelled = TRUE;
    }
    if (prev != out)
        memcpy(out, prev, sizeof(gint32) * (gsize)(len + 1));
}

/* out[j] = LCS length of A[a0..a1) and B[b0+j..b1), for j = 0..b1-b0. */
static void row_backward(Hb *h, gint32 a0, gint32 a1, gint32 b0, gint32 b1, gint32 *out)
{
    gint32 len = b1 - b0, *prev = out, *cur = h->tmp;
    memset(prev, 0, sizeof(gint32) * (gsize)(len + 1));
    for (gint32 i = a1 - 1; i >= a0; i--) {
        cur[len] = 0;
        for (gint32 j = len - 1; j >= 0; j--)
            cur[j] = h->A[i] == h->B[b0 + j] ? prev[j + 1] + 1 : MAX(prev[j], cur[j + 1]);
        {
            gint32 *t = prev;
            prev = cur;
            cur = t;
        }
    }
    if (prev != out)
        memcpy(out, prev, sizeof(gint32) * (gsize)(len + 1));
}

static void add_pair(Hb *h, gint32 i, gint32 j)
{
    gint32 pair[2] = {i, j};
    g_array_append_vals(h->pairs, pair, 1);
}

/* Appends the matched pairs of an LCS of A[a0..a1) and B[b0..b1), in order. */
static void hirschberg(Hb *h, gint32 a0, gint32 a1, gint32 b0, gint32 b1)
{
    gint32 mid, best = -1, k = 0;

    if (h->cancelled || a0 >= a1 || b0 >= b1)
        return;
    if (a1 - a0 == 1) { /* one line: it is in the LCS if it appears in B at all */
        for (gint32 j = b0; j < b1; j++)
            if (h->A[a0] == h->B[j]) {
                add_pair(h, a0, j);
                return;
            }
        return;
    }
    /* where does the best path cross the middle line? */
    mid = a0 + (a1 - a0) / 2;
    row_forward(h, a0, mid, b0, b1, h->fwd);
    row_backward(h, mid, a1, b0, b1, h->bwd);
    for (gint32 j = 0; j <= b1 - b0; j++)
        if (h->fwd[j] + h->bwd[j] > best) {
            best = h->fwd[j] + h->bwd[j];
            k = j;
        }
    /* fwd and bwd are free again: the two halves can reuse them */
    hirschberg(h, a0, mid, b0, b0 + k);
    hirschberg(h, mid, a1, b0 + k, b1);
}

/* ----- the whole comparison ---------------------------------------------------------- */

static void emit(GArray *out, FmDiffKind kind, gint32 a, gint32 b)
{
    FmDiffLine line = {kind, a, b};
    g_array_append_val(out, line);
}

/* Lines -> numbers: equal lines get equal numbers. */
static gint32 *intern(char **lines, gint32 n, GHashTable *ids)
{
    gint32 *out = g_new(gint32, MAX(n, 1));
    for (gint32 i = 0; i < n; i++) {
        gpointer id;
        if (!g_hash_table_lookup_extended(ids, lines[i], NULL, &id)) {
            id = GINT_TO_POINTER(g_hash_table_size(ids));
            g_hash_table_insert(ids, lines[i], id);
        }
        out[i] = GPOINTER_TO_INT(id);
    }
    return out;
}

GArray *fm_diff_lines(char **a, gint32 n, char **b, gint32 m, GCancellable *cancel, GError **error)
{
    GHashTable *ids = g_hash_table_new(g_str_hash, g_str_equal);
    gint32 *A = intern(a, n, ids), *B = intern(b, m, ids);
    gint32 pre = 0, suf = 0, i, j;
    GArray *out = g_array_new(FALSE, FALSE, sizeof(FmDiffLine));
    Hb h = {0};

    g_hash_table_destroy(ids);
    /* the same start and end are matched straight away; only the middle needs the DP */
    while (pre < n && pre < m && A[pre] == B[pre])
        pre++;
    while (suf < n - pre && suf < m - pre && A[n - 1 - suf] == B[m - 1 - suf])
        suf++;
    if ((gint64)(n - pre - suf) * (gint64)(m - pre - suf) > MAX_CELLS) {
        g_set_error(error, FM_ERROR, 0, "These files are too big and too different to compare (%d and %d lines).", n, m);
        g_array_unref(out);
        out = NULL;
        goto done;
    }

    h.A = A;
    h.B = B;
    h.fwd = g_new(gint32, m + 1);
    h.bwd = g_new(gint32, m + 1);
    h.tmp = g_new(gint32, m + 1);
    h.pairs = g_array_new(FALSE, FALSE, sizeof(gint32) * 2);
    h.cancel = cancel;
    hirschberg(&h, pre, n - suf, pre, m - suf);
    if (h.cancelled) {
        g_cancellable_set_error_if_cancelled(cancel, error);
        g_array_unref(out);
        out = NULL;
        goto done;
    }

    /* walk both files; between two matched lines everything is removed or added */
    for (i = 0; i < pre; i++)
        emit(out, FM_DIFF_SAME, i, i);
    i = j = pre;
    for (guint p = 0; p <= h.pairs->len; p++) {
        gint32 mi = n - suf, mj = m - suf; /* after the last pair: run to the common end */
        if (p < h.pairs->len) {
            gint32 *pair = &g_array_index(h.pairs, gint32, p * 2);
            mi = pair[0];
            mj = pair[1];
        }
        for (; i < mi; i++)
            emit(out, FM_DIFF_REMOVED, i, -1);
        for (; j < mj; j++)
            emit(out, FM_DIFF_ADDED, -1, j);
        if (p < h.pairs->len)
            emit(out, FM_DIFF_SAME, i++, j++);
    }
    for (gint32 k = 0; k < suf; k++)
        emit(out, FM_DIFF_SAME, n - suf + k, m - suf + k);

done:
    if (h.pairs)
        g_array_unref(h.pairs);
    g_free(h.fwd);
    g_free(h.bwd);
    g_free(h.tmp);
    g_free(A);
    g_free(B);
    return out;
}

gint32 fm_lcs_length_simple(char **a, gint32 n, char **b, gint32 m)
{
    gint32 *t = g_new0(gint32, (gsize)(n + 1) * (gsize)(m + 1)), result;
#define T(i, j) t[(gsize)(i) * (gsize)(m + 1) + (gsize)(j)]
    for (gint32 i = 1; i <= n; i++)
        for (gint32 j = 1; j <= m; j++)
            T(i, j) = strcmp(a[i - 1], b[j - 1]) == 0 ? T(i - 1, j - 1) + 1 : MAX(T(i - 1, j), T(i, j - 1));
    result = T(n, m);
#undef T
    g_free(t);
    return result;
}

FmDiff *fm_diff_files(const char *path_a, const char *path_b, GCancellable *cancel, GError **error)
{
    char *ta = fm_read_text(path_a, error), *tb;
    FmDiff *d;
    if (ta == NULL)
        return NULL;
    tb = fm_read_text(path_b, error);
    if (tb == NULL) {
        g_free(ta);
        return NULL;
    }
    d = g_new0(FmDiff, 1);
    d->a = fm_split_lines(ta, &d->na);
    d->b = fm_split_lines(tb, &d->nb);
    g_free(ta);
    g_free(tb);
    d->lines = fm_diff_lines(d->a, d->na, d->b, d->nb, cancel, error);
    if (d->lines == NULL) {
        fm_diff_free(d);
        return NULL;
    }
    for (guint i = 0; i < d->lines->len; i++) {
        FmDiffKind k = g_array_index(d->lines, FmDiffLine, i).kind;
        if (k == FM_DIFF_SAME)
            d->same++;
        else if (k == FM_DIFF_REMOVED)
            d->removed++;
        else
            d->added++;
    }
    return d;
}

void fm_diff_free(FmDiff *diff)
{
    if (diff == NULL)
        return;
    g_strfreev(diff->a);
    g_strfreev(diff->b);
    if (diff->lines)
        g_array_unref(diff->lines);
    g_free(diff);
}
