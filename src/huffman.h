/* huffman.h - Compress / Extract with Huffman coding (a greedy algorithm).
 *
 * Compress counts how often each byte value appears, then keeps merging the two
 * rarest groups (taken from a min-heap) into one tree. Bytes that appear a lot end
 * up near the top of the tree and get short codes; rare ones get long codes.
 * The file is rewritten using those codes: O(n + k log k), k <= 256 byte values.
 *
 * .huf file layout (numbers are little-endian):
 *   "FMHUF01\n"                     8 bytes, says what the file is
 *   original size                   8 bytes
 *   name length + original name     2 bytes + UTF-8 text
 *   symbol count k                  2 bytes
 *   k x (byte value, count)         1 + 8 bytes each: Extract rebuilds the same tree from these
 *   the coded bits                  first bit = highest bit of each byte, last byte padded */
#ifndef FM_HUFFMAN_H
#define FM_HUFFMAN_H

#include <gio/gio.h>

#define FM_HUFFMAN_EXT ".huf"

typedef struct {
    int byte;      /* 0..255 */
    guint64 count; /* how often it appears */
    char *code;    /* "0110" */
} FmHuffCode;

typedef struct {
    char *name;            /* the file that was compressed */
    gint64 original_size;
    gint64 packed_size;    /* the whole .huf file */
    int distinct;          /* different byte values in the file */
    double bits_per_byte;  /* average code length */
    GPtrArray *codes;      /* FmHuffCode*, most common first */
} FmHuffStats;

void fm_huff_stats_free(FmHuffStats *stats);

/* Compresses `src` into `dst`. `stats` may be NULL. */
gboolean fm_huffman_compress_file(const char *src, const char *dst, FmHuffStats **stats, GCancellable *cancel,
                                  GError **error);
/* Restores the original from a .huf file. */
gboolean fm_huffman_extract_file(const char *src, const char *dst, GCancellable *cancel, GError **error);

/* The name stored inside a .huf file (g_free), or NULL with error set. */
char *fm_huffman_stored_name(const char *src, GError **error);

/* High level, used by the window: pick a free name next to the file.
 * "report.txt" -> "report.txt.huf", and back to "report.txt" (or "report (2).txt").
 * Return the new path (g_free) or NULL. */
char *fm_huffman_compress(const char *path, FmHuffStats **stats, GCancellable *cancel, GError **error);
char *fm_huffman_extract(const char *path, GCancellable *cancel, GError **error);

gboolean fm_huffman_is_packed(const char *name); /* ends with .huf */

#endif
