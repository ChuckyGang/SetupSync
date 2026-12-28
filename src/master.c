/*
 * master.c - revisions on the master.
 *
 * File data is stored with AmiBackup's archive code: to it every revision
 * is a backup of its own, with the stamp "r000014".
 */
#include "ss.h"
#include "locale_support.h"

static void revname(ULONG rev, char *buf) { snprintf(buf, AB_STAMPLEN, "r%06lu", (unsigned long)rev); }
static void revsdir(const char *master, char *buf, ULONG size) { ab_join(buf, size, web_root(master), "Revs"); }

void ms_catpath(const char *master, ULONG rev, char *buf, ULONG size)
{
    char n[AB_STAMPLEN + 8];
    revsdir(master, buf, size);
    revname(rev, n);
    ab_strlcat(n, ".cat", sizeof(n));
    ab_join(buf, size, buf, n);
}

static BOOL highest(void *ud, const PInfo *pi)
{
    LONG *max = (LONG *)ud, v = 0, i;
    if (pi->type != REC_FILE || (pi->name[0] != 'r' && pi->name[0] != 'R')) return TRUE;
    for (i = 1; i < 7; i++) {
        if (pi->name[i] < '0' || pi->name[i] > '9') return TRUE;
        v = v * 10 + pi->name[i] - '0';
    }
    if (!ab_stricmp(pi->name + 7, ".cat") && v > *max) *max = v;
    return TRUE;
}

/* The groups of a package's "Skip" line, by name: all others are synced.  Startup files are never
 * replaced whole, their lines always come. */
static ULONG skipping(char *l)
{
    ULONG share = ~(ULONG)(1UL << SS_GROUP_STARTUP);
    while (*l) {
        char *w = l;
        LONG g;
        while (*l && *l != ' ') l++;
        if (*l) *l++ = 0;
        if (*w && (g = mc_group(w)) >= 0) share &= ~(1UL << g);
    }
    return share;
}

/* "<date> <time> <bytes> <comment>" after the number, for ms_each. */
static BOOL each_line(char *l, LONG n, RevFn each, void *ud)
{
    char d[24];
    LONG i;
    while (*l && *l != ' ') l++;
    while (*l == ' ') l++;
    ab_strlcpy(d, l, 20);                          /* 2026-12-28 17:22:36 */
    for (i = 0; i < 3 && *l; i++) { while (*l && *l != ' ') l++; while (*l == ' ') l++; }
    return each(ud, n, d, "", l);
}

/* A disk package (docs/FORMAT.md) looks like a master, but one only fetches from it.
 * Its file "Package" says which releases there are: a catalog of a later one is not
 * finished.  p (may be NULL) gets the rest of it, ignore (may be NULL) every path that an
 * update must not touch.  0 = a normal master, -1 = damaged or cannot be read. */
static LONG pk_read(const char *master, PkInfo *p, void (*ignore)(const char *path), RevFn each, void *ud)
{
    char path[AB_PATHLEN], *line;
    BFile *b;
    LONG last = 0, n = 0, ign = 0;
    ULONG l = 0;
    BOOL end = FALSE, good = TRUE;
    if (p) memset(p, 0, sizeof(*p));
    ab_join(path, sizeof(path), web_root(master), "Package");
    if (!plat_exists(path)) return web_is(master) ? -1 : 0;
    b = (BFile *)mem_alloc(sizeof(BFile) + PK_LINE);
    if (!b) return -1;
    line = (char *)(b + 1);
    if (!bf_open(b, path, PF_READ, 1024)) { mem_free(b); return -1; }
    for (;;) {
        char c = (char)bf_g8(b);
        if (b->err) break;
        if (c != '\n') { if (l + 1 < PK_LINE) line[l] = c; l++; continue; }
        line[l < PK_LINE ? l : PK_LINE - 1] = 0;
        if (!n++) good = !strcmp(line, "SetupSync package 1");
        else if (end) good = FALSE;
        else if (!strcmp(line, "End")) end = TRUE;
        else if (!ab_strnicmp(line, "Release=", 8)) {
            if ((LONG)strtoul(line + 8, NULL, 10) == last + 1) last++; else good = FALSE;
            if (each && good && !each_line(line + 8, last, each, ud)) each = NULL;
        } else if (!ab_strnicmp(line, "Ignore=", 7)) {              /* never forget one */
            if (l - 7 >= PK_PATH || l == 7 || ++ign > PK_IGNORES) good = FALSE;
            else if (ignore) ignore(line + 7);
        } else if (p && !ab_strnicmp(line, "Name=", 5)) ab_strlcpy(p->name, line + 5, sizeof(p->name));
        else if (p && !ab_strnicmp(line, "Id=", 3)) ab_strlcpy(p->id, line + 3, sizeof(p->id));
        else if (p && !ab_strnicmp(line, "Address=", 8)) { if (l - 8 < sizeof(p->address)) ab_strlcpy(p->address, line + 8, sizeof(p->address)); }
        else if (p && !ab_strnicmp(line, "Skip=", 5)) { p->groups = TRUE; p->share = skipping(line + 5); }
        else if (p && !ab_strnicmp(line, "Clock=", 6)) p->noclock = !ab_stricmp(line + 6, "Ignore");
        l = 0;
    }
    bf_close(b);
    mem_free(b);
    if (p) p->link = good && end && !l && !last && p->address[0];
    if (!good || !end || l || !last) last = -1;
    if (p) p->last = last;
    return last;
}
LONG ms_package_info(const char *master, PkInfo *p, void (*ignore)(const char *path)) { return pk_read(master, p, ignore, NULL, NULL); }

void ms_resolve(char *path, ULONG size)
{
    PkInfo p;
    if (path[0] && !web_is(path) && ms_package_info(path, &p, NULL) < 0 && p.link && strlen(p.address) < size) ab_strlcpy(path, p.address, size);
}

/* One drawer too high, such as the unpacked archive with the package's drawer in it: is there
 * just one drawer with a package in this one?  Then path becomes that. */
typedef struct { const char *dir; char sub[AB_PATHLEN], hit[AB_PATHLEN]; LONG n; } Inside;

static BOOL inside_fn(void *ud, const PInfo *pi)
{
    Inside *in = (Inside *)ud;
    if (pi->type != REC_DIR) return TRUE;
    ab_join(in->sub, sizeof(in->sub), in->dir, pi->name);
    if (!ms_package(in->sub)) return TRUE;
    if (!in->n++) ab_strlcpy(in->hit, in->sub, sizeof(in->hit));
    return in->n < 2;
}

void ms_find(char *path, ULONG size)
{
    Inside *in;
    if (path[0] && !web_is(path) && !ms_package(path) && plat_exists(path) && (in = (Inside *)mem_alloc(sizeof(Inside)))) {
        in->dir = path;
        plat_scandir(path, inside_fn, in);
        if (in->n == 1 && strlen(in->hit) < size) ab_strlcpy(path, in->hit, size);
        mem_free(in);
    }
    ms_resolve(path, size);
}

LONG ms_package(const char *master) { return ms_package_info(master, NULL, NULL); }

LONG ms_current(const char *master, Report *rep)
{
    char dir[AB_PATHLEN];
    LONG max = 0, pkg = ms_package(master);
    if (pkg > 0) return pkg;
    if (pkg < 0) { rep_msg(rep, RL_ERROR, GS(MSG_THE_DISK_PACKAGE_IS_DAMAGED), master); return -1; }
    if (!plat_exists(master)) { rep_msg(rep, RL_ERROR, GS(MSG_CANNOT_FIND_THE_MASTER), master); return -1; }
    revsdir(master, dir, sizeof(dir));
    if (plat_exists(dir) && plat_scandir(dir, highest, &max)) { rep_msg(rep, RL_ERROR, GS(MSG_CANNOT_READ), dir); return -1; }
    return max;
}

BOOL mr_init(MReader *m, const char *master)
{
    char dir[AB_PATHLEN];
    BOOL ok;
    revsdir(master, dir, sizeof(dir));
    ok = vr_init(&m->v, dir);
    m->web = web_is(master) ? master : NULL;
    m->ch = (CatHdr *)mem_alloc(sizeof(CatHdr));
    m->cr = (CatRec *)mem_alloc(sizeof(CatRec));
    return ok && m->ch && m->cr;
}

void mr_free(MReader *m)
{
    vr_free(&m->v);
    if (m->web) web_close();
    if (m->ch) mem_free(m->ch);
    if (m->cr) mem_free(m->cr);
    m->ch = NULL; m->cr = NULL;
}

LONG mr_extract(MReader *m, const SRec *r, PFile *dest, Report *rep)
{
    if (!r->size) return VR_OK;
    if (m->web) return web_extract(m->web, &m->v, r, dest, rep);
    m->ch->nbak = 1;
    m->ch->bak[0].type = 'F';
    revname(r->rev, m->ch->bak[0].stamp);
    ab_strlcpy(m->cr->path, r->path, sizeof(m->cr->path));
    m->cr->size = r->size; m->cr->crc = r->crc; m->cr->vol = r->vol; m->cr->off = r->off;
    return vr_extract(&m->v, m->ch, m->cr, dest, rep);
}

const char *mr_errtext(LONG code) { return code == WEB_FAILED ? GS(MSG_COULD_NOT_BE_FETCHED) : vr_errtext(code); }

/* Read back every file whose data is in revision `only` (0 = all). */
BOOL ms_check(const char *master, const char *cat, ULONG only, Report *rep, ULONG *files)
{
    MReader m;
    SCat *c = (SCat *)mem_alloc(sizeof(SCat));
    SRec *r = (SRec *)mem_alloc(sizeof(SRec));
    SHdr h;
    LONG rc = 0;
    ABQ bytes = 0;
    BOOL ok = TRUE, have = mr_init(&m, master);

    *files = 0;
    if (!c || !r || !have) { rep_msg(rep, RL_ERROR, GS(MSG_OUT_OF_MEMORY)); ok = FALSE; }
    else if (!sc_open(c, cat, &h)) { rep_msg(rep, RL_ERROR, GS(MSG_THE_FILE_LIST_IS_MISSING_OR), cat); ok = FALSE; }
    else {
        if (m.web) {
            while (sc_next(c, r) == 1) if (r->type == REC_FILE && (!only || r->rev == only)) web_plan(r);
            sc_close(c);
            if (!sc_open(c, cat, &h)) rc = -1;
        }
        while (rc >= 0 && (rc = sc_next(c, r)) == 1) {
            LONG e;
            if (r->type != REC_FILE || (only && r->rev != only)) continue;
            bytes += r->size;
            rep_progress(rep, r->path, *files, bytes);
            e = mr_extract(&m, r, NULL, rep);
            if (e == VR_STOPPED) { ok = FALSE; break; }
            if (e) { rep_msg(rep, RL_ERROR, "r%lu: %s: %s", (unsigned long)r->rev, r->path, mr_errtext(e)); ok = FALSE; if (e == WEB_FAILED) break; }
            (*files)++;
        }
        if (rc < 0) { rep_msg(rep, RL_ERROR, GS(MSG_THE_FILE_LIST_IS_DAMAGED), cat); ok = FALSE; }
        sc_close(c);
    }
    mr_free(&m);
    if (c) mem_free(c);
    if (r) mem_free(r);
    return ok;
}

BOOL ms_verify(const char *master, ULONG rev, Report *rep)
{
    char path[AB_PATHLEN];
    ULONG n;
    BOOL ok;
    if (!web_catalog(master, rev, rep)) return FALSE;
    ms_catpath(master, rev, path, sizeof(path));
    ok = ms_check(master, path, 0, rep, &n);
    if (ok) rep_msg(rep, RL_INFO, GS(MSG_REVISION_IS_GOOD_FILES_CHECKED), (unsigned long)rev, (unsigned long)n);
    return ok;
}

/* ---- the lock ---------------------------------------------------------- */
static void lockpath(const char *master, char *buf, ULONG size) { ab_join(buf, size, master, "Lock"); }

static LONG small_read(const char *path, char *buf, LONG size)
{
    PFile *f = pf_open(path, PF_READ);
    LONG n = 0;
    buf[0] = 0;
    if (!f) return -1;
    n = pf_read(f, buf, size - 1);
    pf_close(f);
    buf[n > 0 ? n : 0] = 0;
    return n;
}

static char mylock[80];

BOOL ms_lock_mine(const char *master)
{
    char path[AB_PATHLEN], is[80];
    lockpath(master, path, sizeof(path));
    return small_read(path, is, sizeof(is)) > 0 && !strcmp(is, mylock);
}

BOOL ms_lock(const char *master, const char *machine, Report *rep)
{
    char path[AB_PATHLEN], is[80], when[24];
    ABDate d;
    PFile *f;
    LONG n;
    if (ms_package(master)) { rep_msg(rep, RL_ERROR, GS(MSG_THIS_IS_A_DISK_PACKAGE_ONLY), master); return FALSE; }
    lockpath(master, path, sizeof(path));
    if (plat_exists(path)) {
        small_read(path, is, sizeof(is));
        ab_trim(is);
        rep_msg(rep, RL_ERROR, GS(MSG_THE_MASTER_IS_IN_USE_BY_IF_THAT), is[0] ? is : "?");
        return FALSE;
    }
    plat_now(&d);
    ab_datestr(&d, when, sizeof(when));
    snprintf(mylock, sizeof(mylock), "%s, %s.%02lu\n", machine, when, (unsigned long)(d.ticks % 50));
    f = pf_open(path, PF_WRITE);
    n = f ? pf_write(f, mylock, (LONG)strlen(mylock)) : -1;
    if (f) pf_close(f);
    if (n < 0 || !ms_lock_mine(master)) {
        if (n < 0) { rep_msg(rep, RL_ERROR, GS(MSG_CANNOT_WRITE_TO_THE_MASTER)); if (f) plat_delete(path); }
        else rep_msg(rep, RL_ERROR, GS(MSG_ANOTHER_MACHINE_STARTED_TO));
        return FALSE;
    }
    return TRUE;
}

void ms_unlock(const char *master)
{
    char path[AB_PATHLEN];
    lockpath(master, path, sizeof(path));
    plat_delete(path);
}

/* ---- what is not finished, and the history ----------------------------- */
typedef struct { char stem[AB_STAMPLEN]; ULONG l; char name[AB_NAMELEN]; } Left;
static BOOL left_fn(void *ud, const PInfo *pi)
{
    Left *l = (Left *)ud;
    if (pi->type != REC_FILE || ab_strnicmp(pi->name, l->stem, l->l)) return TRUE;
    ab_strlcpy(l->name, pi->name, sizeof(l->name));
    return FALSE;
}

/* Remove the files of a revision that was never finished. */
void ms_clean(const char *master, ULONG rev)
{
    char dir[AB_PATHLEN], path[AB_PATHLEN];
    ms_catpath(master, rev, path, sizeof(path));
    if (plat_exists(path)) return;                          /* it is finished */
    revsdir(master, dir, sizeof(dir));
    for (;;) {
        Left l;
        revname(rev, l.stem);
        l.l = strlen(l.stem);
        l.name[0] = 0;
        if (plat_scandir(dir, left_fn, &l) || !l.name[0]) break;
        ab_join(path, sizeof(path), dir, l.name);
        if (!plat_delete(path)) break;
    }
}

BOOL ms_note(const char *master, ULONG rev, const char *machine, const char *comment)
{
    char path[AB_PATHLEN], n[AB_STAMPLEN + 8], when[24];
    ABDate d;
    BFile b;
    revsdir(master, path, sizeof(path));
    revname(rev, n);
    ab_strlcat(n, ".txt", sizeof(n));
    ab_join(path, sizeof(path), path, n);
    plat_now(&d);
    ab_datestr(&d, when, sizeof(when));
    if (!bf_open(&b, path, PF_WRITE, 1024)) return FALSE;
    bf_put(&b, "Machine=", 8); bf_put(&b, machine, strlen(machine));
    bf_put(&b, "\nDate=", 6);  bf_put(&b, when, strlen(when));
    bf_put(&b, "\nComment=", 9); bf_put(&b, comment, strlen(comment));
    bf_put(&b, "\nState=ok\n", 10);
    return bf_close(&b);
}

static void value(const char *text, const char *key, char *out, ULONG size)
{
    ULONG l = strlen(key), i = 0;
    out[0] = 0;
    while (*text) {
        if (!ab_strnicmp(text, key, l) && text[l] == '=') {
            for (text += l + 1; *text && *text != '\n' && i + 1 < size; ) out[i++] = *text++;
            out[i] = 0;
            return;
        }
        while (*text && *text++ != '\n') ;
    }
}

static void sub(const char *master, const char *a, const char *b, char *buf, ULONG size)
{
    ab_join(buf, size, web_root(master), a);
    if (b) { ab_join(buf, size, buf, b); ab_strlcat(buf, ".txt", size); }
}

LONG ms_os(const char *master)
{
    char path[AB_PATHLEN], text[200], v[16];
    sub(master, "Master", NULL, path, sizeof(path));
    if (small_read(path, text, sizeof(text)) < 0) return 0;
    value(text, "Workbench", v, sizeof(v));
    return (LONG)strtoul(v, NULL, 10);
}

static BOOL small_write(const char *path, const char *text)
{
    PFile *f = pf_open(path, PF_WRITE);
    LONG l = (LONG)strlen(text), n = f ? pf_write(f, text, l) : -1;
    if (f) pf_close(f);
    return n == l;
}

BOOL ms_setos(const char *master, LONG os)
{
    char path[AB_PATHLEN], text[80];
    sub(master, "Master", NULL, path, sizeof(path));
    snprintf(text, sizeof(text), "Format=1\nWorkbench=%ld\n", (long)os);
    return small_write(path, text);
}

BOOL ms_machine(const char *master, const Machine *m, ULONG rev, BOOL write)
{
    char path[AB_PATHLEN], text[600], v[24];
    ABDate d;
    LONG i;
    if (ms_package(master)) return TRUE;           /* nothing is written there, and names are nobody's */
    sub(master, "Machines", m->name, path, sizeof(path));
    if (small_read(path, text, sizeof(text)) > 0) {
        value(text, "Id", v, sizeof(v));
        if (v[0] && ab_stricmp(v, m->id)) return FALSE;
    }
    if (!write) return TRUE;
    plat_now(&d);
    ab_datestr(&d, v, sizeof(v));
    snprintf(text, sizeof(text), "Id=%s\nDescription=%s\nRevision=%lu\nSeen=%s\nSkip=", m->id, m->desc, (unsigned long)rev, v);
    for (i = 0; ss_groups[i].name; i++) if (!(m->share & (1UL << i))) { ab_strlcat(text, ss_groups[i].name, sizeof(text)); ab_strlcat(text, " ", sizeof(text)); }
    ab_strlcat(text, "\n", sizeof(text));              /* Web-Distribution/package.py looks at it */
    {
        char dir[AB_PATHLEN];
        sub(master, "Machines", NULL, dir, sizeof(dir));
        plat_mkdir(dir);
    }
    small_write(path, text);                       /* information only: may fail */
    return TRUE;
}

void ms_forget(const char *master, const Machine *m)
{
    char path[AB_PATHLEN], text[400], v[24];
    if (!master[0] || !m->name[0] || !m->id[0] || ms_package(master)) return;
    sub(master, "Machines", m->name, path, sizeof(path));
    if (!plat_exists(path) || small_read(path, text, sizeof(text)) <= 0) return;
    value(text, "Id", v, sizeof(v));
    if (!ab_stricmp(v, m->id)) plat_delete(path);
}

BOOL ms_each(const char *master, RevFn fn, void *ud, Report *rep)
{
    LONG cur = ms_current(master, rep), r;
    if (cur < 0) return FALSE;
    if (web_is(master)) return pk_read(master, NULL, NULL, fn, ud) > 0;
    for (r = 1; r <= cur; r++) {
        char path[AB_PATHLEN], text[600], m[32], d[24], c[300], n[AB_STAMPLEN + 8];
        ms_catpath(master, (ULONG)r, path, sizeof(path));
        if (!plat_exists(path)) continue;
        revsdir(master, path, sizeof(path));
        revname((ULONG)r, n);
        ab_strlcat(n, ".txt", sizeof(n));
        ab_join(path, sizeof(path), path, n);
        small_read(path, text, sizeof(text));
        value(text, "Machine", m, sizeof(m)); value(text, "Date", d, sizeof(d)); value(text, "Comment", c, sizeof(c));
        if (!fn(ud, r, d, m, c)) return FALSE;
    }
    return TRUE;
}
static BOOL hist_fn(void *ud, LONG r, const char *d, const char *m, const char *c)
{
    rep_msg((Report *)ud, RL_INFO, "%4ld  %-19s  %-12s  %s", (long)r, d, m, c);
    return TRUE;
}
void ms_history(const char *master, Report *rep) { ms_each(master, hist_fn, rep, rep); }

/* ---- the ground install ------------------------------------------------- */
/* FALSE: it is there but cannot be read. */
BOOL ms_id(const char *master, char *id, Report *rep)
{
    char path[AB_PATHLEN], text[80];
    id[0] = 0;
    revsdir(master, path, sizeof(path));
    ab_join(path, sizeof(path), path, "Ground");
    if (!plat_exists(path)) return TRUE;
    if (small_read(path, text, sizeof(text)) > 0) value(text, "Id", id, ID_LEN);
    if (id[0]) return TRUE;
    rep_msg(rep, RL_ERROR, GS(MSG_CANNOT_READ), path);
    return FALSE;
}

/* The old revisions stay, as Old-<date>. */
static BOOL any_fn(void *ud, const PInfo *pi) { (void)pi; *(BOOL *)ud = TRUE; return FALSE; }
static BOOL put_away(const char *master)
{
    char from[AB_PATHLEN], to[AB_PATHLEN], when[24], n[40];
    ABDate d;
    LONG i;
    char *p;
    BOOL any = FALSE;
    ab_join(from, sizeof(from), master, "Revs.old");
    if (!plat_exists(from)) return TRUE;
    if (!plat_scandir(from, any_fn, &any) && !any) return plat_delete(from);      /* there was no old master */
    plat_now(&d);
    ab_datestr(&d, when, sizeof(when));
    for (p = when; *p; p++) if (*p == ' ' || *p == ':') *p = '-';
    for (i = 0; i < 100; i++) {
        if (i) snprintf(n, sizeof(n), "Old-%s-%ld", when, (long)i); else snprintf(n, sizeof(n), "Old-%s", when);
        ab_join(to, sizeof(to), master, n);
        if (!plat_exists(to)) return plat_rename(from, to);
    }
    return FALSE;
}

void ms_recover(const char *master, Report *rep)
{
    char old[AB_PATHLEN], path[AB_PATHLEN];
    ab_join(old, sizeof(old), master, "Revs.old");
    if (!plat_exists(old)) return;
    ms_catpath(master, 1, path, sizeof(path));
    if (plat_exists(path)) { put_away(master); return; }           /* the new one is complete */
    revsdir(master, path, sizeof(path));
    if (plat_exists(path)) ss_rmtree(path);
    if (plat_exists(path) || !plat_rename(old, path)) rep_msg(rep, RL_ERROR, GS(MSG_CANNOT_BRING_THE_OLD_MASTER), old);
    else rep_msg(rep, RL_INFO, GS(MSG_THE_MASTER_IS_WHAT_IT_WAS));
}

BOOL ms_ground_begin(const char *master, char *id, Report *rep)
{
    char old[AB_PATHLEN], path[AB_PATHLEN], text[40], was[ID_LEN];
    ABDate d;
    ms_recover(master, rep);
    ab_join(old, sizeof(old), master, "Revs.old");
    if (!ms_id(master, was, rep)) return FALSE;
    revsdir(master, path, sizeof(path));
    if (plat_exists(old)) return FALSE;                            /* could not be recovered: said so */
    if (!plat_exists(path) && !plat_mkdir(path)) { rep_msg(rep, RL_ERROR, GS(MSG_CANNOT_MAKE_2), path); return FALSE; }
    if (!plat_rename(path, old)) { rep_msg(rep, RL_ERROR, GS(MSG_CANNOT_PUT_THE_OLD_MASTER_ASIDE)); return FALSE; }
    plat_now(&d);
    snprintf(id, ID_LEN, "%08lx", (unsigned long)ab_crc32(ab_crc32(ab_crc32(0, &d, sizeof(d)), mylock, strlen(mylock)), was, strlen(was)));   /* never the one before */
    snprintf(text, sizeof(text), "Id=%s\n", id);
    if (plat_mkdir(path)) {
        ab_join(path, sizeof(path), path, "Ground");
        if (small_write(path, text)) return TRUE;
    }
    rep_msg(rep, RL_ERROR, GS(MSG_CANNOT_WRITE_TO_THE_MASTER));
    ms_recover(master, rep);
    return FALSE;
}

BOOL ms_ground_end(const char *master, BOOL good, Report *rep)
{
    if (!good) { ms_recover(master, rep); return FALSE; }
    if (!put_away(master)) rep_msg(rep, RL_WARN, GS(MSG_THE_OLD_MASTER_IS_STILL_CALLED));
    return TRUE;
}
