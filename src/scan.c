/*
 * scan.c - the state of SYS: now, as a catalog.
 *
 * Whatever goes wrong here must never look like "the file was deleted":
 * a file that cannot be read is recorded as unreadable, and a directory
 * that cannot be read fails the whole scan.
 */
#include "ss.h"
#include "locale_support.h"

typedef struct {
    PInfo **e;
    LONG    n, max;
    BOOL    nomem;
} DirList;

typedef struct {
    char        canon[AB_PATHLEN];
    SCat        out, known;
    SRec       *r, *k;
    BOOL        have_known;       /* k holds a record not passed yet    */
    BOOL        full, failed, own;
    char *const *doubt;           /* these are read anyway              */
    LONG        ndoubt;
    UBYTE      *buf;
    Report     *rep;
    ScanStats  *st;
} Scan;

static BOOL collect(void *ud, const PInfo *pi)
{
    DirList *d = (DirList *)ud;
    PInfo *p;
    /* comment is the last member: store only the part in use */
    ULONG size = (ULONG)((const char *)pi->comment - (const char *)pi) + strlen(pi->comment) + 1;
    if (d->n == d->max) {
        LONG nm = d->max ? d->max * 2 : 64;
        PInfo **ne = (PInfo **)mem_alloc((ULONG)nm * sizeof(PInfo *));
        if (!ne) { d->nomem = TRUE; return FALSE; }
        if (d->e) { memcpy(ne, d->e, (ULONG)d->n * sizeof(PInfo *)); mem_free(d->e); }
        d->e = ne; d->max = nm;
    }
    p = (PInfo *)mem_alloc(size);
    if (!p) { d->nomem = TRUE; return FALSE; }
    memcpy(p, pi, size);
    d->e[d->n++] = p;
    return TRUE;
}

static void list_free(DirList *d)
{
    LONG i;
    for (i = 0; i < d->n; i++) if (d->e[i]) mem_free(d->e[i]);
    if (d->e) mem_free(d->e);
}

static void list_sort(DirList *d)                 /* Shell sort, gaps 3h+1 */
{
    LONG gap = 1, i, k;
    while (gap < d->n / 3) gap = gap * 3 + 1;
    for (; gap > 0; gap /= 3)
        for (i = gap; i < d->n; i++) {
            PInfo *t = d->e[i];
            for (k = i; k >= gap && ab_pathcmp(d->e[k - gap]->name, t->name) > 0; k -= gap)
                d->e[k] = d->e[k - gap];
            d->e[k] = t;
        }
}

/* Move the known list up to path; TRUE if it is there (in s->k). */
static BOOL seek_known(Scan *s, const char *path)
{
    while (s->have_known) {
        int c = ss_pathcmp(s->k->path, path);
        if (c == 0) return TRUE;
        if (c > 0) return FALSE;
        if (sc_next(&s->known, s->k) != 1) s->have_known = FALSE;    /* then all is read */
    }
    return FALSE;
}

/* The paths come in the order of the list. */
static BOOL doubted(Scan *s, const char *path)
{
    int c = 1;
    while (s->ndoubt && (c = ss_pathcmp(s->doubt[0], path)) < 0) { s->doubt++; s->ndoubt--; }
    return s->ndoubt && !c;
}

static BOOL checksum(Scan *s, const char *full, ULONG *size, ULONG *crc)
{
    PFile *f = pf_open(full, PF_READ);
    LONG n;
    *crc = 0; *size = 0;
    if (!f) return FALSE;
    while ((n = pf_read(f, s->buf, (LONG)AB_CHUNK)) > 0) {
        *crc = ab_crc32(*crc, s->buf, (ULONG)n);
        *size += (ULONG)n;
        if (rep_aborted(s->rep)) { s->failed = TRUE; break; }
    }
    pf_close(f);
    return n >= 0;
}

/* A hard link's target relative to SYS:, or as it is when outside. */
static void link_rel(Scan *s, char *target)
{
    ULONG l = strlen(s->canon), k = l;
    if (ab_strnicmp(target, s->canon, l)) return;
    if (l && s->canon[l - 1] != ':' && s->canon[l - 1] != '/') { if (target[l] != '/') return; k++; }
    memmove(target, target + k, strlen(target + k) + 1);
}

static void oserror(Scan *s, LONG level, const char *what, const char *path)
{
    char t[100];
    plat_errtext(plat_ioerr(), t, sizeof(t));
    rep_msg(s->rep, level, "%s %s: %s", what, path, t);
}

static void walk(Scan *s, const char *rel)
{
    DirList d;
    LONG i, rc;
    char *full = (char *)mem_alloc(AB_PATHLEN * 2), *path = full + AB_PATHLEN;

    memset(&d, 0, sizeof(d));
    if (!full) { rep_msg(s->rep, RL_ERROR, GS(MSG_OUT_OF_MEMORY)); s->failed = TRUE; return; }
    ab_join(full, AB_PATHLEN, s->canon, rel);
    rc = plat_scandir(full, collect, &d);
    if (rc || d.nomem) {
        if (d.nomem) rep_msg(s->rep, RL_ERROR, GS(MSG_OUT_OF_MEMORY));
        else oserror(s, RL_ERROR, GS(MSG_SCAN_CANNOT_READ_THE_DIRECTORY), full);
        s->failed = TRUE;
    }
    if (!s->failed) list_sort(&d);

    for (i = 0; i < d.n && !s->failed; i++) {
        PInfo *pi = d.e[i];
        SRec *r = s->r;
        LONG mode;
        if (rep_aborted(s->rep)) { s->failed = TRUE; break; }
        if (strlen(rel) + strlen(pi->name) + 2 > AB_PATHLEN - strlen(s->canon) - 1) {
            rep_msg(s->rep, RL_ERROR, GS(MSG_PATH_TOO_LONG_IN), full);
            s->failed = TRUE;
            break;
        }
        if (i && !ab_stricmp(d.e[i - 1]->name, pi->name)) {       /* not on an Amiga */
            rep_msg(s->rep, RL_ERROR, GS(MSG_TWO_NAMES_THAT_DIFFER_ONLY_IN), full, pi->name);
            s->failed = TRUE;
            break;
        }
        ab_join(path, AB_PATHLEN, rel, pi->name);
        mode = ss_mode(path);
        if (mode == MODE_NEVER || (mode == MODE_LOCAL && !s->own)) continue;

        memset(r, 0, sizeof(*r));
        if (mode == MODE_LOCAL) r->flags = SRF_STARTER;
        r->type = pi->type;
        ab_strlcpy(r->path, path, sizeof(r->path));
        r->prot = pi->prot & ~(ULONG)FIBF_ARCHIVE_BIT;
        r->date = pi->date;
        ab_strlcpy(r->comment, pi->comment, sizeof(r->comment));
        ab_join(path, AB_PATHLEN, full, pi->name);                /* now the full path */

        if (pi->type == REC_FILE) {
            BOOL k = seek_known(s, r->path);
            s->st->files++;
            r->size = pi->size;
            if (k && !s->full && !doubted(s, r->path) && s->k->type == REC_FILE && s->k->size == pi->size &&
                !ab_datecmp(&s->k->date, &pi->date)) {
                r->crc = s->k->crc;
            } else if (!checksum(s, path, &r->size, &r->crc)) {
                oserror(s, RL_WARN, GS(MSG_SCAN_CANNOT_READ), path);
                r->flags |= SRF_UNREADABLE;
                s->st->unreadable++;
            } else s->st->reread++;
            s->st->bytes += r->size;
        } else if (pi->type == REC_DIR) {
            s->st->dirs++;
        } else {
            s->st->links++;
            if (!plat_readlink(path, pi->type, r->link, sizeof(r->link))) {
                oserror(s, RL_WARN, GS(MSG_SCAN_CANNOT_READ_THE_LINK), path);
                r->flags |= SRF_UNREADABLE;
                s->st->unreadable++;
            } else if (pi->type != REC_SOFTLINK) link_rel(s, r->link);
        }
        if (s->failed) break;
        if (!sc_put(&s->out, r)) {
            rep_msg(s->rep, RL_ERROR, GS(MSG_CANNOT_WRITE_THE_FILE_LIST_DISK));
            s->failed = TRUE;
            break;
        }
        rep_progress(s->rep, r->path, s->st->files, s->st->bytes);
        if (pi->type == REC_DIR) {
            ab_join(path, AB_PATHLEN, rel, pi->name);
            walk(s, path);
        }
    }
    list_free(&d);
    mem_free(full);
}

BOOL ss_scan(const char *sys, const char *known, const char *out,
             const char *machine, BOOL full, BOOL own, char *const *doubt, LONG n, Report *rep, ScanStats *st)
{
    Scan *s = (Scan *)mem_alloc(sizeof(Scan));
    SHdr h;
    BOOL ok = FALSE;

    memset(st, 0, sizeof(*st));
    if (!s) return FALSE;
    s->rep = rep; s->st = st; s->full = full; s->own = own; s->doubt = doubt; s->ndoubt = n;
    s->r = (SRec *)mem_alloc(sizeof(SRec));
    s->k = (SRec *)mem_alloc(sizeof(SRec));
    s->buf = (UBYTE *)mem_alloc(AB_CHUNK);
    if (!s->r || !s->k || !s->buf) rep_msg(rep, RL_ERROR, GS(MSG_OUT_OF_MEMORY));
    else if (!plat_fullpath(sys, s->canon, sizeof(s->canon))) oserror(s, RL_ERROR, GS(MSG_SCAN_CANNOT_FIND), sys);
    else {
        if (known && plat_exists(known) && sc_open(&s->known, known, &h))
            s->have_known = sc_next(&s->known, s->k) == 1;
        memset(&h, 0, sizeof(h));
        h.kind = SC_LOCAL;
        plat_now(&h.date);
        ab_strlcpy(h.machine, machine, sizeof(h.machine));
        if (!sc_create(&s->out, out, &h)) oserror(s, RL_ERROR, GS(MSG_SCAN_CANNOT_WRITE), out);
        else {
            walk(s, "");
            if (s->failed) sc_close(&s->out);
            else if (sc_finish(&s->out)) ok = TRUE;
            else rep_msg(rep, RL_ERROR, GS(MSG_CANNOT_WRITE_THE_FILE_LIST_DISK));
            if (!ok) plat_delete(out);
        }
        sc_close(&s->known);
    }
    if (s->r) mem_free(s->r);
    if (s->k) mem_free(s->k);
    if (s->buf) mem_free(s->buf);
    mem_free(s);
    return ok;
}
