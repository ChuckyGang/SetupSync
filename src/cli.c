/*
 * cli.c - the Shell interface.
 */
#ifdef AMIBACKUP_HOST
#include "amiga_compat.h"
#include <dos/rdargs.h>
#else
#include <exec/types.h>
#include <dos/dos.h>
#include <dos/rdargs.h>
#include <proto/dos.h>
#endif

#include "ss.h"
#include "cli.h"

#include "version.h"
#include "locale_support.h"

#define TEMPLATE "STATUS/S,PUBLISH/S,UPDATE/S,UNDO/S,RESUME/S,HISTORY/S,VERIFY/S,UNLOCK/S,LIST/K," \
                 "MASTER/K,MACHINE/K,SYS/K,DATA/K,COMMENT/K,SKIP/K,ONLY/K,CONFLICT/K,PREVIEW/S,YES/S," \
                 "MANYDELETES/S,FORCE/S,FULL/S,XPK/K,SETUP/S,DEPLOY/S,TO/K,STARTER/S,DESCRIPTION/K,NEVER/K,ALLOW/K,SYNC/K,NOSYNC/K,TAKEOUT/K,PUTBACK/K,GROUND/S,DIFF/S,IGNORE/S,ROLLBACK/K,ALL/S,UNIGNORE/K,WHOLE/K,DATES/K,CLOCK/K,USER/K,PASSWORD/K,HELP/S"
enum { A_STATUS, A_PUBLISH, A_UPDATE, A_UNDO, A_RESUME, A_HISTORY, A_VERIFY, A_UNLOCK, A_LIST,
       A_MASTER, A_MACHINE, A_SYS, A_DATA, A_COMMENT, A_SKIP, A_ONLY, A_CONFLICT, A_PREVIEW, A_YES,
       A_MANY, A_FORCE, A_FULL, A_XPK, A_SETUP, A_DEPLOY, A_TO, A_STARTER, A_DESC, A_NEVER, A_ALLOW, A_SYNC, A_NOSYNC, A_TAKEOUT, A_PUTBACK, A_GROUND, A_DIFF, A_IGNORE, A_ROLLBACK, A_ALL, A_UNIGNORE, A_WHOLE, A_DATES, A_CLOCK, A_USER, A_PASS, A_HELP, A_COUNT };

static void outf(const char *fmt, ...)
{
    char buf[AB_PATHLEN + 200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    plat_puts(buf);
}

void cli_usage(void)
{
    outf("%s (%s) - keeps the software on several Amigas the same\n%s\n\n", SETUPSYNC_VERTITLE, SetupSync_BuildStamp, SETUPSYNC_URL);
    outf("SetupSync [SYS=<partition>]         the window\n"
         "SetupSync SETUP MACHINE=<name> MASTER=<directory> [DESCRIPTION=<text>]\n"
         "    [NEVER=<paths>] [ALLOW=<paths>]   never touch these, or do again\n"
         "    [SYNC=<groups>] [NOSYNC=<groups>] settings, see SetupSync SETUP\n"
         "    [DATES=ORIGINAL|TODAY]            of the files written here, also with DEPLOY\n"
         "    [CLOCK=IGNORE|ASK]                a wrong clock, on a system from a disk package\n"
         "    [USER=<name> PASSWORD=<word>]     for a disk package on the web, also with DEPLOY\n"
         "SetupSync STATUS                    what differs\n"
         "SetupSync PUBLISH [COMMENT=<text>]  send this machine's changes to the master\n"
         "SetupSync UPDATE                    fetch what the others changed\n"
         "SetupSync ROLLBACK=<revision> [ALL] make this machine as in that revision; ALL: the\n"
         "                                    master too, the others follow with UPDATE\n"
         "SetupSync UNDO [FORCE]              take back the last thing done to this machine\n"
         "SetupSync RESUME                    finish an update that was interrupted\n"
         "SetupSync HISTORY | VERIFY | UNLOCK\n"
         "SetupSync PUBLISH GROUND            start the master over: ALL files of this machine,\n"
         "                                    the ground install that all changes build on\n"
         "SetupSync DEPLOY TO=<partition> MACHINE=<name> MASTER=<directory> [GROUND]\n"
         "                                    install it on an empty partition, then all changes\n"
         "                                    since; GROUND: without them (UPDATE fetches them later)\n"
         "SetupSync DEPLOY TO=<partition> MASTER=<disk package>   the same, from a disk package\n");
    outf("SetupSync TAKEOUT=<what>            take files out of the master; no machine loses them\n"
         "SetupSync PUTBACK=<what>            put them in again\n"
         "SetupSync DIFF                      what this machine has and the master does not\n"
         "SetupSync IGNORE                    make that the machine's own: not synced any more,\n"
         "                                    nothing is copied. Again later: adds what is new\n"
         "          WHOLE=<drawers>           with IGNORE: all in them, now and later\n"
         "SetupSync UNIGNORE=<what>           out of the ignore pack again (paths)\n\n");
    outf("PUBLISH and UPDATE show the list first and ask. PREVIEW only shows it, YES does not ask.\n"
         "SKIP=<what>  ONLY=<what>            paths or patterns, separated by |\n"
         "CONFLICT=SKIP|MINE|MASTER|BOTH      files changed on both sides (UPDATE)\n"
         "SYS=<partition>                     another partition than the running one\n"
         "FULL                                read every file, also those that look the same\n");
}

static const char *const chname[] = { "same", "new", "changed", "attributes", "deleted" };

#define V_STATUS  0
#define V_PUBLISH 1
#define V_UPDATE  2
#define V_DIFF    3
typedef struct {
    LONG  view;
    const Pick *p;
    BOOL  starter;
    ULONG in, out, clash, unread, deleted, left, toolong, here, asks, first;
    ABQ   bytes;
} Show;

static void line(const char *mark, const char *what, const Diff *d, const SRec *r)
{
    char size[24];
    size[0] = 0;
    if (r && r->type == REC_FILE) { size[0] = ' '; size[1] = '('; ab_sizestr(r->size, size + 2, sizeof(size) - 4); ab_strlcat(size, ")", sizeof(size)); }
    else if (r && r->type == REC_DIR) strcpy(size, " (drawer)");
    outf("%s %-10s %s%s\n", mark, what, d->path, size);
}

/* What will happen (PUBLISH, UPDATE) or what differs (STATUS). */
static BOOL show(void *ud, const Diff *d)
{
    Show *t = (Show *)ud;
    LONG a = t->view == V_PUBLISH ? ss_act_publish(t->p, d) : t->view == V_UPDATE ? ss_act_update(t->p, d) : ACT_NO;
    if (d->scan) t->here++;
    if (t->view == V_DIFF) {
        LONG f = ss_own_found(d);
        const SRec *now = d->own ? d->own : d->scan;
        if (!f) return TRUE;
        if (ss_picked(t->p->skip, t->p->nskip, d->path) || ((t->p->nonly || f == 2) && !ss_picked(t->p->only, t->p->nonly, d->path))) { t->left++; if (f == 2) line("!", "conflict", d, now); return TRUE; }
        t->out++;
        if (now->type == REC_FILE) t->bytes += now->size;
        line("+", d->starter || d->master ? "changed" : "new", d, now);
        return TRUE;
    }
    if (t->view != V_STATUS) {
        if (a == ACT_LONG) { t->toolong++; line("-", "too long", d, d->master); return TRUE; }
        if (a == ACT_NO) {
            if (d->dir == DIR_CONFLICT || d->dir == DIR_DIFFERS) {
                t->clash++;
                if (t->view == V_UPDATE) line("!", d->dir == DIR_DIFFERS ? "differs" : "conflict", d, NULL);
            } else if (t->starter && ss_is_starter(t->p, d)) {
                const SRec *now = d->own ? d->own : d->scan;
                if (!ss_same(d->starter, now)) { t->first++; line("*", "starter", d, now); if (now->type == REC_FILE) t->bytes += now->size; }
            } else if (t->starter && !d->master && d->starter && !d->own && !d->scan) { t->first++; line("*", "not any more", d, NULL); }
            else if (d->dir == (t->view == V_PUBLISH ? DIR_OUT : DIR_IN)) {
                t->left++;
                if (d->mode == MODE_ASK) { t->asks++; line(".", chname[t->view == V_PUBLISH ? d->here : d->there], d, d->scan ? d->scan : d->master); }
            }
            return TRUE;
        }
        if (t->view == V_PUBLISH) {
            t->out++;
            if (d->here == CH_DELETED) t->deleted++;
            else if (d->scan && d->here != CH_ATTR) t->bytes += d->scan->size;
            line(">", chname[d->here], d, d->scan);
            return TRUE;
        }
        t->in++;
        if (a == ACT_MINE) { line("=", "keep mine", d, d->scan); return TRUE; }
        if (!d->master) t->deleted++;
        else t->bytes += d->master->size;
        line("<", a == ACT_BOTH ? "both" : !d->master ? "deleted" : !d->scan ? "new" : d->there == CH_ATTR ? "attributes" : "changed", d, d->master);
        return TRUE;
    }
    switch (d->dir) {
    case DIR_OUT:
        if (d->mode == MODE_ASK) { t->asks++; line(".", chname[d->here], d, d->scan); }
        else { t->out++; line(">", chname[d->here], d, d->scan); }
        break;
    case DIR_IN:
        if (d->mode == MODE_ASK) { t->asks++; line(".", chname[d->there], d, d->master); }
        else { t->in++; line("<", chname[d->there], d, d->master); }
        break;
    case DIR_DIFFERS:    t->clash++;  line("?", "differs", d, NULL); break;
    case DIR_UNREADABLE: t->unread++; line("-", "unreadable", d, NULL); break;
    case DIR_CONFLICT:   t->clash++;
        outf(GS(MSG_HERE_MASTER), "conflict", d->path, chname[d->here], chname[d->there]);
        break;
    default: break;
    }
    return TRUE;
}

/* The changes in startup files; STATUS counts and shows both ways. */
static BOOL show_lines(Sync *s, const Pick *p, LONG way, Show *t)
{
    LineInfo f;
    LONG i, k;
    if (!tx_plan(s, way == V_UPDATE)) return FALSE;
    if (t->view == V_DIFF) {
        for (i = 0; i < tx_count(); i++) {
            BOOL off;
            if (!tx_info(i, &f) || f.whole) continue;
            off = f.kind == LK_INFO || ss_picked(p->skip, p->nskip, f.file) || (p->nonly && !ss_picked(p->only, p->nonly, f.file));
            if (off) t->left++; else t->out++;
            outf("%s %-10s %s: %s\n", off ? "." : "+", "lines", f.file, f.what);
            for (k = 0; k < f.nold + f.nnew; k++) outf("      %s %s\n", k < f.nold ? "-" : "+", tx_line(i, k));
        }
        return TRUE;
    }
    for (i = 0; i < tx_count(); i++) {
        BOOL take;
        if (!tx_info(i, &f)) continue;
        take = t->view != V_STATUS && tx_how(p, i);
        if (take || (t->view == V_STATUS && f.kind == LK_CHANGE)) { if (way == V_UPDATE) t->in++; else t->out++; }
        else if (f.kind == LK_ASK) t->asks++;
        else if (f.kind == LK_CHANGE) t->left++;
        else t->clash++;
        outf("%s %-10s %s: %s\n", take || (t->view == V_STATUS && f.kind == LK_CHANGE) ? way == V_UPDATE ? "<" : ">" : f.kind == LK_CLASH || f.kind == LK_INFO ? "!" : ".",
             "lines", f.file, f.what);
        if (f.whole) continue;
        for (k = 0; k < f.nold + f.nnew; k++) outf("      %s %s\n", k < f.nold ? "-" : "+", tx_line(i, k));
    }
    return TRUE;
}

static BOOL nothing(void *ud, const Diff *d) { (void)ud; (void)d; return TRUE; }
static BOOL look(Sync *s, const Pick *p, LONG view, Show *t)
{
    memset(t, 0, sizeof(*t));
    t->starter = s->starter;
    t->view = view; t->p = p;
    if (view == V_DIFF && !ss_walk(s, nothing, NULL)) return FALSE;       /* shows which startup files the master has */
    return ss_walk(s, show, t) && (view == V_STATUS ? show_lines(s, p, V_UPDATE, t) && show_lines(s, p, V_PUBLISH, t) : show_lines(s, p, view, t));
}

typedef struct { const char *w[MAXPICK]; LONG n; BOOL out, show; } Out;
static BOOL out_fn(void *ud, const SRec *r)
{
    const Out *o = (const Out *)ud;
    BOOL was = (r->flags & SRF_OUT) != 0, is = ss_picked(o->w, o->n, r->path) ? o->out : was;
    LONG i;
    ULONG l = strlen(r->path);
    if (!o->out && was)                                /* the drawers above come back too */
        for (i = 0; i < o->n; i++) if (!pat_is_wild(o->w[i]) && !ab_strnicmp(o->w[i], r->path, l) && o->w[i][l] == '/') is = FALSE;
    if (o->show && is != was) outf("%s %s\n", o->out ? "out " : "back", r->path);
    return is;
}

static LONG list(const char *path, Report *rep)
{
    SCat *c = (SCat *)mem_alloc(sizeof(SCat));
    SRec *r = (SRec *)mem_alloc(sizeof(SRec));
    SHdr h;
    LONG rc = -1;
    if (c && r && sc_open(c, path, &h)) {
        while ((rc = sc_next(c, r)) == 1)
            outf("%lu %08lx %8lu %s%s\n", (unsigned long)r->rev, (unsigned long)r->crc, (unsigned long)r->size, r->path,
                 r->type == REC_DIR ? "/" : "");
        sc_close(c);
    }
    if (rc < 0) rep_msg(rep, RL_ERROR, GS(MSG_THE_FILE_LIST_IS_MISSING_OR), path);
    if (c) mem_free(c);
    if (r) mem_free(r);
    return rc < 0 ? RETURN_ERROR : RETURN_OK;
}

/* "a|b|c" into the list; the text is cut up in place. */
static void split(char *t, const char **to, LONG *n)
{
    while (t && *t && *n < MAXPICK) {
        char *e = t;
        /* a | inside ( ) belongs to a pattern */
        LONG depth = 0;
        while (*e && (*e != '|' || depth)) { if (*e == '(') depth++; if (*e == ')') depth--; e++; }
        if (*e) *e++ = 0;
        ab_trim(t);
        if (*t) to[(*n)++] = t;
        t = e;
    }
}

/* Show, ask, let the user untick more, until yes or no. */
static BOOL agree(Sync *s, Pick *p, LONG view, BOOL preview, BOOL yes, BOOL many, LONG *rc)
{
    const char *verb = view == V_PUBLISH ? GS(MSG_PUBLISH) : view == V_DIFF ? GS(MSG_IT_WAS) : GS(MSG_UPDATE);
    for (;;) {
        Show t;
        char ans[256], size[24];
        BOOL mass;
        if (!look(s, p, view, &t)) { *rc = RETURN_ERROR; return FALSE; }
        ab_sizestr(t.bytes, size, sizeof(size));
        if (view == V_DIFF) outf(GS(MSG_FOUND), (unsigned long)t.out, size);
        else outf(GS(MSG_CHANGES_OF_THEM_DELETIONS), (unsigned long)(t.in + t.out), size, (unsigned long)t.deleted);
        if (t.first) outf(GS(MSG_STARTER_FILES), (unsigned long)t.first);
        if (t.left) outf(GS(MSG_LEFT_OUT), (unsigned long)t.left);
        if (t.asks) outf(GS(MSG_TO_BE_ASKED_FOR_NAME_THEM_IN), (unsigned long)t.asks);
        if (t.clash) outf(view == V_UPDATE ? GS(MSG_CHANGED_ON_BOTH_SIDES_SEE) : GS(MSG_CHANGED_ON_BOTH_SIDES_UPDATE), (unsigned long)t.clash);
        outf("\n");
        *rc = RETURN_OK;
        if (preview) return FALSE;
        if (view == V_DIFF && (!t.out || (p->nwhole && yes))) return TRUE;                     /* only whole drawers */
        if (!(t.in + t.out + t.first)) return view == V_UPDATE;       /* an update still moves the state on */
        mass = ss_mass(t.deleted, t.here);
        if (yes) {
            if (!mass || many) return TRUE;
            rep_msg(s->rep, RL_ERROR, GS(MSG_THAT_ARE_MANY_DELETIONS_IF_IT));
            *rc = RETURN_ERROR;
            return FALSE;
        }
        if (mass) outf(GS(MSG_CAREFUL_MANY_FILES_WILL_BE), view == V_PUBLISH ? GS(MSG_ON_THE_OTHER_MACHINES) : GS(MSG_HERE));
        if (!plat_ask(mass ? GS(MSG_TYPE_DELETE_TO_GO_ON_N_TO_STOP) : GS(MSG_GO_ON_Y_N_OR_WHAT_TO_LEAVE_OUT), ans, sizeof(ans))) {
            rep_msg(s->rep, RL_ERROR, GS(MSG_NOBODY_TO_ASK_USE_YES_OR));
            *rc = RETURN_ERROR;
            return FALSE;
        }
        if (mass ? !strcmp(ans, "DELETE") : !ab_stricmp(ans, "y") || !ab_stricmp(ans, "yes")) return TRUE;
        if (!ans[0] || !ab_stricmp(ans, "n") || !ab_stricmp(ans, "no")) {
            outf(GS(MSG_CANCELLED_NOTHING_WAS_CHANGED), verb);
            *rc = RETURN_WARN;
            return FALSE;
        }
        if (!ab_stricmp(ans, "y") || !ab_stricmp(ans, "yes")) continue;
        if (p->nskip < MAXPICK) { char *k = ab_strdup(ans); if (k) p->skip[p->nskip++] = k; }   /* freed at exit */
        else outf(GS(MSG_TOO_MANY));
    }
}

static BOOL groups(Machine *m, char *t, BOOL on, Report *rep)
{
    const char *n[MAXPICK];
    LONG c = 0, i, g;
    split(t, n, &c);
    for (i = 0; i < c; i++) {
        if ((g = mc_group(n[i])) < 0) { rep_msg(rep, RL_ERROR, GS(MSG_THERE_IS_NO_GROUP_SETUPSYNC), n[i]); return FALSE; }
        if (on) m->share |= 1UL << g; else m->share &= ~(1UL << g);
    }
    return TRUE;
}

static BOOL one_line(const char *s) { for (; *s; s++) if (*s == '\n') return FALSE; return TRUE; }

/* Take over what the arguments say about the machine. */
static BOOL machine_args(SIPTR *a, Machine *m, Report *rep)
{
    const char *n[MAXPICK];
    LONG c = 0, i;
    if (a[A_MACHINE]) {
        if (!mc_setname(m, (char *)a[A_MACHINE])) { rep_msg(rep, RL_ERROR, GS(MSG_A_MACHINE_S_NAME_HAS_1_TO_31)); return FALSE; }
    }
    if (a[A_DESC]) { if (!one_line((char *)a[A_DESC])) return FALSE; ab_strlcpy(m->desc, (char *)a[A_DESC], sizeof(m->desc)); }
    if (a[A_MASTER]) {
        if (strlen((char *)a[A_MASTER]) >= sizeof(m->master)) { rep_msg(rep, RL_ERROR, GS(MSG_THE_PATH_OF_THE_MASTER_IS_TOO)); return FALSE; }
        ab_strlcpy(m->master, (char *)a[A_MASTER], sizeof(m->master));
    }
    if (a[A_CLOCK]) {
        m->clock = !ab_stricmp((char *)a[A_CLOCK], "IGNORE") ? CK_IGNORE : CK_ASK;
        if (m->clock == CK_ASK && ab_stricmp((char *)a[A_CLOCK], "ASK")) { rep_msg(rep, RL_ERROR, GS(MSG_CLOCK_MUST_BE_IGNORE_OR_ASK)); return FALSE; }
    }
    if (a[A_DATES]) {
        m->today = !ab_stricmp((char *)a[A_DATES], "TODAY");
        if (!m->today && ab_stricmp((char *)a[A_DATES], "ORIGINAL")) { rep_msg(rep, RL_ERROR, GS(MSG_DATES_MUST_BE_ORIGINAL_OR)); return FALSE; }
    }
    if (!groups(m, (char *)a[A_SYNC], TRUE, rep) || !groups(m, (char *)a[A_NOSYNC], FALSE, rep)) return FALSE;
    split((char *)a[A_NEVER], n, &c);
    for (i = 0; i < c; i++) if (!mc_never(m, n[i])) { rep_msg(rep, RL_ERROR, GS(MSG_CANNOT_ADD_TOO_LONG_OR_TOO_MANY), n[i]); return FALSE; }
    c = 0;
    split((char *)a[A_ALLOW], n, &c);
    for (i = 0; i < c; i++) if (!mc_allow(m, n[i])) { rep_msg(rep, RL_ERROR, GS(MSG_IS_NOT_ON_THE_LIST), n[i]); return FALSE; }
    return TRUE;
}

static void show_machine(const Machine *m, const char *sys)
{
    LONG i, minor, os = ss_osversion(sys, &minor);
    outf(GS(MSG_MACHINE_DESCRIPTION_MASTER), m->name, m->desc, m->master);
    if (os) outf("%ld.%ld\n\n", (long)os, (long)minor); else outf("?\n\n");
    for (i = 0; ss_groups[i].name; i++)
        outf("%-12s  %-12s  %s\n", ss_groups[i].name, (m->share & (1UL << i)) ? GS(MSG_SYNCED) : GS(MSG_NOT_SYNCED), ss_groups[i].about);
    outf("%-12s  %s\n", GS(MSG_DATES), m->today ? GS(MSG_TODAYS_DATE) : GS(MSG_ORIGINAL_DATE));
    outf(GS(MSG_NEVER_TOUCHED));
    for (i = 0; i < m->nnever; i++) outf("  %s\n", m->never[i]);
    if (!m->nnever) outf(GS(MSG_NOTHING_MORE));
}

/* The server of a disk package wants a login. */
static BOOL ask_login(const char *host, char *user, char *pass, BOOL again, BOOL *keep)
{
    (void)keep;
    char t[200], u[200], p[200];
    snprintf(t, sizeof(t), again ? GS(MSG_THE_LOGIN_IS_WRONG_NAME) : GS(MSG_THE_SERVER_WANTS_NAME), host);
    if (!plat_ask(t, u, sizeof(u)) || !u[0] || !plat_ask(GS(MSG_PASSWORD_ASK), p, sizeof(p))) return FALSE;
    ab_strlcpy(user, u, WEB_LOGIN); ab_strlcpy(pass, p, WEB_LOGIN);
    return TRUE;
}

static LONG run(SIPTR *a, Report *rep)
{
    static Pick p;
    static Machine m;
    LONG mc;                       /* were there settings? */
    static char dbuf[AB_PATHLEN], undo[AB_PATHLEN];
    const char *sys, *data;
    Sync s;
    ScanStats st;
    LONG rc = RETURN_ERROR, failed = 0, view;
    BOOL catchup = FALSE, deploy = a[A_DEPLOY] != 0;
    char clock[24];
    const char *c = (const char *)a[A_CONFLICT];

    if (a[A_DEPLOY] && !a[A_TO]) { rep_msg(rep, RL_ERROR, GS(MSG_DEPLOY_NEEDS_TO_PARTITION)); return rc; }
    sys = a[A_DEPLOY] ? (char *)a[A_TO] : a[A_SYS] ? (char *)a[A_SYS] : SS_DEFAULT_SYS;
    if (!*sys) { rep_msg(rep, RL_ERROR, GS(MSG_SYS_IS_NEEDED)); return rc; }
    ss_datadir(sys, dbuf, sizeof(dbuf));
    data = a[A_DATA] ? (char *)a[A_DATA] : dbuf;
    if (!plat_exists(sys)) { rep_msg(rep, RL_ERROR, GS(MSG_CANNOT_FIND), sys); return rc; }
    mc = mc_load(&m, data);
    if (mc < 0) { rep_msg(rep, RL_ERROR, GS(MSG_THE_MACHINE_S_SETTINGS_IN), data); return rc; }
    if (a[A_DEPLOY] && !ss_empty(sys, rep)) return rc;
    if (a[A_MASTER] && strlen((char *)a[A_MASTER]) < sizeof(m.master)) {
        static char master[256];
        ab_strlcpy(master, (char *)a[A_MASTER], sizeof(master));
        if (a[A_DEPLOY]) ms_find(master, sizeof(master)); else ms_resolve(master, sizeof(master));
        a[A_MASTER] = (SIPTR)master;
        if (web_is(master) && !web_good(master)) { rep_msg(rep, RL_ERROR, GS(MSG_THIS_IS_NO_ADDRESS), master); return rc; }
    }
    web_ask = ask_login;
    if (a[A_USER] || a[A_PASS]) {
        const char *to = a[A_MASTER] ? (const char *)a[A_MASTER] : m.master;
        if (!a[A_USER] || !a[A_PASS] || !web_login(to, (char *)a[A_USER], (char *)a[A_PASS])) { rep_msg(rep, RL_ERROR, GS(MSG_USER_AND_PASSWORD_GO_TOGETHER)); return rc; }
    }
    if (a[A_DEPLOY] && a[A_MASTER] && !web_refresh((char *)a[A_MASTER], TRUE, rep)) return rc;
    if (a[A_DEPLOY] && !a[A_MACHINE] && a[A_MASTER]) {      /* a disk package has a name of its own */
        PkInfo pk;
        if (ms_package_info((char *)a[A_MASTER], &pk, NULL) > 0) mc_setname(&m, pk.name);
    }
    if (a[A_DEPLOY] && a[A_MASTER]) {
        ab_strlcpy(m.master, (char *)a[A_MASTER], sizeof(m.master));
        mc_package(&m);
    }
    if (!machine_args(a, &m, rep)) return rc;
    if (!ss_clock(clock) && !mc_noclock(&m)) rep_msg(rep, RL_WARN, GS(MSG_THE_CLOCK_IS_NOT_SET_SHELL), clock);
    if (a[A_SETUP]) {
        if (!m.name[0]) { rep_msg(rep, RL_ERROR, GS(MSG_GIVE_THIS_MACHINE_A_NAME)); return rc; }
        if (!mc_save(&m, data)) { rep_msg(rep, RL_ERROR, GS(MSG_CANNOT_WRITE_THE_SETTINGS_IN_2), data); return rc; }
        show_machine(&m, sys);
        return RETURN_OK;
    }
    ss_open(&s, &p, sys, data, &m, a[A_DEPLOY] != 0, rep);
    s.ground = a[A_GROUND] && (a[A_PUBLISH] || a[A_DEPLOY]);
    s.starter = a[A_PUBLISH] && (a[A_STARTER] || s.ground);
    p.starters = s.ground && s.starter;
    s.comment = (char *)a[A_COMMENT];
    s.xpk = (char *)a[A_XPK];

    if (a[A_UNDO] || a[A_RESUME]) {                 /* these need no master */
        LONG k = un_find(s.data, undo, sizeof(undo));
        if (a[A_RESUME]) {
            if (k != UN_PLAN) { rep_msg(rep, RL_INFO, k == UN_UNDOING ? GS(MSG_AN_UNDO_WAS_INTERRUPTED) : GS(MSG_NOTHING_TO_FINISH)); return RETURN_WARN; }
            if (!un_run(s.sys, s.data, undo, rep, &failed)) return rc;
            rep_msg(rep, RL_INFO, GS(MSG_THE_UPDATE_IS_FINISHED_FAILED), (long)failed);
            return failed ? RETURN_WARN : RETURN_OK;
        }
        if (k == UN_NONE) { rep_msg(rep, RL_INFO, GS(MSG_THERE_IS_NO_UPDATE_TO_TAKE_BACK)); return RETURN_WARN; }
        {
            static UnInfo u;
            char text[600];
            if (!un_info(s.sys, undo, &u, rep)) return rc;
            un_text(&u, text, sizeof(text));
            outf("%s\n\n", text);
            if (u.whole && k == UN_DONE) { rep_msg(rep, RL_ERROR, GS(MSG_NOTHING_WAS_TAKEN_BACK)); return rc; }
            if (!un_undo(s.sys, s.data, undo, a[A_FORCE] != 0, rep)) return rc;
            un_done(&u, rep);
        }
        return RETURN_OK;
    }
    if (!s.master) { rep_msg(rep, RL_ERROR, GS(MSG_NO_MASTER_YET_SETUPSYNC_SETUP)); return rc; }
    if ((a[A_UNLOCK] || a[A_PUBLISH] || a[A_TAKEOUT] || a[A_PUTBACK] || (a[A_ROLLBACK] && a[A_ALL])) && ms_package(s.master)) {
        rep_msg(rep, RL_ERROR, GS(MSG_THIS_IS_A_DISK_PACKAGE_ONLY), s.master);
        return rc;
    }
    if (a[A_UNLOCK]) { ms_recover(s.master, rep); ms_unlock(s.master); return RETURN_OK; }
    if ((a[A_HISTORY] || a[A_VERIFY]) && !web_refresh(s.master, FALSE, rep)) return rc;
    if (a[A_HISTORY]) { ms_history(s.master, rep); return RETURN_OK; }
    if (a[A_VERIFY]) {
        LONG cur = ms_current(s.master, rep);
        if (cur == 0) rep_msg(rep, RL_ERROR, GS(MSG_THE_MASTER_IS_EMPTY));
        return cur > 0 && ms_verify(s.master, (ULONG)cur, rep) ? RETURN_OK : RETURN_ERROR;
    }
    if (a[A_TAKEOUT] || a[A_PUTBACK]) {
        static Out o;
        char ans[20];
        ULONG n;
        memset(&o, 0, sizeof(o));
        if (a[A_TAKEOUT] && a[A_PUTBACK]) { rep_msg(rep, RL_ERROR, GS(MSG_TAKEOUT_OR_PUTBACK_ONE_AT_A)); return rc; }
        if (!m.name[0]) { rep_msg(rep, RL_ERROR, GS(MSG_THIS_MACHINE_HAS_NO_NAME_YET_2)); return rc; }
        o.out = a[A_TAKEOUT] != 0; o.show = TRUE;
        split((char *)a[o.out ? A_TAKEOUT : A_PUTBACK], o.w, &o.n);
        if (!ss_takeout(&s, out_fn, &o, TRUE, &n)) return rc;
        outf("%lu %s\n", (unsigned long)n, o.out ? GS(MSG_ARE_TAKEN_OUT_OF_THE_MASTER) : GS(MSG_ARE_PUT_BACK));
        if (!n) return RETURN_WARN;
        if (a[A_PREVIEW]) return RETURN_OK;
        if (!a[A_YES]) {
            if (!plat_ask("Go on? Y or N: ", ans, sizeof(ans))) { rep_msg(rep, RL_ERROR, GS(MSG_NOBODY_TO_ASK_USE_YES_OR)); return rc; }
            if (ab_stricmp(ans, "y") && ab_stricmp(ans, "yes")) return RETURN_WARN;
        }
        o.show = FALSE;
        return ss_takeout(&s, out_fn, &o, FALSE, &n) ? RETURN_OK : RETURN_ERROR;
    }
    if (a[A_UNIGNORE]) {
        const char *w[MAXPICK];
        LONG c = 0;
        split((char *)a[A_UNIGNORE], w, &c);
        return ss_unignore(s.data, (char **)w, c, rep) ? RETURN_OK : RETURN_ERROR;
    }
    if (a[A_IGNORE] && a[A_DIFF]) { rep_msg(rep, RL_ERROR, GS(MSG_DIFF_OR_IGNORE_ONE_AT_A)); return rc; }
    view = a[A_IGNORE] || a[A_DIFF] ? V_DIFF : a[A_PUBLISH] ? V_PUBLISH : a[A_UPDATE] || a[A_DEPLOY] || a[A_ROLLBACK] ? V_UPDATE : V_STATUS;
    if (view != V_STATUS && !m.name[0]) { rep_msg(rep, RL_ERROR, GS(MSG_THIS_MACHINE_HAS_NO_NAME_YET_2)); return rc; }
    if (view != V_STATUS && a[A_PREVIEW] == 0 && !a[A_DIFF]) {
        BOOL told = a[A_MACHINE] || a[A_DESC] || a[A_MASTER] || a[A_SYNC] || a[A_NOSYNC] || a[A_NEVER] || a[A_ALLOW] || a[A_DATES] || a[A_CLOCK];
        if ((mc == 0 || told) && !mc_save(&m, s.data)) { rep_msg(rep, RL_ERROR, GS(MSG_CANNOT_WRITE_THE_SETTINGS_IN_2), s.data); return rc; }
        if (!ms_machine(s.master, &m, 0, FALSE)) {
            rep_msg(rep, RL_ERROR, GS(MSG_THE_MASTER_KNOWS_ANOTHER_2), m.name);
            return rc;
        }
    }
    if (c) {
        if (!ab_stricmp(c, "MINE")) p.conflict = CF_MINE;
        else if (!ab_stricmp(c, "MASTER")) p.conflict = CF_MASTER;
        else if (!ab_stricmp(c, "BOTH")) p.conflict = CF_BOTH;
        else if (ab_stricmp(c, "SKIP")) { rep_msg(rep, RL_ERROR, GS(MSG_CONFLICT_MUST_BE_SKIP_MINE)); return rc; }
    }
    split((char *)a[A_SKIP], p.skip, &p.nskip);
    split((char *)a[A_ONLY], p.only, &p.nonly);

    if (s.deploy && !s.ground) {
        char id[ID_LEN];
        if (!ms_id(s.master, id, rep)) return rc;
        s.ground = catchup = id[0] != 0;
    }
    s.kit = view == V_DIFF;
    split((char *)a[A_WHOLE], p.whole, &p.nwhole);
    if (a[A_ROLLBACK]) { s.target = (LONG)strtoul((char *)a[A_ROLLBACK], NULL, 10); if (s.target < 1) s.target = -1; p.back = TRUE; }
    if (!ss_prepare(&s, a[A_FULL] != 0, &st)) return rc;
    outf(GS(MSG_THIS_MACHINE_REVISION_MASTER), (unsigned long)s.rev, (long)s.cur);
    if (view == V_STATUS) {
        Show t;
        if (!look(&s, &p, view, &t)) return rc;
        outf(GS(MSG_TO_PUBLISH_TO_FETCH_SETTINGS_2),
             (unsigned long)t.out, (unsigned long)t.in, (unsigned long)t.asks, (unsigned long)t.clash, (unsigned long)t.unread);
        return RETURN_OK;
    }
    if (view == V_PUBLISH && s.rev != (ULONG)s.cur) { rep_msg(rep, RL_ERROR, GS(MSG_THE_MASTER_HAS_A_NEWER_REVISION)); return rc; }
    if (view == V_UPDATE && !s.cur) { rep_msg(rep, RL_ERROR, GS(MSG_THE_MASTER_IS_EMPTY_PUBLISH)); return rc; }
    if (!agree(&s, &p, view, a[A_PREVIEW] || a[A_DIFF], a[A_YES] != 0, a[A_MANY] != 0, &rc)) return rc;
    if (view == V_DIFF) return ss_ignore(&s, &p, NULL) ? RETURN_OK : RETURN_ERROR;
    if (view == V_PUBLISH) {
        if (!ss_publish(&s, &p)) return RETURN_ERROR;
        ms_machine(s.master, &m, (ULONG)ms_current(s.master, rep), TRUE);
        return RETURN_OK;
    }
    if (a[A_ROLLBACK] && a[A_ALL] && !ss_revert(&s)) return RETURN_ERROR;
    if (!ss_update(&s, &p, &failed)) return RETURN_ERROR;
    if (catchup && s.latest > s.cur) {
        LONG more = 0;
        outf(GS(MSG_NOW_THE_CHANGES_SINCE_THE_2));
        if (!ss_catchup(&s, &p, sys, data, &m, rep, NULL, &more)) { rep_msg(rep, RL_ERROR, GS(MSG_THE_GROUND_INSTALL_IS_THERE_THE), sys); return RETURN_ERROR; }
        failed += more;
    }
    ms_machine(s.master, &m, (ULONG)s.cur, TRUE);
    if (deploy) {
        static PkInfo pk;
        outf(GS(MSG_IS_READY_ADD_IT_TO_2), s.sys);
        if (!web_is(s.master) && ms_package_info(s.master, &pk, NULL) > 0 && pk.address[0])
            rep_msg(rep, RL_INFO, GS(MSG_UPDATES_COME_FROM_HERE), s.master, s.sys, pk.address);
    }
    return failed ? RETURN_WARN : RETURN_OK;
}

char cli_sys[256];

LONG cli_run(void)
{
    LONG i, n;
    SIPTR a[A_COUNT];
    struct RDArgs *rda;
    Report rep;
    LONG rc;

    memset(a, 0, sizeof(a));
    rda = ReadArgs((STRPTR)TEMPLATE, (APTR)a, NULL);
    if (!rda) { outf(GS(MSG_SETUPSYNC_BAD_ARGUMENTS_TRY)); return RETURN_ERROR; }
    rep_console(&rep);
    cli_sys[0] = 0;
    for (i = 0, n = 0; i < A_COUNT; i++) if (a[i] && i != A_SYS) n++;
    if (!n) {                                          /* nothing to do: the window */
        ab_strlcpy(cli_sys, a[A_SYS] ? (const char *)a[A_SYS] : SS_DEFAULT_SYS, sizeof(cli_sys));
        rc = CLI_NO_ARGS;
    } else if (a[A_LIST]) rc = list((const char *)a[A_LIST], &rep);
    else if (!a[A_STATUS] && !a[A_PUBLISH] && !a[A_UPDATE] && !a[A_UNDO] && !a[A_RESUME] && !a[A_HISTORY] && !a[A_VERIFY] && !a[A_UNLOCK] && !a[A_SETUP] && !a[A_DEPLOY] && !a[A_TAKEOUT] && !a[A_PUTBACK] && !a[A_DIFF] && !a[A_IGNORE] && !a[A_ROLLBACK] && !a[A_UNIGNORE]) {
        cli_usage();
        rc = RETURN_WARN;
    } else rc = run(a, &rep);
    FreeArgs(rda);
    if (rc == RETURN_OK && rep.warnings) rc = RETURN_WARN;
    return rc;
}
