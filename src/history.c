/* history.c - Back / Forward and recent folders (see history.h). */
#include "history.h"

#include "util.h"

#define RECENT_LIMIT 10

FmHistory *fm_history_new(const char *start)
{
    FmHistory *h = g_new0(FmHistory, 1);
    h->current = g_strdup(start);
    fm_stack_init(&h->back);
    fm_stack_init(&h->forward);
    h->recent = fm_lru_new(RECENT_LIMIT);
    fm_lru_touch(h->recent, start);
    return h;
}

void fm_history_free(FmHistory *h)
{
    g_free(h->current);
    fm_stack_free(&h->back);
    fm_stack_free(&h->forward);
    fm_lru_free(h->recent);
    g_free(h);
}

void fm_history_set_current(FmHistory *h, const char *path)
{
    char *copy = g_strdup(path); /* path may point at h->current itself */
    g_free(h->current);
    h->current = copy;
    fm_lru_touch(h->recent, copy);
}

void fm_history_visit(FmHistory *h, const char *path)
{
    if (fm_same_path(path, h->current))
        return;
    fm_stack_push(&h->back, h->current);
    fm_stack_clear(&h->forward); /* a new branch of history, like a browser */
    fm_history_set_current(h, path);
}

const char *fm_history_back(FmHistory *h)
{
    char *prev = fm_stack_pop(&h->back);
    if (prev == NULL)
        return NULL;
    fm_stack_push(&h->forward, h->current);
    fm_history_set_current(h, prev);
    g_free(prev);
    return h->current;
}

const char *fm_history_forward(FmHistory *h)
{
    char *next = fm_stack_pop(&h->forward);
    if (next == NULL)
        return NULL;
    fm_stack_push(&h->back, h->current);
    fm_history_set_current(h, next);
    g_free(next);
    return h->current;
}

gboolean fm_history_can_back(FmHistory *h)
{
    return !fm_stack_is_empty(&h->back);
}

gboolean fm_history_can_forward(FmHistory *h)
{
    return !fm_stack_is_empty(&h->forward);
}

GPtrArray *fm_history_recent(FmHistory *h)
{
    return fm_lru_items(h->recent);
}
