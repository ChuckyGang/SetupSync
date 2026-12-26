/*
 * compare.c - the four lists side by side (docs/DESIGN.md section 4).
 *
 * The state at the last sync is kept twice: as it was here (local) and as
 * it was on the master (base).  They differ when a file was changed on
 * purpose after an update, e.g. icons, and when a line was unticked.
 */
#include "ss.h"
#include "locale_support.h"

#define N_SCAN   0
#define N_LOCAL  1
#define N_BASE   2
#define N_MASTER 3

BOOL ss_same(const SRec *a, const SRec *b)
{
    if (!a || !b) return a == b;
    if (a->type != b->type || strcmp(a->comment, b->comment)) return FALSE;
    if ((a->prot ^ b->prot) & SS_PROT) return FALSE;
    if (a->type == REC_FILE) return a->size == b->size && a->crc == b->crc;
    if (a->type == REC_DIR) return TRUE;
    return !ab_stricmp(a->link, b->link);
}

static LONG change(const SRec *old, const SRec *now)
{
    if (ss_same(old, now)) return CH_NONE;
    if (!old) return CH_NEW;
    if (!now) return CH_DELETED;
    if (old->type == now->type && old->size == now->size && old->crc == now->crc &&
        !ab_stricmp(old->link, now->link)) return CH_ATTR;
    return CH_CHANGED;
}

static LONG direction(const Diff *d)
{
    if (d->mode == MODE_LOCAL || d->mode == MODE_NEVER) return DIR_NONE;
    if (d->scan && (d->scan->flags & SRF_UNREADABLE)) return DIR_UNREADABLE;
    if (ss_same(d->scan, d->master)) return DIR_NONE;
    /* as in the ground install: nothing to ask about */
    if (d->scan && !d->master && !d->base && ss_same(d->scan, d->starter)) return DIR_NONE;
    if (d->mode == MODE_ONCE) {
        /* New objects and deletions travel, changes do not. */
        if (d->here == CH_NEW && !d->master && !d->base) return DIR_OUT;
        if (d->here == CH_DELETED && d->there == CH_NONE) return DIR_OUT;
        if (d->there == CH_NEW && !d->scan && !d->local) return DIR_IN;
        if (d->there == CH_DELETED && d->here == CH_NONE) return DIR_IN;
        return DIR_NONE;
    }
    if (d->here == CH_NONE && d->there == CH_NONE) return DIR_NONE;
    if (d->there == CH_NONE) return DIR_OUT;
    if (d->here == CH_NONE) return DIR_IN;
    return !d->local && !d->base ? DIR_DIFFERS : DIR_CONFLICT;
}

BOOL ss_compare(const char *scan, const char *local, const char *base,
                const char *master, BOOL deploy, DiffFn fn, void *ud, Report *rep)
{
    const char *path[4];
    char *outdir = (char *)mem_alloc(AB_PATHLEN);   /* a drawer taken out: what is in it too */
    ULONG outlen = 0;
    SCat *c = (SCat *)mem_alloc(4 * sizeof(SCat));
    SRec *r = (SRec *)mem_alloc(4 * sizeof(SRec));
    BOOL have[4], ok = c && r && outdir;
    SHdr h;
    LONG i;

    path[N_SCAN] = scan; path[N_LOCAL] = local; path[N_BASE] = base; path[N_MASTER] = master;
    if (!ok) rep_msg(rep, RL_ERROR, GS(MSG_OUT_OF_MEMORY));
    for (i = 0; i < 4; i++) have[i] = FALSE;
    for (i = 0; i < 4 && ok; i++) {
        LONG rc;
        if (!path[i]) continue;
        rc = sc_open(&c[i], path[i], &h) ? sc_next(&c[i], &r[i]) : -1;
        if (rc < 0) { rep_msg(rep, RL_ERROR, GS(MSG_THE_FILE_LIST_IS_MISSING_OR), path[i]); ok = FALSE; }
        have[i] = rc == 1;
    }
    while (ok) {
        BOOL hit[4];
        LONG min = -1;
        Diff d;
        for (i = 0; i < 4; i++)
            if (have[i] && (min < 0 || ss_pathcmp(r[i].path, r[min].path) < 0)) min = i;
        if (min < 0) break;
        for (i = 0; i < 4; i++) hit[i] = have[i] && !ss_pathcmp(r[i].path, r[min].path);
        d.path   = r[min].path;
        d.scan   = hit[N_SCAN]   ? &r[N_SCAN]   : NULL;
        d.local  = hit[N_LOCAL]  ? &r[N_LOCAL]  : NULL;
        d.base   = hit[N_BASE]   ? &r[N_BASE]   : NULL;
        d.master = hit[N_MASTER] ? &r[N_MASTER] : NULL;
        d.own = d.starter = d.out = NULL;
        if (outlen && (ab_strnicmp(d.path, outdir, outlen) || d.path[outlen] != '/')) outlen = 0;
        if (d.master && (d.master->flags & SRF_OUT)) {
            d.out = d.master;
            if (d.out->type == REC_DIR && !outlen) { ab_strlcpy(outdir, d.path, AB_PATHLEN); outlen = strlen(outdir); }
        }
        if (d.out || outlen) d.scan = d.local = d.base = d.master = NULL;
        if (d.scan && (d.scan->flags & SRF_STARTER)) { d.own = d.scan; d.scan = NULL; }
        if (d.master && (d.master->flags & SRF_STARTER) && !deploy) { d.starter = d.master; d.master = NULL; }
        /* kept when it went, in case it was in use and stayed: it is gone, so it is new when it comes again */
        if (d.local && d.local->type == REC_DIR && !d.scan && !d.base) d.local = NULL;
        d.mode   = d.out || outlen ? MODE_NEVER : ss_mode(d.path);
        d.here   = change(d.local, d.scan);
        d.there  = change(d.base, d.master);
        d.dir    = direction(&d);
        if (deploy && d.dir == DIR_DIFFERS) d.dir = DIR_IN;       /* an icon or trashcan of the empty partition: replaced */
        if (!fn(ud, &d) || rep_aborted(rep)) { ok = FALSE; break; }
        for (i = 0; i < 4 && ok; i++) {
            LONG rc;
            if (!hit[i]) continue;
            rc = sc_next(&c[i], &r[i]);
            if (rc < 0) { rep_msg(rep, RL_ERROR, GS(MSG_THE_FILE_LIST_IS_DAMAGED), path[i]); ok = FALSE; }
            have[i] = rc == 1;
        }
    }
    if (c) for (i = 0; i < 4; i++) sc_close(&c[i]);
    if (outdir) mem_free(outdir);
    if (c) mem_free(c);
    if (r) mem_free(r);
    return ok;
}
