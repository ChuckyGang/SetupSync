/*
 * apply.c - changing SYS:, so that it can always be finished or undone.
 *
 * Undo/NNNNNN/ holds everything about one update:
 *   Stage/   the new files, checked, waiting to be moved into place
 *   Old/     the files they replaced
 *   base.new, local.new, base.old, local.old    the state after and before
 *   Plan     the list of steps; renamed to Done when all is finished, and
 *            to Undoing during an undo
 *
 * Nothing in SYS: changes before Plan is there.  How far a step came is
 * never written down: it shows from which files are in Stage and Old, so a
 * crash cannot leave the notes and the disk in disagreement.
 */
#include "ss.h"
#include "locale_support.h"

/* ---- the plan file ------------------------------------------------------ */
static BOOL grow(Plan *p)
{
    if (p->n == p->max) {
        ULONG nm = p->max ? p->max * 2 : 256, *na = (ULONG *)mem_alloc(nm * sizeof(ULONG));
        if (!na) return FALSE;
        if (p->at) { memcpy(na, p->at, p->n * sizeof(ULONG)); mem_free(p->at); }
        p->at = na; p->max = nm;
    }
    return TRUE;
}

BOOL pl_create(Plan *p, const char *dir)
{
    char f[AB_PATHLEN];
    memset(p, 0, sizeof(*p));
    ab_strlcpy(p->dir, dir, sizeof(p->dir));
    ab_join(f, sizeof(f), dir, "Plan.tmp");
    if (!bf_open(&p->bf, f, PF_WRITE, 8192)) return FALSE;
    p->open = TRUE;
    bf_put(&p->bf, "SSKP", 4);
    bf_u16(&p->bf, 1);
    return !p->bf.err;
}

BOOL pl_add(Plan *p, const Op *o)
{
    BFile *b = &p->bf;
    p->n++;
    bf_u8(b, 1);
    bf_u8(b, o->hasold); bf_u8(b, o->hasnew); bf_u8(b, (UBYTE)(o->meta | (o->lines ? 2 : 0)));
    bf_str(b, o->keep);
    if (o->hasold) sc_wrec(b, &o->o);
    if (o->hasnew) sc_wrec(b, &o->n);
    return !b->err;
}

BOOL pl_finish(Plan *p)
{
    ULONG crc;
    bf_u8(&p->bf, 0);
    bf_u32(&p->bf, p->n);
    crc = p->bf.crc;
    bf_u32(&p->bf, crc);
    p->open = FALSE;
    return bf_close(&p->bf);
}

void pl_close(Plan *p)
{
    if (p->open) bf_close(&p->bf);
    if (p->at) mem_free(p->at);
    p->open = FALSE; p->at = NULL;
}

static BOOL rd_op(BFile *b, Op *o)
{
    o->hasold = (UBYTE)bf_g8(b); o->hasnew = (UBYTE)bf_g8(b); o->meta = (UBYTE)bf_g8(b);
    o->lines = o->meta >> 1; o->meta &= 1;
    bf_gstr(b, o->keep, sizeof(o->keep));
    if (o->hasold) { o->o.type = (UBYTE)bf_g8(b); if (!sc_rrec(b, &o->o)) return FALSE; }
    if (o->hasnew) { o->n.type = (UBYTE)bf_g8(b); if (!sc_rrec(b, &o->n)) return FALSE; }
    return !b->err && (o->hasold || o->hasnew);
}

static BOOL pl_open(Plan *p, const char *sys, const char *dir, const char *name, Op *o)
{
    char f[AB_PATHLEN];
    BFile *b = &p->bf;
    BOOL ok = FALSE;
    char m[4];
    memset(p, 0, sizeof(*p));
    ab_strlcpy(p->dir, dir, sizeof(p->dir));
    ab_strlcpy(p->sys, sys, sizeof(p->sys));
    ab_join(f, sizeof(f), dir, name);
    if (!bf_open(b, f, PF_READ, 8192)) return FALSE;
    p->open = TRUE;
    bf_get(b, m, 4);
    if (!memcmp(m, "SSKP", 4) && bf_g16(b) == 1)
        for (;;) {
            ULONG at = bf_tell(b), t = bf_g8(b);
            if (b->err || t > 1) break;
            if (!t) {
                ULONG n = bf_g32(b), want = b->crc;
                ok = bf_g32(b) == want && !b->err && n == p->n;
                break;
            }
            if (!grow(p)) break;
            p->at[p->n++] = at;
            if (!rd_op(b, o)) break;
        }
    b->nocrc = TRUE;
    if (!ok) pl_close(p);
    return ok;
}

static BOOL get_op(Plan *p, ULONG i, Op *o)
{
    return bf_seek(&p->bf, p->at[i]) && bf_g8(&p->bf) == 1 && rd_op(&p->bf, o);
}

/* ---- where things are ---------------------------------------------------- */
static void numbered(const Plan *p, const char *sub, ULONG i, char *buf, ULONG size)
{
    char n[40];                       /* few files per drawer: long ones are slow on FFS */
    snprintf(n, sizeof(n), "%s/%lu/%lu", sub, (unsigned long)(i / 64), (unsigned long)i);
    ab_join(buf, size, p->dir, n);
}
void pl_stage(const Plan *p, ULONG i, char *buf, ULONG size) { numbered(p, "Stage", i, buf, size); }

static void oldplace(const Plan *p, ULONG i, const Op *o, char *buf, ULONG size)
{
    if (o->keep[0]) ab_join(buf, size, p->sys, o->keep);
    else numbered(p, "Old", i, buf, size);
}

/* Make the drawers above path that are missing. */
void pl_mkparent(const char *path)
{
    char d[AB_PATHLEN];
    ULONG i;
    for (i = 1; path[i]; i++)
        if (path[i] == '/') {
            memcpy(d, path, i);
            d[i] = 0;
            if (!plat_exists(d)) plat_mkdir(d);
        }
}

static BOOL is_link(const SRec *r) { return r->type != REC_FILE && r->type != REC_DIR; }

static void target(const Plan *p, const SRec *r, char *buf, ULONG size)
{
    if (r->type == REC_SOFTLINK) ab_strlcpy(buf, r->link, size);
    else ab_join(buf, size, p->sys, r->link);
}

static BOOL link_there(const Plan *p, const SRec *r, const char *path)
{
    char is[AB_PATHLEN], want[AB_PATHLEN];
    if (r->type != REC_SOFTLINK && !plat_exists(path)) return FALSE;
    if (!plat_readlink(path, r->type, is, sizeof(is))) return FALSE;
    target(p, r, want, sizeof(want));
    if (r->type != REC_SOFTLINK && !plat_fullpath(want, want, sizeof(want))) return FALSE;
    return !ab_stricmp(is, want);
}

static BOOL make_link(const Plan *p, const SRec *r, const char *path)
{
    char t[AB_PATHLEN];
    target(p, r, t, sizeof(t));
    return plat_makelink(path, t, r->type == REC_SOFTLINK);
}

static BOOL set_meta(const char *path, const SRec *r)
{
    return plat_setmeta(path, r->prot, r->comment, &r->date, 0, 0);
}

static BOOL like(const PInfo *pi, const SRec *r)
{
    if (pi->type != r->type) return FALSE;
    return r->type != REC_FILE || (pi->size == r->size && !ab_datecmp(&pi->date, &r->date));
}

/* ---- doing it -------------------------------------------------------------- */
typedef struct {
    Plan    p;
    Op      o;
    char    path[AB_PATHLEN], old[AB_PATHLEN], stage[AB_PATHLEN];
    Report *rep;
} Run;

/* A plan from before the data drawer moved names a pack's list at its old place. */
static void moved(SRec *r)
{
    ULONG a = sizeof(SS_OLDDATA) - 1, b = sizeof(SS_DATADIR) - 1;
    if (ab_strnicmp(r->path, SS_OLDDATA "/" SS_KITDIR "/", a + sizeof(SS_KITDIR) + 1)) return;
    memmove(r->path + b, r->path + a, strlen(r->path + a) + 1);         /* the new name is shorter */
    memcpy(r->path, SS_DATADIR, b);
}

static BOOL load(Run *r, ULONG i)
{
    if (!get_op(&r->p, i, &r->o)) { rep_msg(r->rep, RL_ERROR, GS(MSG_THE_PLAN_IN_CANNOT_BE_READ), r->p.dir); return FALSE; }
    moved(&r->o.o);
    moved(&r->o.n);
    ab_join(r->path, sizeof(r->path), r->p.sys, r->o.hasnew ? r->o.n.path : r->o.o.path);
    oldplace(&r->p, i, &r->o, r->old, sizeof(r->old));
    pl_stage(&r->p, i, r->stage, sizeof(r->stage));
    return TRUE;
}

static void trouble(Run *r, const char *what)
{
    char t[100];
    if (!what) { plat_errtext(plat_ioerr(), t, sizeof(t)); what = t; }
    rep_msg(r->rep, RL_WARN, "%s: %s", r->path, what);
}

static BOOL meta_is(const PInfo *pi, const SRec *r)
{
    return !((pi->prot ^ r->prot) & SS_PROT) && !strcmp(pi->comment, r->comment);
}

/* Is this step finished?  Read from the disk, see above. */
static BOOL op_done(Run *r)
{
    Op *o = &r->o;
    PInfo pi;
    if (o->meta) return plat_examine(r->path, &pi) && pi.type == o->n.type && meta_is(&pi, &o->n);
    if (o->hasnew) {
        if (o->n.type == REC_FILE) return !plat_exists(r->stage);
        if (o->n.type == REC_DIR) return plat_examine(r->path, &pi) && pi.type == REC_DIR && meta_is(&pi, &o->n);
        return link_there(&r->p, &o->n, r->path);
    }
    if (o->o.type == REC_FILE) return plat_exists(r->old) || !plat_exists(r->path);
    if (o->o.type == REC_DIR) return TRUE;           /* may stay when something is left in it */
    return !link_there(&r->p, &o->o, r->path);
}

/* Move the old file or link away; TRUE if it is gone. */
static BOOL take_away(Run *r)
{
    Op *o = &r->o;
    PInfo pi;
    if (is_link(&o->o)) {
        if (!link_there(&r->p, &o->o, r->path)) return TRUE;
        if (plat_delete(r->path)) return TRUE;
        trouble(r, NULL);
        return FALSE;
    }
    if (o->o.type == REC_DIR) {                        /* emptied and removed before */
        if (!plat_exists(r->path)) return TRUE;
        trouble(r, GS(MSG_THE_DRAWER_IS_NOT_EMPTY));
        return FALSE;
    }
    if (plat_exists(r->old)) return TRUE;
    if (!plat_examine(r->path, &pi)) return !plat_exists(r->path);
    if (!like(&pi, &o->o)) { trouble(r, GS(MSG_CHANGED_SINCE_IT_WAS_LOOKED_AT)); return FALSE; }
    pl_mkparent(r->old);
    if (plat_rename(r->path, r->old)) return TRUE;
    trouble(r, NULL);
    return FALSE;
}

static void put_new(Run *r)
{
    Op *o = &r->o;
    BOOL ok;
    if (o->n.type == REC_FILE) {
        if (!plat_exists(r->stage)) return;
        if (plat_exists(r->path)) { trouble(r, GS(MSG_SOMETHING_ELSE_IS_THERE_NOW)); return; }
        ok = plat_rename(r->stage, r->path);
    } else if (o->n.type == REC_DIR) {
        BOOL was = plat_exists(r->path);           /* made before a crash */
        ok = (was || plat_mkdir(r->path)) && set_meta(r->path, &o->n);
        if (!ok && !was && plat_exists(r->path)) { trouble(r, NULL); plat_delete(r->path); return; }
    } else {
        if (link_there(&r->p, &o->n, r->path)) return;
        ok = make_link(&r->p, &o->n, r->path);
    }
    if (ok) return;
    trouble(r, NULL);
    if (o->hasold && o->o.type == REC_FILE && !plat_exists(r->path)) plat_rename(r->old, r->path);
    if (o->hasold && is_link(&o->o)) make_link(&r->p, &o->o, r->path);
    if (o->hasold && o->o.type == REC_DIR && !plat_exists(r->path) && plat_mkdir(r->path)) set_meta(r->path, &o->o);
}

static BOOL failed_path(Plan *p, ULONG *idx, ULONG n, ULONG *k, Op *o, const char *path)
{
    while (*k < n) {
        int c;
        if (!get_op(p, idx[*k], o)) return FALSE;
        c = ss_pathcmp(o->hasnew ? o->n.path : o->o.path, path);
        if (c == 0) return TRUE;
        if (c > 0) return FALSE;
        (*k)++;
    }
    return FALSE;
}

/* The new state with the old records for the steps that failed, so that
 * they show up again next time. */
static BOOL patch_state(Run *r, const char *name, ULONG *idx, ULONG nidx, char *result, ULONG size)
{
    char a[AB_PATHLEN], b[AB_PATHLEN], n[24];
    SCat *c = (SCat *)mem_alloc(3 * sizeof(SCat));
    SRec *rec = (SRec *)mem_alloc(2 * sizeof(SRec));
    SHdr h, ho;
    LONG x = 0, y = 0;
    ULONG k = 0;
    BOOL ok = FALSE;
    snprintf(n, sizeof(n), "%s.new", name); ab_join(a, sizeof(a), r->p.dir, n);
    snprintf(n, sizeof(n), "%s.old", name); ab_join(b, sizeof(b), r->p.dir, n);
    snprintf(n, sizeof(n), "%s.fix", name); ab_join(result, size, r->p.dir, n);
    if (c && rec && sc_open(&c[0], a, &h)) {
        x = sc_next(&c[0], &rec[0]);
        if (plat_exists(b)) y = sc_open(&c[1], b, &ho) ? sc_next(&c[1], &rec[1]) : -1;
        ok = sc_create(&c[2], result, &h);
        while (ok && (x == 1 || y == 1)) {
            int d = x != 1 ? 1 : y != 1 ? -1 : ss_pathcmp(rec[0].path, rec[1].path);
            SRec *first = d <= 0 ? &rec[0] : &rec[1];
            BOOL bad = failed_path(&r->p, idx, nidx, &k, &r->o, first->path);
            if (bad ? d >= 0 : d <= 0) ok = sc_put(&c[2], bad ? &rec[1] : &rec[0]);
            if (d <= 0) x = sc_next(&c[0], &rec[0]);
            if (d >= 0) y = sc_next(&c[1], &rec[1]);
        }
        if (x < 0 || y < 0) ok = FALSE;
        if (ok) ok = sc_finish(&c[2]);
    }
    if (c) { sc_close(&c[0]); sc_close(&c[1]); sc_close(&c[2]); mem_free(c); }
    if (rec) mem_free(rec);
    return ok;
}

static BOOL any_fn(void *ud, const PInfo *pi) { (void)pi; *(BOOL *)ud = TRUE; return FALSE; }
static BOOL is_empty(const char *dir)
{
    BOOL any = FALSE;
    return !plat_scandir(dir, any_fn, &any) && !any;
}

static BOOL rename_plan(const char *dir, const char *from, const char *to)
{
    char a[AB_PATHLEN], b[AB_PATHLEN];
    ab_join(a, sizeof(a), dir, from);
    ab_join(b, sizeof(b), dir, to);
    return plat_rename(a, b);
}

BOOL un_run(const char *sys, const char *data, const char *dir, Report *rep, LONG *failed)
{
    Run *r = (Run *)mem_alloc(sizeof(Run));
    ULONG i, *bad = NULL, nbad = 0;
    char *base = (char *)mem_alloc(3 * AB_PATHLEN), *local = base + AB_PATHLEN, *text = local + AB_PATHLEN;
    BOOL ok = FALSE, lines = TRUE;

    *failed = 0;
    if (!r || !base) { rep_msg(rep, RL_ERROR, GS(MSG_OUT_OF_MEMORY)); goto out; }
    r->rep = rep;
    if (!pl_open(&r->p, sys, dir, "Plan", &r->o)) { rep_msg(rep, RL_ERROR, GS(MSG_THE_PLAN_IN_IS_DAMAGED), dir); goto out; }
    bad = (ULONG *)mem_alloc((r->p.n + 1) * sizeof(ULONG));
    if (!bad) { rep_msg(rep, RL_ERROR, GS(MSG_OUT_OF_MEMORY)); goto out; }

    /* 1. files and links that go */
    for (i = 0; i < r->p.n; i++) {
        if (!load(r, i)) goto out;
        if (!r->o.hasnew && r->o.o.type != REC_DIR) take_away(r);
    }
    /* 2. drawers that go, innermost first; one that is not empty stays */
    for (i = r->p.n; i-- > 0; ) {
        if (!load(r, i)) goto out;
        if (r->o.hasold && r->o.o.type == REC_DIR && (!r->o.hasnew || r->o.n.type != REC_DIR) && plat_exists(r->path)) {
            PInfo pi;
            if (plat_examine(r->path, &pi) && pi.type == REC_DIR) plat_delete(r->path);
        }
    }
    /* 3. what comes, drawers before their contents */
    for (i = 0; i < r->p.n; i++) {
        if (!load(r, i)) goto out;
        rep_progress(rep, r->path, i, 0);
        if (!r->o.hasnew) continue;
        if (r->o.meta) { if (!set_meta(r->path, &r->o.n)) trouble(r, NULL); continue; }
        if (op_done(r)) continue;
        if (r->o.hasold && !take_away(r)) continue;
        put_new(r);
        /* The list of what is ignored is the first step: without it those files would
         * be sent to everybody, so nothing may follow. */
        if (!ab_strnicmp(r->o.n.path, SS_DATADIR "/" SS_KITDIR "/", sizeof(SS_DATADIR) + sizeof(SS_KITDIR)) && !op_done(r)) {
            rep_msg(rep, RL_ERROR, GS(MSG_THE_LIST_OF_WHAT_IS_IGNORED));
            goto out;
        }
    }
    /* what was put into a new drawer changed its date; innermost first */
    for (i = r->p.n; i-- > 0; ) {
        if (!load(r, i)) goto out;
        if (r->o.hasnew && (!r->o.hasold || r->o.meta) && r->o.n.type == REC_DIR && plat_exists(r->path)) set_meta(r->path, &r->o.n);
    }
    /* Backwards: a drawer that could not go because of a failed step inside
     * it has failed too, and so has an empty one.  One that holds other
     * files just stays.  The
     * nearest failed step after a drawer is inside it if any is. */
    base[0] = 0;
    for (i = r->p.n; i-- > 0; ) {
        BOOL fail;
        ULONG l;
        if (!load(r, i)) goto out;
        fail = !op_done(r);
        l = strlen(r->path);
        if (!fail && !r->o.hasnew && r->o.o.type == REC_DIR && plat_exists(r->path) &&
            ((!ab_strnicmp(base, r->path, l) && base[l] == '/') || is_empty(r->path))) fail = TRUE;
        if (fail && r->o.lines) lines = FALSE;
        if (fail) { bad[nbad++] = i; ab_strlcpy(base, r->path, AB_PATHLEN); }
    }
    for (i = 0; i < nbad / 2; i++) { ULONG t = bad[i]; bad[i] = bad[nbad - 1 - i]; bad[nbad - 1 - i] = t; }
    ab_join(base, AB_PATHLEN, dir, "base.new");
    ab_join(local, AB_PATHLEN, dir, "local.new");
    if (nbad && (!patch_state(r, "base", bad, nbad, base, AB_PATHLEN) || !patch_state(r, "local", bad, nbad, local, AB_PATHLEN))) {
        rep_msg(rep, RL_ERROR, GS(MSG_CANNOT_SAVE_THE_STATE_OF_THIS));
        goto out;
    }
    /* a startup file that could not be written: as before, what did go in is recognized next time */
    ab_join(text, AB_PATHLEN, dir, lines ? "text.new" : "text.old");
    if (!st_install(data, base, local, text, rep)) goto out;
    ss_revvar(sys, data);
    pl_close(&r->p);
    ok = rename_plan(dir, "Plan", "Done");
    *failed = (LONG)nbad;
out:
    if (r) { pl_close(&r->p); mem_free(r); }
    if (bad) mem_free(bad);
    if (base) mem_free(base);
    return ok;
}

/* ---- undoing it ------------------------------------------------------------ */
static BOOL bring_back(Run *r, BOOL force)          /* the old file or link */
{
    Op *o = &r->o;
    if (o->o.type == REC_FILE) {
        if (!plat_exists(r->old)) return TRUE;
        if (plat_exists(r->path)) {
            if (!force) { trouble(r, GS(MSG_SOMETHING_ELSE_IS_THERE_NOW)); return FALSE; }
            pl_mkparent(r->stage);
            if (!plat_rename(r->path, r->stage)) { trouble(r, NULL); return FALSE; }
        }
        pl_mkparent(r->path);
        if (plat_rename(r->old, r->path)) return TRUE;
    } else {
        if (link_there(&r->p, &o->o, r->path)) return TRUE;
        if (plat_exists(r->path)) { trouble(r, GS(MSG_SOMETHING_ELSE_IS_THERE_NOW)); return FALSE; }
        if (make_link(&r->p, &o->o, r->path)) return TRUE;
    }
    trouble(r, NULL);
    return FALSE;
}

static BOOL undo_new(Run *r, BOOL force)
{
    Op *o = &r->o;
    PInfo pi;
    BOOL there = plat_examine(r->path, &pi);
    if (o->meta) {
        if (!there || pi.type != o->n.type) return TRUE;
        if (set_meta(r->path, &o->o)) return TRUE;
        trouble(r, NULL);
        return FALSE;
    }
    /* put on the "Never touch" list since: it stays, whichever it is */
    if (there && o->n.type != REC_DIR && ss_is_never(o->n.path)) return TRUE;
    /* the old one was moved away first: if it is not there, nothing was done, or all is undone */
    if (o->hasold && o->o.type == REC_FILE && !plat_exists(r->old)) return TRUE;
    if (o->n.type == REC_FILE) {
        if (!plat_exists(r->stage) && there) {
            if (!like(&pi, &o->n) && !force) { trouble(r, GS(MSG_CHANGED_SINCE_THE_UPDATE_LEFT)); return FALSE; }
            pl_mkparent(r->stage);
            if (!plat_rename(r->path, r->stage)) { trouble(r, NULL); return FALSE; }
        }
    } else if (o->n.type == REC_DIR) {
        if (there && pi.type == REC_DIR && !plat_delete(r->path)) {
            if (o->hasold) { trouble(r, GS(MSG_THE_DRAWER_IS_NOT_EMPTY_LEFT)); return FALSE; }
            if (is_empty(r->path)) trouble(r, GS(MSG_THIS_EMPTY_DRAWER_IS_IN_USE_AN));
            return TRUE;                                /* somebody uses it now: it may stay */
        }
    } else if (link_there(&r->p, &o->n, r->path) && !plat_delete(r->path)) {
        trouble(r, NULL);
        return FALSE;
    }
    if (o->hasold && o->o.type != REC_DIR && !bring_back(r, force)) {
        /* better the new one than none: it may be a startup file */
        if (o->n.type == REC_FILE && !plat_exists(r->path) && plat_exists(r->stage)) plat_rename(r->stage, r->path);
        return FALSE;
    }
    return TRUE;
}

BOOL un_undo(const char *sys, const char *data, const char *dir, BOOL force, Report *rep)
{
    Run *r = (Run *)mem_alloc(sizeof(Run));
    char *base = (char *)mem_alloc(3 * AB_PATHLEN), *local = base + AB_PATHLEN, *text = local + AB_PATHLEN;
    ULONG i, left = 0;
    BOOL ok = FALSE;

    if (!r || !base) { rep_msg(rep, RL_ERROR, GS(MSG_OUT_OF_MEMORY)); goto out; }
    r->rep = rep;
    ab_join(base, AB_PATHLEN, dir, "Undoing");
    if (!plat_exists(base) && !rename_plan(dir, "Done", "Undoing") && !rename_plan(dir, "Plan", "Undoing")) {
        rep_msg(rep, RL_ERROR, GS(MSG_CANNOT_START_THE_UNDO_IN), dir);
        goto out;
    }
    if (!pl_open(&r->p, sys, dir, "Undoing", &r->o)) { rep_msg(rep, RL_ERROR, GS(MSG_THE_PLAN_IN_IS_DAMAGED), dir); goto out; }
    for (i = r->p.n; i-- > 0; ) {                         /* 3 backwards */
        if (!load(r, i)) goto out;
        rep_progress(rep, r->path, r->p.n - i, 0);
        if (r->o.hasnew && !undo_new(r, force)) left++;
    }
    for (i = 0; i < r->p.n; i++) {                        /* 2 backwards */
        if (!load(r, i)) goto out;
        if (r->o.hasold && r->o.o.type == REC_DIR && (!r->o.hasnew || r->o.n.type != REC_DIR) && !plat_exists(r->path))
            if (!plat_mkdir(r->path) || !set_meta(r->path, &r->o.o)) { trouble(r, NULL); left++; }
    }
    for (i = 0; i < r->p.n; i++) {                        /* 1 */
        if (!load(r, i)) goto out;
        if (!r->o.hasnew && r->o.o.type != REC_DIR && !bring_back(r, force)) left++;
    }
    pl_close(&r->p);
    ab_join(base, AB_PATHLEN, dir, "base.old");
    ab_join(local, AB_PATHLEN, dir, "local.old");
    ab_join(text, AB_PATHLEN, dir, "text.old");
    if (!st_install(data, plat_exists(base) ? base : NULL, local, text, rep)) goto out;
    ss_revvar(sys, data);
    if (left) {
        rename_plan(dir, "Undoing", "Done");
        rep_msg(rep, RL_WARN, GS(MSG_WERE_LEFT_AS_THEY_ARE), (unsigned long)left);
        ok = TRUE;
    } else {
        ab_join(base, AB_PATHLEN, dir, "Undoing");
        ok = plat_delete(base);                           /* from here on it is only rubbish */
        ss_rmtree(dir);
    }
out:
    if (r) { pl_close(&r->p); mem_free(r); }
    if (base) mem_free(base);
    return ok;
}

/* ---- the updates kept --------------------------------------------------------- */
typedef struct { ULONG hi, lo, below, n; } UNums;
static BOOL unums(void *ud, const PInfo *pi)
{
    UNums *u = (UNums *)ud;
    ULONG v = strtoul(pi->name, NULL, 10);
    if (pi->type != REC_DIR || !v) return TRUE;
    if (u->below && v >= u->below) return TRUE;
    u->n++;
    if (v > u->hi) u->hi = v;
    if (!u->lo || v < u->lo) u->lo = v;
    return TRUE;
}

static void undir(const char *data, ULONG v, char *buf, ULONG size)
{
    char n[24];
    snprintf(n, sizeof(n), "%s/%06lu", SS_UNDODIR, (unsigned long)v);
    ab_join(buf, size, data, n);
}

static LONG kind(const char *dir)
{
    static const char *const n[] = { "Undoing", "Plan", "Done" };
    static const LONG k[] = { UN_UNDOING, UN_PLAN, UN_DONE };
    char p[AB_PATHLEN];
    LONG i;
    for (i = 0; i < 3; i++) { ab_join(p, sizeof(p), dir, n[i]); if (plat_exists(p)) return k[i]; }
    return UN_NONE;
}

LONG un_find(const char *data, char *dir, ULONG size)
{
    UNums u;
    memset(&u, 0, sizeof(u));
    for (;;) {
        LONG k;
        ULONG below = u.below;
        ab_join(dir, size, data, SS_UNDODIR);
        memset(&u, 0, sizeof(u));
        u.below = below;
        if (!plat_exists(dir) || plat_scandir(dir, unums, &u) || !u.hi) return UN_NONE;
        undir(data, u.hi, dir, size);
        k = kind(dir);
        if (k != UN_NONE) return k;                       /* else: never started, look below */
        u.below = u.hi;
    }
}

/* A directory for a new update.  Removes what never started and all but
 * the newest two finished ones. */
ULONG un_next(const char *data, char *dir, ULONG size)
{
    UNums u;
    ULONG v, keep = 0;
    ab_join(dir, size, data, SS_UNDODIR);
    if (!plat_mkdir(dir)) return 0;
    memset(&u, 0, sizeof(u));
    if (plat_scandir(dir, unums, &u)) return 0;
    for (v = u.hi; v && v >= u.lo; v--) {
        undir(data, v, dir, size);
        if (!plat_exists(dir)) continue;
        if (kind(dir) == UN_NONE || ++keep > 2) {
            char d[AB_PATHLEN];
            ab_join(d, sizeof(d), dir, "Done");           /* first: half of it cannot be undone */
            if (plat_exists(d)) plat_delete(d);
            ss_rmtree(dir);
        }
    }
    undir(data, u.hi + 1, dir, size);
    return plat_mkdir(dir) ? u.hi + 1 : 0;
}

/* ---- what an undo would do ----------------------------------------------------- */
static BOOL rev_of(const char *dir, const char *name, ULONG *rev)
{
    char p[AB_PATHLEN];
    SCat *c = (SCat *)mem_alloc(sizeof(SCat));
    SHdr h;
    BOOL ok;
    *rev = 0;
    ab_join(p, sizeof(p), dir, name);
    ok = c && plat_exists(p) && sc_open(c, p, &h);
    if (ok) { *rev = h.rev; sc_close(c); }
    if (c) mem_free(c);
    return ok;
}
BOOL un_revs(const char *dir, ULONG *rev, ULONG *back)
{
    rev_of(dir, "base.old", back);                        /* none: never synced before */
    return rev_of(dir, "base.new", rev);
}

BOOL un_info(const char *sys, const char *dir, UnInfo *u, Report *rep)
{
    static const char *const name[] = { "Undoing", "Plan", "Done" };
    Run *r = (Run *)mem_alloc(sizeof(Run));
    char p[AB_PATHLEN];
    PInfo pi;
    ULONG i, kit = sizeof(SS_DATADIR) + sizeof(SS_KITDIR);
    BOOL ok = FALSE;
    memset(u, 0, sizeof(*u));
    if (!r) { rep_msg(rep, RL_ERROR, GS(MSG_OUT_OF_MEMORY)); return FALSE; }
    r->rep = rep;
    for (i = 0; i < 2; i++) { ab_join(p, sizeof(p), dir, name[i]); if (plat_exists(p)) break; }
    ab_join(p, sizeof(p), dir, name[i]);
    if (plat_examine(p, &pi)) u->date = pi.date;
    un_revs(dir, &u->rev, &u->back);
    if (!pl_open(&r->p, sys, dir, name[i], &r->o)) { rep_msg(rep, RL_ERROR, GS(MSG_THE_PLAN_IN_IS_DAMAGED), dir); goto out; }
    for (i = 0; i < r->p.n; i++) {
        const Op *o = &r->o;
        const char *path;
        if (!load(r, i)) goto out;
        path = o->hasnew ? o->n.path : o->o.path;
        if (!ab_strnicmp(path, SS_DATADIR "/" SS_KITDIR "/", kit)) {
            const char *n = path + kit;
            ab_strlcpy(u->pack, n, sizeof(u->pack));
            if (strlen(n) >= 4 && strlen(n) - 4 < sizeof(u->pack)) u->pack[strlen(n) - 4] = 0;       /* .cat */
            u->more = o->hasold;
            continue;
        }
        if (o->hasnew && o->n.type != REC_DIR && ss_is_never(path) && plat_exists(r->path)) continue;
        if (o->lines) { u->startup++; continue; }
        if (o->meta || (o->hasnew ? o->n.type : o->o.type) == REC_DIR) continue;
        if (o->hasnew && o->hasold) u->changed++;
        else if (o->hasnew) u->added++;
        else u->removed++;
        if (!u->back && o->hasnew && !o->hasold && !ab_stricmp(path, "Libs/version.library")) u->whole = TRUE;
    }
    ok = TRUE;
out:
    pl_close(&r->p);
    mem_free(r);
    return ok;
}

static void line(char *buf, ULONG size, const char *fmt, ULONG n)
{
    ULONG l = strlen(buf);
    if (n) snprintf(buf + l, size - l, fmt, (unsigned long)n);
}

void un_text(const UnInfo *u, char *buf, ULONG size)
{
    char d[24], b[40];
    BOOL files = u->added || u->changed || u->removed;
    ab_datestr(&u->date, d, sizeof(d));
    d[16] = 0;                                            /* no seconds */
    if (u->back) snprintf(b, sizeof(b), "%lu", (unsigned long)u->back);
    else ab_strlcpy(b, GS(MSG_BEFORE_ITS_FIRST_SYNC), sizeof(b));
    if (u->whole) snprintf(buf, size, GS(MSG_THIS_WOULD_DELETE_THE_WHOLE));
    else if (u->pack[0] && !files) {
        if (!ab_stricmp(u->pack, SS_IGNORED)) snprintf(buf, size, GS(MSG_IGNORE_PACK), u->more ? GS(MSG_WHAT_WAS_ADDED_TO_THE) : GS(MSG_THE), d);
        else snprintf(buf, size, GS(MSG_MAKING_THE_INSTALL_PACK_IT), u->pack, d);
        ab_strlcat(buf, GS(MSG_ITS_FILES_STAY_HERE_BUT_ARE_NOT), size);
    } else if (u->pack[0]) snprintf(buf, size, GS(MSG_THE_INSTALL_PACK), u->pack, d);
    else if (u->rev == u->back) snprintf(buf, size, GS(MSG_A_CHANGE_IN_THE_STARTUP_FILES), d);
    else snprintf(buf, size, GS(MSG_THE_UPDATE_OF_THIS_MACHINE_GOES), d, (unsigned long)u->rev, b);
    if (u->whole) return;
    line(buf, size, GS(MSG_FILES_THAT_CAME_WITH_IT_ARE), u->added);
    line(buf, size, GS(MSG_FILES_GET_THEIR_OLD_VERSION), u->changed);
    line(buf, size, GS(MSG_FILES_THAT_WERE_DELETED_COME), u->removed);
    line(buf, size, GS(MSG_STARTUP_FILES_GET_THEIR_OLD), u->startup);
    ab_strlcat(buf, GS(MSG_WHAT_YOU_INSTALLED_HERE), size);
}

void un_done(const UnInfo *u, Report *rep)
{
    if (u->pack[0] && !ab_stricmp(u->pack, SS_IGNORED)) rep_msg(rep, RL_INFO, u->more ? GS(MSG_WHAT_WAS_ADDED_TO_THE_IGNORE) : GS(MSG_THE_IGNORE_PACK_WAS_TAKEN_BACK));
    else if (u->pack[0]) rep_msg(rep, RL_INFO, GS(MSG_THE_INSTALL_PACK_WAS_TAKEN_BACK), u->pack);
    else if (u->rev == u->back) rep_msg(rep, RL_INFO, GS(MSG_THE_CHANGE_IN_THE_STARTUP_FILES));
    else if (!u->back) rep_msg(rep, RL_INFO, GS(MSG_THE_UPDATE_WAS_TAKEN_BACK_THIS));
    else rep_msg(rep, RL_INFO, GS(MSG_THE_UPDATE_WAS_TAKEN_BACK_THIS_2), (unsigned long)u->back);
}
