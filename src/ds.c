/* ds.c - the data structures the app is built on (see ds.h for the list). */
#include "ds.h"

#include <string.h>

/* ===== stack of strings ===================================================== */

void fm_stack_init(FmStack *s)
{
    s->items = g_ptr_array_new_with_free_func(g_free);
}

void fm_stack_clear(FmStack *s)
{
    g_ptr_array_set_size(s->items, 0);
}

void fm_stack_push(FmStack *s, const char *text)
{
    g_ptr_array_add(s->items, g_strdup(text));
}

char *fm_stack_pop(FmStack *s)
{
    if (s->items->len == 0)
        return NULL;
    /* steal the last element so the array does not free it */
    return g_ptr_array_steal_index(s->items, s->items->len - 1);
}

const char *fm_stack_peek(const FmStack *s)
{
    return s->items->len ? g_ptr_array_index(s->items, s->items->len - 1) : NULL;
}

gboolean fm_stack_is_empty(const FmStack *s)
{
    return s->items->len == 0;
}

guint fm_stack_size(const FmStack *s)
{
    return s->items->len;
}

void fm_stack_free(FmStack *s)
{
    g_ptr_array_unref(s->items);
    s->items = NULL;
}

/* ===== bounded stack on a ring buffer ======================================== */

FmRing *fm_ring_new(int capacity, GDestroyNotify free_func)
{
    FmRing *r = g_new0(FmRing, 1);
    r->slots = g_new0(gpointer, capacity);
    r->capacity = capacity;
    r->free_func = free_func;
    return r;
}

void fm_ring_push(FmRing *r, gpointer item)
{
    if (r->count == r->capacity) {
        /* Full: the oldest item falls off the bottom, its slot is reused. */
        if (r->free_func)
            r->free_func(r->slots[r->start]);
        r->slots[r->start] = item;
        r->start = (r->start + 1) % r->capacity;
        return;
    }
    r->slots[(r->start + r->count) % r->capacity] = item;
    r->count++;
}

gpointer fm_ring_pop(FmRing *r)
{
    int top;
    gpointer item;

    if (r->count == 0)
        return NULL;
    top = (r->start + r->count - 1) % r->capacity;
    item = r->slots[top];
    r->slots[top] = NULL;
    r->count--;
    return item;
}

gpointer fm_ring_peek(const FmRing *r)
{
    if (r->count == 0)
        return NULL;
    return r->slots[(r->start + r->count - 1) % r->capacity];
}

int fm_ring_count(const FmRing *r)
{
    return r->count;
}

void fm_ring_free(FmRing *r)
{
    gpointer item;
    while ((item = fm_ring_pop(r)) != NULL)
        if (r->free_func)
            r->free_func(item);
    g_free(r->slots);
    g_free(r);
}

/* ===== trie ================================================================= */

/* Children are kept as a linked list of siblings: names use few distinct
 * characters per position, so this is much smaller than a 256-slot table. */
struct FmTrieNode {
    unsigned char ch;
    FmTrieNode *child;   /* first child */
    FmTrieNode *sibling; /* next child of the same parent */
    GPtrArray *values;   /* values of the words that end here, or NULL */
};

FmTrie *fm_trie_new(void)
{
    FmTrie *t = g_new0(FmTrie, 1);
    t->root = g_new0(FmTrieNode, 1);
    return t;
}

static FmTrieNode *trie_child(FmTrieNode *node, unsigned char ch, gboolean create)
{
    FmTrieNode *c;
    for (c = node->child; c; c = c->sibling)
        if (c->ch == ch)
            return c;
    if (!create)
        return NULL;
    c = g_new0(FmTrieNode, 1);
    c->ch = ch;
    c->sibling = node->child;
    node->child = c;
    return c;
}

void fm_trie_insert(FmTrie *t, const char *word, gpointer value)
{
    char *key = g_utf8_casefold(word, -1);
    FmTrieNode *node = t->root;

    for (const unsigned char *p = (const unsigned char *)key; *p; p++)
        node = trie_child(node, *p, TRUE);
    if (node->values == NULL)
        node->values = g_ptr_array_new();
    g_ptr_array_add(node->values, value);
    t->size++;
    g_free(key);
}

GPtrArray *fm_trie_starts_with(FmTrie *t, const char *prefix)
{
    GPtrArray *found = g_ptr_array_new();
    GPtrArray *todo;
    char *key = g_utf8_casefold(prefix, -1);
    FmTrieNode *node = t->root;

    /* 1. walk down to the node for the prefix */
    for (const unsigned char *p = (const unsigned char *)key; *p && node; p++)
        node = trie_child(node, *p, FALSE);
    g_free(key);
    if (node == NULL)
        return found;

    /* 2. collect everything below it (iterative DFS, no recursion) */
    todo = g_ptr_array_new();
    g_ptr_array_add(todo, node);
    while (todo->len) {
        FmTrieNode *n = g_ptr_array_steal_index(todo, todo->len - 1);
        if (n->values)
            for (guint i = 0; i < n->values->len; i++)
                g_ptr_array_add(found, g_ptr_array_index(n->values, i));
        for (FmTrieNode *c = n->child; c; c = c->sibling)
            g_ptr_array_add(todo, c);
    }
    g_ptr_array_unref(todo);
    return found;
}

void fm_trie_free(FmTrie *t)
{
    GPtrArray *todo = g_ptr_array_new();
    g_ptr_array_add(todo, t->root);
    while (todo->len) {
        FmTrieNode *n = g_ptr_array_steal_index(todo, todo->len - 1);
        for (FmTrieNode *c = n->child; c; c = c->sibling)
            g_ptr_array_add(todo, c);
        if (n->values)
            g_ptr_array_unref(n->values);
        g_free(n);
    }
    g_ptr_array_unref(todo);
    g_free(t);
}

/* ===== LRU cache ============================================================= */

FmLru *fm_lru_new(guint capacity)
{
    FmLru *lru = g_new0(FmLru, 1);
    g_queue_init(&lru->order);
    /* keys in the table are the same strings as in the queue; the queue owns them */
    lru->lookup = g_hash_table_new(g_str_hash, g_str_equal);
    lru->capacity = capacity;
    return lru;
}

void fm_lru_touch(FmLru *lru, const char *key)
{
    GList *link = g_hash_table_lookup(lru->lookup, key);

    if (link) {
        /* already there: move it to the front */
        g_queue_unlink(&lru->order, link);
        g_queue_push_head_link(&lru->order, link);
        return;
    }
    g_queue_push_head(&lru->order, g_strdup(key));
    g_hash_table_insert(lru->lookup, lru->order.head->data, lru->order.head);
    if (lru->order.length > lru->capacity) {
        char *oldest = g_queue_pop_tail(&lru->order);
        g_hash_table_remove(lru->lookup, oldest);
        g_free(oldest);
    }
}

void fm_lru_remove(FmLru *lru, const char *key)
{
    GList *link = g_hash_table_lookup(lru->lookup, key);
    if (link == NULL)
        return;
    g_hash_table_remove(lru->lookup, key);
    g_free(link->data);
    g_queue_delete_link(&lru->order, link);
}

GPtrArray *fm_lru_items(FmLru *lru)
{
    GPtrArray *items = g_ptr_array_new();
    for (GList *l = lru->order.head; l; l = l->next)
        g_ptr_array_add(items, l->data);
    return items;
}

void fm_lru_free(FmLru *lru)
{
    g_hash_table_destroy(lru->lookup);
    g_queue_clear_full(&lru->order, g_free);
    g_free(lru);
}

/* ===== min-heap ============================================================== */

FmHeap *fm_heap_new(guint limit, gint64 (*key)(gconstpointer item))
{
    FmHeap *h = g_new0(FmHeap, 1);
    h->items = g_ptr_array_new();
    h->limit = limit;
    h->key = key;
    return h;
}

#define HKEY(h, i) ((h)->key(g_ptr_array_index((h)->items, (i))))

static void heap_swap(FmHeap *h, guint a, guint b)
{
    gpointer tmp = h->items->pdata[a];
    h->items->pdata[a] = h->items->pdata[b];
    h->items->pdata[b] = tmp;
}

static void heap_sift_up(FmHeap *h, guint i)
{
    while (i > 0) {
        guint parent = (i - 1) / 2;
        if (HKEY(h, parent) <= HKEY(h, i))
            break;
        heap_swap(h, parent, i);
        i = parent;
    }
}

static void heap_sift_down(FmHeap *h, guint i)
{
    guint n = h->items->len;
    for (;;) {
        guint smallest = i, l = 2 * i + 1, r = 2 * i + 2;
        if (l < n && HKEY(h, l) < HKEY(h, smallest))
            smallest = l;
        if (r < n && HKEY(h, r) < HKEY(h, smallest))
            smallest = r;
        if (smallest == i)
            break;
        heap_swap(h, i, smallest);
        i = smallest;
    }
}

void fm_heap_offer(FmHeap *h, gpointer item)
{
    if (h->limit == 0)
        return;
    if (h->items->len < h->limit) {
        g_ptr_array_add(h->items, item);
        heap_sift_up(h, h->items->len - 1);
    } else if (h->key(item) > HKEY(h, 0)) {
        /* bigger than the smallest of the kept ones: it replaces that one */
        h->items->pdata[0] = item;
        heap_sift_down(h, 0);
    }
}

static gint64 (*sort_key)(gconstpointer);

static int by_key_desc(gconstpointer a, gconstpointer b)
{
    gint64 ka = sort_key(*(gconstpointer *)a), kb = sort_key(*(gconstpointer *)b);
    return ka < kb ? 1 : ka > kb ? -1 : 0;
}

GPtrArray *fm_heap_take_sorted(FmHeap *h)
{
    GPtrArray *items = h->items;
    sort_key = h->key; /* only used from one thread at a time */
    g_ptr_array_sort(items, by_key_desc);
    g_free(h);
    return items;
}

/* ===== folder tree ============================================================ */

FmDirNode *fm_dir_node_new(const char *name, const char *path, gboolean is_dir, FmDirNode *parent)
{
    FmDirNode *node = g_new0(FmDirNode, 1);
    node->name = g_strdup(name);
    node->path = g_strdup(path);
    node->is_dir = is_dir;
    node->parent = parent;
    if (is_dir)
        node->children = g_ptr_array_new_with_free_func((GDestroyNotify)fm_dir_node_free);
    if (parent)
        g_ptr_array_add(parent->children, node);
    return node;
}

void fm_dir_node_free(FmDirNode *node)
{
    if (node->children)
        g_ptr_array_unref(node->children);
    g_free(node->name);
    g_free(node->path);
    g_free(node);
}

static int node_size_desc(gconstpointer a, gconstpointer b)
{
    const FmDirNode *x = *(FmDirNode *const *)a, *y = *(FmDirNode *const *)b;
    if (x->is_dir != y->is_dir)
        return x->is_dir ? -1 : 1; /* folders first */
    if (x->size != y->size)
        return x->size < y->size ? 1 : -1;
    return g_utf8_collate(x->name, y->name);
}

void fm_dir_node_sort_by_size(FmDirNode *node)
{
    if (node->children == NULL)
        return;
    g_ptr_array_sort(node->children, node_size_desc);
    for (guint i = 0; i < node->children->len; i++)
        fm_dir_node_sort_by_size(g_ptr_array_index(node->children, i));
}
