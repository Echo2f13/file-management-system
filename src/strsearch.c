/* strsearch.c - suffix array (SA-IS) and Two-Way matching (see strsearch.h). */
#include "strsearch.h"

#include <string.h>

/* ===== SA-IS ======================================================================
 *
 * Every suffix is S-type (smaller than the suffix after it) or L-type (larger).
 * An LMS position is an S-type position right after an L-type one. The idea:
 *   1. sort only the LMS substrings (by "inducing" from bucket edges),
 *   2. give each distinct LMS substring a number; if they are not all different,
 *      solve the same problem recursively on that much shorter string of numbers,
 *   3. place the now sorted LMS suffixes and induce the order of all the others.
 * Each level is O(n) and the next level is at most half as long, so O(n) in total.
 *
 * The text is either bytes (top level) or gint32 (recursive levels): `wide` says which. */

typedef struct {
    const void *s;
    gboolean wide;
    guint8 *t; /* type bits: 1 = S-type */
} Text;

static inline gint32 chr(const Text *x, gint32 i)
{
    return x->wide ? ((const gint32 *)x->s)[i] : ((const guint8 *)x->s)[i];
}

static inline gboolean is_s(const Text *x, gint32 i)
{
    return (x->t[i >> 3] >> (i & 7)) & 1;
}

static inline void set_type(Text *x, gint32 i, gboolean s_type)
{
    if (s_type)
        x->t[i >> 3] |= (guint8)(1 << (i & 7));
    else
        x->t[i >> 3] &= (guint8)~(1 << (i & 7));
}

static inline gboolean is_lms(const Text *x, gint32 i)
{
    return i > 0 && is_s(x, i) && !is_s(x, i - 1);
}

/* Start (or end) of each character's bucket in the suffix array. */
static void buckets(const Text *x, gint32 *bkt, gint32 n, gint32 k, gboolean end)
{
    gint32 sum = 0;
    memset(bkt, 0, sizeof(gint32) * (gsize)(k + 1));
    for (gint32 i = 0; i < n; i++)
        bkt[chr(x, i)]++;
    for (gint32 i = 0; i <= k; i++) {
        sum += bkt[i];
        bkt[i] = end ? sum : sum - bkt[i];
    }
}

/* L-type suffixes, left to right, from bucket starts. */
static void induce_l(const Text *x, gint32 *sa, gint32 *bkt, gint32 n, gint32 k)
{
    buckets(x, bkt, n, k, FALSE);
    for (gint32 i = 0; i < n; i++) {
        gint32 j = sa[i] - 1;
        if (sa[i] > 0 && !is_s(x, j))
            sa[bkt[chr(x, j)]++] = j;
    }
}

/* S-type suffixes, right to left, from bucket ends. */
static void induce_s(const Text *x, gint32 *sa, gint32 *bkt, gint32 n, gint32 k)
{
    buckets(x, bkt, n, k, TRUE);
    for (gint32 i = n - 1; i >= 0; i--) {
        gint32 j = sa[i] - 1;
        if (sa[i] > 0 && is_s(x, j))
            sa[--bkt[chr(x, j)]] = j;
    }
}

/* k = largest character value. */
static void sais(const void *s, gboolean wide, gint32 *sa, gint32 n, gint32 k)
{
    Text x = {s, wide, g_malloc0((gsize)n / 8 + 1)};
    gint32 *bkt = g_new(gint32, k + 1);
    gint32 n1 = 0, name = 0, prev = -1, *s1, *sa1;

    /* 1. types, from the right: the sentinel is S, the character before it L */
    set_type(&x, n - 1, TRUE);
    if (n > 1)
        set_type(&x, n - 2, FALSE);
    for (gint32 i = n - 3; i >= 0; i--)
        set_type(&x, i, chr(&x, i) < chr(&x, i + 1) || (chr(&x, i) == chr(&x, i + 1) && is_s(&x, i + 1)));

    /* 2. sort the LMS substrings: drop LMS positions at their bucket ends, then induce */
    buckets(&x, bkt, n, k, TRUE);
    for (gint32 i = 0; i < n; i++)
        sa[i] = -1;
    for (gint32 i = 1; i < n; i++)
        if (is_lms(&x, i))
            sa[--bkt[chr(&x, i)]] = i;
    induce_l(&x, sa, bkt, n, k);
    induce_s(&x, sa, bkt, n, k);

    /* 3. pack the sorted LMS positions to the front and name them */
    for (gint32 i = 0; i < n; i++)
        if (is_lms(&x, sa[i]))
            sa[n1++] = sa[i];
    for (gint32 i = n1; i < n; i++)
        sa[i] = -1;
    for (gint32 i = 0; i < n1; i++) {
        gint32 pos = sa[i];
        gboolean diff = FALSE;
        for (gint32 d = 0; d < n; d++) {
            if (prev == -1 || chr(&x, pos + d) != chr(&x, prev + d) || is_s(&x, pos + d) != is_s(&x, prev + d)) {
                diff = TRUE;
                break;
            }
            if (d > 0 && (is_lms(&x, pos + d) || is_lms(&x, prev + d)))
                break;
        }
        if (diff) {
            name++;
            prev = pos;
        }
        sa[n1 + pos / 2] = name - 1; /* LMS positions are at least 2 apart */
    }
    for (gint32 i = n - 1, j = n - 1; i >= n1; i--)
        if (sa[i] >= 0)
            sa[j--] = sa[i];

    /* 4. order of the LMS suffixes: recurse if some names repeat */
    sa1 = sa;
    s1 = sa + n - n1;
    if (name < n1)
        sais(s1, TRUE, sa1, n1, name - 1);
    else
        for (gint32 i = 0; i < n1; i++)
            sa1[s1[i]] = i;

    /* 5. put the LMS suffixes in their final order and induce everything else */
    buckets(&x, bkt, n, k, TRUE);
    for (gint32 i = 1, j = 0; i < n; i++)
        if (is_lms(&x, i))
            s1[j++] = i;
    for (gint32 i = 0; i < n1; i++)
        sa1[i] = s1[sa1[i]];
    for (gint32 i = n1; i < n; i++)
        sa[i] = -1;
    for (gint32 i = n1 - 1; i >= 0; i--) {
        gint32 j = sa[i];
        sa[i] = -1;
        sa[--bkt[chr(&x, j)]] = j;
    }
    induce_l(&x, sa, bkt, n, k);
    induce_s(&x, sa, bkt, n, k);
    g_free(bkt);
    g_free(x.t);
}

gint32 *fm_suffix_array(const guint8 *text, gint32 n)
{
    gint32 *sa = g_new(gint32, n);
    if (n == 1)
        sa[0] = 0;
    else
        sais(text, FALSE, sa, n, 255);
    return sa;
}

/* <0, 0, >0 like strcmp, but only looks at the first m bytes of the pattern. */
static int compare_prefix(const guint8 *suffix, const char *pattern, gsize m)
{
    return strncmp((const char *)suffix, pattern, m);
}

gint32 fm_suffix_range(const guint8 *text, const gint32 *sa, gint32 n, const char *pattern, gint32 *lo, gint32 *hi)
{
    gsize m = strlen(pattern);
    gint32 a = 0, b = n;

    /* first suffix >= pattern */
    while (a < b) {
        gint32 mid = a + (b - a) / 2;
        if (compare_prefix(text + sa[mid], pattern, m) < 0)
            a = mid + 1;
        else
            b = mid;
    }
    *lo = a;
    /* first suffix that is > pattern and does not start with it */
    b = n;
    while (a < b) {
        gint32 mid = a + (b - a) / 2;
        if (compare_prefix(text + sa[mid], pattern, m) <= 0)
            a = mid + 1;
        else
            b = mid;
    }
    *hi = a;
    return *hi - *lo;
}

/* ===== Two-Way ======================================================================
 *
 * The pattern is cut at a "critical factorization" x = u v, found from the two
 * maximal suffixes (one per alphabet order). Matching compares v left to right,
 * then u right to left; on a mismatch the shift is safe because of the cut's
 * properties. For periodic patterns a "memory" remembers what is known to match,
 * which keeps the whole search linear. */

struct FmFinder {
    guint8 *x; /* the pattern, already folded */
    gssize m;
    gboolean fold;
    gssize ell;      /* the cut: u = x[0..ell], v = x[ell+1..m) */
    gssize period;   /* shift after a full match (periodic case) */
    gboolean periodic;
    gssize rare;     /* index of the rarest byte in the pattern */
    guint8 rare_a, rare_b; /* that byte (and its upper-case form when ignoring case) */
};

static guint8 FOLD[256];

static void init_fold(void)
{
    static gsize done = 0;
    if (g_once_init_enter(&done)) {
        for (int c = 0; c < 256; c++)
            FOLD[c] = (guint8)(c >= 'A' && c <= 'Z' ? c + 32 : c);
        g_once_init_leave(&done, 1);
    }
}

/* How common a byte is in ordinary text and code; higher = more common.
 * Used only to pick which byte to jump to with memchr. */
static int commonness(guint8 c)
{
    static const char order[] = " etaoinsrhldcumfpgwybv,.\n\r\tk_-()=;\"'/0123456789x:jqz";
    const char *p;
    if (c >= 'A' && c <= 'Z')
        return commonness((guint8)(c + 32)) - 40;
    p = c ? strchr(order, c) : NULL;
    return p ? 200 - (int)(p - order) : 0;
}

/* Maximal suffix of x for one alphabet order (reverse = the other one). Sets *period. */
static gssize max_suffix(const guint8 *x, gssize m, gboolean reverse, gssize *period)
{
    gssize ms = -1, j = 0, k = 1, p = 1;
    while (j + k < m) {
        guint8 a = x[j + k], b = x[ms + k];
        if (reverse ? a > b : a < b) {
            j += k;
            k = 1;
            p = j - ms;
        } else if (a == b) {
            if (k != p) {
                k++;
            } else {
                j += p;
                k = 1;
            }
        } else {
            ms = j;
            j = ms + 1;
            k = p = 1;
        }
    }
    *period = p;
    return ms;
}

FmFinder *fm_finder_new(const char *pattern, gboolean ignore_case)
{
    FmFinder *f = g_new0(FmFinder, 1);
    gssize i, j, p, q;
    int best = G_MAXINT;

    init_fold();
    f->m = (gssize)strlen(pattern);
    f->x = (guint8 *)g_strdup(pattern);
    f->fold = ignore_case;
    if (ignore_case)
        for (i = 0; i < f->m; i++)
            f->x[i] = FOLD[f->x[i]];

    i = max_suffix(f->x, f->m, FALSE, &p);
    j = max_suffix(f->x, f->m, TRUE, &q);
    f->ell = i > j ? i : j;
    f->period = i > j ? p : q;
    /* periodic when u is a suffix of what follows one period later */
    f->periodic = f->period + f->ell + 1 <= f->m && memcmp(f->x, f->x + f->period, (gsize)(f->ell + 1)) == 0;
    if (!f->periodic)
        f->period = MAX(f->ell + 1, f->m - f->ell - 1) + 1;

    for (i = 0; i < f->m; i++) {
        int c = commonness(f->x[i]);
        if (c < best) {
            best = c;
            f->rare = i;
        }
    }
    if (f->m) {
        f->rare_a = f->x[f->rare];
        f->rare_b = (ignore_case && f->rare_a >= 'a' && f->rare_a <= 'z') ? (guint8)(f->rare_a - 32) : f->rare_a;
    }
    return f;
}

void fm_finder_free(FmFinder *f)
{
    if (f == NULL)
        return;
    g_free(f->x);
    g_free(f);
}

gsize fm_finder_length(const FmFinder *f)
{
    return (gsize)f->m;
}

/* The rare-byte skip. Remembers the last memchr result for each of the two byte values,
 * so the text is only scanned once overall even when both cases are looked for. */
typedef struct {
    gboolean on;
    gssize next_a, next_b; /* last hit for rare_a / rare_b, or -2 = not looked yet, -1 = none left */
    gssize candidates, skipped;
} Skip;

static gssize next_byte(const guint8 *y, gssize n, gssize from, guint8 c, gssize *cache)
{
    if (*cache == -1 || (*cache >= from))
        return *cache;
    {
        const guint8 *hit = from < n ? memchr(y + from, c, (gsize)(n - from)) : NULL;
        *cache = hit ? hit - y : -1;
    }
    return *cache;
}

/* Moves j forward to the next spot where the rare byte lines up. FALSE = no more matches possible. */
static gboolean skip_ahead(const FmFinder *f, Skip *s, const guint8 *y, gssize n, gssize *j)
{
    gssize from = *j + f->rare, a, b, hit;
    a = next_byte(y, n, from, f->rare_a, &s->next_a);
    b = f->rare_b == f->rare_a ? -1 : next_byte(y, n, from, f->rare_b, &s->next_b);
    hit = a < 0 ? b : (b < 0 ? a : MIN(a, b));
    if (hit < 0)
        return FALSE;
    s->skipped += hit - from;
    s->candidates++;
    /* if the rare byte turns out to be everywhere, memchr only adds overhead: switch it off */
    if (s->candidates > 64 && s->skipped < s->candidates * 8)
        s->on = FALSE;
    *j = hit - f->rare;
    return TRUE;
}

gssize fm_finder_find(const FmFinder *f, const guint8 *y, gsize len, gsize from)
{
    const guint8 *x = f->x;
    const gssize m = f->m, n = (gssize)len, ell = f->ell;
    gssize j = (gssize)from, i, memory = -1;
    Skip skip = {m > 0, -2, -2, 0, 0};

#define Y(k) (f->fold ? FOLD[y[k]] : y[k])
    if (m == 0)
        return j <= n ? j : -1;
    while (j + m <= n) {
        if (skip.on && memory < 0) {
            gssize before = j;
            if (!skip_ahead(f, &skip, y, n, &j))
                return -1;
            if (j < before)
                j = before; /* never go backwards */
            if (j + m > n)
                return -1;
        }
        /* right half, left to right */
        i = MAX(ell, memory) + 1;
        while (i < m && x[i] == Y(i + j))
            i++;
        if (i < m) {
            j += i - ell;
            memory = -1;
            continue;
        }
        /* left half, right to left */
        i = ell;
        while (i > memory && x[i] == Y(i + j))
            i--;
        if (i <= memory)
            return j;
        j += f->period;
        memory = f->periodic ? m - f->period - 1 : -1;
    }
#undef Y
    return -1;
}

/* ===== looking inside a file ======================================================== */

gboolean fm_file_find_text(const FmFinder *f, const char *path, FmTextHit *hit, GError **error)
{
    GMappedFile *map;
    const guint8 *y;
    gsize n;
    gssize pos, line_start, line_end;
    gint64 line = 1;

    memset(hit, 0, sizeof *hit);
    map = g_mapped_file_new(path, FALSE, error); /* the OS pages it in; no copy */
    if (map == NULL)
        return FALSE;
    y = (const guint8 *)g_mapped_file_get_contents(map);
    n = g_mapped_file_get_length(map);
    if (y == NULL || n == 0 || memchr(y, 0, MIN(n, (gsize)8192)) != NULL) { /* empty or binary */
        g_mapped_file_unref(map);
        return FALSE;
    }
    pos = fm_finder_find(f, y, n, 0);
    if (pos < 0) {
        g_mapped_file_unref(map);
        return FALSE;
    }

    /* line number and the line itself */
    for (const guint8 *p = y; (p = memchr(p, '\n', (gsize)(y + pos - p))) != NULL; p++)
        line++;
    line_start = pos;
    while (line_start > 0 && y[line_start - 1] != '\n')
        line_start--;
    line_end = pos;
    while ((gsize)line_end < n && y[line_end] != '\n' && y[line_end] != '\r')
        line_end++;
    if (line_end - line_start > 160) { /* very long line: show the part around the match */
        line_start = MAX(line_start, pos - 60);
        line_end = MIN(line_end, line_start + 160);
    }
    {
        char *raw = g_strndup((const char *)y + line_start, (gsize)(line_end - line_start));
        hit->preview = g_strstrip(g_utf8_make_valid(raw, -1));
        g_free(raw);
    }
    hit->line = line;

    /* count the matches (not overlapping) */
    hit->count = 1;
    while (hit->count < 9999 && (pos = fm_finder_find(f, y, n, (gsize)pos + MAX(fm_finder_length(f), 1))) >= 0)
        hit->count++;
    g_mapped_file_unref(map);
    return TRUE;
}
