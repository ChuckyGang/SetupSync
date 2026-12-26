/*
 * hold.c - drawers left out so far.  When something inside one of them is
 * written after all, the drawer has to be written first.
 */
#include "ss.h"

BOOL hold_push(Hold *h, const SRec *r)
{
    SRec *c = (SRec *)mem_alloc(sizeof(SRec));
    if (!c) return FALSE;
    if (h->n == h->max) {
        LONG nm = h->max + 16;
        SRec **nr = (SRec **)mem_alloc((ULONG)nm * sizeof(SRec *));
        if (!nr) { mem_free(c); return FALSE; }
        if (h->r) { memcpy(nr, h->r, (ULONG)h->n * sizeof(SRec *)); mem_free(h->r); }
        h->r = nr; h->max = nm;
    }
    *c = *r;
    h->r[h->n++] = c;
    return TRUE;
}

void hold_upto(Hold *h, const char *path)
{
    while (h->n) {
        const char *d = h->r[h->n - 1]->path;
        ULONG l = strlen(d);
        if (!ab_strnicmp(d, path, l) && path[l] == '/') return;
        mem_free(h->r[--h->n]);
    }
}

void hold_free(Hold *h)
{
    while (h->n) mem_free(h->r[--h->n]);
    if (h->r) mem_free(h->r);
    memset(h, 0, sizeof(*h));
}
