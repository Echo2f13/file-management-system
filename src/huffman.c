/* huffman.c - Huffman compression (see huffman.h). */
#include "huffman.h"

#include <errno.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <string.h>

#include "util.h"

#define MAGIC "FMHUF01\n"
#define MAGIC_LEN 8
#define CHUNK (1 << 16)

/* ===== the tree ===================================================================== */

/* Up to 256 leaves + 255 joins. Leaves have byte >= 0; joins have byte -1. */
typedef struct {
    guint64 count;
    int left, right, parent;
    int byte;
} Node;

typedef struct {
    Node nodes[511];
    int n_nodes;
    int root; /* -1 for an empty file */
} Tree;

/* Min-heap of node numbers ordered by (count, node number). The node number breaks
 * ties, so Extract builds exactly the same tree as Compress did. */
typedef struct {
    int items[256];
    int size;
    const Node *nodes;
} MinHeap;

static gboolean heap_less(const MinHeap *h, int a, int b)
{
    const Node *x = &h->nodes[a], *y = &h->nodes[b];
    return x->count < y->count || (x->count == y->count && a < b);
}

static void heap_push(MinHeap *h, int node)
{
    int i = h->size++;
    h->items[i] = node;
    while (i > 0) { /* sift up */
        int parent = (i - 1) / 2;
        if (!heap_less(h, h->items[i], h->items[parent]))
            break;
        int t = h->items[i];
        h->items[i] = h->items[parent];
        h->items[parent] = t;
        i = parent;
    }
}

static int heap_pop(MinHeap *h)
{
    int top = h->items[0], i = 0;
    h->items[0] = h->items[--h->size];
    for (;;) { /* sift down */
        int l = 2 * i + 1, r = l + 1, small = i;
        if (l < h->size && heap_less(h, h->items[l], h->items[small]))
            small = l;
        if (r < h->size && heap_less(h, h->items[r], h->items[small]))
            small = r;
        if (small == i)
            break;
        int t = h->items[i];
        h->items[i] = h->items[small];
        h->items[small] = t;
        i = small;
    }
    return top;
}

/* The greedy step: always join the two rarest groups. O(k log k). */
static void build_tree(Tree *t, const guint64 freq[256])
{
    MinHeap heap = {.size = 0, .nodes = t->nodes};
    t->n_nodes = 0;
    for (int b = 0; b < 256; b++) {
        if (freq[b] == 0)
            continue;
        t->nodes[t->n_nodes] = (Node){freq[b], -1, -1, -1, b};
        heap_push(&heap, t->n_nodes++);
    }
    if (heap.size == 0) {
        t->root = -1;
        return;
    }
    while (heap.size > 1) {
        int a = heap_pop(&heap), b = heap_pop(&heap), joined = t->n_nodes++;
        t->nodes[joined] = (Node){t->nodes[a].count + t->nodes[b].count, a, b, -1, -1};
        t->nodes[a].parent = joined;
        t->nodes[b].parent = joined;
        heap_push(&heap, joined);
    }
    t->root = heap_pop(&heap);
}

/* Code of every byte: walk from its leaf up to the root, then reverse.
 * A file with a single byte value still needs one bit per byte: "0". */
static void make_codes(const Tree *t, char *codes[256])
{
    memset(codes, 0, sizeof(char *) * 256);
    if (t->root < 0)
        return;
    if (t->nodes[t->root].byte >= 0) {
        codes[t->nodes[t->root].byte] = g_strdup("0");
        return;
    }
    for (int i = 0; i < t->n_nodes; i++) {
        char path[257];
        int len = 0;
        if (t->nodes[i].byte < 0)
            continue;
        for (int n = i; t->nodes[n].parent >= 0; n = t->nodes[n].parent)
            path[len++] = t->nodes[t->nodes[n].parent].left == n ? '0' : '1';
        for (int a = 0, b = len - 1; a < b; a++, b--) {
            char c = path[a];
            path[a] = path[b];
            path[b] = c;
        }
        path[len] = '\0';
        codes[t->nodes[i].byte] = g_strdup(path);
    }
}

/* ===== small file helpers ============================================================ */

static gboolean fail(GError **error, const char *what, const char *path, const char *why)
{
    char *base = g_path_get_basename(path);
    g_set_error(error, FM_ERROR, 0, "Could not %s '%s': %s", what, base, why);
    g_free(base);
    return FALSE;
}

static void put_u64(guint8 *p, guint64 v)
{
    for (int i = 0; i < 8; i++)
        p[i] = (guint8)(v >> (8 * i));
}

static guint64 get_u64(const guint8 *p)
{
    guint64 v = 0;
    for (int i = 7; i >= 0; i--)
        v = (v << 8) | p[i];
    return v;
}

static gboolean read_exact(FILE *f, void *buf, gsize n)
{
    return fread(buf, 1, n, f) == n;
}

typedef struct {
    guint64 original;
    char *name;
    guint64 freq[256];
    int distinct;
} Header;

/* Reads and checks everything before the coded bits. */
static gboolean read_header(FILE *f, Header *h, const char *path, GError **error)
{
    guint8 buf[16];
    guint64 sum = 0;
    int k, name_len;

    memset(h, 0, sizeof *h);
    if (!read_exact(f, buf, MAGIC_LEN) || memcmp(buf, MAGIC, MAGIC_LEN) != 0)
        return fail(error, "extract", path, "it is not a file made with Compress.");
    if (!read_exact(f, buf, 8 + 2))
        return fail(error, "extract", path, "the file is damaged (too short).");
    h->original = get_u64(buf);
    name_len = buf[8] | (buf[9] << 8);
    h->name = g_malloc0((gsize)name_len + 1);
    if (!read_exact(f, h->name, (gsize)name_len) || !read_exact(f, buf, 2))
        return fail(error, "extract", path, "the file is damaged (too short).");
    k = buf[0] | (buf[1] << 8);
    if (k > 256)
        return fail(error, "extract", path, "the file is damaged (bad symbol table).");
    for (int i = 0; i < k; i++) {
        if (!read_exact(f, buf, 9))
            return fail(error, "extract", path, "the file is damaged (too short).");
        if (h->freq[buf[0]] != 0)
            return fail(error, "extract", path, "the file is damaged (bad symbol table).");
        h->freq[buf[0]] = get_u64(buf + 1);
        sum += h->freq[buf[0]];
    }
    h->distinct = k;
    if (sum != h->original)
        return fail(error, "extract", path, "the file is damaged (counts do not add up).");
    return TRUE;
}

/* ===== compress ====================================================================== */

/* Collects bits and writes whole bytes. A code is fed in pieces of up to 32 bits. */
typedef struct {
    FILE *f;
    guint64 acc;
    int nbits;
    gboolean failed;
} BitWriter;

static inline void put_bits(BitWriter *w, guint32 value, int n)
{
    w->acc = (w->acc << n) | value;
    w->nbits += n;
    while (w->nbits >= 8) {
        w->nbits -= 8;
        if (putc((int)((w->acc >> w->nbits) & 0xFF), w->f) == EOF)
            w->failed = TRUE;
    }
    w->acc &= (((guint64)1) << w->nbits) - 1;
}

/* A code, cut into 32-bit pieces for put_bits. */
typedef struct {
    guint32 part[8];
    guint8 bits[8];
    int n_parts;
} PackedCode;

static void pack_code(const char *code, PackedCode *p)
{
    int len = (int)strlen(code);
    p->n_parts = 0;
    for (int start = 0; start < len; start += 32) {
        int n = MIN(32, len - start);
        guint32 v = 0;
        for (int i = 0; i < n; i++)
            v = (v << 1) | (guint32)(code[start + i] == '1');
        p->part[p->n_parts] = v;
        p->bits[p->n_parts++] = (guint8)n;
    }
}

void fm_huff_stats_free(FmHuffStats *stats)
{
    if (stats == NULL)
        return;
    g_free(stats->name);
    g_ptr_array_unref(stats->codes);
    g_free(stats);
}

static void code_free(FmHuffCode *c)
{
    g_free(c->code);
    g_free(c);
}

static int code_by_count(gconstpointer a, gconstpointer b)
{
    const FmHuffCode *x = *(FmHuffCode *const *)a, *y = *(FmHuffCode *const *)b;
    if (x->count != y->count)
        return x->count > y->count ? -1 : 1;
    return x->byte - y->byte;
}

gboolean fm_huffman_compress_file(const char *src, const char *dst, FmHuffStats **stats, GCancellable *cancel,
                                  GError **error)
{
    guint64 freq[256] = {0}, total = 0;
    guint8 *buf = g_malloc(CHUNK), head[16];
    Tree *tree = g_new(Tree, 1);
    char *codes[256];
    PackedCode packed[256];
    FILE *in = NULL, *out = NULL;
    BitWriter w = {0};
    gsize got, name_len;
    gboolean ok = FALSE;
    char *name = g_path_get_basename(src);
    int distinct = 0;

    memset(codes, 0, sizeof codes);
    if (g_file_test(src, G_FILE_TEST_IS_DIR)) {
        fail(error, "compress", src, "only files can be compressed, not folders.");
        goto done;
    }
    in = g_fopen(src, "rb");
    if (in == NULL) {
        fail(error, "compress", src, g_strerror(errno));
        goto done;
    }

    /* pass 1: how often does each byte appear? */
    while ((got = fread(buf, 1, CHUNK, in)) > 0) {
        for (gsize i = 0; i < got; i++)
            freq[buf[i]]++;
        total += got;
        if (g_cancellable_set_error_if_cancelled(cancel, error))
            goto done;
    }
    if (ferror(in)) {
        fail(error, "compress", src, "it could not be read.");
        goto done;
    }

    /* the tree and the codes */
    build_tree(tree, freq);
    make_codes(tree, codes);
    for (int b = 0; b < 256; b++)
        if (codes[b]) {
            pack_code(codes[b], &packed[b]);
            distinct++;
        }

    /* header */
    out = g_fopen(dst, "wb");
    if (out == NULL) {
        fail(error, "create", dst, g_strerror(errno));
        goto done;
    }
    setvbuf(out, NULL, _IOFBF, CHUNK);
    name_len = MIN(strlen(name), (gsize)65535);
    fwrite(MAGIC, 1, MAGIC_LEN, out);
    put_u64(head, total);
    head[8] = (guint8)(name_len & 0xFF);
    head[9] = (guint8)(name_len >> 8);
    fwrite(head, 1, 10, out);
    fwrite(name, 1, name_len, out);
    head[0] = (guint8)(distinct & 0xFF);
    head[1] = (guint8)(distinct >> 8);
    fwrite(head, 1, 2, out);
    for (int b = 0; b < 256; b++) {
        if (freq[b] == 0)
            continue;
        head[0] = (guint8)b;
        put_u64(head + 1, freq[b]);
        fwrite(head, 1, 9, out);
    }

    /* pass 2: write every byte as its code */
    rewind(in);
    w.f = out;
    while ((got = fread(buf, 1, CHUNK, in)) > 0) {
        for (gsize i = 0; i < got; i++) {
            const PackedCode *p = &packed[buf[i]];
            for (int k = 0; k < p->n_parts; k++)
                put_bits(&w, p->part[k], p->bits[k]);
        }
        if (g_cancellable_set_error_if_cancelled(cancel, error))
            goto done;
    }
    if (w.nbits > 0)
        put_bits(&w, 0, 8 - w.nbits); /* pad the last byte with zeros */
    if (w.failed || ferror(out) || fflush(out) != 0) {
        fail(error, "write", dst, "the disk may be full.");
        goto done;
    }

    if (stats) {
        FmHuffStats *s = g_new0(FmHuffStats, 1);
        double bits = 0;
        s->name = g_strdup(name);
        s->original_size = (gint64)total;
        GStatBuf st;
        s->packed_size = g_stat(dst, &st) == 0 ? (gint64)st.st_size : 0;
        s->distinct = distinct;
        s->codes = g_ptr_array_new_with_free_func((GDestroyNotify)code_free);
        for (int b = 0; b < 256; b++) {
            FmHuffCode *c;
            if (codes[b] == NULL)
                continue;
            c = g_new(FmHuffCode, 1);
            c->byte = b;
            c->count = freq[b];
            c->code = g_strdup(codes[b]);
            bits += (double)freq[b] * (double)strlen(codes[b]);
            g_ptr_array_add(s->codes, c);
        }
        g_ptr_array_sort(s->codes, code_by_count);
        s->bits_per_byte = total ? bits / (double)total : 0;
        *stats = s;
    }
    ok = TRUE;

done:
    if (in)
        fclose(in);
    if (out && fclose(out) != 0 && ok)
        ok = fail(error, "write", dst, "the disk may be full.");
    if (!ok && out)
        g_remove(dst); /* no half-written files left behind */
    for (int b = 0; b < 256; b++)
        g_free(codes[b]);
    g_free(tree);
    g_free(buf);
    g_free(name);
    return ok;
}

/* ===== extract ======================================================================= */

gboolean fm_huffman_extract_file(const char *src, const char *dst, GCancellable *cancel, GError **error)
{
    Header h;
    Tree *tree = g_new(Tree, 1);
    guint8 *buf = g_malloc(CHUNK);
    FILE *in = NULL, *out = NULL;
    guint64 written = 0;
    gboolean ok = FALSE;

    memset(&h, 0, sizeof h);
    in = g_fopen(src, "rb");
    if (in == NULL) {
        fail(error, "extract", src, g_strerror(errno));
        goto done;
    }
    if (!read_header(in, &h, src, error))
        goto done;
    build_tree(tree, h.freq);
    out = g_fopen(dst, "wb");
    if (out == NULL) {
        fail(error, "create", dst, g_strerror(errno));
        goto done;
    }
    setvbuf(out, NULL, _IOFBF, CHUNK);

    if (tree->root >= 0 && tree->nodes[tree->root].byte >= 0) {
        /* only one byte value: no need to read the bits */
        int c = tree->nodes[tree->root].byte;
        for (; written < h.original; written++)
            putc(c, out);
    } else if (tree->root >= 0) {
        /* follow the bits down the tree; every leaf reached is one byte of output */
        int node = tree->root;
        gsize got;
        while (written < h.original && (got = fread(buf, 1, CHUNK, in)) > 0) {
            for (gsize i = 0; i < got && written < h.original; i++) {
                for (int bit = 7; bit >= 0; bit--) {
                    const Node *nd = &tree->nodes[node];
                    node = ((buf[i] >> bit) & 1) ? nd->right : nd->left;
                    if (tree->nodes[node].byte >= 0) {
                        putc(tree->nodes[node].byte, out);
                        node = tree->root;
                        if (++written == h.original)
                            break;
                    }
                }
            }
            if (g_cancellable_set_error_if_cancelled(cancel, error))
                goto done;
        }
        if (written < h.original) {
            fail(error, "extract", src, "the file is damaged (it ends too early).");
            goto done;
        }
    }
    if (ferror(out) || fflush(out) != 0) {
        fail(error, "write", dst, "the disk may be full.");
        goto done;
    }
    ok = TRUE;

done:
    if (in)
        fclose(in);
    if (out && fclose(out) != 0 && ok)
        ok = fail(error, "write", dst, "the disk may be full.");
    if (!ok && out)
        g_remove(dst);
    g_free(h.name);
    g_free(tree);
    g_free(buf);
    return ok;
}

char *fm_huffman_stored_name(const char *src, GError **error)
{
    Header h;
    FILE *in = g_fopen(src, "rb");
    char *name;
    if (in == NULL) {
        fail(error, "extract", src, g_strerror(errno));
        return NULL;
    }
    if (!read_header(in, &h, src, error)) {
        fclose(in);
        g_free(h.name);
        return NULL;
    }
    fclose(in);
    name = h.name;
    /* never trust a name from inside a file: it must be a plain, valid file name */
    {
        char *why = NULL;
        gboolean valid = fm_validate_name(name, &why);
        g_free(why);
        if (!valid || strchr(name, '\\') || strchr(name, '/')) {
            g_free(name);
            g_set_error(error, FM_ERROR, 0, "The name stored in the file is not usable.");
            return NULL;
        }
    }
    return name;
}

/* ===== high level ===================================================================== */

gboolean fm_huffman_is_packed(const char *name)
{
    char *ext = fm_extension(name);
    gboolean yes = strcmp(ext, FM_HUFFMAN_EXT) == 0;
    g_free(ext);
    return yes;
}

char *fm_huffman_compress(const char *path, FmHuffStats **stats, GCancellable *cancel, GError **error)
{
    char *folder = g_path_get_dirname(path), *base = g_path_get_basename(path);
    char *name = g_strconcat(base, FM_HUFFMAN_EXT, NULL), *dst = fm_unique_path(folder, name);
    if (!fm_huffman_compress_file(path, dst, stats, cancel, error))
        g_clear_pointer(&dst, g_free);
    g_free(folder);
    g_free(base);
    g_free(name);
    return dst;
}

char *fm_huffman_extract(const char *path, GCancellable *cancel, GError **error)
{
    char *folder = g_path_get_dirname(path), *name = fm_huffman_stored_name(path, NULL), *dst;
    if (name == NULL) {
        /* no usable name inside: "report.txt.huf" -> "report.txt" */
        char *base = g_path_get_basename(path);
        if (fm_huffman_is_packed(base) && strlen(base) > strlen(FM_HUFFMAN_EXT))
            base[strlen(base) - strlen(FM_HUFFMAN_EXT)] = '\0';
        name = base;
    }
    dst = fm_unique_path(folder, name);
    if (!fm_huffman_extract_file(path, dst, cancel, error))
        g_clear_pointer(&dst, g_free);
    g_free(folder);
    g_free(name);
    return dst;
}
