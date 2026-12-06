/* history.h - Back / Forward like a web browser (two stacks), plus the
 * recently visited folders (an LRU cache) for the Quick access list. */
#ifndef FM_HISTORY_H
#define FM_HISTORY_H

#include "ds.h"

typedef struct {
    char *current;
    FmStack back;
    FmStack forward;
    FmLru *recent;
} FmHistory;

FmHistory *fm_history_new(const char *start);
void fm_history_free(FmHistory *h);

void fm_history_visit(FmHistory *h, const char *path); /* a new place: clears Forward */
void fm_history_set_current(FmHistory *h, const char *path); /* refresh / replace, no history entry */
const char *fm_history_back(FmHistory *h);    /* NULL if nothing; result owned by h */
const char *fm_history_forward(FmHistory *h);
gboolean fm_history_can_back(FmHistory *h);
gboolean fm_history_can_forward(FmHistory *h);
GPtrArray *fm_history_recent(FmHistory *h); /* most recent first; strings owned by h */

#endif
