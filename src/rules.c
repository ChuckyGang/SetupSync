/*
 * rules.c - what happens to a path on this machine (docs/DESIGN.md 5),
 * and the machine's settings, SYS:S/SetupSync/Machine (docs/FORMAT.md).
 *
 * Strongest first:
 *   1  never, on any machine
 *   2  "Never" paths of this machine
 *   3  the settings groups: not synced unless the machine says so
 *   4  "Ask": the rest of the settings and startup files
 *   5  everything else is synced
 */
#include "ss.h"
#include "locale_support.h"

static const char *const always[] = {
    SS_DATADIR, SS_OLDDATA, SS_VARDIR "/" SS_REVVAR, "T", "Trashcan", "Trashcan.info", "Disk.info", ".backdrop", "#?/IconSwapGlow.undo#?", "IconSwapGlow.undo#?", NULL
};

/* Paths, or patterns on the whole path. */
#define PRE "Prefs/Env-Archive/"
static const char *const g_screen[]   = { "Devs/Monitors", "Devs/system-configuration", PRE "Sys/screenmode.prefs", PRE "Sys/overscan.prefs", NULL };
static const char *const g_rtg[]      = { "Devs/Picasso96Settings", "Libs/Picasso96", PRE "Picasso96", NULL };
static const char *const g_ahi[]      = { "Devs/AHI", "Devs/AudioModes", PRE "Sys/ahi#?", NULL };
static const char *const g_network[]  = { "Devs/NetInterfaces", "Devs/Internet", "Devs/iSCSI.config", "S/Network-Startup", "S/PPP-Configurations",
                                          PRE "HOST", PRE "USER", NULL };
static const char *const g_cpu[]      = { "Libs/680#?.library", "Libs/ppc.library", "Libs/warp#?.library", PRE "MMU-Configuration", NULL };
static const char *const g_drives[]   = { "Devs/DOSDrivers", NULL };
static const char *const g_startup[]  = { "S/#?Startup#?", "S/MultiBoot#?.cfg", NULL };
static const char *const g_printer[]  = { PRE "Sys/printer#?", PRE "Sys/postscript#?", NULL };
static const char *const g_look[]     = { PRE "Sys/font.prefs", PRE "Sys/palette.prefs", PRE "Sys/pointer.prefs", PRE "Sys/wbpattern.prefs",
                                          PRE "Sys/workbench.prefs", PRE "Sys/wbconfig.prefs", PRE "Sys/screengadgets.prefs", PRE "Sys/reaction.prefs", NULL };
static const char *const g_language[] = { PRE "Sys/locale.prefs", PRE "Sys/input.prefs", NULL };

const Group ss_groups[] = {
    { "Screenmodes", "screenmode, overscan, monitors", "Screenmodes, monitors",       g_screen },
    { "RTG",         "graphics card settings", "Graphics card (RTG)",               g_rtg },
    { "AHI",         "sound", "AHI (sound)",                                g_ahi },
    { "Network",     "TCP/IP, iSCSI; may hold passwords", "Network",    g_network },
    { "CPU",         "680x0 libraries, MMU", "CPU libraries, MMU",                 g_cpu },
    { "Drives",      "DOSDrivers", "Mounted drives",                           g_drives },
    { "Startup",     "startup files whole; else line by line", "Whole startup files",       g_startup },
    { "Printer",     "printer", "Printer",                              g_printer },
    { "Look",        "fonts, colours, pointer, backdrop", "Fonts, colours, pointer",    g_look },
    { "Language",    "locale, keyboard", "Language, keyboard",                     g_language },
    { "Icons",       "changed icons; new ones still come", "Changed icons",   NULL },
    { NULL, NULL, NULL, NULL }
};

static const char *const ask[] = { "Prefs/Env-Archive", "S", "WBStartup", NULL };

static Machine cur;
static BOOL    everything, grounding, kitting;

/* ---- what this machine ignores: S/SetupSync/Kits/<name>.cat --------------------------- */
typedef struct { char *path; UBYTE dir, kit; } KitPath;
static KitPath *kp;
static LONG     nkp, maxkp, nkits;
static char     kitname[MAXKITS][KIT_LEN];

void ss_kits_free(void)
{
    while (nkp) mem_free(kp[--nkp].path);
    if (kp) mem_free(kp);
    kp = NULL; maxkp = nkits = 0;
}

typedef struct { const char *ext; BOOL ok; } Names;
static BOOL kit_fn(void *ud, const PInfo *pi)
{
    Names *n = (Names *)ud;
    ULONG l = strlen(pi->name);
    if (pi->type != REC_FILE || l < 5 || ab_stricmp(pi->name + l - 4, n->ext)) return TRUE;
    if (nkits == MAXKITS || l - 4 >= KIT_LEN) { n->ok = FALSE; return FALSE; }
    ab_strlcpy(kitname[nkits++], pi->name, l - 3);
    return TRUE;
}

/* A list is written anew as .new, the old one is kept as .old until that has
 * its name: a crash never leaves the machine without a list. */
static void list_path(const char *data, const char *name, const char *ext, char *buf) { char d[AB_PATHLEN]; ab_join(d, sizeof(d), data, SS_KITDIR); snprintf(buf, AB_PATHLEN, "%s/%s%s", d, name, ext); }
static void settle(const char *data, const char *name)
{
    char cat[AB_PATHLEN], old[AB_PATHLEN], neu[AB_PATHLEN];
    list_path(data, name, ".cat", cat); list_path(data, name, ".old", old); list_path(data, name, ".new", neu);
    if (!plat_exists(cat) && plat_exists(old)) plat_rename(old, cat);
    if (!plat_exists(cat)) return;
    if (plat_exists(old)) plat_delete(old);
    if (plat_exists(neu)) plat_delete(neu);
}

/* The names of the lists, those with ext; FALSE: too many, or it cannot be read. */
static BOOL list_names(const char *data, const char *ext)
{
    char dir[AB_PATHLEN];
    Names n;
    n.ext = ext; n.ok = TRUE;
    nkits = 0;
    ab_join(dir, sizeof(dir), data, SS_KITDIR);
    return !plat_exists(dir) || (!plat_scandir(dir, kit_fn, &n) && n.ok);
}

static BOOL unignore_one(const char *data, const char *name, char **paths, LONG n, ULONG *gone, Report *rep)
{
    char *t = (char *)mem_alloc(3 * AB_PATHLEN), *cat = t, *old = t + AB_PATHLEN, *neu = old + AB_PATHLEN;
    SCat *c = (SCat *)mem_alloc(2 * sizeof(SCat));
    SRec *r = (SRec *)mem_alloc(sizeof(SRec));
    SHdr h;
    LONG i, rc = -1;
    ULONG left = 0, out_n = 0;
    BOOL ok = FALSE;
    if (!t || !c || !r) { rep_msg(rep, RL_ERROR, GS(MSG_OUT_OF_MEMORY)); goto out; }
    list_path(data, name, ".cat", cat); list_path(data, name, ".old", old); list_path(data, name, ".new", neu);
    if (!sc_open(&c[0], cat, &h)) { rep_msg(rep, RL_ERROR, GS(MSG_THE_IGNORE_PACK_CANNOT_BE_READ)); goto out; }
    ok = sc_create(&c[1], neu, &h);
    while (ok && (rc = sc_next(&c[0], r)) == 1) {
        ULONG l = strlen(r->path);
        BOOL out = FALSE;
        for (i = 0; i < n && !out; i++) {
            ULONG k = strlen(paths[i]);
            if (!ab_strnicmp(r->path, paths[i], k) && (!r->path[k] || r->path[k] == '/')) out = TRUE;
            else if (r->type == REC_DIR && !ab_strnicmp(paths[i], r->path, l) && paths[i][l] == '/') r->flags |= SRF_OUT;       /* no longer all in it */
        }
        if (out) { out_n++; continue; }
        if (!(r->flags & SRF_OUT)) left++;
        ok = sc_put(&c[1], r);
    }
    ok = ok && !rc && sc_finish(&c[1]);
    sc_close(&c[0]);
    ok = ok && plat_rename(cat, old) && (left ? plat_rename(neu, cat) : plat_delete(neu));
    if (ok) { plat_delete(old); *gone += out_n; }
    else rep_msg(rep, RL_ERROR, GS(MSG_CANNOT_WRITE_THE_IGNORE_PACK_IT));
out:
    if (c) { sc_close(&c[0]); sc_close(&c[1]); mem_free(c); }
    if (t) { if (!ok) settle(data, name); mem_free(t); }
    if (r) mem_free(r);
    return ok;
}

BOOL ss_unignore(const char *data, char **paths, LONG n, Report *rep)
{
    LONG i;
    ULONG gone = 0;
    BOOL ok = ss_kits_load(data) && nkits;
    if (!ok) { rep_msg(rep, RL_ERROR, GS(MSG_THE_IGNORE_PACK_CANNOT_BE_READ)); return FALSE; }
    for (i = 0; ok && i < nkits; i++) ok = unignore_one(data, kitname[i], paths, n, &gone, rep);
    if (ok) rep_msg(rep, RL_INFO, GS(MSG_FILES_AND_DRAWERS_ARE_NOT), (unsigned long)gone);
    return ok;
}

/* FALSE: one cannot be read.  Then nothing may be synced: what is in it would be sent. */
BOOL ss_kits_load(const char *data)
{
    char dir[AB_PATHLEN], path[AB_PATHLEN];
    SCat *c = (SCat *)mem_alloc(sizeof(SCat));
    SRec *r = (SRec *)mem_alloc(sizeof(SRec));
    SHdr h;
    LONG i, k, gap, rc;
    BOOL ok = c && r;
    ss_kits_free();
    settle(data, SS_IGNORED);
    if (list_names(data, ".old")) for (i = 0; i < nkits; i++) settle(data, kitname[i]);
    ab_join(dir, sizeof(dir), data, SS_KITDIR);
    ok = list_names(data, ".cat") && ok;
    for (i = 0; ok && i < nkits; i++) {
        snprintf(path, sizeof(path), "%s/%s.cat", dir, kitname[i]);
        if (!sc_open(c, path, &h)) { ok = FALSE; break; }
        while ((rc = sc_next(c, r)) == 1) {
            if (r->flags || !ab_strnicmp(r->path, SS_OLDDATA "/", sizeof(SS_OLDDATA))) continue;
            if (nkp == maxkp) {
                KitPath *n = (KitPath *)mem_alloc((ULONG)(maxkp + 256) * sizeof(KitPath));
                if (!n) { rc = -1; break; }
                if (kp) { memcpy(n, kp, (ULONG)nkp * sizeof(KitPath)); mem_free(kp); }
                kp = n; maxkp += 256;
            }
            if (!(kp[nkp].path = ab_strdup(r->path))) { rc = -1; break; }
            kp[nkp].dir = r->type == REC_DIR; kp[nkp++].kit = (UBYTE)i;
        }
        sc_close(c);
        if (rc < 0) ok = FALSE;
    }
    if (nkits > 1)                                      /* each one is in order by itself */
        for (gap = nkp / 2; gap; gap /= 2)
            for (i = gap; i < nkp; i++) {
                KitPath t = kp[i];
                for (k = i; k >= gap && ss_pathcmp(kp[k - gap].path, t.path) > 0; k -= gap) kp[k] = kp[k - gap];
                kp[k] = t;
            }
    if (c) mem_free(c);
    if (r) mem_free(r);
    return ok;
}

/* Is something below this drawer ignored? */
BOOL ss_kit_below(const char *path)
{
    LONG i;
    ULONG l = strlen(path);
    for (i = 0; i < nkp; i++) if (!ab_strnicmp(kp[i].path, path, l) && kp[i].path[l] == '/') return TRUE;
    return FALSE;
}

LONG ss_kits(void) { return nkits; }
const char *ss_kitname(LONG i) { return kitname[i]; }

/* The list a path is in, or in a drawer of: its number, or -1. */
LONG ss_in_kit(const char *path) { return ss_in_this_kit(path, -1); }
LONG ss_in_this_kit(const char *path, LONG kit)
{
    char b[AB_PATHLEN];
    ULONG l, full = strlen(path);
    if (!nkp) return -1;
    ab_strlcpy(b, path, sizeof(b));
    for (l = full; l; ) {
        LONG lo = 0, hi = nkp - 1;
        while (lo <= hi) {
            LONG m = (lo + hi) / 2;
            int c = ss_pathcmp(kp[m].path, b);
            if (!c) {
                while (m && !ss_pathcmp(kp[m - 1].path, b)) m--;      /* more lists may have it */
                for (; m < nkp && !ss_pathcmp(kp[m].path, b); m++)
                    if ((l == full || kp[m].dir) && (kit < 0 || kp[m].kit == kit)) return kp[m].kit;
                break;
            }
            if (c < 0) lo = m + 1; else hi = m - 1;
        }
        while (l && b[l - 1] != '/') l--;
        if (l) l--;
        b[l] = 0;
    }
    return -1;
}


static BOOL is_in(const char *w, const char *path)
{
    ULONG l = strlen(w);
    if (pat_is_wild(w)) return pat_match(w, path);
    if (l && w[l - 1] == '/') l--;
    return l && !ab_strnicmp(path, w, l) && (!path[l] || path[l] == '/');
}

/* What the disk package this system came from says an update must not touch. */
static char pk[PK_IGNORES][PK_PATH];
static LONG npk;
static BOOL from_pk;             /* this system only fetches: who made the package has answered */
static void pk_add(const char *path) { ab_strlcpy(pk[npk++], path, PK_PATH); }
static BOOL in_pk(const char *path)
{
    LONG i;
    for (i = 0; i < npk; i++) if (is_in(pk[i], path)) return TRUE;
    return FALSE;
}

/* On this machine's "Never touch" list, or on its disk package's? */
BOOL ss_is_never(const char *path)
{
    LONG i;
    if (in_pk(path)) return TRUE;
    for (i = 0; i < cur.nnever; i++) if (is_in(cur.never[i], path)) return TRUE;
    return FALSE;
}

LONG ss_mode(const char *path)
{
    LONG i, k;
    /* A ground install has ALL files, and a new machine gets them all; only the
     * program's own data (the first two) says which machine this is. */
    for (i = 0; always[i]; i++) if (is_in(always[i], path)) return i < 2 ? MODE_NEVER : grounding ? MODE_LOCAL : everything ? MODE_SYNC : MODE_NEVER;
    if (everything) return MODE_SYNC;
    if (nkp && ss_in_kit(path) >= 0) return grounding || kitting ? MODE_LOCAL : MODE_NEVER;
    for (i = 0; i < cur.nnever; i++) if (is_in(cur.never[i], path)) return grounding ? MODE_LOCAL : MODE_NEVER;
    if (npk && in_pk(path)) return MODE_NEVER;
    for (i = 0; ss_groups[i].name; i++) {
        if (!ss_groups[i].paths) continue;
        for (k = 0; ss_groups[i].paths[k]; k++)
            if (is_in(ss_groups[i].paths[k], path)) return (cur.share & (1UL << i)) ? MODE_SYNC : MODE_LOCAL;
    }
    for (i = 0; ask[i]; i++) if (path[strlen(ask[i])] && is_in(ask[i], path)) return from_pk ? MODE_SYNC : MODE_ASK;
    if (!(cur.share & (1UL << SS_GROUP_ICONS)) && pat_match("#?.info", path)) return MODE_ONCE;
    return MODE_SYNC;
}

BOOL ss_from_package(void) { return from_pk; }

void ss_rules_package(const char *master)
{
    npk = 0;
    from_pk = master[0] && ms_package_info(master, NULL, pk_add) > 0;
}

void ss_rules(const Machine *m, BOOL all)
{
    if (m) {
        cur = *m;
        ss_rules_package(m->master);
    }
    everything = all;
    grounding = kitting = FALSE;
}
void ss_rules_kit(void) { kitting = TRUE; }
void ss_rules_ground(void) { grounding = TRUE; }
BOOL ss_rules_all(void) { return everything; }

LONG mc_group(const char *name)
{
    LONG i;
    for (i = 0; ss_groups[i].name; i++) if (!ab_stricmp(ss_groups[i].name, name)) return i;
    return -1;
}

void mc_init(Machine *m)
{
    memset(m, 0, sizeof(*m));
    m->share = 1UL << SS_GROUP_ICONS;                 /* icons are synced, settings are not */
}

void mc_package(Machine *m)
{
    PkInfo p;
    if (ms_package_info(m->master, &p, NULL) > 0 && p.groups) m->share = p.share;
}

BOOL mc_noclock(const Machine *m)
{
    PkInfo p;
    if (!m->master[0] || ms_package_info(m->master, &p, NULL) <= 0) return FALSE;
    return m->clock ? m->clock == CK_IGNORE : p.noclock;
}

BOOL mc_setname(Machine *m, const char *name)
{
    ULONG l = strlen(name);
    const char *p;
    if (!l || l > 31) return FALSE;
    for (p = name; *p; p++) if (*p == '/' || *p == ':' || *p == '\n') return FALSE;
    if (ab_stricmp(m->name, name)) m->id[0] = 0;       /* another machine now */
    ab_strlcpy(m->name, name, sizeof(m->name));
    return TRUE;
}

BOOL mc_never(Machine *m, const char *path)
{
    LONG i;
    ULONG l;
    const char *p = path;
    if (!ab_strnicmp(p, "SYS:", 4)) p += 4;
    l = strlen(p);
    if (!l || l >= sizeof(m->never[0]) || m->nnever >= MAXNEVER) return FALSE;
    for (i = 0; i < m->nnever; i++) if (!ab_stricmp(m->never[i], p)) return TRUE;
    ab_strlcpy(m->never[m->nnever++], p, sizeof(m->never[0]));
    if (l > 1 && p[l - 1] == '/') m->never[m->nnever - 1][l - 1] = 0;
    return TRUE;
}

BOOL mc_allow(Machine *m, const char *path)
{
    LONG i;
    if (!ab_strnicmp(path, "SYS:", 4)) path += 4;
    for (i = 0; i < m->nnever; i++)
        if (!ab_stricmp(m->never[i], path)) {
            for (m->nnever--; i < m->nnever; i++) strcpy(m->never[i], m->never[i + 1]);
            return TRUE;
        }
    return FALSE;
}

/* 1 = read, 0 = there is none, -1 = cannot be read */
LONG mc_load(Machine *m, const char *data)
{
    char path[AB_PATHLEN], *text, *p;
    PFile *f;
    LONG n, size;
    mc_init(m);
    web_at(data);
    ab_join(path, sizeof(path), data, "Machine");
    if (!plat_exists(path)) {                 /* stopped while it was being saved */
        ab_join(path, sizeof(path), data, "Machine.old");
        if (!plat_exists(path)) return 0;
    }
    f = pf_open(path, PF_READ);
    size = f ? pf_size(f) : -1;
    text = size > 0 && size < 100000 ? (char *)mem_alloc((ULONG)size + 1) : NULL;
    n = text ? pf_read(f, text, size) : -1;
    if (f) pf_close(f);
    if (n != size || size <= 0) { if (text) mem_free(text); return -1; }
    for (p = text; *p; ) {
        char *e = p, *v, *next;
        while (*e && *e != '\n') e++;
        next = *e ? e + 1 : e;
        *e = 0;
        ab_trim(p);
        v = ab_strchr(p, '=');
        if (*p != ';' && v) {
            *v++ = 0;
            ab_trim(p); ab_trim(v);
            if (!ab_stricmp(p, "Name")) ab_strlcpy(m->name, v, sizeof(m->name));
            else if (!ab_stricmp(p, "Description")) ab_strlcpy(m->desc, v, sizeof(m->desc));
            else if (!ab_stricmp(p, "Id")) ab_strlcpy(m->id, v, sizeof(m->id));
            else if (!ab_stricmp(p, "Master")) ab_strlcpy(m->master, v, sizeof(m->master));
            else if (!ab_stricmp(p, "Dates")) m->today = !ab_stricmp(v, "Today");
            else if (!ab_stricmp(p, "Clock")) m->clock = !ab_stricmp(v, "Ignore") ? CK_IGNORE : CK_ASK;
            else if (!ab_stricmp(p, "Never")) { if (!mc_never(m, v)) { mem_free(text); return -1; } }   /* never forget one */
            else if (!ab_stricmp(p, "Sync") || !ab_stricmp(p, "NoSync")) {
                LONG g = mc_group(v);
                if (g >= 0) { if (p[0] == 'S' || p[0] == 's') m->share |= 1UL << g; else m->share &= ~(1UL << g); }
            }
        }
        p = next;
    }
    mem_free(text);
    return m->name[0] ? 1 : -1;
}

static void put(BFile *b, const char *key, const char *v)
{
    bf_put(b, key, strlen(key));
    bf_put(b, "=", 1);
    bf_put(b, v, strlen(v));
    bf_put(b, "\n", 1);
}

BOOL mc_save(Machine *m, const char *data)
{
    char path[AB_PATHLEN], tmp[AB_PATHLEN], old[AB_PATHLEN];
    BFile b;
    LONG i;
    if (!m->id[0]) {
        ABDate d;
        plat_now(&d);
        snprintf(m->id, sizeof(m->id), "%08lx", (unsigned long)(ab_crc32(ab_crc32(0, &d, sizeof(d)), m->name, strlen(m->name)) ^ (ULONG)(IPTR)&b));
    }
    pl_mkparent(data);
    if (!plat_mkdir(data)) return FALSE;
    ab_join(path, sizeof(path), data, "Machine");
    ab_join(tmp, sizeof(tmp), data, "Machine.new");
    ab_join(old, sizeof(old), data, "Machine.old");
    if (!bf_open(&b, tmp, PF_WRITE, 2048)) return FALSE;
    put(&b, "Name", m->name);
    put(&b, "Description", m->desc);
    put(&b, "Id", m->id);
    put(&b, "Master", m->master);
    put(&b, "Dates", m->today ? "Today" : "Original");
    if (m->clock) put(&b, "Clock", m->clock == CK_IGNORE ? "Ignore" : "Ask");
    for (i = 0; ss_groups[i].name; i++) put(&b, (m->share & (1UL << i)) ? "Sync" : "NoSync", ss_groups[i].name);
    for (i = 0; i < m->nnever; i++) put(&b, "Never", m->never[i]);
    if (!bf_close(&b)) return FALSE;
    if (plat_exists(path)) {
        if (plat_exists(old) && !plat_delete(old)) return FALSE;
        if (!plat_rename(path, old)) return FALSE;
    }
    return plat_rename(tmp, path);
}

/* The Workbench version of the installation in sys (which need not be the
 * running one), e.g. 45 and 3, from Libs/version.library.  0 = unknown. */
LONG ss_osversion(const char *sys, LONG *minor)
{
    char path[AB_PATHLEN], b[2048];
    PFile *f;
    LONG n, i;
    *minor = 0;
    ab_join(path, sizeof(path), sys, "Libs/version.library");
    f = pf_open(path, PF_READ);
    if (!f) return 0;
    n = pf_read(f, b, sizeof(b) - 1);
    pf_close(f);
    if (n < 0) return 0;
    b[n] = 0;
    for (i = 0; i + 10 < n; i++)
        if (!memcmp(b + i, "version ", 8) && b[i + 8] >= '0' && b[i + 8] <= '9') {
            char *e;
            LONG v = (LONG)strtoul(b + i + 8, &e, 10);
            if (*e == '.') *minor = (LONG)strtoul(e + 1, NULL, 10);
            return v;
        }
    return 0;
}
