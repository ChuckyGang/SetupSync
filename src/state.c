/*
 * state.c - this machine's state at its last sync: a pair of catalogs,
 * State/NNNNNN.base (the master then) and .local (this machine then).
 *
 * The highest .base with its .local counts.  A new pair gets the next
 * number, its .local first and its .base last, and only then the older
 * pair goes, so a crash at any point leaves one complete pair.
 */
#include "ss.h"
#include "locale_support.h"

BOOL ss_copyfile(const char *from, const char *to)
{
    PFile *a = pf_open(from, PF_READ), *b = a ? pf_open(to, PF_WRITE) : NULL;
    UBYTE *buf = (UBYTE *)mem_alloc(16384);
    LONG n = -1;
    if (a && b && buf)
        while ((n = pf_read(a, buf, 16384)) > 0)
            if (pf_write(b, buf, n) != n) { n = -1; break; }
    if (a) pf_close(a);
    if (b) pf_close(b);
    if (buf) mem_free(buf);
    return n == 0;
}

BOOL ss_revof(const char *cat, ULONG *rev, char *id)
{
    SCat *c = (SCat *)mem_alloc(sizeof(SCat));
    SHdr h;
    BOOL ok = c && sc_open(c, cat, &h);
    *rev = 0;
    if (id) id[0] = 0;
    if (ok) {
        *rev = h.rev;
        if (id && h.machine[0] == 1) ab_strlcpy(id, h.machine + 1, ID_LEN);
        sc_close(c);
    }
    if (c) mem_free(c);
    return ok;
}

typedef struct { char name[AB_NAMELEN]; UBYTE type; } First;
static BOOL first_fn(void *ud, const PInfo *pi)
{
    First *f = (First *)ud;
    ab_strlcpy(f->name, pi->name, sizeof(f->name));
    f->type = pi->type;
    return FALSE;
}

void ss_rmtree(const char *dir)
{
    char *p = (char *)mem_alloc(AB_PATHLEN);
    First f;
    if (!p) return;
    for (;;) {
        f.name[0] = 0;
        if (plat_scandir(dir, first_fn, &f) || !f.name[0]) break;
        ab_join(p, AB_PATHLEN, dir, f.name);
        if (f.type == REC_DIR) ss_rmtree(p);
        if (plat_exists(p) && !plat_delete(p)) break;
    }
    mem_free(p);
    plat_delete(dir);
}

/* The settings go first, their old copy before them (mc_load takes it when the
 * other is gone): stopped halfway, the system is either set up or it is not. */
BOOL ss_wipe(const char *data, const Machine *m)
{
    static const char *const name[] = { "Machine.new", "Machine.old", "Machine" };
    char p[AB_PATHLEN];
    ULONG i;
    for (i = 0; i < 3; i++) {
        ab_join(p, sizeof(p), data, name[i]);
        if (plat_exists(p) && !plat_delete(p)) return FALSE;
    }
    ms_forget(m->master, m);
    ss_rmtree(data);
    return !plat_exists(data);
}

typedef struct { LONG text, base, local, lowbase, lowlocal; } Nums;
static BOOL nums_fn(void *ud, const PInfo *pi)
{
    Nums *n = (Nums *)ud;
    LONG v = 0, i;
    for (i = 0; i < 6; i++) {
        if (pi->name[i] < '0' || pi->name[i] > '9') return TRUE;
        v = v * 10 + pi->name[i] - '0';
    }
    if (!ab_stricmp(pi->name + 6, ".base")) { if (v > n->base) n->base = v; if (!n->lowbase || v < n->lowbase) n->lowbase = v; }
    if (!ab_stricmp(pi->name + 6, ".text") && v > n->text) n->text = v;
    if (!ab_stricmp(pi->name + 6, ".local")) { if (v > n->local) n->local = v; if (!n->lowlocal || v < n->lowlocal) n->lowlocal = v; }
    return TRUE;
}

static BOOL numbers(const char *data, char *dir, Nums *n)
{
    memset(n, 0, sizeof(*n));
    ab_join(dir, AB_PATHLEN, data, SS_STATEDIR);
    return !plat_exists(dir) || !plat_scandir(dir, nums_fn, n);
}

static void pair(const char *dir, LONG v, const char *ext, char *buf, ULONG size)
{
    char n[24];
    snprintf(n, sizeof(n), "%06lu.%s", (unsigned long)v, ext);
    ab_join(buf, size, dir, n);
}

void st_textof(const char *base, char *buf, ULONG size)
{
    ULONG l;
    ab_strlcpy(buf, base, size);
    l = strlen(buf);
    if (l > 5) strcpy(buf + l - 4, "text");
}

LONG st_find(const char *data, char *base, char *local, ULONG size, Report *rep)
{
    char dir[AB_PATHLEN];
    Nums n;
    if (!numbers(data, dir, &n)) { rep_msg(rep, RL_ERROR, GS(MSG_CANNOT_READ), dir); return -1; }
    if (!n.base) return 0;
    pair(dir, n.base, "base", base, size);
    pair(dir, n.base, "local", local, size);
    if (!plat_exists(local)) {        /* never from a crash: would make files look new or deleted */
        rep_msg(rep, RL_ERROR, GS(MSG_IS_MISSING_THE_STATE_OF_THE), local);
        return -1;
    }
    return 1;
}

BOOL st_install(const char *data, const char *base, const char *local, const char *text, Report *rep)
{
    char dir[AB_PATHLEN], tmp[AB_PATHLEN], to[AB_PATHLEN];
    Nums n;
    LONG v, keep = 0;
    BOOL ok = numbers(data, dir, &n) && plat_mkdir(dir);
    if (ok && base) {
        keep = (n.base > n.local ? n.base : n.local) + 1;
        if (n.text >= keep) keep = n.text + 1;             /* never pair up with one left by a crash */
        ab_join(tmp, sizeof(tmp), dir, "tmp");
        if (text && plat_exists(text)) {
            pair(dir, keep, "text", to, sizeof(to));
            ok = ss_copyfile(text, tmp) && plat_rename(tmp, to);
        }
        pair(dir, keep, "local", to, sizeof(to));
        ok = ok && ss_copyfile(local, tmp) && plat_rename(tmp, to);
        pair(dir, keep, "base", to, sizeof(to));
        ok = ok && ss_copyfile(base, tmp) && plat_rename(tmp, to);
    }
    if (!ok) { rep_msg(rep, RL_ERROR, GS(MSG_CANNOT_SAVE_THE_STATE_OF_THIS_2), dir); return FALSE; }
    /* the older ones: lowest first, .base before .local */
    for (v = n.lowbase; v && v <= n.base; v++) {
        pair(dir, v, "base", to, sizeof(to));
        if (v != keep && plat_exists(to) && !plat_delete(to)) ok = FALSE;
    }
    for (v = n.lowlocal; ok && v && v <= n.local; v++) {
        pair(dir, v, "local", to, sizeof(to));
        if (v != keep && plat_exists(to)) plat_delete(to);
    }
    for (v = n.lowlocal ? n.lowlocal : 1; ok && v <= n.text; v++) {
        pair(dir, v, "text", to, sizeof(to));
        if (v != keep && plat_exists(to)) plat_delete(to);
    }
    if (!ok && !base) rep_msg(rep, RL_ERROR, GS(MSG_CANNOT_REMOVE_THE_OLD_STATE_IN), dir);
    return ok || base != NULL;
}

/* $SetupSyncRevision, for scripts.  Only a copy: what goes wrong here changes
 * nothing, and ss_prepare() puts it right the next time. */
void ss_revvar(const char *sys, const char *data)
{
    char *t = (char *)mem_alloc(3 * AB_PATHLEN), *base = t + AB_PATHLEN, *local = base + AB_PATHLEN;
    char text[16], old[16];
    ULONG rev = 0;
    LONG have, n = 0;
    Nums nums;
    PInfo pi;                                           /* the drawer: it keeps its date */
    PFile *f;
    if (!t) return;
    if (!numbers(data, t, &nums)) goto out;
    have = nums.base ? st_find(data, base, local, AB_PATHLEN, NULL) : 0;
    if (have < 0 || (have && !ss_revof(base, &rev, NULL))) goto out;
    snprintf(text, sizeof(text), "%lu", (unsigned long)rev);
    ab_join(t, AB_PATHLEN, sys, SS_VARDIR);
    if (!plat_examine(t, &pi) || pi.type != REC_DIR) goto out;      /* not a drawer to make: it would be synced */
    ab_join(t, AB_PATHLEN, sys, SS_VARDIR "/" SS_REVVAR);
    if (!have) {
        if (!plat_exists(t) || !plat_delete(t)) pi.type = 0;
    } else {
        if (plat_exists(t) && (f = pf_open(t, PF_READ))) { n = pf_read(f, old, sizeof(old)); pf_close(f); }
        if (n == (LONG)strlen(text) && !memcmp(old, text, n)) pi.type = 0;
        else if ((f = pf_open(t, PF_WRITE))) { pf_write(f, text, strlen(text)); pf_close(f); }
    }
    if (pi.type) {
        ab_join(t, AB_PATHLEN, sys, SS_VARDIR);
        plat_setmeta(t, pi.prot, pi.comment, &pi.date, pi.uid, pi.gid);
    }
    plat_envvar(sys, SS_REVVAR, have ? text : NULL);
out:
    mem_free(t);
}

BOOL ss_clock(char *text)
{
    ABDate now;
    plat_now(&now);
    ab_datestr(&now, text, 24);
    text[16] = 0;                                        /* no seconds */
    return strtoul(text, NULL, 10) >= CLK_MINYEAR;
}
