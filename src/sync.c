/*
 * sync.c - Publish and Update.
 */
#include "ss.h"
#include "locale_support.h"
#ifdef AMIBACKUP_HOST
#include <stdlib.h>                     /* getenv: test knobs */
#endif

/* ---- what is ticked ------------------------------------------------------- */
/* A path takes everything below it, a pattern counts for every part of the
 * path: "#?.info" or "Fonts" or "Libs/mui". */
BOOL ss_picked(const char *const *list, LONG n, const char *path)
{
    char part[AB_NAMELEN];
    LONG i;
    for (i = 0; i < n; i++) {
        const char *w = list[i];
        ULONG l = strlen(w);
        if (!pat_is_wild(w)) {
            if (l && w[l - 1] == '/') l--;
            if (l && !ab_strnicmp(w, path, l) && (!path[l] || path[l] == '/')) return TRUE;
        } else {
            const char *p = path;
            if (pat_match(w, path)) return TRUE;
            while (*p) {
                ULONG k = 0;
                while (*p && *p != '/') { if (k + 1 < sizeof(part)) part[k++] = *p; p++; }
                part[k] = 0;
                if (*p) p++;
                if (pat_match(w, part)) return TRUE;
            }
        }
    }
    return FALSE;
}

static BOOL unticked(const Pick *p, const Diff *d)
{
    return p->choose ? p->choose(p->ud, d->path) < 0 : ss_picked(p->skip, p->nskip, d->path);
}

static BOOL ticked(const Pick *p, const Diff *d)
{
    if (p->choose) return !unticked(p, d);
    if (ss_picked(p->skip, p->nskip, d->path)) return FALSE;
    if (p->nonly || (d->mode == MODE_ASK && !(p->back && d->dir == DIR_IN))) return ss_picked(p->only, p->nonly, d->path);
    return TRUE;
}

BOOL ss_is_starter(const Pick *p, const Diff *d)
{
    const SRec *r = d->own ? d->own : d->mode == MODE_ASK && !d->master ? d->scan : NULL;
    return r && !(r->flags & SRF_UNREADABLE) && !unticked(p, d) && ss_act_publish(p, d) == ACT_NO;
}

BOOL ss_toolong(const Pick *p, const Diff *d)
{
    return d->master && p->oldffs && strlen(ab_basename(d->master->path)) > 30;
}

BOOL ss_mass(ULONG deleted, ULONG files) { return deleted > MANY_DELETES || deleted * 10 > files; }

LONG ss_act_publish(const Pick *p, const Diff *d)
{
    if (p->starters && d->mode == MODE_ASK && !d->master) return ACT_NO;
    return d->dir == DIR_OUT && ticked(p, d) ? ACT_TAKE : ACT_NO;
}

LONG ss_act_update(const Pick *p, const Diff *d)
{
    LONG a;
    if ((d->dir != DIR_IN && d->dir != DIR_CONFLICT && d->dir != DIR_DIFFERS) || !ticked(p, d)) return ACT_NO;
    if (d->dir == DIR_IN) a = ACT_TAKE;
    else switch (p->choose ? p->choose(p->ud, d->path) : p->conflict) {
    case CF_MINE:   return ACT_MINE;
    case CF_MASTER: a = ACT_TAKE; break;
    case CF_BOTH:
        if (!d->master) return ACT_MINE;
        a = !d->scan ? ACT_TAKE : d->scan->type == REC_FILE ? ACT_BOTH : ACT_NO;
        break;
    default:
        if (!p->back || p->choose || d->master) return ACT_NO;
        a = ACT_TAKE;                                  /* it came later: it goes, changed since or not */
    }
    if (a != ACT_NO && ss_toolong(p, d)) return ACT_LONG;
    return a;
}

/* Still at the old place, and nothing at the new one? */
static BOOL old_place(const char *sys)
{
    char a[AB_PATHLEN], b[AB_PATHLEN];
    ab_join(a, sizeof(a), sys, SS_DATADIR);
    ab_join(b, sizeof(b), sys, SS_OLDDATA);
    return !plat_exists(a) && plat_exists(b);
}

/* Moves the drawer from its old place first. */
void ss_datadir(const char *sys, char *buf, ULONG size)
{
    char old[AB_PATHLEN];
    ab_join(buf, size, sys, SS_DATADIR);
    if (!old_place(sys)) return;
    ab_join(old, sizeof(old), sys, SS_OLDDATA);
    pl_mkparent(buf);
    if (!plat_rename(old, buf)) ab_strlcpy(buf, old, size);     /* ready() refuses to sync then */
}

void ss_open(Sync *s, Pick *p, const char *sys, const char *data, Machine *m, BOOL deploy, Report *rep)
{
    static char dbuf[AB_PATHLEN], scan[AB_PATHLEN], local[AB_PATHLEN], base[AB_PATHLEN], cat[AB_PATHLEN];
    char vol[AB_NAMELEN];
    ULONG dos, bs;
    tx_free();
    memset(s, 0, sizeof(*s));
    memset(p, 0, sizeof(*p));
    s->rep = rep;
    s->pick = p;
    s->sys = (char *)sys;
    ss_datadir(sys, dbuf, sizeof(dbuf));
    s->data = data ? (char *)data : dbuf;
    s->scan = scan; s->local = local; s->base = base; s->cat = cat;
    s->deploy = deploy;
    s->master = m->master[0] ? m->master : NULL;
    s->machine = m->name;
    s->splitmb = 2047;
    ss_rules(m, deploy);
    if (plat_volinfo(sys, vol, sizeof(vol), &dos, &bs)) p->oldffs = (dos & 0xFFFFFF00UL) == 0x444F5300UL && (dos & 0xFF) <= 5;
}

/* A new partition may hold its icon and trashcan, and what a deploy that was
 * called off left, nothing else. */
static BOOL used_fn(void *ud, const PInfo *pi)
{
    static const char *const may[] = { "Disk.info", "Trashcan", "Trashcan.info", ".backdrop", SS_OLDDATA, "S" };
    ULONG i;
    for (i = 0; i < sizeof(may) / sizeof(may[0]); i++) if (!ab_stricmp(pi->name, may[i])) return TRUE;
    ab_strlcpy((char *)ud, pi->name, AB_NAMELEN);
    return FALSE;
}

static BOOL s_fn(void *ud, const PInfo *pi)                 /* in S: only our own drawer */
{
    if (!ab_stricmp(pi->name, SS_DATADIR + 2)) return TRUE;
    snprintf((char *)ud, AB_NAMELEN, "S/%s", pi->name);
    return FALSE;
}

BOOL ss_empty(const char *sys, Report *rep)
{
    char other[AB_NAMELEN], a[AB_PATHLEN], b[AB_PATHLEN], c[AB_PATHLEN];
    other[0] = 0;
    ss_datadir(sys, a, sizeof(a));
    if (un_find(a, b, sizeof(b)) == UN_PLAN) { rep_msg(rep, RL_ERROR, GS(MSG_A_DEPLOY_WAS_INTERRUPTED_THERE), sys); return FALSE; }
    if (plat_scandir(sys, used_fn, other)) { rep_msg(rep, RL_ERROR, GS(MSG_CANNOT_READ), sys); return FALSE; }
    ab_join(b, sizeof(b), sys, "S");
    if (!other[0] && plat_exists(b) && plat_scandir(b, s_fn, other)) { rep_msg(rep, RL_ERROR, GS(MSG_CANNOT_READ), b); return FALSE; }
    if (other[0]) { rep_msg(rep, RL_ERROR, GS(MSG_IS_NOT_EMPTY_IS_THERE_DEPLOY), sys, other); return FALSE; }
    if (st_find(a, b, c, sizeof(b), rep) == 1) { rep_msg(rep, RL_ERROR, GS(MSG_WAS_SYNCED_BEFORE_IT_HAS_A), sys, SS_DATADIR); return FALSE; }
    return TRUE;
}

/* What was taken out of the master since the ground install. */
static struct { char **p; LONG n, max; } outs;
static void outs_free(void)
{
    while (outs.n) mem_free(outs.p[--outs.n]);
    if (outs.p) mem_free(outs.p);
    outs.p = NULL; outs.max = 0;
}
static BOOL outs_read(Sync *s)
{
    char path[AB_PATHLEN];
    SCat *c = (SCat *)mem_alloc(sizeof(SCat));
    SRec *r = (SRec *)mem_alloc(sizeof(SRec));
    SHdr h;
    LONG rc = -1;
    outs_free();
    ms_catpath(s->master, (ULONG)s->latest, path, sizeof(path));
    if (c && r && sc_open(c, path, &h)) {
        while ((rc = sc_next(c, r)) == 1) {
            if (!(r->flags & SRF_OUT)) continue;
            if (outs.n == outs.max) {
                char **np = (char **)mem_alloc((ULONG)(outs.max + 64) * sizeof(char *));
                if (!np) { rc = -1; break; }
                if (outs.p) { memcpy(np, outs.p, (ULONG)outs.n * sizeof(char *)); mem_free(outs.p); }
                outs.p = np; outs.max += 64;
            }
            if (!(outs.p[outs.n] = ab_strdup(r->path))) { rc = -1; break; }
            outs.n++;
        }
        sc_close(c);
    }
    if (rc < 0) rep_msg(s->rep, RL_ERROR, GS(MSG_THE_FILE_LIST_CANNOT_BE_READ), path);
    if (c) mem_free(c);
    if (r) mem_free(r);
    return rc == 0;
}

/* A disk may say it is an old FFS and take long names all the same (a
 * directory in an emulator does), so try one. */
#define LONGNAME "SetupSync-name-with-more-than-30-characters"
static BOOL name_fn(void *ud, const PInfo *pi)
{
    if (ab_strnicmp(pi->name, LONGNAME, 20)) return TRUE;
    ab_strlcpy((char *)ud, pi->name, AB_NAMELEN);
    return FALSE;
}
static BOOL long_names(const char *data)
{
    char path[AB_PATHLEN], name[AB_NAMELEN];
    PFile *f;
#ifdef AMIBACKUP_HOST
    if (getenv("SS_SHORTNAMES")) return FALSE;
#endif
    ab_join(path, sizeof(path), data, LONGNAME);
    f = pf_open(path, PF_WRITE);
    if (!f) return FALSE;
    pf_close(f);
    name[0] = 0;
    plat_scandir(data, name_fn, name);
    if (name[0]) { ab_join(path, sizeof(path), data, name); plat_delete(path); }
    return !strcmp(name, LONGNAME);
}

/* ---- preparing -------------------------------------------------------------- */
/* May something be changed here, and is it the right Workbench? */
static BOOL ready(Sync *s)
{
    LONG minor, os = ms_os(s->master), k;
    char dir[AB_PATHLEN];
    s->os = ss_osversion(s->sys, &minor);
    if (os && s->os && os != s->os) {
        rep_msg(s->rep, RL_ERROR, GS(MSG_THIS_IS_WORKBENCH_BUT_THE), (long)s->os, (long)os);
        return FALSE;
    }
    if (!s->os && !s->deploy) rep_msg(s->rep, RL_WARN, GS(MSG_CANNOT_TELL_THE_WORKBENCH), s->sys);
    if (old_place(s->sys)) { rep_msg(s->rep, RL_ERROR, GS(MSG_CANNOT_MOVE_THE_DRAWER), s->sys); return FALSE; }
    pl_mkparent(s->data);
    if (!plat_mkdir(s->data)) { rep_msg(s->rep, RL_ERROR, GS(MSG_CANNOT_MAKE_2), s->data); return FALSE; }
    if (s->pick->oldffs && long_names(s->data)) s->pick->oldffs = FALSE;
    k = un_find(s->data, dir, sizeof(dir));
    if (k == UN_PLAN || k == UN_UNDOING) {
        rep_msg(s->rep, RL_ERROR, k == UN_PLAN ? GS(MSG_THE_LAST_UPDATE_WAS_INTERRUPTED)
                                               : GS(MSG_AN_UNDO_WAS_INTERRUPTED_2));
        return FALSE;
    }
    if (ss_kits_load(s->data)) return TRUE;
    rep_msg(s->rep, RL_ERROR, GS(MSG_A_LIST_IN_KITS_CANNOT_BE_READ), s->data);
    return FALSE;
}

BOOL ss_prepare(Sync *s, BOOL full, ScanStats *st)
{
    LONG have;
    if (s->ground && !s->deploy) {
        ss_rules_ground();
        if (!plat_exists(s->master)) { rep_msg(s->rep, RL_ERROR, GS(MSG_CANNOT_FIND_THE_MASTER), s->master); return FALSE; }
        s->cur = 0;
    } else {
        s->cur = ms_current(s->master, s->rep);
        if (s->cur < 0 || !ms_id(s->master, s->id, s->rep)) return FALSE;
    }
    outs_free();
    if (s->target) {
        s->latest = s->cur;
        ms_catpath(s->master, (ULONG)s->target, s->cat, AB_PATHLEN);
        if (s->target < 1 || s->target > s->cur || !plat_exists(s->cat)) { rep_msg(s->rep, RL_ERROR, GS(MSG_THE_MASTER_HAS_NO_REVISION), (long)s->target); return FALSE; }
        s->cur = s->target;
    }
    if (s->ground && s->deploy) {
        if (!s->id[0] || !s->cur) { rep_msg(s->rep, RL_ERROR, GS(MSG_THERE_IS_NO_GROUND_INSTALL_ON)); return FALSE; }
        s->latest = s->cur;
        s->cur = 1;
        if (!outs_read(s)) return FALSE;
    }
    if (s->kit) ss_rules_kit();
    if (!ready(s)) return FALSE;
    ab_join(s->scan, AB_PATHLEN, s->data, SS_SCANFILE);
    ms_catpath(s->master, (ULONG)s->cur, s->cat, AB_PATHLEN);
    have = st_find(s->data, s->base, s->local, AB_PATHLEN, s->rep);
    if (have < 0) return FALSE;
    s->have_state = have == 1;
    s->rev = 0;
    if (s->have_state) {
        char id[ID_LEN];
        if (!ss_revof(s->base, &s->rev, id)) { rep_msg(s->rep, RL_ERROR, GS(MSG_THE_FILE_LIST_IS_MISSING_OR), s->base); return FALSE; }
        if (s->ground || strcmp(id, s->id)) {          /* of another master: it says nothing about this one */
            if (!s->ground && s->cur) rep_msg(s->rep, RL_INFO, GS(MSG_THE_MASTER_WAS_STARTED_OVER));
            s->have_state = FALSE;
            s->rev = 0;
        }
    }
    if (s->rev > (ULONG)(s->target ? s->latest : s->cur)) {
        rep_msg(s->rep, RL_ERROR, GS(MSG_THIS_MACHINE_IS_AT_REVISION_BUT),
                (unsigned long)s->rev, (long)(s->target ? s->latest : s->cur));
        return FALSE;
    }
    return ss_scan(s->sys, have == 1 ? s->local : NULL, s->scan, s->machine, full, s->starter || s->kit, s->rep, st);
}

/* ---- the new state ------------------------------------------------------------ */
typedef struct {
    Sync       *s;
    const Pick *p;
    BOOL        fail;
    SCat        m, b, l;             /* new catalogs: master, base, local */
    Hold        hold;
    VolWriter   w;
    CatRec     *cr;
    SRec       *r, *r2;
    char       *full;
    MReader     mr;
    Plan        plan;
    Op         *op;
    ULONG       count, rev;          /* rev: what store() writes */
    LONG        text;                /* the next startup file */
    ABQ         bytes;
} Build;

static void put(Build *b, SCat *c, const SRec *r)
{
    if (r && !b->fail && !sc_put(c, r)) {
        rep_msg(b->s->rep, RL_ERROR, GS(MSG_CANNOT_WRITE_A_FILE_LIST_DISK));
        b->fail = TRUE;
    }
}

/* Records when nothing is done with a path. */
static void unchanged(const Diff *d, const SRec **base, const SRec **local)
{
    if (d->mode == MODE_LOCAL || d->mode == MODE_NEVER) { *base = *local = NULL; return; }
    if (d->dir != DIR_NONE) { *base = d->base; *local = d->local; return; }       /* pending */
    *base = d->master;
    *local = d->scan;
    if (d->mode == MODE_ONCE && d->local && !ss_same(d->scan, d->master)) *local = d->local;
}

static BOOL same_data(const SRec *a, const SRec *b)
{
    return a && b && a->type == REC_FILE && b->type == REC_FILE && a->size == b->size && a->crc == b->crc;
}

static void phase(Sync *s, const char *what) { if (s->phase) s->phase(what); }

/* ---- Publish -------------------------------------------------------------------- */
/* Fill b->r with the new master record; FALSE if the file must wait. */
static BOOL store(Build *b, const Diff *d, BOOL starter)
{
    SRec *r = b->r;
    const SRec *scan = d->own ? d->own : d->scan, *had = d->master ? d->master : d->starter;
    *r = *scan;
    r->flags = starter ? SRF_STARTER : 0;
    r->rev = 0; r->vol = 0; r->off = 0;
    if (had) ab_strlcpy(r->path, had->path, sizeof(r->path));                 /* its spelling stays */
    if (r->type != REC_FILE || !r->size) return TRUE;
    if (same_data(scan, had)) {
        r->rev = had->rev; r->vol = had->vol; r->off = had->off;
        return TRUE;
    }
    {
        PInfo pi;
        LONG v;
        memset(&pi, 0, sizeof(pi));
        pi.type = r->type; pi.size = r->size; pi.prot = r->prot; pi.date = r->date;
        ab_join(b->full, AB_PATHLEN, b->s->sys, scan->path);
        rep_progress(b->s->rep, r->path, b->count, b->bytes);
        b->bytes += r->size;
        v = vw_add(&b->w, 0, r->path, b->full, &pi, b->cr, b->s->rep);
        if (v == VW_FAIL) {
            rep_msg(b->s->rep, RL_ERROR, GS(MSG_STOPPED_OR_WRITING_TO_THE));
            b->fail = TRUE;
            return FALSE;
        }
        if (v != VW_OK || b->cr->size != r->size || b->cr->crc != r->crc) {
            rep_msg(b->s->rep, RL_WARN, GS(MSG_CHANGED_OR_COULD_NOT_BE_READ), r->path);
            return FALSE;
        }
        r->rev = b->rev; r->vol = b->cr->vol; r->off = b->cr->off;
    }
    return TRUE;
}

static BOOL texts_upto(Build *b, const char *path);

static BOOL pub_fn(void *ud, const Diff *d)
{
    Build *b = (Build *)ud;
    const SRec *m = d->out ? d->out : d->master ? d->master : d->starter, *bs, *lo;
    LONG i;
    if (texts_upto(b, d->path)) return !b->fail;
    hold_upto(&b->hold, d->path);
    unchanged(d, &bs, &lo);
    if (d->out) { put(b, &b->m, m); return !b->fail; }
    if (ss_act_publish(b->p, d) == ACT_TAKE) {
        if (!d->scan) {
            m = NULL;
            if (d->master->type != REC_DIR) bs = lo = NULL;       /* a drawer may have to stay */
            b->count++;
        } else if (store(b, d, FALSE)) {
            m = bs = b->r;
            lo = d->scan;
            b->count++;
        }
        if (b->fail) return FALSE;
    } else if (b->s->starter && !d->master) {
        BOOL is = ss_is_starter(b->p, d);
        const SRec *now = d->own ? d->own : d->scan;
        if (is && !(d->starter && ss_same(d->starter, now))) {
            if (store(b, d, TRUE)) { m = b->r; b->count++; }
            if (b->fail) return FALSE;
        } else if (!now && d->starter && !unticked(b->p, d)) { m = NULL; b->count++; }
        if (is && d->scan) lo = d->scan;          /* known now: only a change is asked about */
    }
    if (m) {
        for (i = 0; i < b->hold.n; i++) put(b, &b->m, b->hold.r[i]);
        hold_free(&b->hold);
        put(b, &b->m, m);
    } else {
        const SRec *dir = d->scan && d->scan->type == REC_DIR ? d->scan : d->master && d->master->type == REC_DIR ? d->master : NULL;
        if (dir && !hold_push(&b->hold, dir)) b->fail = TRUE;
    }
    put(b, &b->b, bs);
    put(b, &b->l, lo);
    return !b->fail;
}

static Build *build_new(Sync *s, const Pick *p)
{
    Build *b = (Build *)mem_alloc(sizeof(Build));
    if (!b) return NULL;
    b->s = s; b->p = p; b->rev = (ULONG)s->cur + 1;
    b->r = (SRec *)mem_alloc(sizeof(SRec));
    b->r2 = (SRec *)mem_alloc(sizeof(SRec));
    b->cr = (CatRec *)mem_alloc(sizeof(CatRec));
    b->op = (Op *)mem_alloc(sizeof(Op));
    b->full = (char *)mem_alloc(AB_PATHLEN);
    b->fail = !b->r || !b->r2 || !b->cr || !b->op || !b->full;
    if (b->fail) rep_msg(s->rep, RL_ERROR, GS(MSG_OUT_OF_MEMORY));
    return b;
}

static void build_free(Build *b)
{
    sc_close(&b->m); sc_close(&b->b); sc_close(&b->l);
    hold_free(&b->hold);
    if (b->r) mem_free(b->r);
    if (b->r2) mem_free(b->r2);
    if (b->cr) mem_free(b->cr);
    if (b->op) mem_free(b->op);
    if (b->full) mem_free(b->full);
    mem_free(b);
}

static BOOL no_fn(void *ud, const Diff *d) { (void)ud; (void)d; return TRUE; }
typedef struct { DiffFn fn; void *ud; } See;
static BOOL see_fn(void *ud, const Diff *d)
{
    See *w = (See *)ud;
    Diff x;
    if (outs.n && d->master && ss_picked((const char *const *)outs.p, outs.n, d->path)) {
        x = *d;
        x.master = NULL; x.dir = DIR_NONE; x.mode = MODE_NEVER;
        d = &x;
    }
    if (d->master) tx_see(d->master);
    return w->fn(w->ud, d);
}

BOOL ss_walk(Sync *s, DiffFn fn, void *ud)
{
    See w;
    w.fn = fn; w.ud = ud;
    return ss_compare(s->scan, s->have_state ? s->local : NULL, s->have_state ? s->base : NULL,
                      s->cur ? s->cat : NULL, s->deploy, see_fn, &w, s->rep);
}

/* The master's new texts of the startup files that come before path (NULL =
 * all that are left).  TRUE: path itself is one, and is written. */
static BOOL texts_upto(Build *b, const char *path)
{
    const char *f;
    BOOL hit = FALSE;
    while (!b->fail && !hit && (f = tx_out(&b->text)) != NULL) {
        SRec *r = b->r;
        PInfo pi;
        int c;
        memset(r, 0, sizeof(*r));
        snprintf(r->path, sizeof(r->path), "%s%s", TX_DIR, f);
        c = path ? ss_pathcmp(r->path, path) : -1;
        if (c > 0) break;
        hit = c == 0;
        ab_join(b->full, AB_PATHLEN, b->s->data, "lines.tmp");
        if (!tx_write(b->full, b->text) || !plat_examine(b->full, &pi) ||
            vw_add(&b->w, 0, r->path, b->full, &pi, b->cr, b->s->rep) != VW_OK) {
            rep_msg(b->s->rep, RL_ERROR, GS(MSG_STOPPED_OR_WRITING_TO_THE));
            b->fail = TRUE;
        }
        plat_delete(b->full);
        r->type = REC_FILE; r->size = b->cr->size; r->crc = b->cr->crc; r->date = pi.date;
        if (r->size) { r->rev = (ULONG)b->s->cur + 1; r->vol = b->cr->vol; r->off = b->cr->off; }
        put(b, &b->m, r);
        b->text++;
    }
    return hit;
}

/* The state's own lists say which master they are about. */
static void state_id(const Sync *s, SHdr *h)
{
    if (s->id[0]) snprintf(h->machine, sizeof(h->machine), "\001%s", s->id);
}

BOOL ss_publish(Sync *s, const Pick *p)
{
    char *t = (char *)mem_alloc(6 * AB_PATHLEN);
    char *dir = t, *cat = t + AB_PATHLEN, *tmp = cat + AB_PATHLEN, *nb = tmp + AB_PATHLEN, *nl = nb + AB_PATHLEN, *nt = nl + AB_PATHLEN;
    char stamp[AB_STAMPLEN];
    Build *b = NULL;
    ULONG rev = (ULONG)s->cur + 1, files, n;
    SHdr h;
    BOOL ok = FALSE, locked = FALSE, good, begun = FALSE;

    if (!t) { rep_msg(s->rep, RL_ERROR, GS(MSG_OUT_OF_MEMORY)); return FALSE; }
    if (s->rev != (ULONG)s->cur) {
        rep_msg(s->rep, RL_ERROR, GS(MSG_THIS_MACHINE_IS_AT_REVISION_THE),
                (unsigned long)s->rev, (long)s->cur);
        goto out;
    }
    if (!ms_lock(s->master, s->machine, s->rep)) goto out;
    locked = TRUE;
    if (s->ground && !(begun = ms_ground_begin(s->master, s->id, s->rep))) goto out;
    if (!s->cur && s->os && !ms_setos(s->master, s->os)) { rep_msg(s->rep, RL_ERROR, GS(MSG_CANNOT_WRITE_TO_THE_MASTER)); goto out; }
    if (!s->ground && ms_current(s->master, s->rep) != s->cur) { rep_msg(s->rep, RL_ERROR, GS(MSG_ANOTHER_MACHINE_HAS_PUBLISHED)); goto out; }
    ab_join(dir, AB_PATHLEN, s->master, "Revs");
    if (!plat_mkdir(dir)) { rep_msg(s->rep, RL_ERROR, GS(MSG_CANNOT_MAKE_2), dir); goto out; }
    ms_clean(s->master, rev);
    ms_catpath(s->master, rev, cat, AB_PATHLEN);
    ab_strlcpy(tmp, cat, AB_PATHLEN); ab_strlcat(tmp, ".tmp", AB_PATHLEN);
    ab_join(nb, AB_PATHLEN, s->data, "base.tmp");
    ab_join(nl, AB_PATHLEN, s->data, "local.tmp");
    ab_join(nt, AB_PATHLEN, s->data, "text.tmp");

    b = build_new(s, p);
    if (!b || b->fail) goto out;
    memset(&h, 0, sizeof(h));
    plat_now(&h.date);
    h.rev = rev;
    ab_strlcpy(h.machine, s->machine, sizeof(h.machine));
    snprintf(stamp, sizeof(stamp), "r%06lu", (unsigned long)rev);
    h.kind = SC_MASTER;
    good = vw_init(&b->w, dir, stamp, 'F', stamp, s->xpk, s->splitmb) && sc_create(&b->m, tmp, &h);
    state_id(s, &h);
    good = good && sc_create(&b->b, nb, &h);
    h.kind = SC_LOCAL;
    good = good && sc_create(&b->l, nl, &h);
    if (!good) rep_msg(s->rep, RL_ERROR, GS(MSG_CANNOT_START_WRITING));
    else good = tx_commit(s, p, nt, &b->count) && ss_walk(s, pub_fn, b) && !b->fail;
    if (good) { texts_upto(b, NULL); good = !b->fail; }
    if (good && !b->count) { rep_msg(s->rep, RL_INFO, GS(MSG_NOTHING_TO_PUBLISH)); good = FALSE; ok = TRUE; }
    if (good) {
        good = vw_finish(&b->w);
        good = sc_finish(&b->m) && good;
        good = sc_finish(&b->b) && good;
        good = sc_finish(&b->l) && good;
        if (!good) rep_msg(s->rep, RL_ERROR, GS(MSG_WRITING_FAILED_DISK_FULL));
    }
    vw_free(&b->w);
    n = b->count;
    if (good) phase(s, GS(MSG_STEP_2_OF_2_CHECKING));
    if (good) good = ms_check(s->master, tmp, rev, s->rep, &files);               /* read it back */
    if (good && !ms_note(s->master, rev, s->machine, s->comment && *s->comment ? s->comment : s->ground ? "Ground install" : "")) {
        rep_msg(s->rep, RL_ERROR, GS(MSG_CANNOT_WRITE_TO_THE_MASTER));
        good = FALSE;
    }
    if (good && !ms_lock_mine(s->master)) {
        rep_msg(s->rep, RL_ERROR, GS(MSG_THE_LOCK_ON_THE_MASTER_WAS));
        locked = FALSE;                                                          /* not ours to remove */
        goto out;
    }
    if (good && !plat_rename(tmp, cat)) { rep_msg(s->rep, RL_ERROR, GS(MSG_CANNOT_FINISH_REVISION), (unsigned long)rev); good = FALSE; }
    if (good) {
        if (begun) ms_ground_end(s->master, TRUE, s->rep);
        begun = FALSE;
        if (s->ground) rep_msg(s->rep, RL_INFO, GS(MSG_THE_GROUND_INSTALL_IS_ON_THE), (unsigned long)n);
        else rep_msg(s->rep, RL_INFO, GS(MSG_PUBLISHED_REVISION_CHANGES), (unsigned long)rev, (unsigned long)n);
        ok = st_install(s->data, nb, nl, nt, s->rep);            /* if not: the next Update finds all equal */
    } else ms_clean(s->master, rev);
out:
    if (b) build_free(b);
    if (nb) { if (plat_exists(nb)) plat_delete(nb); if (plat_exists(nl)) plat_delete(nl); if (plat_exists(nt)) plat_delete(nt); }
    if (begun && locked) ms_ground_end(s->master, FALSE, s->rep);
    if (locked) ms_unlock(s->master);
    mem_free(t);
    return ok;
}

/* ---- Update ----------------------------------------------------------------------- */
static void add_op(Build *b)
{
    if (!pl_add(&b->plan, b->op)) {
        rep_msg(b->s->rep, RL_ERROR, GS(MSG_CANNOT_WRITE_THE_PLAN_DISK_FULL));
        b->fail = TRUE;
    }
}

/* Drawers left out so far that the next file needs. */
static void need_dirs(Build *b)
{
    LONG i;
    for (i = 0; i < b->hold.n && !b->fail; i++) {
        memset(b->op, 0, sizeof(*b->op));
        b->op->hasnew = TRUE;
        b->op->n = *b->hold.r[i];
        add_op(b);
    }
    hold_free(&b->hold);
}

static BOOL keep_name(Build *b, const char *path, char *out)
{
    LONG i;
    char add[12];
    ULONG base = (ULONG)(ab_basename(path) - path), room = AB_PATHLEN;
    if (b->p->oldffs) room = base + 31;
    for (i = 1; i < 100; i++) {
        ULONG al;
        if (i == 1) strcpy(add, "-mine"); else snprintf(add, sizeof(add), "-mine%ld", (long)i);
        al = strlen(add);
        ab_strlcpy(out, path, room - al);
        ab_strlcat(out, add, AB_PATHLEN);
        ab_join(b->full, AB_PATHLEN, b->s->sys, out);
        if (!plat_exists(b->full)) return TRUE;
    }
    return FALSE;
}

/* Unpack the new file of the next step; b->r2 = how it is on this disk. */
static BOOL stage(Build *b, const SRec *m)
{
    PFile *f;
    PInfo pi;
    LONG e;
    char t[100];
    rep_progress(b->s->rep, m->path, b->plan.n, b->bytes);
    b->bytes += m->size;
    pl_stage(&b->plan, b->plan.n, b->full, AB_PATHLEN);
    pl_mkparent(b->full);
    f = pf_open(b->full, PF_WRITE);
    e = f ? mr_extract(&b->mr, m, f, b->s->rep) : VR_WRITE;
    if (f) pf_close(f);
    if (e) { rep_msg(b->s->rep, RL_ERROR, "%s: %s", m->path, vr_errtext(e)); return FALSE; }
    if (!plat_setmeta(b->full, m->prot, m->comment, &m->date, 0, 0) || !plat_examine(b->full, &pi) || pi.size != m->size) {
        plat_errtext(plat_ioerr(), t, sizeof(t));
        rep_msg(b->s->rep, RL_ERROR, "%s: %s", m->path, t);
        return FALSE;
    }
    *b->r2 = *m;                                /* a filesystem may keep less than it was given */
    b->r2->prot = pi.prot & ~(ULONG)FIBF_ARCHIVE_BIT;
    b->r2->date = pi.date;
    ab_strlcpy(b->r2->comment, pi.comment, sizeof(b->r2->comment));
    b->r2->rev = 0; b->r2->vol = 0; b->r2->off = 0;
    return TRUE;
}

static BOOL upd_fn(void *ud, const Diff *d)
{
    Build *b = (Build *)ud;
    LONG act = ss_act_update(b->p, d);
    const SRec *bs, *lo;
    hold_upto(&b->hold, d->path);
    unchanged(d, &bs, &lo);
    if (act == ACT_MINE) {
        bs = d->master;
        lo = NULL;
        if (d->master) {                       /* as if this machine had had the master's */
            *b->r2 = *d->master;
            memset(&b->r2->date, 0, sizeof(b->r2->date));      /* never trust size and date of it */
            b->r2->rev = 0; b->r2->vol = 0; b->r2->off = 0;
            lo = b->r2;
        }
        b->count++;
    } else if (act == ACT_TAKE || act == ACT_BOTH) {
        Op *o = b->op;
        if (d->master) need_dirs(b);
        memset(o, 0, sizeof(*o));
        if (d->scan) { o->hasold = TRUE; o->o = *d->scan; }
        lo = d->scan && d->scan->type == REC_DIR ? d->scan : NULL;    /* a drawer that goes may stay */
        if (d->master) {
            o->hasnew = TRUE;
            o->n = *d->master;
            if (d->scan) ab_strlcpy(o->n.path, d->scan->path, sizeof(o->n.path));   /* it is called so here */
            if (d->scan && act == ACT_TAKE && d->scan->type == d->master->type &&
                (d->scan->type == REC_DIR || same_data(d->scan, d->master))) o->meta = TRUE;
            lo = d->master;
            if (d->master->type == REC_FILE && !o->meta) {
                if (!stage(b, d->master)) { b->fail = TRUE; return FALSE; }
                o->n.date = b->r2->date;
                lo = b->r2;
            } else {
                *b->r2 = *d->master;
                b->r2->rev = 0; b->r2->vol = 0; b->r2->off = 0;
                lo = b->r2;
            }
            if (act == ACT_BOTH && !keep_name(b, d->scan->path, o->keep)) { b->fail = TRUE; return FALSE; }
        }
        if (!b->fail) add_op(b);
        bs = d->master && (d->master->flags & SRF_STARTER) ? NULL : d->master;
        b->count++;
    } else if (b->s->deploy && d->scan && d->master && d->scan->type == REC_DIR && d->master->type == REC_DIR) {
        Op *o = b->op;                         /* S is there already, for our own data: it gets its date */
        memset(o, 0, sizeof(*o));
        o->hasold = o->hasnew = o->meta = TRUE;
        o->o = *d->scan;
        o->n = *d->master;
        add_op(b);
    }
    if (!d->scan && d->master && d->master->type == REC_DIR && act != ACT_TAKE)
        if (!hold_push(&b->hold, d->master)) b->fail = TRUE;
    put(b, &b->b, bs);
    put(b, &b->l, lo);
    return !b->fail;
}

/* The startup files with their new lines. */
static void text_ops(Build *b)
{
    const char *f;
    for (; !b->fail && (f = tx_out(&b->text)) != NULL; b->text++) {
        Op *o = b->op;
        PInfo pi;
        char old[AB_PATHLEN];
        ABDate now;
        memset(o, 0, sizeof(*o));
        ab_strlcpy(o->n.path, f, sizeof(o->n.path));
        o->hasnew = o->lines = TRUE;
        o->n.type = REC_FILE;
        plat_now(&now);
        ab_join(old, sizeof(old), b->s->sys, f);
        if (plat_exists(old)) {
            if (!plat_examine(old, &pi)) { rep_msg(b->s->rep, RL_ERROR, GS(MSG_CANNOT_BE_READ), old); b->fail = TRUE; return; }
            o->hasold = TRUE;
            o->o = o->n;
            o->o.size = pi.size; o->o.date = pi.date; o->o.prot = pi.prot;
            ab_strlcpy(o->o.comment, pi.comment, sizeof(o->o.comment));
            o->n.prot = pi.prot & ~(ULONG)FIBF_ARCHIVE_BIT;
            ab_strlcpy(o->n.comment, pi.comment, sizeof(o->n.comment));
        }
        pl_stage(&b->plan, b->plan.n, b->full, AB_PATHLEN);
        pl_mkparent(b->full);
        if (!tx_write(b->full, b->text) || !plat_setmeta(b->full, o->n.prot, o->n.comment, &now, 0, 0) || !plat_examine(b->full, &pi)) {
            rep_msg(b->s->rep, RL_ERROR, GS(MSG_CANNOT_WRITE_ITS_NEW_VERSION), f);
            b->fail = TRUE;
            return;
        }
        o->n.size = pi.size; o->n.date = pi.date;
        add_op(b);
    }
}

BOOL ss_update(Sync *s, const Pick *p, LONG *failed)
{
    char *t = (char *)mem_alloc(4 * AB_PATHLEN), *dir = t, *x = t + AB_PATHLEN, *y = x + AB_PATHLEN, *z = y + AB_PATHLEN;
    Build *b = NULL;
    SHdr h;
    BOOL ok = FALSE, good, started = FALSE;
    ULONG n;

    *failed = 0;
    if (!t) { rep_msg(s->rep, RL_ERROR, GS(MSG_OUT_OF_MEMORY)); return FALSE; }
    if (!s->cur) { rep_msg(s->rep, RL_ERROR, GS(MSG_THE_MASTER_IS_EMPTY_PUBLISH)); goto out; }
    if (!un_next(s->data, dir, AB_PATHLEN)) { rep_msg(s->rep, RL_ERROR, GS(MSG_CANNOT_MAKE_A_DIRECTORY_IN), s->data); goto out; }
    b = build_new(s, p);
    if (!b || b->fail) goto out;
    memset(&h, 0, sizeof(h));
    plat_now(&h.date);
    h.rev = (ULONG)s->cur;
    ab_strlcpy(h.machine, s->machine, sizeof(h.machine));
    state_id(s, &h);
    h.kind = SC_MASTER;
    ab_join(x, AB_PATHLEN, dir, "base.new");
    ab_join(y, AB_PATHLEN, dir, "local.new");
    good = mr_init(&b->mr, s->master) && pl_create(&b->plan, dir) && sc_create(&b->b, x, &h);
    h.kind = SC_LOCAL;
    good = good && sc_create(&b->l, y, &h);
    if (!good) rep_msg(s->rep, RL_ERROR, GS(MSG_CANNOT_START_WRITING_TO), dir);
    else {
        ab_join(z, AB_PATHLEN, dir, "text.new");
        good = tx_commit(s, p, z, &b->count) && ss_walk(s, upd_fn, b) && !b->fail;
    }
    if (good) { text_ops(b); good = !b->fail; }
    if (good) {
        good = pl_finish(&b->plan);
        good = sc_finish(&b->b) && good;
        good = sc_finish(&b->l) && good;
        if (good && s->have_state) {
            ab_join(x, AB_PATHLEN, dir, "base.old");
            ab_join(y, AB_PATHLEN, dir, "local.old");
            good = ss_copyfile(s->base, x) && ss_copyfile(s->local, y);
            st_textof(s->base, x, AB_PATHLEN);
            ab_join(y, AB_PATHLEN, dir, "text.old");
            if (good && plat_exists(x)) good = ss_copyfile(x, y);
        }
        if (!good) rep_msg(s->rep, RL_ERROR, GS(MSG_WRITING_FAILED_DISK_FULL));
    }
    pl_close(&b->plan);
    mr_free(&b->mr);
    n = b->count;
    if (good && !n) {                             /* only the state moves on */
        ab_join(x, AB_PATHLEN, dir, "base.new");
        ab_join(y, AB_PATHLEN, dir, "local.new");
        ok = st_install(s->data, x, y, z, s->rep);
        if (ok) rep_msg(s->rep, RL_INFO, GS(MSG_NOTHING_TO_CHANGE_THIS_MACHINE), (long)s->cur);
        goto out;
    }
    if (good) {
        ab_join(x, AB_PATHLEN, dir, "Plan.tmp");
        ab_join(y, AB_PATHLEN, dir, "Plan");
        good = plat_rename(x, y);                 /* from here on SYS: may change */
    }
    if (!good) { rep_msg(s->rep, RL_ERROR, GS(MSG_NOTHING_WAS_CHANGED_ON_THIS)); goto out; }
    started = TRUE;
    phase(s, GS(MSG_STEP_2_OF_2_INSTALLING));
    ok = un_run(s->sys, s->data, dir, s->rep, failed);
    if (ok) rep_msg(s->rep, RL_INFO, GS(MSG_THIS_MACHINE_IS_AT_REVISION),
                    (long)s->cur, (unsigned long)(n - (ULONG)*failed), (long)*failed);
out:
    if (b) build_free(b);
    if (!started && dir[0] && ab_strnicmp(ab_basename(dir), "0", 1) == 0) ss_rmtree(dir);
    mem_free(t);
    return ok;
}

BOOL ss_catchup(Sync *s, Pick *p, const char *sys, const char *data, Machine *m, Report *rep, void (*phase)(const char *), LONG *failed)
{
    ScanStats st;
    ss_open(s, p, sys, data, m, FALSE, rep);
    s->phase = phase;
    p->only[p->nonly++] = "#?";                   /* also what is asked about */
    p->conflict = CF_MASTER;
    *failed = 0;
    return ss_prepare(s, FALSE, &st) && ss_walk(s, no_fn, NULL) && tx_plan(s, TRUE) && ss_update(s, p, failed);
}

/* ---- blocking lines ------------------------------------------------------------------ */
static BOOL empty_cat(const char *path, UBYTE kind)
{
    SCat *c = (SCat *)mem_alloc(sizeof(SCat));
    SHdr h;
    BOOL ok;
    memset(&h, 0, sizeof(h));
    h.kind = kind;
    ok = c && sc_create(c, path, &h);
    if (ok) ok = sc_finish(c);
    if (c) mem_free(c);
    return ok;
}

/* A change of this machine that is no update: done as one, so a crash cannot
 * leave half of it and Undo takes it back.  The state stays the same, but for
 * the startup files' texts when `texts` is a new file for them. */
static BOOL extra_begin(Build *b, char *dir)
{
    if (un_next(b->s->data, dir, AB_PATHLEN) && pl_create(&b->plan, dir)) return TRUE;
    rep_msg(b->s->rep, RL_ERROR, GS(MSG_CANNOT_START_WRITING_IN), b->s->data);
    return FALSE;
}

static BOOL extra_run(Build *b, const char *dir, const char *texts, BOOL ok, LONG *failed)
{
    static const char *const ext[] = { "base", "local", "text" };
    Sync *s = b->s;
    char *t = (char *)mem_alloc(5 * AB_PATHLEN), *x = t, *y = t + AB_PATHLEN, *st = y + AB_PATHLEN;
    LONG i, k, have = t ? st_find(s->data, st, st + AB_PATHLEN, AB_PATHLEN, s->rep) : -1;
    BOOL started = FALSE;
    *failed = 0;
    ok = ok && have >= 0;
    if (ok && have) st_textof(st, st + 2 * AB_PATHLEN, AB_PATHLEN);
    for (i = 0; i < 3 && ok; i++) for (k = 0; k < 2 && ok; k++) {
        char n[16];
        const char *from = st + i * AB_PATHLEN;
        snprintf(n, sizeof(n), "%s.%s", ext[i], k ? "old" : "new");
        ab_join(x, AB_PATHLEN, dir, n);
        if (have && i == 2 && !k && texts) from = texts;
        if (have) { if (plat_exists(from)) ok = ss_copyfile(from, x); }
        else if (!k && i < 2) ok = empty_cat(x, i ? SC_LOCAL : SC_MASTER);
    }
    if (ok) ok = pl_finish(&b->plan);
    pl_close(&b->plan);
    if (ok) {
        ab_join(x, AB_PATHLEN, dir, "Plan.tmp");
        ab_join(y, AB_PATHLEN, dir, "Plan");
        ok = started = plat_rename(x, y);
    }
    if (ok) ok = un_run(s->sys, s->data, dir, s->rep, failed);
    if (!started && dir[0] && ab_strnicmp(ab_basename(dir), "0", 1) == 0) ss_rmtree(dir);
    if (t) mem_free(t);
    return ok;
}

BOOL ss_block(Sync *s)
{
    char dir[AB_PATHLEN];
    Build *b;
    LONG failed = 0;
    BOOL ok;
    if (!tx_blocks()) return TRUE;
    b = build_new(s, NULL);
    dir[0] = 0;
    ok = b && !b->fail && extra_begin(b, dir);
    if (ok) { text_ops(b); ok = !b->fail; }
    if (b) { ok = extra_run(b, dir, NULL, ok, &failed) && !failed; build_free(b); }
    if (ok) rep_msg(s->rep, RL_INFO, GS(MSG_THE_LINES_ARE_BLOCKED_WITH));
    else rep_msg(s->rep, RL_ERROR, GS(MSG_THE_LINES_COULD_NOT_BE_BLOCKED));
    return ok;
}

/* ---- taking files out of the master --------------------------------------------------- */
BOOL ss_takeout(Sync *s, OutFn fn, void *ud, BOOL look, ULONG *n)
{
    char *t = (char *)mem_alloc(2 * AB_PATHLEN), *cat = t, *tmp = t + AB_PATHLEN;
    SCat *c = (SCat *)mem_alloc(2 * sizeof(SCat));
    SRec *r = (SRec *)mem_alloc(sizeof(SRec));
    SHdr h;
    LONG rc = -1, cur = -1;
    BOOL ok = FALSE, locked = FALSE;
    ULONG files;
    *n = 0;
    if (!t || !c || !r) { rep_msg(s->rep, RL_ERROR, GS(MSG_OUT_OF_MEMORY)); goto out; }
    if (!look) {
        if (!ms_lock(s->master, s->machine, s->rep)) goto out;
        locked = TRUE;
    }
    cur = ms_current(s->master, s->rep);
    if (cur < 0) goto out;
    if (!cur) { rep_msg(s->rep, RL_ERROR, GS(MSG_THE_MASTER_IS_EMPTY)); goto out; }
    if (s->cur && cur != s->cur) { rep_msg(s->rep, RL_ERROR, GS(MSG_ANOTHER_MACHINE_HAS_PUBLISHED_2)); goto out; }
    s->cur = cur;
    ms_catpath(s->master, (ULONG)cur, cat, AB_PATHLEN);
    if (!sc_open(&c[0], cat, &h)) { rep_msg(s->rep, RL_ERROR, GS(MSG_THE_FILE_LIST_IS_MISSING_OR), cat); goto out; }
    if (!look) {
        ms_clean(s->master, (ULONG)cur + 1);
        ms_catpath(s->master, (ULONG)cur + 1, tmp, AB_PATHLEN);
        ab_strlcat(tmp, ".tmp", AB_PATHLEN);
        h.rev = (ULONG)cur + 1;
        plat_now(&h.date);
        ab_strlcpy(h.machine, s->machine, sizeof(h.machine));
        if (!sc_create(&c[1], tmp, &h)) { rep_msg(s->rep, RL_ERROR, GS(MSG_CANNOT_WRITE_TO_THE_MASTER)); goto out; }
    }
    ok = TRUE;
    while (ok && (rc = sc_next(&c[0], r)) == 1) {
        if (ab_strnicmp(r->path, SS_OLDDATA, sizeof(SS_OLDDATA) - 1)) {
            BOOL is = fn(ud, r);
            if (is != ((r->flags & SRF_OUT) != 0)) { (*n)++; r->flags ^= SRF_OUT; }
        }
        if (!look) ok = sc_put(&c[1], r);
    }
    if (rc < 0) { rep_msg(s->rep, RL_ERROR, GS(MSG_THE_FILE_LIST_IS_DAMAGED), cat); ok = FALSE; }
    if (look || !ok) goto out;
    if (!*n) { rep_msg(s->rep, RL_INFO, GS(MSG_NOTHING_CHANGED_ON_THE_MASTER)); ms_clean(s->master, (ULONG)cur + 1); sc_close(&c[1]); if (plat_exists(tmp)) plat_delete(tmp); goto out; }
    ok = sc_finish(&c[1]) && ms_check(s->master, tmp, (ULONG)cur + 1, s->rep, &files) &&
         ms_note(s->master, (ULONG)cur + 1, s->machine, s->comment && *s->comment ? s->comment : "Files taken out or put back");
    if (ok && !ms_lock_mine(s->master)) { rep_msg(s->rep, RL_ERROR, GS(MSG_THE_LOCK_ON_THE_MASTER_WAS_2)); locked = FALSE; ok = FALSE; goto out; }
    ms_catpath(s->master, (ULONG)cur + 1, cat, AB_PATHLEN);
    ok = ok && plat_rename(tmp, cat);
    if (ok) rep_msg(s->rep, RL_INFO, GS(MSG_THE_MASTER_IS_AT_REVISION_TAKEN), (unsigned long)cur + 1, (unsigned long)*n);
    else { rep_msg(s->rep, RL_ERROR, GS(MSG_CANNOT_WRITE_TO_THE_MASTER_2)); }
out:
    if (c) { sc_close(&c[0]); sc_close(&c[1]); mem_free(c); }
    if (!ok && locked && cur > 0) ms_clean(s->master, (ULONG)cur + 1);
    if (locked) ms_unlock(s->master);
    if (r) mem_free(r);
    if (t) mem_free(t);
    return ok;
}

/* Rolls the master back: a new revision with the list of the old one, whose
 * data is all still there.  Nothing is lost: it can be rolled back too. */
BOOL ss_revert(Sync *s)
{
    char *t = (char *)mem_alloc(2 * AB_PATHLEN), *tmp = t, *cat = t + AB_PATHLEN, note[60];
    SCat *c = (SCat *)mem_alloc(2 * sizeof(SCat));
    SRec *r = (SRec *)mem_alloc(sizeof(SRec));
    SHdr h;
    LONG rc = -1, cur = -1;
    ULONG files;
    BOOL ok = FALSE, locked = FALSE;
    if (!t || !c || !r) { rep_msg(s->rep, RL_ERROR, GS(MSG_OUT_OF_MEMORY)); goto out; }
    if (!ms_lock(s->master, s->machine, s->rep)) goto out;
    locked = TRUE;
    cur = ms_current(s->master, s->rep);
    if (cur < 0) goto out;
    if (cur != s->latest) { rep_msg(s->rep, RL_ERROR, GS(MSG_ANOTHER_MACHINE_HAS_PUBLISHED_2)); cur = -1; goto out; }
    if (!sc_open(&c[0], s->cat, &h)) { rep_msg(s->rep, RL_ERROR, GS(MSG_THE_FILE_LIST_IS_MISSING_OR), s->cat); goto out; }
    ms_clean(s->master, (ULONG)cur + 1);
    ms_catpath(s->master, (ULONG)cur + 1, cat, AB_PATHLEN);
    ab_strlcpy(tmp, cat, AB_PATHLEN);
    ab_strlcat(tmp, ".tmp", AB_PATHLEN);
    h.rev = (ULONG)cur + 1;
    plat_now(&h.date);
    ab_strlcpy(h.machine, s->machine, sizeof(h.machine));
    ok = sc_create(&c[1], tmp, &h);
    while (ok && (rc = sc_next(&c[0], r)) == 1) ok = sc_put(&c[1], r);
    snprintf(note, sizeof(note), "Rolled back to revision %ld", (long)s->target);
    ok = ok && !rc && sc_finish(&c[1]) && ms_check(s->master, tmp, (ULONG)cur + 1, s->rep, &files) && ms_note(s->master, (ULONG)cur + 1, s->machine, note);
    if (ok && !ms_lock_mine(s->master)) { rep_msg(s->rep, RL_ERROR, GS(MSG_THE_LOCK_ON_THE_MASTER_WAS_2)); locked = ok = FALSE; goto out; }
    ok = ok && plat_rename(tmp, cat);
    if (!ok) { rep_msg(s->rep, RL_ERROR, GS(MSG_CANNOT_ROLL_THE_MASTER_BACK)); goto out; }
    s->cur = s->latest = cur + 1;                            /* what follows here leads to that one */
    ab_strlcpy(s->cat, cat, AB_PATHLEN);
    rep_msg(s->rep, RL_INFO, GS(MSG_THE_MASTER_IS_AT_REVISION_NOW), (long)s->cur, (long)s->target);
out:
    if (c) { sc_close(&c[0]); sc_close(&c[1]); mem_free(c); }
    if (!ok && locked && cur > 0) ms_clean(s->master, (ULONG)cur + 1);
    if (locked) ms_unlock(s->master);
    if (r) mem_free(r);
    if (t) mem_free(t);
    return ok;
}

/* ---- kits ----------------------------------------------------------------------------- */
/* On the master a kit is a small master of its own: Kits/<name>/Revs, where
 * every version holds all its files.  On a machine that has it, its list is
 * in S/SetupSync/Kits: what is in the list is not synced (rules.c).
 *
 * A drawer in the list is in the kit with all that ever comes into it.  One
 * marked SRF_OUT is only there because something in it is. */
#define KIT_ROOM (KIT_LEN + 8)

BOOL ss_kit_name(const char *n)
{
    ULONG l = strlen(n);
    if (!l || l >= KIT_LEN || pat_is_wild(n) || n[0] == '.' || !ab_stricmp(n, SS_IGNORED)) return FALSE;
    for (; *n; n++) if (*n == '/' || *n == ':' || *n == '|' || *n == '"' || (UBYTE)*n < 32) return FALSE;
    return TRUE;
}

static void kit_dir(const char *master, const char *name, char *buf, ULONG size)
{
    ab_join(buf, size, master, SS_KITDIR);
    if (name) ab_join(buf, size, buf, name);
}

static void kit_file(const char *name, char *buf)           /* below SYS: */
{
    snprintf(buf, sizeof(SS_DATADIR) + sizeof(SS_KITDIR) + KIT_ROOM, "%s/%s/%s.cat", SS_DATADIR, SS_KITDIR, name);
}
#define KITFILE (sizeof(SS_DATADIR) + sizeof(SS_KITDIR) + KIT_ROOM)

typedef struct { KitFn fn; void *ud; const char *dir; } KitList;
static BOOL kits_fn(void *ud, const PInfo *pi)
{
    KitList *k = (KitList *)ud;
    char p[AB_PATHLEN];
    if (pi->type != REC_DIR || !ss_kit_name(pi->name)) return TRUE;
    ab_join(p, sizeof(p), k->dir, pi->name);
    return ms_current(p, NULL) > 0 ? k->fn(k->ud, pi->name) : TRUE;
}

BOOL ss_kit_list(const char *master, KitFn fn, void *ud)
{
    char dir[AB_PATHLEN];
    KitList k;
    kit_dir(master, NULL, dir, sizeof(dir));
    if (!plat_exists(dir)) return TRUE;
    k.fn = fn; k.ud = ud; k.dir = dir;
    return !plat_scandir(dir, kits_fn, &k);
}

/* The version of it: here (its list), and on the master.  0 = none. */
ULONG ss_kit_here(const char *sys, const char *name)
{
    char f[KITFILE], p[AB_PATHLEN];
    ULONG rev = 0;
    kit_file(name, f);
    ab_join(p, sizeof(p), sys, f);
    return plat_exists(p) && ss_revof(p, &rev, NULL) ? rev : 0;
}
LONG ss_kit_there(const char *master, const char *name)
{
    char p[AB_PATHLEN];
    kit_dir(master, name, p, sizeof(p));
    return plat_exists(p) ? ms_current(p, NULL) : 0;
}

/* Off the master.  A machine that has it keeps its files, and its list.  It
 * is renamed first, so that no half of it is ever offered. */
#define KIT_GONE ".deleted"
BOOL ss_kit_delete(const char *master, const char *machine, const char *name, Report *rep)
{
    char p[AB_PATHLEN], gone[AB_PATHLEN];
    BOOL ok;
    kit_dir(master, name, p, sizeof(p));
    kit_dir(master, KIT_GONE, gone, sizeof(gone));
    if (!ss_kit_name(name) || !plat_exists(p)) { rep_msg(rep, RL_ERROR, GS(MSG_THERE_IS_NO_INSTALL_PACK_ON_THE_2), name); return FALSE; }
    if (!ms_lock(master, machine, rep)) return FALSE;
    if (plat_exists(gone)) ss_rmtree(gone);                 /* the rest of one that was interrupted */
    ok = !plat_exists(gone) && plat_rename(p, gone);
    if (!ok) rep_msg(rep, RL_ERROR, GS(MSG_CANNOT_DELETE_THE_INSTALL_PACK), name);
    else {
        rep_msg(rep, RL_INFO, GS(MSG_THE_INSTALL_PACK_IS_DELETED), name);
        ss_rmtree(gone);
        if (plat_exists(gone)) rep_msg(rep, RL_WARN, GS(MSG_SOME_OF_ITS_FILES_ARE_LEFT_IN), gone);
    }
    ms_unlock(master);
    return ok;
}

LONG ss_kit_found(const Diff *d)
{
    const SRec *now = d->own ? d->own : d->scan;
    if (!now || (now->flags & SRF_UNREADABLE) || d->mode == MODE_NEVER || d->out) return 0;
    if (ss_in_kit(d->path) >= 0 || (tx_is(d->path) && tx_onmaster(d->path))) return 0;
    if (d->own) return ss_same(now, d->starter ? d->starter : d->master) ? 0 : 1;
    if (d->dir == DIR_CONFLICT || d->dir == DIR_DIFFERS) return 2;
    return d->dir == DIR_OUT;
}

typedef struct {
    Build *b;
    LONG   kit;                  /* its number when it is made again, or -1 */
    BOOL   gather;
    char **left;                 /* found, but not wanted in it          */
    LONG   nleft, maxleft;
    LONG   text;
    BOOL   ignore;               /* only a list on this machine           */
    ULONG  added;
} Make;

static BOOL wanted(const Pick *p, const Diff *d, LONG found)
{
    if (p->choose) return p->choose(p->ud, d->path) >= 0;
    if (ss_picked(p->skip, p->nskip, d->path)) return FALSE;
    return p->nonly || found == 2 ? ss_picked(p->only, p->nonly, d->path) : TRUE;
}

static BOOL leave(Make *m, const char *path)
{
    if (m->nleft == m->maxleft) {
        char **n = (char **)mem_alloc((ULONG)(m->maxleft + 128) * sizeof(char *));
        if (!n) return FALSE;
        if (m->left) { memcpy(n, m->left, (ULONG)m->nleft * sizeof(char *)); mem_free(m->left); }
        m->left = n; m->maxleft += 128;
    }
    return (m->left[m->nleft] = ab_strdup(path)) != NULL && ++m->nleft;
}

static BOOL something_left(const Make *m, const char *dir)
{
    ULONG l = strlen(dir);
    LONG i;
    for (i = 0; i < m->nleft; i++) if (!ab_strnicmp(m->left[i], dir, l) && m->left[i][l] == '/') return TRUE;
    return FALSE;
}

/* The startup lines that come before path (NULL = all). */
/* In a drawer that goes in as a whole?  Not the startup files, they go line by line, nor what is in another pack. */
static LONG in_whole(const Make *m, const char *path)
{
    LONG i, k;
    if (!m->b->p->nwhole || !ss_picked(m->b->p->whole, m->b->p->nwhole, path)) return 0;
    if (tx_is(path)) return -1;
    k = ss_in_kit(path);
    i = m->kit >= 0 && ss_in_this_kit(path, m->kit) >= 0;
    return k < 0 || i ? 1 : -1;
}

static void kit_texts(Make *m, const char *path)
{
    Build *b = m->b;
    const char *f;
    while (!b->fail && (f = tx_kit_next(&m->text)) != NULL) {
        SRec *r = b->r;
        PInfo pi;
        memset(r, 0, sizeof(*r));
        snprintf(r->path, sizeof(r->path), "%s%s", TX_DIR, f);
        if (path && ss_pathcmp(r->path, path) > 0) return;
        ab_join(b->full, AB_PATHLEN, b->s->data, "lines.tmp");
        if (!tx_kit_write(b->full, m->text) || !plat_examine(b->full, &pi) ||
            vw_add(&b->w, 0, r->path, b->full, &pi, b->cr, b->s->rep) != VW_OK) {
            rep_msg(b->s->rep, RL_ERROR, GS(MSG_STOPPED_OR_WRITING_TO_THE));
            b->fail = TRUE;
        }
        plat_delete(b->full);
        r->type = REC_FILE; r->size = b->cr->size; r->crc = b->cr->crc; r->date = pi.date;
        r->rev = b->rev; r->vol = b->cr->vol; r->off = b->cr->off;
        hold_free(&b->hold);                           /* nothing before it needs them */
        put(b, &b->m, r);
        b->count++;
        m->text++;
    }
}

static BOOL make_fn(void *ud, const Diff *d)
{
    Make *m = (Make *)ud;
    Build *b = m->b;
    const SRec *now = d->own ? d->own : d->scan;
    LONG found, i, all;
    BOOL in;
    if (m->ignore && (!now || (now->flags & SRF_UNREADABLE))) {     /* gone here: still ignored */
        const SRec *o = now ? now : d->master ? d->master : d->starter;
        if (m->gather || !o || m->kit < 0 || ss_in_this_kit(d->path, m->kit) < 0) return TRUE;
        hold_upto(&b->hold, d->path);
        *b->r = *o;
        b->r->flags = 0; b->r->rev = 0; b->r->vol = 0; b->r->off = 0;
        put(b, &b->m, b->r);
        return !b->fail;
    }
    if (!now || (now->flags & SRF_UNREADABLE)) return TRUE;
    found = ss_kit_found(d);
    in = found ? wanted(b->p, d, found) : m->kit >= 0 && ss_in_this_kit(d->path, m->kit) >= 0;
    all = in_whole(m, d->path);
    if (all > 0) in = TRUE;
    if (m->gather) return in || (!found && !all) || leave(m, d->path);
    if (!m->ignore) kit_texts(m, d->path);
    hold_upto(&b->hold, d->path);
    if (in) {
        Diff x = *d;
        x.master = x.starter = NULL;                  /* every version has all its data */
        if (m->ignore) { *b->r = *now; b->r->flags = 0; b->r->rev = 0; b->r->vol = 0; b->r->off = 0; if (found || (all && (m->kit < 0 || ss_in_this_kit(d->path, m->kit) < 0))) m->added++; }
        else if (!store(b, &x, FALSE)) return !b->fail;
        if (now->type == REC_DIR && something_left(m, d->path)) b->r->flags = SRF_OUT;
        for (i = 0; i < b->hold.n; i++) { *b->r2 = *b->hold.r[i]; b->r2->flags = SRF_OUT; put(b, &b->m, b->r2); }
        hold_free(&b->hold);
        put(b, &b->m, b->r);
        b->count++;
    } else if (now->type == REC_DIR && !hold_push(&b->hold, now)) b->fail = TRUE;
    return !b->fail;
}

/* The lines the kit had so far. */
static BOOL had_lines(Sync *s, const char *dir, ULONG rev, const char *tmp)
{
    char cat[AB_PATHLEN];
    SCat *c = (SCat *)mem_alloc(sizeof(SCat));
    SRec *r = (SRec *)mem_alloc(sizeof(SRec));
    MReader mr;
    SHdr h;
    LONG rc = -1;
    BOOL have = mr_init(&mr, dir);
    ms_catpath(dir, rev, cat, sizeof(cat));
    if (c && r && have && sc_open(c, cat, &h)) {
        while ((rc = sc_next(c, r)) == 1) {
            PFile *o;
            if (ab_strnicmp(r->path, TX_DIR, sizeof(TX_DIR) - 1)) continue;
            o = pf_open(tmp, PF_WRITE);
            rc = o && !mr_extract(&mr, r, o, s->rep) ? 1 : -1;
            if (o) pf_close(o);
            if (rc < 0 || !tx_kit_had(r->path + sizeof(TX_DIR) - 1, tmp)) { rc = -1; break; }
        }
        sc_close(c);
    }
    mr_free(&mr);
    if (plat_exists(tmp)) plat_delete(tmp);
    if (c) mem_free(c);
    if (r) mem_free(r);
    if (rc < 0) rep_msg(s->rep, RL_ERROR, GS(MSG_THE_INSTALL_PACK_IN_CANNOT_BE), dir);
    return rc >= 0;
}

/* Its list is one more file that comes: Undo takes the kit away again. */
static BOOL list_op(Build *b, const char *name, const char *cat)
{
    Op *o = b->op;
    PInfo pi;
    char dir[AB_PATHLEN];
    ab_join(dir, sizeof(dir), b->s->data, SS_KITDIR);
    if (!plat_mkdir(dir)) { b->fail = TRUE; return FALSE; }
    memset(o, 0, sizeof(*o));
    kit_file(name, o->n.path);
    o->hasnew = TRUE;
    o->n.type = REC_FILE;
    ab_join(b->full, AB_PATHLEN, b->s->sys, o->n.path);
    if (plat_examine(b->full, &pi)) {
        o->hasold = TRUE;
        o->o = o->n;
        o->o.size = pi.size; o->o.date = pi.date; o->o.prot = pi.prot;
        ab_strlcpy(o->o.comment, pi.comment, sizeof(o->o.comment));
    }
    pl_stage(&b->plan, b->plan.n, b->full, AB_PATHLEN);
    pl_mkparent(b->full);
    if (!ss_copyfile(cat, b->full) || !plat_examine(b->full, &pi)) {
        rep_msg(b->s->rep, RL_ERROR, GS(MSG_CANNOT_WRITE_IN), b->s->data);
        b->fail = TRUE;
        return FALSE;
    }
    o->n.size = pi.size; o->n.date = pi.date; o->n.prot = pi.prot;
    add_op(b);
    return !b->fail;
}

static BOOL own_place(const Sync *s)
{
    char d[AB_PATHLEN];
    ss_datadir(s->sys, d, sizeof(d));
    if (!ab_stricmp(d, s->data)) return TRUE;
    rep_msg(s->rep, RL_ERROR, GS(MSG_INSTALL_PACKS_NEED_THE_USUAL));
    return FALSE;
}

static BOOL diff_ok(Sync *s)
{
    if (!own_place(s)) return FALSE;
    if (!s->id[0]) { rep_msg(s->rep, RL_ERROR, GS(MSG_THIS_NEEDS_A_GROUND_INSTALL_ON)); return FALSE; }
    if (!s->have_state) { rep_msg(s->rep, RL_ERROR, GS(MSG_THIS_MACHINE_WAS_NEVER_COMPARED)); return FALSE; }
    return TRUE;
}

/* The ignore pack: a list on this machine only, which grows with every call. */
BOOL ss_ignore(Sync *s, const Pick *p, LineSel sel)
{
    char *t = (char *)mem_alloc(3 * AB_PATHLEN), *tmp = t, *x = tmp + AB_PATHLEN, *un = x + AB_PATHLEN;
    Build *b = NULL;
    Make m;
    SHdr h;
    LONG i, failed = 0;
    ULONG n = 0;
    BOOL ok = FALSE, good;

    memset(&m, 0, sizeof(m));
    m.kit = -1;
    m.ignore = TRUE;
    if (!t) { rep_msg(s->rep, RL_ERROR, GS(MSG_OUT_OF_MEMORY)); return FALSE; }
    if (!diff_ok(s)) goto out;
    for (i = 0; i < ss_kits(); i++) if (!ab_stricmp(ss_kitname(i), SS_IGNORED)) m.kit = i;
    if (m.kit < 0 && ss_kits() >= MAXKITS) { rep_msg(s->rep, RL_ERROR, GS(MSG_TOO_MANY_PACKS_ON_THIS_MACHINE)); goto out; }
    b = build_new(s, p);
    if (!b || b->fail) goto out;
    m.b = b;
    if (!tx_keep(p, sel, p->ud)) { rep_msg(s->rep, RL_ERROR, GS(MSG_OUT_OF_MEMORY)); goto out; }
    memset(&h, 0, sizeof(h));
    plat_now(&h.date);
    h.rev = ss_kit_here(s->sys, SS_IGNORED) + 1;
    h.kind = SC_MASTER;
    ab_strlcpy(h.machine, s->machine, sizeof(h.machine));
    ab_join(tmp, AB_PATHLEN, s->data, "ignore.tmp");
    m.gather = TRUE;
    good = ss_walk(s, make_fn, &m);
    m.gather = FALSE;
    if (good && !(good = sc_create(&b->m, tmp, &h))) rep_msg(s->rep, RL_ERROR, GS(MSG_CANNOT_WRITE), tmp);
    if (good) good = ss_walk(s, make_fn, &m) && !b->fail;
    if (good && !(good = sc_finish(&b->m))) rep_msg(s->rep, RL_ERROR, GS(MSG_WRITING_FAILED_DISK_FULL));
    sc_close(&b->m);
    for (i = 0; tx_kit_next(&i); i++) n++;
    if (good && !m.added && !n) { rep_msg(s->rep, RL_INFO, GS(MSG_NOTHING_NEW_TO_IGNORE)); ok = TRUE; good = FALSE; }
    if (good) {
        ab_join(x, AB_PATHLEN, s->data, "text.tmp");
        un[0] = 0;
        n = 0;
        good = tx_commit(s, p, x, &n) && extra_begin(b, un) && list_op(b, SS_IGNORED, tmp);
        b->text = 0;
        if (good) { if (tx_blocks()) text_ops(b); good = !b->fail; }
        ok = extra_run(b, un, x, good, &failed) && !failed;
        if (plat_exists(x)) plat_delete(x);
        if (ok) rep_msg(s->rep, RL_INFO, GS(MSG_THIS_MACHINE_IGNORES_MORE_FILES), (unsigned long)m.added);
        else rep_msg(s->rep, RL_ERROR, GS(MSG_NOT_ALL_COULD_BE_SET_UP_CREATE));
    }
    if (plat_exists(tmp)) plat_delete(tmp);
out:
    while (m.nleft) mem_free(m.left[--m.nleft]);
    if (m.left) mem_free(m.left);
    if (b) build_free(b);
    mem_free(t);
    return ok;
}

BOOL ss_kit_make(Sync *s, const Pick *p, LineSel sel, const char *name)
{
    char *t = (char *)mem_alloc(5 * AB_PATHLEN), *dir = t, *cat = t + AB_PATHLEN, *tmp = cat + AB_PATHLEN, *x = tmp + AB_PATHLEN, *un = x + AB_PATHLEN;
    char stamp[AB_STAMPLEN];
    Build *b = NULL;
    Make m;
    SHdr h;
    LONG there, i, failed = 0;
    ULONG here, files, n = 0;
    BOOL ok = FALSE, locked = FALSE, good;

    memset(&m, 0, sizeof(m));
    m.kit = -1;
    if (!t) { rep_msg(s->rep, RL_ERROR, GS(MSG_OUT_OF_MEMORY)); return FALSE; }
    if (!diff_ok(s)) goto out;
    if (!ss_kit_name(name)) { rep_msg(s->rep, RL_ERROR, GS(MSG_AN_INSTALL_PACK_S_NAME_HAS_1_TO), (long)KIT_LEN - 1); goto out; }
    for (i = 0; i < ss_kits(); i++) if (!ab_stricmp(ss_kitname(i), name)) { m.kit = i; name = ss_kitname(i); }
    if (m.kit < 0 && ss_kits() >= MAXKITS) { rep_msg(s->rep, RL_ERROR, GS(MSG_TOO_MANY_INSTALL_PACKS_ON_THIS)); goto out; }
    if (!ms_lock(s->master, s->machine, s->rep)) goto out;
    locked = TRUE;
    here = m.kit < 0 ? 0 : ss_kit_here(s->sys, name);
    kit_dir(s->master, NULL, dir, AB_PATHLEN);
    if (!plat_mkdir(dir)) { rep_msg(s->rep, RL_ERROR, GS(MSG_CANNOT_MAKE_2), dir); goto out; }
    kit_dir(s->master, name, dir, AB_PATHLEN);
    ab_join(x, AB_PATHLEN, dir, "Revs");
    if (!plat_mkdir(dir) || !plat_mkdir(x)) { rep_msg(s->rep, RL_ERROR, GS(MSG_CANNOT_MAKE_2), x); goto out; }
    there = ms_current(dir, s->rep);
    if (there < 0) goto out;
    if (there && m.kit < 0) { rep_msg(s->rep, RL_ERROR, GS(MSG_THE_MASTER_HAS_AN_INSTALL_PACK_2), name); goto out; }
    if (there && here != (ULONG)there) { rep_msg(s->rep, RL_ERROR, GS(MSG_THE_MASTER_HAS_VERSION_OF_THE), (long)there, name, (unsigned long)here); goto out; }

    b = build_new(s, p);
    if (!b || b->fail) goto out;
    m.b = b;
    b->rev = (ULONG)there + 1;
    ms_clean(dir, b->rev);
    ms_catpath(dir, b->rev, cat, AB_PATHLEN);
    ab_strlcpy(tmp, cat, AB_PATHLEN); ab_strlcat(tmp, ".tmp", AB_PATHLEN);
    ab_join(un, AB_PATHLEN, s->data, "lines.tmp");
    if (there && !had_lines(s, dir, (ULONG)there, un)) goto out;
    if (!tx_keep(p, sel, p->ud)) { rep_msg(s->rep, RL_ERROR, GS(MSG_OUT_OF_MEMORY)); goto out; }
    memset(&h, 0, sizeof(h));
    plat_now(&h.date);
    h.rev = b->rev;
    h.kind = SC_MASTER;
    ab_strlcpy(h.machine, s->machine, sizeof(h.machine));
    snprintf(stamp, sizeof(stamp), "r%06lu", (unsigned long)b->rev);
    m.gather = TRUE;
    good = ss_walk(s, make_fn, &m);
    m.gather = FALSE;
    if (good && !(good = vw_init(&b->w, x, stamp, 'F', stamp, s->xpk, s->splitmb) && sc_create(&b->m, tmp, &h))) rep_msg(s->rep, RL_ERROR, GS(MSG_CANNOT_START_WRITING));
    if (good) good = ss_walk(s, make_fn, &m) && !b->fail;
    if (good) { kit_texts(&m, NULL); good = !b->fail; }
    n = b->count;
    if (good && !n) { rep_msg(s->rep, RL_ERROR, GS(MSG_NOTHING_WOULD_BE_IN_THE_INSTALL), name); good = FALSE; }
    if (good) {
        good = vw_finish(&b->w);
        good = sc_finish(&b->m) && good;
        if (!good) rep_msg(s->rep, RL_ERROR, GS(MSG_WRITING_FAILED_DISK_FULL));
    }
    vw_free(&b->w);
    sc_close(&b->m);
    if (good) phase(s, GS(MSG_STEP_2_OF_2_CHECKING));
    good = good && ms_check(dir, tmp, b->rev, s->rep, &files) && ms_note(dir, b->rev, s->machine, "");
    if (good && !ms_lock_mine(s->master)) { rep_msg(s->rep, RL_ERROR, GS(MSG_THE_LOCK_ON_THE_MASTER_WAS_3)); locked = FALSE; goto out; }
    if (good && !(good = plat_rename(tmp, cat))) rep_msg(s->rep, RL_ERROR, GS(MSG_CANNOT_FINISH_THE_INSTALL_PACK));
    if (!good) { ms_clean(dir, b->rev); goto out; }

    /* on the master it is ready; now this machine has it too */
    ab_join(x, AB_PATHLEN, s->data, "text.tmp");
    un[0] = 0;
    good = tx_commit(s, p, x, &files) && extra_begin(b, un) && list_op(b, name, cat);
    b->text = 0;
    if (good) { if (tx_blocks()) text_ops(b); good = !b->fail; }
    ok = extra_run(b, un, x, good, &failed) && !failed;
    if (plat_exists(x)) plat_delete(x);
    if (ok) rep_msg(s->rep, RL_INFO, GS(MSG_THE_INSTALL_PACK_VERSION_IS_ON), name, (unsigned long)b->rev, (unsigned long)n);
    else rep_msg(s->rep, RL_ERROR, GS(MSG_THE_INSTALL_PACK_IS_ON_THE), name);
    if (b->rev > 2) {                                 /* the one before it stays */
        ms_catpath(dir, b->rev - 2, cat, AB_PATHLEN);
        if (plat_exists(cat) && plat_delete(cat)) ms_clean(dir, b->rev - 2);
    }
out:
    while (m.nleft) mem_free(m.left[--m.nleft]);
    if (m.left) mem_free(m.left);
    if (b) build_free(b);
    if (locked) ms_unlock(s->master);
    mem_free(t);
    return ok;
}

/* What is at r's place now.  FALSE: nothing.  *crc is only read when it matters. */
static BOOL now_at(Build *b, const SRec *want, SRec *r)
{
    PInfo pi;
    memset(r, 0, sizeof(*r));
    ab_join(b->full, AB_PATHLEN, b->s->sys, want->path);
    if (!plat_examine(b->full, &pi)) return FALSE;
    ab_strlcpy(r->path, want->path, sizeof(r->path));
    r->type = pi.type; r->size = pi.type == REC_FILE ? pi.size : 0; r->date = pi.date;
    r->prot = pi.prot & ~(ULONG)FIBF_ARCHIVE_BIT;
    ab_strlcpy(r->comment, pi.comment, sizeof(r->comment));
    if (r->type == REC_FILE) {
        if (want->type == REC_FILE && want->size == r->size) {
            PFile *f = pf_open(b->full, PF_READ);
            UBYTE *buf = (UBYTE *)mem_alloc(AB_CHUNK);
            LONG n = -1;
            if (f && buf) while ((n = pf_read(f, buf, (LONG)AB_CHUNK)) > 0) r->crc = ab_crc32(r->crc, buf, (ULONG)n);
            if (n < 0) r->crc = ~want->crc;
            if (f) pf_close(f);
            if (buf) mem_free(buf);
        }
    } else if (r->type != REC_DIR && plat_readlink(b->full, r->type, r->link, sizeof(r->link)) && r->type != REC_SOFTLINK) {
        char c[AB_PATHLEN];
        ULONG l;
        if (plat_fullpath(b->s->sys, c, sizeof(c)) && (l = strlen(c)) != 0 && !ab_strnicmp(r->link, c, l)) {
            if (c[l - 1] != ':' && c[l - 1] != '/' && r->link[l] == '/') l++;
            memmove(r->link, r->link + l, strlen(r->link + l) + 1);
        }
    }
    return TRUE;
}

/* One line of the new list. */
static void kit_op(Build *b, const SRec *r)
{
    Op *o = b->op;
    memset(o, 0, sizeof(*o));
    o->hasold = now_at(b, r, &o->o);
    if (o->hasold && r->type == REC_DIR && o->o.type == REC_DIR) return;
    if (o->hasold && ss_same(&o->o, r)) return;
    if (b->p->oldffs && strlen(ab_basename(r->path)) > 30) { rep_msg(b->s->rep, RL_WARN, GS(MSG_THE_NAME_IS_TOO_LONG_FOR_THIS), r->path); return; }
    o->hasnew = TRUE;
    o->n = *r;
    o->n.flags = 0; o->n.rev = 0; o->n.vol = 0; o->n.off = 0;
    if (o->hasold && same_data(&o->o, r)) o->meta = TRUE;
    else if (r->type == REC_FILE) {
        if (!stage(b, r)) { b->fail = TRUE; return; }
        o->n.date = b->r2->date;
    }
    add_op(b);
    b->count++;
}

/* The version before had it, this one does not. */
static void kit_gone(Build *b, const SRec *r)
{
    Op *o = b->op;
    memset(o, 0, sizeof(*o));
    if (!now_at(b, r, &o->o) || o->o.type != r->type) return;
    if (r->type != REC_DIR && !ss_same(&o->o, r)) { rep_msg(b->s->rep, RL_INFO, GS(MSG_IS_NOT_IN_THE_INSTALL_PACK_ANY), r->path); return; }
    o->hasold = TRUE;
    add_op(b);
    b->count++;
}

/* The kit's lines into a startup file; texts = the state to adjust. */
static void kit_lines(Build *b, const SRec *r, const char *texts)
{
    const char *f = r->path + sizeof(TX_DIR) - 1;
    char list[AB_PATHLEN], file[AB_PATHLEN];
    PFile *p;
    PInfo pi;
    Op *o = b->op;
    ABDate now;
    BOOL ok, changed = FALSE;
    ab_join(list, sizeof(list), b->s->data, "lines.tmp");
    p = pf_open(list, PF_WRITE);
    ok = p && !mr_extract(&b->mr, r, p, b->s->rep);
    if (p) pf_close(p);
    ab_join(file, sizeof(file), b->s->sys, f);
    pl_stage(&b->plan, b->plan.n, b->full, AB_PATHLEN);
    pl_mkparent(b->full);
    ok = ok && tx_kit_put(list, file, b->full, &changed);
    if (ok && changed) {
        memset(o, 0, sizeof(*o));
        ab_strlcpy(o->n.path, f, sizeof(o->n.path));
        o->hasnew = o->lines = TRUE;
        o->n.type = REC_FILE;
        plat_now(&now);
        if (plat_examine(file, &pi)) {
            o->hasold = TRUE;
            o->o = o->n;
            o->o.size = pi.size; o->o.date = pi.date; o->o.prot = pi.prot;
            ab_strlcpy(o->o.comment, pi.comment, sizeof(o->o.comment));
            o->n.prot = pi.prot & ~(ULONG)FIBF_ARCHIVE_BIT;
            ab_strlcpy(o->n.comment, pi.comment, sizeof(o->n.comment));
        }
        ok = plat_setmeta(b->full, o->n.prot, o->n.comment, &now, 0, 0) && plat_examine(b->full, &pi);
        o->n.size = pi.size; o->n.date = pi.date;
        if (ok) { add_op(b); b->count++; }
    }
    ok = ok && tx_kit_state(texts, f, list);
    tx_free();
    plat_delete(list);
    if (!ok) { rep_msg(b->s->rep, RL_ERROR, GS(MSG_CANNOT_PUT_THE_INSTALL_PACK_S), f); b->fail = TRUE; }
}

BOOL ss_kit_install(Sync *s, Pick *p, const char *name, LONG *failed)
{
    char *t = (char *)mem_alloc(6 * AB_PATHLEN), *dir = t, *cat = t + AB_PATHLEN, *old = cat + AB_PATHLEN, *un = old + AB_PATHLEN, *txt = un + AB_PATHLEN, *y = txt + AB_PATHLEN;
    SCat *c = (SCat *)mem_alloc(2 * sizeof(SCat));
    SRec *r = (SRec *)mem_alloc(2 * sizeof(SRec));
    Build *b = NULL;
    SHdr h;
    LONG cur, a = 0, z = 0, pass, have;
    ULONG n = 0;
    BOOL ok = FALSE, good;
    char f[KITFILE];

    *failed = 0;
    if (!t || !c || !r) { rep_msg(s->rep, RL_ERROR, GS(MSG_OUT_OF_MEMORY)); goto out; }
    if (!own_place(s) || !ready(s)) goto out;
    if (!ss_kit_name(name) || (cur = ss_kit_there(s->master, name)) <= 0) { rep_msg(s->rep, RL_ERROR, GS(MSG_THERE_IS_NO_INSTALL_PACK_ON_THE_2), name); goto out; }
    if (ss_kits() >= MAXKITS && !ss_kit_here(s->sys, name)) { rep_msg(s->rep, RL_ERROR, GS(MSG_TOO_MANY_INSTALL_PACKS_ON_THIS)); goto out; }
    kit_dir(s->master, name, dir, AB_PATHLEN);
    ms_catpath(dir, (ULONG)cur, cat, AB_PATHLEN);
    kit_file(name, f);
    ab_join(old, AB_PATHLEN, s->sys, f);
    ab_join(txt, AB_PATHLEN, s->data, "text.tmp");
    un[0] = 0;
    b = build_new(s, p);
    if (!b || b->fail) goto out;
    have = st_find(s->data, un, y, AB_PATHLEN, s->rep);
    if (have < 0) goto out;
    if (plat_exists(txt)) plat_delete(txt);
    if (have) { st_textof(un, y, AB_PATHLEN); if (plat_exists(y) && !ss_copyfile(y, txt)) { rep_msg(s->rep, RL_ERROR, GS(MSG_CANNOT_WRITE_IN), s->data); un[0] = 0; goto out; } }
    un[0] = 0;
    ss_kits_free();                                   /* only what this machine never wants touched counts */
    good = extra_begin(b, un) && mr_init(&b->mr, dir) && list_op(b, name, cat);     /* first: see un_run() */
    for (pass = 0; good && pass < 2; pass++) {        /* the files, then the startup lines */
        BOOL was = !pass && plat_exists(old);
        good = sc_open(&c[0], cat, &h) && (!was || sc_open(&c[1], old, &h));
        if (good) { a = sc_next(&c[0], &r[0]); z = was ? sc_next(&c[1], &r[1]) : 0; }
        while (good && a >= 0 && z >= 0 && (a || z) && !b->fail) {
            int d = !a ? 1 : !z ? -1 : ss_pathcmp(r[0].path, r[1].path);
            const SRec *q = d <= 0 ? &r[0] : &r[1];
            BOOL line = !ab_strnicmp(q->path, TX_DIR, sizeof(TX_DIR) - 1);
            if (rep_aborted(s->rep)) { good = FALSE; break; }
            if (pass) { if (line) kit_lines(b, q, txt); }
            else if (line) ;
            else if (d <= 0) {
                if (ss_mode(q->path) == MODE_NEVER) rep_msg(s->rep, RL_INFO, GS(MSG_IS_NEVER_TOUCHED_ON_THIS), q->path);
                else kit_op(b, q);
            } else if (!(q->flags & SRF_OUT) && ss_mode(q->path) != MODE_NEVER) kit_gone(b, q);
            if (d <= 0) a = sc_next(&c[0], &r[0]);
            if (d >= 0 && was) z = sc_next(&c[1], &r[1]);
        }
        sc_close(&c[0]); sc_close(&c[1]);
        if (good && (a < 0 || z < 0)) good = FALSE;
        if (b->fail) good = FALSE;
        else if (!good) rep_msg(s->rep, RL_ERROR, rep_aborted(s->rep) ? GS(MSG_STOPPED) : GS(MSG_THE_LIST_OF_THE_INSTALL_PACK_IS), name);
    }
    n = b->count;
    mr_free(&b->mr);
    if (good) phase(s, GS(MSG_INSTALLING_THE_PACK));
    if (un[0]) ok = extra_run(b, un, txt, good, failed);
    if (plat_exists(txt)) plat_delete(txt);
    if (ok) rep_msg(s->rep, RL_INFO, GS(MSG_THE_INSTALL_PACK_VERSION_IS_ON_2), name, (long)cur, (unsigned long)n, (long)*failed);
    else rep_msg(s->rep, RL_ERROR, GS(MSG_THE_INSTALL_PACK_WAS_NOT_2), name);
out:
    if (b) build_free(b);
    if (c) mem_free(c);
    if (r) mem_free(r);
    if (t) mem_free(t);
    return ok;
}
