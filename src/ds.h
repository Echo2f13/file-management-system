/* ds.h - the data structures the app is built on.
 *
 *   FmStack   - stack of strings (Back / Forward history)                  push/pop O(1)
 *   FmRing    - bounded stack on a ring buffer (Undo, keeps the last 50)    push/pop O(1)
 *   FmTrie    - prefix tree of names ("starts with" search)                 O(length of prefix)
 *   FmLru     - least-recently-used cache (recent folders)                  O(1) with a hash map
 *   FmHeap    - binary min-heap keeping the N largest files                 O(log N) per file
 *   FmDirNode - n-ary tree of a folder; sizes are added up bottom-up        O(number of items)
 */
#ifndef FM_DS_H
#define FM_DS_H

#include <glib.h>

/* ----- stack of strings ----------------------------------------------- */

typedef struct {
    GPtrArray *items; /* top of the stack is the last element */
} FmStack;

void fm_stack_init(FmStack *s);
void fm_stack_clear(FmStack *s);
void fm_stack_push(FmStack *s, const char *text); /* copies text */
char *fm_stack_pop(FmStack *s);                  /* caller frees; NULL if empty */
const char *fm_stack_peek(const FmStack *s);
gboolean fm_stack_is_empty(const FmStack *s);
guint fm_stack_size(const FmStack *s);
void fm_stack_free(FmStack *s); /* frees the contents, not s */

/* ----- bounded stack (ring buffer) -------------------------------------- */

typedef struct {
    gpointer *slots;
    int capacity;
    int start; /* index of the oldest item */
    int count;
    GDestroyNotify free_func;
} FmRing;

FmRing *fm_ring_new(int capacity, GDestroyNotify free_func);
void fm_ring_push(FmRing *r, gpointer item); /* drops (and frees) the oldest item when full */
gpointer fm_ring_pop(FmRing *r);             /* newest item, ownership to caller; NULL if empty */
gpointer fm_ring_peek(const FmRing *r);
int fm_ring_count(const FmRing *r);
void fm_ring_free(FmRing *r);

/* ----- trie --------------------------------------------------------------- */

typedef struct FmTrieNode FmTrieNode;
typedef struct {
    FmTrieNode *root;
    guint size;
} FmTrie;

FmTrie *fm_trie_new(void);
/* Words are case-folded, so lookups are case-insensitive. Values are not owned. */
void fm_trie_insert(FmTrie *t, const char *word, gpointer value);
/* Every value whose word starts with prefix. Free the array (not the values). */
GPtrArray *fm_trie_starts_with(FmTrie *t, const char *prefix);
void fm_trie_free(FmTrie *t);

/* ----- LRU cache ------------------------------------------------------------ */

typedef struct {
    GQueue order;       /* most recent first; data = char* key */
    GHashTable *lookup; /* key -> GList link inside order, for O(1) moves */
    guint capacity;
} FmLru;

FmLru *fm_lru_new(guint capacity);
void fm_lru_touch(FmLru *lru, const char *key); /* add or mark as most recent */
void fm_lru_remove(FmLru *lru, const char *key);
GPtrArray *fm_lru_items(FmLru *lru); /* most recent first; strings owned by the cache */
void fm_lru_free(FmLru *lru);

/* ----- min-heap for "N largest" -------------------------------------------- */

typedef struct {
    GPtrArray *items;
    guint limit;
    gint64 (*key)(gconstpointer item);
} FmHeap;

FmHeap *fm_heap_new(guint limit, gint64 (*key)(gconstpointer item));
void fm_heap_offer(FmHeap *h, gpointer item); /* keeps it only if it is among the largest */
GPtrArray *fm_heap_take_sorted(FmHeap *h);    /* largest first; frees the heap */

/* ----- folder tree ---------------------------------------------------------- */

typedef struct FmDirNode FmDirNode;
struct FmDirNode {
    char *name;
    char *path;
    gboolean is_dir;
    gboolean hidden;
    gint64 size;     /* for folders: everything inside, added up */
    gint64 modified; /* unix seconds */
    int n_files;     /* for folders: files anywhere inside */
    int n_dirs;      /* for folders: folders anywhere inside */
    FmDirNode *parent;
    GPtrArray *children; /* FmDirNode*, owned; NULL for files */
};

FmDirNode *fm_dir_node_new(const char *name, const char *path, gboolean is_dir, FmDirNode *parent);
void fm_dir_node_free(FmDirNode *node); /* frees the whole subtree */
void fm_dir_node_sort_by_size(FmDirNode *node); /* biggest first, all levels */

#endif
