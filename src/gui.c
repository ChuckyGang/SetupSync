/*
 * gui.c - the main window, the settings and "New machine".
 *
 *   what is known about this machine and the master
 *   Check  Publish...  Update...  Roll back...  Settings...
 *   Create ignore  New machine  Ground...  Master...  System...
 *   History  About  Stop
 *   log, status line
 *
 * The work runs synchronously; the Report callbacks read the window's
 * messages meanwhile, so Stop works and the window is redrawn.  The same
 * source is the Linux window of test/guitest.py (AmiBackup's Intuition
 * layer on SDL2), hence the IPTR casts.
 */
#ifdef AMIBACKUP_HOST
#include "amiga_compat.h"
#endif
#include <exec/types.h>
#include <exec/memory.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <graphics/gfxbase.h>
#include <graphics/rastport.h>
#include <graphics/text.h>
#include <libraries/gadtools.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/gadtools.h>
#include "gt_compat.h"

#include "tree.h"
#include "gui.h"
#include "version.h"
#include "locale_support.h"

#define MAX_LINES 1000
#define NINFO     4
#define NBUTTONS  14
#define NCOLS     5

enum { GID_CHECK = 1, GID_PUBLISH, GID_UPDATE, GID_ROLL, GID_SETTINGS, GID_DIFF, GID_NEW, GID_STARTER, GID_MASTER, GID_SYSTEM, GID_HISTORY, GID_ABOUT, GID_PACKAGE, GID_STOP,
       GID_INFO, GID_LOG };
enum { FID_TARGET = 200, FID_NAME, FID_DESC, FID_MASTER, FID_PICKTARGET, FID_PICKMASTER, FID_NEVER, FID_OK, FID_CANCEL, FID_DATES, FID_ONLY, FID_PACKAGE, FID_CLOCK, FID_USER, FID_PASS, FID_KEEP, FID_LOGIN, FID_GROUP = 220 };

struct Line { struct Node node; char text[1]; };

struct Gui {
    TreeEnv        e;
    struct Window *win;
    struct Gadget *glist, *g_info[NINFO], *g_btn[NBUTTONS], *g_log, *g_clock;
    struct List    lines;
    ULONG          nlines, pending, progcount;
    BOOL           attached, busy, stop, quit;
    UWORD          log_cols, status_y, bar_y, win_w, win_h;
    LONG           bar;                     /* percent, -1 = moving, -2 = empty */
    UWORD         *pen;
    char           status[200], info[NINFO][200], sys[256], clock[60];
    BOOL           ground;                  /* it has a ground install    */
    BOOL           package;                 /* a disk package: fetching only */
    BOOL           only;                    /* not set up, only here to install others */
    BOOL           go_new;                  /* New machine comes next */
    BOOL           go_package;              /* Deploy disk package comes next */
    char           from[256];               /* the master for that */
    const char    *home;                    /* the system it was started for */
    LONG           known;                   /* the master's revision when last seen, -1 = not yet */
    const char    *phase;                   /* what is going on, for the status line */
    ULONG          total_kb, total_n;       /* how much that is, 0 = not known */
    char           sum[900];                /* the messages of this run, for the requester */
    Machine        m;                       /* of the installation in sys */
    BOOL           have;                    /* it has settings            */
    Report         rep;                     /* must stay the last but one  */
    LONG target;                  /* the revision to roll back to */
};
static struct Gui *gui;                     /* for the Report callbacks    */

static void draw_status(struct Gui *g);
static void draw_bar(struct Gui *g);

/* ---- small things --------------------------------------------------------- */
static void init_list(struct List *l)
{
    l->lh_Head     = (struct Node *)&l->lh_Tail;
    l->lh_Tail     = NULL;
    l->lh_TailPred = (struct Node *)&l->lh_Head;
}

static void tag_set(struct Gadget *gad, struct Window *w, ULONG tag, IPTR data)
{
    struct TagItem t[2];
    t[0].ti_Tag = tag; t[0].ti_Data = data;
    t[1].ti_Tag = TAG_DONE; t[1].ti_Data = 0;
    GT_SetGadgetAttrsA(gad, w, NULL, t);
}

static UWORD textw(struct Gui *g, const char *s) { return (UWORD)TextLength(&g->e.scr->RastPort, (CONST_STRPTR)s, strlen(s)); }

static struct Gadget *mk(struct Gadget *prev, struct NewGadget *ng, ULONG kind, const char *label, UWORD id,
                         ULONG flags, ULONG t1, IPTR d1, ULONG t2, IPTR d2)
{
    struct TagItem t[3];
    t[0].ti_Tag = t1 ? t1 : TAG_IGNORE; t[0].ti_Data = d1;
    t[1].ti_Tag = t2 ? t2 : TAG_IGNORE; t[1].ti_Data = d2;
    t[2].ti_Tag = TAG_DONE; t[2].ti_Data = 0;
    ng->ng_GadgetText = (UBYTE *)label;
    ng->ng_GadgetID = id;
    ng->ng_Flags = flags;
    return prev ? CreateGadgetA(kind, prev, ng, t) : NULL;
}

static struct Window *open_window(struct Gui *g, const char *title, UWORD w, UWORD h, struct Gadget *gl)
{
    struct TagItem wt[11];
    struct Screen *s = g->e.scr;
    struct Window *win;
    LONG i = 0, bar = s->BarHeight + 1;
    if (w > s->Width) w = s->Width;
    if (h > s->Height) h = s->Height;
    wt[i].ti_Tag = WA_Left;      wt[i++].ti_Data = (ULONG)((s->Width - w) / 2);
    wt[i].ti_Tag = WA_Top;       wt[i++].ti_Data = (ULONG)(s->Height >= h + bar ? bar + (s->Height - bar - h) / 2 : s->Height - h);
    wt[i].ti_Tag = WA_Width;     wt[i++].ti_Data = w;
    wt[i].ti_Tag = WA_Height;    wt[i++].ti_Data = h;
    wt[i].ti_Tag = WA_Title;     wt[i++].ti_Data = (IPTR)title;
    wt[i].ti_Tag = WA_Gadgets;   wt[i++].ti_Data = (IPTR)gl;
    wt[i].ti_Tag = WA_PubScreen; wt[i++].ti_Data = (IPTR)s;
    wt[i].ti_Tag = WA_IDCMP;     wt[i++].ti_Data = IDCMP_CLOSEWINDOW | IDCMP_GADGETUP | IDCMP_REFRESHWINDOW | IDCMP_GADGETDOWN |
                                                   IDCMP_MOUSEMOVE | IDCMP_MOUSEBUTTONS | IDCMP_INTUITICKS;
    wt[i].ti_Tag = WA_Flags;     wt[i++].ti_Data = WFLG_DRAGBAR | WFLG_DEPTHGADGET | WFLG_CLOSEGADGET | WFLG_ACTIVATE | WFLG_SMART_REFRESH;
    wt[i].ti_Tag = TAG_DONE;     wt[i].ti_Data = 0;
    win = OpenWindowTagList(NULL, wt);
    if (win) {
        SetFont(win->RPort, s->RastPort.Font);          /* it starts with the system font */
        GT_RefreshWindow(win, NULL);
    }
    return win;
}

/* Throw away what was clicked in the main window behind another one. */
static void drain(struct Gui *g)
{
    struct IntuiMessage *m;
    while ((m = GT_GetIMsg(g->win->UserPort)) != NULL) {
        ULONG c = m->Class;
        GT_ReplyIMsg(m);
        if (c == IDCMP_REFRESHWINDOW) { GT_BeginRefresh(g->win); draw_status(g); draw_bar(g); GT_EndRefresh(g->win, TRUE); }
    }
}

/* ---- the log and the status line ---------------------------------------------- */
#define BAR_H 10
static void draw_bar(struct Gui *g)
{
    struct RastPort *rp = g->win->RPort;
    LONG x0 = g->e.bor_l + 4, x1 = g->win_w - g->e.bor_r - 5, y0 = g->bar_y, y1 = y0 + BAR_H - 1, w = x1 - x0 - 3, a = 0, b = 0;
    if (g->bar >= 0) b = w * g->bar / 100;
    else if (g->bar == -1) { a = (LONG)((g->progcount / 8) % 10) * w / 10; b = a + w / 10; }
    SetDrMd(rp, JAM1);
    SetAPen(rp, g->pen[BACKGROUNDPEN]);
    RectFill(rp, x0, y0, x1, y1);
    SetAPen(rp, g->pen[SHADOWPEN]);
    Move(rp, x0, y1); Draw(rp, x0, y0); Draw(rp, x1, y0);
    SetAPen(rp, g->pen[SHINEPEN]);
    Draw(rp, x1, y1); Draw(rp, x0, y1);
    if (b > a) { SetAPen(rp, g->pen[FILLPEN]); RectFill(rp, x0 + 2 + a, y0 + 2, x0 + 1 + b, y1 - 2); }
}

static void set_bar(struct Gui *g, LONG v)
{
    if (v == g->bar && v != -1) return;
    g->bar = v;
    draw_bar(g);
}

static void draw_status(struct Gui *g)
{
    struct RastPort *rp = g->win->RPort;
    UWORD x = g->e.bor_l + 6;
    ULONG len = strlen(g->status);
    LONG max = g->win_w - g->e.bor_r - 6 - x;
    SetAPen(rp, g->pen[BACKGROUNDPEN]);
    RectFill(rp, x, g->status_y, g->win_w - g->e.bor_r - 1, g->status_y + g->e.fh - 1);
    SetAPen(rp, g->pen[TEXTPEN]);
    SetDrMd(rp, JAM1);
    while (len && TextLength(rp, (CONST_STRPTR)g->status, len) > max) len--;
    Move(rp, x, g->status_y + g->e.baseline);
    if (len) Text(rp, (CONST_STRPTR)g->status, len);
}

static void set_status(struct Gui *g, const char *s)
{
    ab_strlcpy(g->status, s, sizeof(g->status));
    draw_status(g);
}

static void detach(struct Gui *g)
{
    if (g->attached) tag_set(g->g_log, g->win, GTLV_Labels, (IPTR)~0UL);
    g->attached = FALSE;
}

static void attach(struct Gui *g)
{
    struct TagItem t[3];
    t[0].ti_Tag = GTLV_Labels; t[0].ti_Data = (IPTR)&g->lines;
    t[1].ti_Tag = GTLV_Top;    t[1].ti_Data = g->nlines > 4 ? g->nlines - 4 : 0;
    t[2].ti_Tag = TAG_DONE;    t[2].ti_Data = 0;
    GT_SetGadgetAttrsA(g->g_log, g->win, NULL, t);
    g->attached = TRUE;
    g->pending = 0;
}

static void add_line(struct Gui *g, const char *s)
{
    ULONG len = strlen(s), cols = g->log_cols > 20 ? g->log_cols : 70;
    BOOL first = TRUE;
    detach(g);
    do {
        ULONG room = first ? cols : cols - 2, n = len, ind = first ? 0 : 2;
        struct Line *ln;
        if (n > room) { n = room; while (n > room / 2 && s[n] != ' ') n--; if (s[n] != ' ') n = room; }
        if (g->nlines >= MAX_LINES) {
            struct Node *o = g->lines.lh_Head;
            o->ln_Pred->ln_Succ = o->ln_Succ; o->ln_Succ->ln_Pred = o->ln_Pred;
            FreeVec(o);
            g->nlines--;
        }
        ln = (struct Line *)AllocVec(sizeof(struct Line) + n + ind, MEMF_PUBLIC | MEMF_CLEAR);
        if (!ln) break;
        if (ind) ln->text[0] = ln->text[1] = ' ';
        memcpy(ln->text + ind, s, n);
        ln->node.ln_Name = ln->text;
        AddTail(&g->lines, &ln->node);
        g->nlines++; g->pending++;
        s += n; len -= n;
        while (len && *s == ' ') { s++; len--; }
        first = FALSE;
    } while (len);
    attach(g);
}

/* ---- the engine's reports --------------------------------------------------------- */
static void poll(struct Gui *g)
{
    struct IntuiMessage *m;
    while ((m = GT_GetIMsg(g->win->UserPort)) != NULL) {
        ULONG c = m->Class;
        struct Gadget *gad = (struct Gadget *)m->IAddress;
        GT_ReplyIMsg(m);
        if (c == IDCMP_REFRESHWINDOW) { GT_BeginRefresh(g->win); draw_status(g); draw_bar(g); GT_EndRefresh(g->win, TRUE); }
        else if (c == IDCMP_GADGETUP && gad->GadgetID == GID_STOP) g->stop = TRUE;
        else if (c == IDCMP_CLOSEWINDOW) g->stop = g->quit = TRUE;
    }
}

/* The clock is always in sight: every file and revision gets its date. */
static void show_clock(struct Gui *g)
{
    char t[24], s[sizeof(g->clock)];
    BOOL good = ss_clock(t);
    snprintf(s, sizeof(s), GS(MSG_CLOCK), t, good ? "" : GS(MSG_CLOCK_WRONG));
    if (!strcmp(s, g->clock)) return;
    strcpy(g->clock, s);
    if (g->win) tag_set(g->g_clock, g->win, GTTX_Text, (IPTR)g->clock);
}

/* Before something is written.  FALSE: the user sets the clock first. */
static BOOL clock_ok(struct Gui *g)
{
    char t[24];
    show_clock(g);
    return ss_clock(t) || mc_noclock(&g->m) || ui_ask(g->win, GS(MSG_THE_CLOCK_IS_NOT_SET), t, GS(MSG_GO_ON_ANYWAY_CANCEL)) == 1;
}

/* Collect the messages, in lines a requester can show. */
static void note(struct Gui *g, const char *s)
{
    ULONG at = strlen(g->sum), col = 0;
    if (at + strlen(s) + 40 > sizeof(g->sum)) return;
    if (at) g->sum[at++] = '\n';
    for (; *s; s++, col++) {
        if (*s == ' ' && col >= 48) { g->sum[at++] = '\n'; col = 0; }
        else g->sum[at++] = *s;
    }
    g->sum[at] = 0;
}

static void gr_msg(Report *r, LONG level, const char *text)
{
    char buf[AB_PATHLEN + 220];
    (void)r;
    snprintf(buf, sizeof(buf), "%s%s", level == RL_WARN ? GS(MSG_WARNING) : level == RL_ERROR ? GS(MSG_ERROR) : "", text);
    add_line(gui, buf);
    note(gui, buf);
}

static void gr_phase(const char *what)
{
    char s[100];
    gui->phase = what;
    gui->progcount = 0;
    set_bar(gui, 0);
    snprintf(s, sizeof(s), "%s ...", what);
    add_line(gui, s);
    set_status(gui, s);
}

static void gr_progress(Report *r, const char *what, ULONG files, ABQ bytes)
{
    char s[200], sz[32];
    (void)r;
    if ((gui->progcount++ & 7) != 0) return;
    ab_sizestr(bytes, sz, sizeof(sz));
    if (bytes && gui->total_kb) {
        ULONG pc = (ULONG)(bytes >> 10) * 100UL / gui->total_kb;
        set_bar(gui, (LONG)(pc > 100 ? 100 : pc));
        snprintf(s, sizeof(s), "%s: %lu%%, %s  %s", gui->phase, (unsigned long)(pc > 100 ? 100 : pc), sz, ab_basename(what));
    } else if (!bytes && gui->total_n) {
        set_bar(gui, (LONG)(files >= gui->total_n ? 100 : files * 100UL / gui->total_n));
        snprintf(s, sizeof(s), "%s: %lu of %lu  %s", gui->phase, (unsigned long)files, (unsigned long)gui->total_n, ab_basename(what));
    } else if (bytes) {
        set_bar(gui, -1);
        snprintf(s, sizeof(s), GS(MSG_FILES), gui->phase, (unsigned long)files, sz, ab_basename(what));
    } else snprintf(s, sizeof(s), "%s: %lu  %s", gui->phase, (unsigned long)files, ab_basename(what));
    set_status(gui, s);
    show_clock(gui);
    poll(gui);
}

static BOOL gr_aborted(Report *r) { (void)r; poll(gui); return gui->stop; }

/* Stop only while it works; without a master only what does not need one; with an
 * empty master only the ground install, which is made once: starting over is for the
 * Shell (PUBLISH GROUND).  Whoever came with System... can go back. */
static BOOL linked(const struct Gui *g) { return g->have && g->m.master[0]; }
static void set_buttons(struct Gui *g)
{
    LONG i;
    for (i = 0; i < NBUTTONS; i++) {
        LONG id = GID_CHECK + i;
        BOOL can = id == GID_SETTINGS || id == GID_ABOUT || id == GID_PACKAGE || (id == GID_SYSTEM && ab_stricmp(g->sys, g->home)) ||
                   (id == GID_NEW && g->only && !linked(g)) ||
                   (linked(g) && !(g->package && (id == GID_PUBLISH || id == GID_STARTER || id == GID_MASTER)) && (id == GID_STARTER ? !g->ground : g->known != 0));
        can = id == GID_STOP ? g->busy : can && !g->busy;
        tag_set(g->g_btn[i], g->win, GA_Disabled, !can);
    }
}

static void busy(struct Gui *g, BOOL on, const char *what)
{
    g->busy = on;
    if (on) {
        memset(&g->rep, 0, sizeof(g->rep));
        g->rep.msg = gr_msg; g->rep.progress = gr_progress; g->rep.aborted = gr_aborted;
        g->stop = FALSE;
        g->progcount = 0;
        g->phase = what;
        g->total_kb = g->total_n = 0;
        g->sum[0] = 0;
    }
    set_buttons(g);
    if (!on) { attach(g); set_bar(g, -2); }
    set_status(g, on ? what : g->stop ? GS(MSG_STOPPED) : g->rep.errors ? GS(MSG_FAILED_SEE_ABOVE) : GS(MSG_READY));
}

/* At the end of a run: say it so that nobody has to wonder. */
static void finished(struct Gui *g, BOOL ok)
{
    if (ok) set_bar(g, 100);
    set_status(g, g->stop ? GS(MSG_STOPPED_2) : ok ? GS(MSG_DONE) : GS(MSG_NOT_DONE_SEE_ABOVE));
    ui_ask(g->win, g->stop ? GS(MSG_STOPPED_3) : ok ? GS(MSG_DONE_2) : GS(MSG_NOT_DONE), g->sum, GS(MSG_OK));
    drain(g);
}

/* ---- what is known ------------------------------------------------------------------- */
static void data_dir(struct Gui *g, char *buf) { ss_datadir(g->sys, buf, AB_PATHLEN); }

static void show_info(struct Gui *g)
{
    char data[AB_PATHLEN], a[AB_PATHLEN], b[AB_PATHLEN];
    char id[ID_LEN], mid[ID_LEN];
    ULONG rev = 0;
    LONG i, minor, os = ss_osversion(g->sys, &minor), k;
    data_dir(g, data);
    web_at(data);                                /* a new disk may have been worked on */
    if (g->have) snprintf(g->info[0], sizeof(g->info[0]), GS(MSG_MACHINE), g->m.name, g->m.desc[0] ? " - " : "", g->m.desc);
    else ab_strlcpy(g->info[0], GS(MSG_THIS_MACHINE_HAS_NO_NAME_YET), sizeof(g->info[0]));
    if (os) snprintf(g->info[1], sizeof(g->info[1]), GS(MSG_SYSTEM_WORKBENCH), g->sys, (long)os, (long)minor);
    else snprintf(g->info[1], sizeof(g->info[1]), GS(MSG_SYSTEM), g->sys);
    snprintf(g->info[2], sizeof(g->info[2]), GS(MSG_MASTER), g->m.master[0] ? g->m.master : GS(MSG_NONE_YET_SEE_SETTINGS));
    memset(&g->rep, 0, sizeof(g->rep));
    g->rep.msg = gr_msg;
    if (st_find(data, a, b, sizeof(a), &g->rep) == 1 && ss_revof(a, &rev, id)) {
        if (g->known >= 0 && ms_id(g->m.master, mid, &g->rep) && strcmp(id, mid)) snprintf(g->info[3], sizeof(g->info[3]), GS(MSG_REVISION_NOT_COMPARED_WITH_THIS), (long)g->known);
        else if (g->known >= 0) snprintf(g->info[3], sizeof(g->info[3]), GS(MSG_REVISION_THIS_MACHINE_THE), (unsigned long)rev, (long)g->known);
        else snprintf(g->info[3], sizeof(g->info[3]), GS(MSG_REVISION_THIS_MACHINE), (unsigned long)rev);
    } else ab_strlcpy(g->info[3], GS(MSG_REVISION_NEVER_SYNCED), sizeof(g->info[3]));
    k = un_find(data, a, sizeof(a));
    ab_strlcat(g->info[3], k == UN_PLAN ? GS(MSG_UPDATE_INTERRUPTED) : k == UN_UNDOING ? GS(MSG_UNDO_INTERRUPTED) : "", sizeof(g->info[3]));
    { ULONG l = strlen(g->info[0]); while (l && textw(g, g->info[0]) > g->g_info[0]->Width) g->info[0][--l] = 0; }       /* not into the clock */
    for (i = 0; i < NINFO; i++) tag_set(g->g_info[i], g->win, GTTX_Text, (IPTR)g->info[i]);
    set_buttons(g);
    show_clock(g);
}

/* Which revision is the master at?  Tells which buttons make sense. */
static void look_master(struct Gui *g)
{
    char id[ID_LEN];
    g->known = -1;
    g->ground = g->package = FALSE;
    if (!linked(g)) return;
    g->package = ms_package(g->m.master) != 0;
    busy(g, TRUE, GS(MSG_LOOKING_AT_THE_MASTER));
    if (web_is(g->m.master)) {                   /* not at every start: Check and Update ask */
        if (ms_package(g->m.master) > 0) add_line(g, GS(MSG_CHECK_AND_UPDATE_ASK_THE_WEB));
        else if (!web_refresh(g->m.master, FALSE, &g->rep)) { busy(g, FALSE, NULL); return; }
    }
    g->known = ms_current(g->m.master, &g->rep);
    if (g->known > 0) g->ground = ms_id(g->m.master, id, &g->rep) && id[0];
    busy(g, FALSE, NULL);
    if (!g->known) add_line(g, GS(MSG_THE_MASTER_IS_EMPTY_GROUND));
}

static void load_system(struct Gui *g)
{
    char data[AB_PATHLEN];
    LONG r;
    data_dir(g, data);
    r = mc_load(&g->m, data);
    g->have = r == 1;
    if (r < 0) { mc_init(&g->m); add_line(g, GS(MSG_ERROR_THE_SETTINGS_IN_S)); }
    look_master(g);
    show_info(g);
}

/* ---- settings, and a new machine ---------------------------------------------------------- */
#define NFIELDS 4
typedef struct { char v[NFIELDS][256]; } Fields;

/* Make the directory of the master if it is not there. */
static BOOL master_there(struct Window *w, const char *path)
{
    char x[AB_PATHLEN];
    if (web_is(path)) {
        if (web_good(path)) return TRUE;
        ui_ask(w, GS(MSG_THIS_IS_NO_ADDRESS), path, GS(MSG_OK));
        return FALSE;
    }
    if (plat_exists(path)) return TRUE;
    if (!ui_ask(w, GS(MSG_THERE_IS_NO_DRAWER), path, GS(MSG_MAKE_IT_CANCEL))) return FALSE;
    ab_join(x, sizeof(x), path, "x");
    pl_mkparent(x);
    if (plat_exists(path)) return TRUE;
    ui_ask(w, GS(MSG_CANNOT_MAKE), path, GS(MSG_OK));
    return FALSE;
}

/* The login for a disk package.  keep NULL: from Settings, where no name = no login.  The password
 * that is there is never shown: an empty field leaves it as it is. */
static BOOL login_window(const char *text, char *user, char *pass, BOOL *keep)
{
    struct Gui *g = gui;
    TreeEnv *e = &g->e;
    struct Gadget *gl = NULL, *prev, *str[2];
    struct NewGadget ng;
    struct Window *w = NULL;
    struct Gadget *tick = NULL;
    char *v[2];
    UWORD pad = 4, lw, ww, y, i, bw, rh = (UWORD)(e->fh + 6), ty;
    BOOL ok = FALSE, done = FALSE;
    v[0] = user; v[1] = pass;
    lw = (UWORD)(textw(g, GS(MSG_PASSWORD)) + 12);
    if (textw(g, GS(MSG_NAME)) + 12 > lw) lw = (UWORD)(textw(g, GS(MSG_NAME)) + 12);
    ww = (UWORD)(textw(g, text) + e->bor_l + e->bor_r + 4 * pad);
    if (ww < 400) ww = 400;
    if (ww > e->scr->Width) ww = e->scr->Width;
    ty = (UWORD)(e->bor_t + pad + 1);
    y = (UWORD)(ty + e->fh + 2 * pad);
    memset(&ng, 0, sizeof(ng));
    ng.ng_VisualInfo = e->vi;
    ng.ng_TextAttr = e->scr->Font;
    prev = CreateContext(&gl);
    for (i = 0; i < 2; i++) {
        ng.ng_LeftEdge = (WORD)(e->bor_l + pad + lw); ng.ng_TopEdge = (WORD)y;
        ng.ng_Width = (WORD)(ww - e->bor_l - e->bor_r - 2 * pad - lw); ng.ng_Height = rh;
        prev = str[i] = mk(prev, &ng, STRING_KIND, GS(i ? MSG_PASSWORD : MSG_NAME), (UWORD)(FID_USER + i), PLACETEXT_LEFT,
                           GTST_String, (IPTR)(i ? "" : v[i]), GTST_MaxChars, WEB_LOGIN - 1);
        y += rh + pad;
    }
    if (keep) {
        ng.ng_TopEdge = (WORD)y; ng.ng_Width = 26; ng.ng_Height = 11;
        prev = tick = mk(prev, &ng, CHECKBOX_KIND, GS(MSG_SAVE_ON_THIS_DISK), FID_KEEP, PLACETEXT_RIGHT, GTCB_Checked, *keep, 0, 0);
        y += (e->fh + 2 < 13 ? 13 : e->fh + 2) + pad;
    }
    bw = (UWORD)((ww - e->bor_l - e->bor_r - 3 * pad) / 2);
    ng.ng_TopEdge = (WORD)y; ng.ng_Width = (WORD)bw; ng.ng_Height = (WORD)(e->fh + 4);
    for (i = 0; i < 2; i++) {
        ng.ng_LeftEdge = (WORD)(e->bor_l + pad + i * (bw + pad));
        prev = mk(prev, &ng, BUTTON_KIND, i ? GS(keep ? MSG_GO_ON_DOTS : MSG_SAVE) : GS(MSG_CANCEL), i ? FID_OK : FID_CANCEL, PLACETEXT_IN, 0, 0, 0, 0);
    }
    if (prev) w = open_window(g, GS(MSG_NAME_AND_PASSWORD), ww, (UWORD)(y + e->fh + 4 + pad + e->bor_b), gl);
#define SAY() { SetAPen(w->RPort, g->pen[TEXTPEN]); SetDrMd(w->RPort, JAM1); Move(w->RPort, e->bor_l + 2 * pad, ty + e->baseline); Text(w->RPort, (CONST_STRPTR)text, strlen(text)); }
    if (w) { SAY(); ActivateGadget(str[0], w, NULL); }
    while (w && !done) {
        struct IntuiMessage *im;
        WaitPort(w->UserPort);
        while (!done && (im = GT_GetIMsg(w->UserPort)) != NULL) {
            ULONG cls = im->Class;
            struct Gadget *gad = (struct Gadget *)im->IAddress;
            UWORD code = im->Code;
            GT_ReplyIMsg(im);
            if (cls == IDCMP_CLOSEWINDOW) done = TRUE;
            else if (cls == IDCMP_REFRESHWINDOW) { GT_BeginRefresh(w); SAY(); GT_EndRefresh(w, TRUE); }
            else if (cls == IDCMP_GADGETUP && gad->GadgetID == FID_CANCEL) done = TRUE;
            else if (cls == IDCMP_GADGETUP && gad->GadgetID == FID_USER) { if (code != 9) ActivateGadget(str[1], w, NULL); }      /* Tab does it itself */
            else if (cls == IDCMP_GADGETUP && (gad->GadgetID == FID_OK || (gad->GadgetID == FID_PASS && code != 9))) {          /* also Return in the password */
                for (i = 0; i < 2; i++) {
                    const char *b = (const char *)((struct StringInfo *)str[i]->SpecialInfo)->Buffer;
                    if (!i || keep || *b) ab_strlcpy(v[i], b, WEB_LOGIN);
                }
                ab_trim(user);
                if ((user[0] || !keep) && !ab_strchr(user, ':')) ok = done = TRUE;
                if (done && keep) *keep = (tick->Flags & GFLG_SELECTED) != 0;
            }
        }
    }
    if (w) CloseWindow(w);
    if (gl) FreeGadgets(gl);
    drain(g);
    return ok;
}

/* The server wants one.  Comes up in the middle of the work. */
static BOOL gui_login(const char *host, char *user, char *pass, BOOL again, BOOL *keep)
{
    char text[200];
    snprintf(text, sizeof(text), GS(again ? MSG_THE_LOGIN_IS_WRONG : MSG_THE_SERVER_WANTS), host);
    return login_window(text, user, pass, keep);
}

/* The form.  target NULL: the settings in m.  Else a new machine: only name,
 * description and master, and target gets the partition.  package: that from a disk
 * package, which has the name. */
static BOOL form(struct Gui *g, Machine *m, char *target, ULONG tsize, BOOL package)
{
    static const UWORD labels[NFIELDS] = { MSG_PARTITION, MSG_NAME, MSG_DESCRIPTION, MSG_MASTER_2 };
    const TreeEnv *e = &g->e;
    Machine *work = (Machine *)mem_alloc(sizeof(Machine));
    Fields *f = (Fields *)mem_alloc(sizeof(Fields));
    struct Gadget *gl = NULL, *prev, *str[NFIELDS] = { 0 }, *chk[16], *quiet = NULL;
    struct NewGadget ng;
    struct Window *w = NULL;
    UWORD pad = 4, ww, iw, y, lw, pw, rh, bw, i, ng_n = 0, head_y = 0;
    BOOL ok = FALSE, done = FALSE, noclock = FALSE;
    const char *bl[4];
    UWORD bid[4], nb = 0;
    PkInfo pk;
    const char *dates[3];

    if (!work || !f) goto out;
    *work = *m;
    if (target) ab_strlcpy(f->v[0], target, 256);
    ab_strlcpy(f->v[1], m->name, 256); ab_strlcpy(f->v[2], m->desc, 256); ab_strlcpy(f->v[3], m->master, 256);

    lw = (UWORD)(textw(g, GS(package ? MSG_DISK_PACKAGE : labels[2])) + 12);
    if (package && textw(g, GS(MSG_INSTALL_TO)) + 12 > lw) lw = (UWORD)(textw(g, GS(MSG_INSTALL_TO)) + 12);
    pw = (UWORD)(textw(g, GS(MSG_PICK)) + 16);
    rh = (UWORD)(e->fh + 6);
    ww = 560;
    for (i = 0; ss_groups[i].name; i++) { UWORD n = (UWORD)(2 * (textw(g, GS(MSG_GROUP_SCREENMODES_MONITORS + i)) + 26 + 16) + 2 * pad); if (n > ww) ww = n; }
    if (ww > e->scr->Width) ww = e->scr->Width;
    iw = ww - e->bor_l - e->bor_r;
    y = e->bor_t + pad;
    memset(&ng, 0, sizeof(ng));
    ng.ng_VisualInfo = e->vi;
    ng.ng_TextAttr = e->scr->Font;
    prev = CreateContext(&gl);
    for (i = target ? 0 : 1; i < NFIELDS; i++) {
        BOOL pick = i == 0 || i == 3;
        static const UWORD max[NFIELDS] = { 255, 31, 79, 255 };
        if (package && !pick) continue;
        ng.ng_LeftEdge = e->bor_l + pad + lw; ng.ng_TopEdge = y;
        ng.ng_Width = iw - 2 * pad - lw - (pick ? pw + pad : 0); ng.ng_Height = rh;
        prev = str[i] = mk(prev, &ng, STRING_KIND, GS(!package ? labels[i] : i ? MSG_DISK_PACKAGE : MSG_INSTALL_TO), (UWORD)(FID_TARGET + i), PLACETEXT_LEFT,
                           GTST_String, (IPTR)f->v[i], GTST_MaxChars, max[i]);
        if (pick) {
            ng.ng_LeftEdge += ng.ng_Width + pad; ng.ng_Width = pw;
            prev = mk(prev, &ng, BUTTON_KIND, GS(MSG_PICK), i ? FID_PICKMASTER : FID_PICKTARGET, PLACETEXT_IN, 0, 0, 0, 0);
        }
        y += rh + pad;
    }
    dates[0] = GS(MSG_ORIGINAL_DATE); dates[1] = GS(MSG_TODAYS_DATE); dates[2] = NULL;
    ng.ng_LeftEdge = e->bor_l + pad + lw; ng.ng_TopEdge = y; ng.ng_Width = iw - 2 * pad - lw; ng.ng_Height = e->fh + 5;
    prev = mk(prev, &ng, CYCLE_KIND, GS(MSG_DATES), FID_DATES, PLACETEXT_LEFT, GTCY_Labels, (IPTR)dates, GTCY_Active, m->today ? 1 : 0);
    y += e->fh + 5 + pad;
    if (!target) {
        UWORD col = (UWORD)((iw - 2 * pad) / 2), ch = e->fh + 2 < 13 ? 13 : e->fh + 2, half;
        head_y = y;
        y += e->fh + pad;
        while (ss_groups[ng_n].name) ng_n++;
        half = (UWORD)((ng_n + 1) / 2);
        for (i = 0; i < ng_n; i++) {
            ng.ng_LeftEdge = (WORD)(e->bor_l + pad + (i / half) * col); ng.ng_TopEdge = (WORD)(y + (i % half) * ch);
            ng.ng_Width = 26; ng.ng_Height = 11;
            prev = chk[i] = mk(prev, &ng, CHECKBOX_KIND, GS(MSG_GROUP_SCREENMODES_MONITORS + i), (UWORD)(FID_GROUP + i), PLACETEXT_RIGHT,
                               GTCB_Checked, !(m->share & (1UL << i)), 0, 0);
        }
        y += half * ch + pad;
        if (g->package) {
            noclock = mc_noclock(m);
            ng.ng_LeftEdge = (WORD)(e->bor_l + pad); ng.ng_TopEdge = (WORD)y; ng.ng_Width = 26; ng.ng_Height = 11;
            prev = quiet = mk(prev, &ng, CHECKBOX_KIND, GS(MSG_DO_NOT_ASK_ABOUT_THE_CLOCK), FID_CLOCK, PLACETEXT_RIGHT, GTCB_Checked, noclock, 0, 0);
            y += ch + pad;
        }
        /* a row of its own, if the screen has room; the main window has the button too */
        if (!linked(g) && y + 2 * (e->fh + 4 + pad) + e->bor_b <= e->scr->Height) {
            ng.ng_LeftEdge = (WORD)(e->bor_l + pad); ng.ng_TopEdge = (WORD)y; ng.ng_Width = iw - 2 * pad; ng.ng_Height = e->fh + 4;
            prev = mk(prev, &ng, BUTTON_KIND, GS(MSG_DEPLOY_DISK_PACKAGE), FID_PACKAGE, PLACETEXT_IN, 0, 0, 0, 0);
            y += e->fh + 4 + pad;
        }
        bl[nb] = GS(MSG_NEVER_TOUCH); bid[nb++] = FID_NEVER;
        if (!linked(g)) { bl[nb] = GS(MSG_INSTALL_ONLY); bid[nb++] = FID_ONLY; }
        else if (web_good(m->master)) { bl[nb] = GS(MSG_LOGIN_DOTS); bid[nb++] = FID_LOGIN; }
    }
    bl[nb] = GS(MSG_CANCEL); bid[nb++] = FID_CANCEL;
    bl[nb] = target ? GS(MSG_GO_ON_DOTS) : GS(MSG_SAVE); bid[nb++] = FID_OK;
    bw = (UWORD)((iw - pad * (nb + 1)) / nb);
    ng.ng_TopEdge = y; ng.ng_Width = bw; ng.ng_Height = e->fh + 4;
    for (i = 0; i < nb; i++) {
        ng.ng_LeftEdge = (WORD)(e->bor_l + pad + i * (bw + pad));
        prev = mk(prev, &ng, BUTTON_KIND, bl[i], bid[i], PLACETEXT_IN, 0, 0, 0, 0);
    }
    if (y + e->fh + 4 + pad + e->bor_b > e->scr->Height) {
        ui_ask(g->win, GS(MSG_THE_SCREEN_IS_TOO_SMALL_FOR), target ? "DEPLOY" : "SETUP", GS(MSG_OK));
        goto out;
    }
    if (prev) w = open_window(g, package ? GS(MSG_A_DISK_PACKAGE_ON_AN_EMPTY) : target ? GS(MSG_A_NEW_MACHINE_ON_AN_EMPTY) : GS(MSG_THIS_MACHINE), ww, (UWORD)(y + e->fh + 4 + pad + e->bor_b), gl);
    if (!w) goto out;
#define HEAD() if (head_y) { SetAPen(w->RPort, g->pen[TEXTPEN]); SetDrMd(w->RPort, JAM1); Move(w->RPort, e->bor_l + pad, head_y + e->baseline); \
                             Text(w->RPort, (CONST_STRPTR)GS(MSG_DO_NOT_SYNC_THESE_THIS_MACHINE), strlen(GS(MSG_DO_NOT_SYNC_THESE_THIS_MACHINE))); }
    HEAD();
    while (!done) {
        struct IntuiMessage *im;
        WaitPort(w->UserPort);
        while (!done && (im = GT_GetIMsg(w->UserPort)) != NULL) {
            ULONG cls = im->Class;
            struct Gadget *gad = (struct Gadget *)im->IAddress;
            UWORD code = im->Code;
            GT_ReplyIMsg(im);
            if (cls == IDCMP_CLOSEWINDOW) { done = TRUE; break; }
            if (cls == IDCMP_REFRESHWINDOW) { GT_BeginRefresh(w); HEAD(); GT_EndRefresh(w, TRUE); continue; }
            if (cls != IDCMP_GADGETUP) continue;
            for (i = target ? 0 : 1; i < NFIELDS; i++) {
                if (!str[i]) continue;
                ab_strlcpy(f->v[i], (const char *)((struct StringInfo *)str[i]->SpecialInfo)->Buffer, 256);
                ab_trim(f->v[i]);
            }
            switch (gad->GadgetID) {
            case FID_PICKTARGET: case FID_PICKMASTER: {
                LONG k = gad->GadgetID == FID_PICKTARGET ? 0 : 3;
                if (tree_pick(e, k ? GS(package ? MSG_THE_DISK_PACKAGE : MSG_THE_MASTER) : GS(MSG_THE_EMPTY_PARTITION), f->v[k], f->v[k], 256)) tag_set(str[k], w, GTST_String, (IPTR)f->v[k]);
                break; }
            case FID_DATES: work->today = code == 1; break;
            case FID_LOGIN: {                    /* for the address that is in use, and at once */
                char user[WEB_LOGIN], pass[WEB_LOGIN];
                BOOL had = web_login_get(m->master, user, pass);
                if (!login_window(GS(MSG_THE_SAVED_LOGIN), user, pass, NULL)) break;
                if (user[0]) { if (!web_login(m->master, user, pass)) ui_ask(w, GS(MSG_CANNOT_SAVE_THE_LOGIN), "", GS(MSG_OK)); }
                else if (had) web_logout(m->master);
                break; }
            case FID_NEVER:
                for (i = 0; i < ng_n; i++) if (chk[i]->Flags & GFLG_SELECTED) work->share &= ~(1UL << i); else work->share |= 1UL << i;
                tree_never(e, g->sys, work, &g->rep);
                break;
            case FID_ONLY:
                if (f->v[3][0]) ab_strlcpy(g->from, f->v[3], sizeof(g->from));
                g->only = g->go_new = done = TRUE;
                break;
            case FID_PACKAGE: g->only = g->go_package = done = TRUE; break;
            case FID_CANCEL: done = TRUE; break;
            case FID_OK:
                if (target && !f->v[0][0]) { ui_ask(w, GS(MSG_WHICH_PARTITION), "", GS(MSG_OK)); break; }
                if (package) {
                    if (!f->v[3][0]) { ui_ask(w, GS(MSG_WHERE_IS_THE_DISK_PACKAGE), "", GS(MSG_OK)); break; }
                    if (!ab_stricmp(f->v[0], f->v[3])) { ui_ask(w, GS(MSG_THE_PACKAGE_CANNOT_BE_INSTALLED_ON), f->v[3], GS(MSG_OK)); break; }
                    ms_find(f->v[3], 256);
                    if (web_is(f->v[3])) {                   /* its name comes when it is fetched */
                        if (!web_good(f->v[3])) { ui_ask(w, GS(MSG_THIS_IS_NO_ADDRESS), f->v[3], GS(MSG_OK)); break; }
                        strcpy(pk.name, "Package");
                    } else if (ms_package_info(f->v[3], &pk, NULL) <= 0) { ui_ask(w, pk.last < 0 ? GS(MSG_THE_DISK_PACKAGE_IS_DAMAGED) : GS(MSG_THERE_IS_NO_DISK_PACKAGE_IN), f->v[3], GS(MSG_OK)); break; }
                    ab_strlcpy(f->v[1], pk.name, 256);
                }
                if (!mc_setname(work, f->v[1])) { ui_ask(w, GS(MSG_THE_NAME_NEEDS_1_TO_31), "", GS(MSG_OK)); break; }
                ab_strlcpy(work->desc, f->v[2], sizeof(work->desc));
                if (!f->v[3][0]) { ui_ask(w, GS(MSG_WHERE_IS_THE_MASTER_A_DRAWER_ON), "", GS(MSG_OK)); break; }
                ms_resolve(f->v[3], 256);
                if (!master_there(w, f->v[3])) break;
                ab_strlcpy(work->master, f->v[3], sizeof(work->master));
                for (i = 0; i < ng_n; i++) if (chk[i]->Flags & GFLG_SELECTED) work->share &= ~(1UL << i); else work->share |= 1UL << i;
                if (quiet && ((quiet->Flags & GFLG_SELECTED) != 0) != noclock) work->clock = noclock ? CK_ASK : CK_IGNORE;
                *m = *work;
                if (target) ab_strlcpy(target, f->v[0], tsize);
                ok = done = TRUE;
                break;
            }
        }
    }
out:
    if (w) CloseWindow(w);
    if (gl) FreeGadgets(gl);
    if (work) mem_free(work);
    if (f) mem_free(f);
    if (g->win) drain(g);
    return ok;
}

static BOOL save_machine(struct Gui *g)
{
    char data[AB_PATHLEN];
    data_dir(g, data);
    if (mc_save(&g->m, data)) { g->have = TRUE; return TRUE; }
    ui_ask(g->win, GS(MSG_CANNOT_WRITE_THE_SETTINGS_IN), data, GS(MSG_OK));
    return FALSE;
}

static BOOL settings(struct Gui *g)
{
    BOOL ok = form(g, &g->m, NULL, 0, FALSE) && save_machine(g);
    if (ok) { add_line(g, GS(MSG_THE_SETTINGS_ARE_SAVED)); look_master(g); }
    show_info(g);
    return ok;
}

/* A system without settings: nothing works before they are made, so begin there. */
static void begin(struct Gui *g)
{
    load_system(g);
    if (!linked(g) && !settings(g)) add_line(g, g->go_new || g->go_package ? GS(MSG_INSTALL_ONLY_THIS_SYSTEM_IS) : GS(MSG_PRESS_SETTINGS_FIRST_A_NAME_FOR));
}

/* ---- the work ------------------------------------------------------------------------------- */
#define W_CHECK   0
#define W_ROLL    5
#define W_PUBLISH 1
#define W_UPDATE  2
#define W_STARTER 3
#define W_DEPLOY  4            /* catchup: all changes since the ground install too */

typedef struct {
    LONG    what;
    Review *rv;
    const Pick *p;
    BOOL    fail;
    ULONG   here, out, in, ask, clash, unread, toolong;
} Collect;

static const UWORD chname[] = { MSG_SAME, MSG_NEW, MSG_CHANGED, MSG_ATTRIBUTES, MSG_DELETED };

static BOOL collect(void *ud, const Diff *d)
{
    Collect *c = (Collect *)ud;
    const SRec *r = NULL;
    const char *text = NULL;
    UBYTE kind = d->mode == MODE_ASK ? RK_ASK : RK_CHANGE;
    BOOL del = FALSE;

    if (d->scan) c->here++;
    if (d->dir == DIR_UNREADABLE) c->unread++;
    else if (d->dir == DIR_CONFLICT || d->dir == DIR_DIFFERS) c->clash++;
    else if (d->dir != DIR_NONE && d->mode == MODE_ASK) c->ask++;
    else if (d->dir == DIR_OUT) c->out++;
    else if (d->dir == DIR_IN) c->in++;
    if (c->what == W_CHECK) return TRUE;

    if (c->what == W_STARTER) {                         /* the starter files, and what Publish has */
        const SRec *now = d->own ? d->own : d->mode == MODE_ASK && !d->master ? d->scan : NULL;
        if (now && !(now->flags & SRF_UNREADABLE)) {
            if (ss_same(d->starter, now)) return TRUE;
            r = now; text = d->starter ? GS(MSG_NEW_MACHINES_ONLY_CHANGED) : GS(MSG_NEW_MACHINES_ONLY); kind = RK_CHANGE;
        } else if (!now && d->starter && !d->scan && !d->master) { r = d->starter; text = GS(MSG_NEW_MACHINES_ONLY_GONE); del = TRUE; kind = RK_CHANGE; }
        else if (d->dir == DIR_OUT) { r = d->scan ? d->scan : d->master; text = GS(chname[d->here]); del = !d->scan; }
    } else if (c->what == W_PUBLISH) {
        if (d->dir == DIR_OUT) { r = d->scan ? d->scan : d->master; text = GS(chname[d->here]); del = !d->scan; }
    } else if (d->dir == DIR_IN || d->dir == DIR_CONFLICT || d->dir == DIR_DIFFERS) {
        r = d->master ? d->master : d->scan;
        del = !d->master;
        if (c->what == W_ROLL && d->dir == DIR_IN) kind = RK_CHANGE;                 /* settings that were published too */
        if (d->dir != DIR_IN) { kind = c->what == W_ROLL && del ? RK_GONE : RK_CLASH; text = GS(MSG_CHANGED_ON_BOTH); }
        else text = del ? GS(MSG_DELETED) : !d->scan ? GS(MSG_NEW) : GS(chname[d->there == CH_ATTR ? CH_ATTR : CH_CHANGED]);
        if (ss_toolong(c->p, d)) { kind = RK_INFO; text = GS(MSG_NAME_TOO_LONG_FOR_THIS_DISK); c->toolong++; }
    }
    if (r && !rv_add(c->rv, d->path, r->type, r->size, text, kind, del)) { c->fail = TRUE; return FALSE; }
    return TRUE;
}

/* An update or undo that was interrupted must be settled first. */
static BOOL settled(struct Gui *g)
{
    char data[AB_PATHLEN], dir[AB_PATHLEN];
    LONG k, a, failed = 0;
    BOOL ok;
    data_dir(g, data);
    k = un_find(data, dir, sizeof(dir));
    if (k != UN_PLAN && k != UN_UNDOING) return TRUE;
    a = k == UN_PLAN ? ui_ask(g->win, GS(MSG_THE_LAST_UPDATE_OF_WAS), g->sys, GS(MSG_FINISH_IT_TAKE_IT_BACK_NOT_NOW))
                     : ui_ask(g->win, GS(MSG_AN_UNDO_ON_WAS_INTERRUPTED_IT), g->sys, GS(MSG_FINISH_IT_NOT_NOW));
    if (!a) return FALSE;
    ss_rules(&g->m, FALSE);
    busy(g, TRUE, GS(MSG_WORKING));
    if (k == UN_PLAN && a == 1) {
        ok = un_run(g->sys, data, dir, &g->rep, &failed);
        if (ok) rep_msg(&g->rep, RL_INFO, GS(MSG_THE_UPDATE_IS_FINISHED_FAILED), (long)failed);
    } else {
        ok = un_undo(g->sys, data, dir, FALSE, &g->rep);
        if (ok) rep_msg(&g->rep, RL_INFO, GS(MSG_THE_UPDATE_WAS_TAKEN_BACK));
    }
    busy(g, FALSE, NULL);
    show_info(g);
    return ok && k != UN_UNDOING;                        /* after an undo: look again first */
}

/* ---- Create ignore ----------------------------------------------------------------------- */
static BOOL nothing(void *ud, const Diff *d) { (void)ud; (void)d; return TRUE; }
static BOOL diff_collect(void *ud, const Diff *d)
{
    Collect *c = (Collect *)ud;
    LONG f = ss_own_found(d);
    const SRec *r = d->own ? d->own : d->scan;
    if (!f) return TRUE;
    if (rv_add(c->rv, d->path, r->type, r->size, f == 2 ? GS(MSG_CHANGED_ON_THE_MASTER_TOO) : d->starter || d->master ? GS(MSG_CHANGED) : GS(MSG_NEW), f == 2 ? RK_ASK : RK_CHANGE, FALSE)) return TRUE;
    c->fail = TRUE;
    return FALSE;
}

static void create_diff(struct Gui *g)
{
    static Sync s;
    static Pick p;
    ScanStats st;
    Collect c;
    RvTotals t;
    LONG i;
    BOOL ok = FALSE, never, go = FALSE, called_off = FALSE;
    if (!linked(g)) { add_line(g, GS(MSG_PRESS_SETTINGS_FIRST_A_NAME_FOR)); return; }
    if (!clock_ok(g)) return;
    if (!settled(g)) return;
    memset(&c, 0, sizeof(c));
    busy(g, TRUE, GS(MSG_LOOKING_WHAT_IS_DIFFERENT));
    ss_open(&s, &p, g->sys, NULL, &g->m, FALSE, &g->rep);
    s.kit = TRUE;
    s.phase = gr_phase;
    if (!ss_prepare(&s, FALSE, &st)) goto out;
    if (!s.id[0]) { rep_msg(&g->rep, RL_ERROR, GS(MSG_THIS_NEEDS_A_GROUND_INSTALL_ON)); goto out; }
    if (!s.have_state) { rep_msg(&g->rep, RL_ERROR, GS(MSG_THIS_MACHINE_WAS_NEVER_COMPARED)); goto out; }
    c.rv = rv_new();
    if (!c.rv) { rep_msg(&g->rep, RL_ERROR, GS(MSG_OUT_OF_MEMORY)); goto out; }
    rv_diff(c.rv);
    if (!ss_walk(&s, nothing, NULL) || !tx_plan(&s, FALSE) || !ss_walk(&s, diff_collect, &c)) {
        if (c.fail) rep_msg(&g->rep, RL_ERROR, GS(MSG_NOT_ENOUGH_MEMORY_FOR_THE_LIST));
        goto out;
    }
    for (i = 0; i < tx_count(); i++) {
        LineInfo f;
        if (tx_info(i, &f) && !f.whole && !rv_lines(c.rv, i + 1, &f)) { rep_msg(&g->rep, RL_ERROR, GS(MSG_NOT_ENOUGH_MEMORY_FOR_THE_LIST_2)); goto out; }
    }
    rv_totals(c.rv, &t);
    if (!t.changes) { rep_msg(&g->rep, RL_INFO, GS(MSG_NOTHING_NEW_ALL_THIS_MACHINE)); ok = TRUE; goto out; }
    for (;;) {
        char n[24];
        LONG a;
        set_status(g, GS(MSG_LOOK_THROUGH_THE_LIST));
        if (!(go = rv_run(c.rv, &g->e, GS(MSG_WHAT_THIS_MACHINE_HAS_AND_THE), GS(MSG_GO_ON_DOTS), NULL, 0, &g->m, &never))) break;
        rv_totals(c.rv, &t);
        if (!t.ticked) { ui_ask(g->win, GS(MSG_NOTHING_IS_TICKED), "", GS(MSG_OK)); continue; }
        snprintf(n, sizeof(n), "%lu", (unsigned long)t.ticked);
        a = ui_ask(g->win, GS(MSG_SHALL_THIS_MACHINE_IGNORE_THE), n, GS(MSG_IGNORE_THEM_BACK_TO_THE_LIST));
        if (a != 2) { go = a == 1; break; }
    }
    drain(g);
    if (!go) { called_off = TRUE; goto out; }
    p.choose = rv_choose;
    p.ud = c.rv;
    p.nwhole = rv_wholes(c.rv, p.whole, MAXPICK);
    if (p.nwhole < 0) { p.nwhole = 0; rep_msg(&g->rep, RL_ERROR, GS(MSG_TOO_MANY_WHOLE_DRAWERS_AT_ONCE)); goto out; }
    g->sum[0] = 0;
    g->total_kb = (ULONG)(t.bytes >> 10);
    g->total_n = t.ticked;
    gr_phase(GS(MSG_WRITING_THE_IGNORE_PACK));
    ok = ss_ignore(&s, &p, rv_lineon);
out:
    if (c.rv) rv_free(c.rv);
    busy(g, FALSE, NULL);
    show_info(g);
    if (called_off) add_line(g, GS(MSG_CALLED_OFF_NOTHING_WAS_CHANGED));
    else finished(g, ok);
}

/* TRUE: the revision went well. */
static BOOL work(struct Gui *g, LONG what, const char *sys, Machine *m, BOOL ground, BOOL catchup)
{
    static Sync s;
    static Pick p;
    static char comment[200];
    static const UWORD doing[] = { MSG_LOOKING_FOR_CHANGES, MSG_LOOKING_FOR_CHANGES, MSG_LOOKING_FOR_CHANGES, MSG_LOOKING_AT_ALL_FILES, MSG_PREPARING, MSG_COMPARING_WITH_THAT_REVISION };
    ScanStats st;
    Collect c;
    RvTotals t;
    BOOL ok = FALSE, called_off = FALSE, never = FALSE, go, main_sys = m == &g->m, update = what == W_UPDATE || what == W_DEPLOY || what == W_ROLL, all = FALSE;
    LONG failed = 0, way;
    const char *title, *button;

    memset(&c, 0, sizeof(c));
    busy(g, TRUE, GS(doing[what]));
    ss_open(&s, &p, sys, NULL, m, what == W_DEPLOY, &g->rep);
    s.starter = what == W_STARTER;
    s.ground = ground;
    s.phase = gr_phase;
    p.starters = s.starter;
    if (what == W_ROLL) { s.target = g->target; p.back = TRUE; }
    if (what != W_CHECK && !ms_machine(s.master, m, 0, FALSE)) {
        rep_msg(&g->rep, RL_ERROR, GS(MSG_THE_MASTER_KNOWS_ANOTHER), m->name);
        goto out;
    }
    if (what == W_DEPLOY && !mc_save(m, s.data)) { rep_msg(&g->rep, RL_ERROR, GS(MSG_CANNOT_WRITE_TO), sys); goto out; }
    if (!ss_prepare(&s, FALSE, &st)) goto out;
    if (main_sys && !ground) g->known = s.target ? s.latest : s.cur;
    c.what = what; c.p = &p;
    if (what != W_CHECK) {
        if (update && !s.cur) { rep_msg(&g->rep, RL_ERROR, GS(MSG_THE_MASTER_IS_EMPTY_PUBLISH)); goto out; }
        if (!update && s.rev != (ULONG)s.cur) {
            rep_msg(&g->rep, RL_WARN, GS(MSG_THE_MASTER_HAS_REVISION_THIS), (long)s.cur, (unsigned long)s.rev);
            goto out;
        }
        c.rv = rv_new();
        if (!c.rv) { rep_msg(&g->rep, RL_ERROR, GS(MSG_OUT_OF_MEMORY)); goto out; }
    }
    if (!ss_walk(&s, collect, &c)) {
        if (c.fail) rep_msg(&g->rep, RL_ERROR, GS(MSG_NOT_ENOUGH_MEMORY_FOR_THE_LIST_3), update ? "UPDATE" : "PUBLISH");
        goto out;
    }
    for (way = 0; way < 2; way++) {                      /* the startup files; Check looks both ways */
        LineInfo f;
        LONG i;
        if (what != W_CHECK && way != (update ? 1 : 0)) continue;
        if (!tx_plan(&s, way != 0)) goto out;
        for (i = 0; i < tx_count(); i++) {
            if (!tx_info(i, &f)) continue;
            if (what != W_CHECK) { if (!rv_lines(c.rv, i + 1, &f)) { rep_msg(&g->rep, RL_ERROR, GS(MSG_NOT_ENOUGH_MEMORY_FOR_THE_LIST_2)); goto out; } }
            else if (f.kind == LK_CHANGE) { if (way) c.in++; else c.out++; }
            else if (f.kind == LK_ASK) c.ask++;
            else c.clash++;
        }
    }
    if (c.toolong) rep_msg(&g->rep, RL_WARN, GS(MSG_NAMES_ARE_TOO_LONG_FOR_THIS), (unsigned long)c.toolong);
    if (c.unread) rep_msg(&g->rep, RL_WARN, GS(MSG_CANNOT_BE_READ_HERE_AND_ARE), (unsigned long)c.unread);
    if (what == W_CHECK) {
        rep_msg(&g->rep, RL_INFO, GS(MSG_TO_PUBLISH_TO_FETCH_SETTINGS),
                (unsigned long)c.out, (unsigned long)c.in, (unsigned long)c.ask, (unsigned long)c.clash);
        ok = TRUE;
        goto out;
    }
    if (!update && c.clash) rep_msg(&g->rep, RL_INFO, GS(MSG_CHANGED_ON_BOTH_SIDES_ARE_NOT), (unsigned long)c.clash);
    rv_totals(c.rv, &t);
    if (!t.changes && !t.clashes) {
        ok = TRUE;
        if (what != W_ROLL && (!update || s.rev == (ULONG)s.cur)) { rep_msg(&g->rep, RL_INFO, update ? GS(MSG_NOTHING_TO_FETCH) : GS(MSG_NOTHING_TO_PUBLISH)); goto out; }
        /* else: only the revision moves on */
    } else {
        ab_strlcpy(comment, what == W_STARTER ? "Ground install" : "", sizeof(comment));
        title = what == W_ROLL ? GS(MSG_ROLLING_BACK_CHANGES_THIS) : what == W_DEPLOY ? GS(MSG_THIS_IS_INSTALLED_ON_THE_NEW) : update ? GS(MSG_THIS_COMES_FROM_THE_MASTER) : what == W_STARTER ? GS(MSG_THE_GROUND_INSTALL_A_NEW_MASTER) : GS(MSG_THIS_IS_SENT_TO_THE_MASTER);
        button = what == W_ROLL ? GS(MSG_GO_ON_DOTS) : what == W_DEPLOY ? GS(MSG_INSTALL) : update ? GS(MSG_UPDATE) : GS(MSG_PUBLISH);
        set_status(g, GS(MSG_LOOK_THROUGH_THE_LIST));
        for (;;) {
            LONG a = 1;                                    /* 1 = go on, 2 = back to the list, 0 = Cancel */
            go = rv_run(c.rv, &g->e, title, button, update ? NULL : comment, sizeof(comment), main_sys ? &g->m : m, &never);
            rv_totals(c.rv, &t);
            if (!go) break;
            if (!t.ticked && !t.answered && !t.blocks && !update) { if (ui_ask(g->win, GS(MSG_NOTHING_IS_TICKED), "", GS(MSG_BACK_TO_THE_LIST_CANCEL))) continue; go = FALSE; break; }
            if (what == W_STARTER && t.ticked < t.changes) {
                char n[24];
                snprintf(n, sizeof(n), "%lu", (unsigned long)(t.changes - t.ticked));
                a = ui_ask(g->win, GS(MSG_ARE_NOT_TICKED_NEW_MACHINES), n, GS(MSG_GO_ON_BACK_TO_THE_LIST));
            }
            if (a == 1 && ss_mass(t.deletes, c.here)) {
                char n[24];
                snprintf(n, sizeof(n), "%lu", (unsigned long)t.deletes);
                a = ui_ask(g->win, update ? GS(MSG_CAREFUL_FILES_AND_DRAWERS_WILL)
                                          : GS(MSG_CAREFUL_FILES_AND_DRAWERS_WILL_2), n, GS(MSG_DELETE_THEM_BACK_TO_THE_LIST));
            }
            if (a == 2) continue;
            go = a == 1;
            break;
        }
        drain(g);
        if (never && !mc_save(m, s.data)) rep_msg(&g->rep, RL_ERROR, GS(MSG_CANNOT_SAVE_WHAT_MUST_NEVER_BE));
        if (!go) { rep_msg(&g->rep, RL_INFO, GS(MSG_CALLED_OFF_NOTHING_WAS_CHANGED)); called_off = TRUE; goto out; }
    }
    p.choose = rv_choose;
    p.line = rv_line;
    p.ud = c.rv;
    g->sum[0] = 0;
    g->total_kb = (ULONG)(t.bytes >> 10);
    g->total_n = t.ticked + t.answered;
    if (what == W_ROLL && !ms_package(s.master)) {
        char n[24];
        LONG a;
        snprintf(n, sizeof(n), "%ld", (long)s.target);
        a = ui_ask(g->win, GS(MSG_ROLL_BACK_TO_REVISION_ONLY_THIS), n, GS(MSG_ONLY_THIS_MACHINE_ALL_MACHINES));
        drain(g);
        if (!a) { called_off = TRUE; ok = FALSE; rep_msg(&g->rep, RL_INFO, GS(MSG_CALLED_OFF_NOTHING_WAS_CHANGED)); goto out; }
        all = a == 2;
    }
    if (update) {
        if (all && !ss_revert(&s)) { ok = FALSE; goto out; }
        if (all) g->known = s.cur;
        gr_phase(GS(MSG_STEP_1_OF_2_FETCHING));
        ok = ss_update(&s, &p, &failed);
        if (ok && catchup && s.latest > s.cur) {
            LONG more = 0;
            rep_msg(&g->rep, RL_INFO, GS(MSG_NOW_THE_CHANGES_SINCE_THE));
            ok = ss_catchup(&s, &p, sys, NULL, m, &g->rep, gr_phase, &more);
            if (!ok) rep_msg(&g->rep, RL_ERROR, GS(MSG_THE_GROUND_INSTALL_IS_ON_BUT), sys);
            failed += more;
        }
        if (ok) ms_machine(s.master, m, (ULONG)s.cur, TRUE);
        if (ok && what != W_DEPLOY && t.system) rep_msg(&g->rep, RL_INFO, GS(MSG_FILES_OF_THE_SYSTEM_WERE));
        if (ok && what == W_DEPLOY) {
            rep_msg(&g->rep, RL_INFO, GS(MSG_IS_READY_ADD_IT_TO), sys);
        }
        if (failed) rep_msg(&g->rep, RL_WARN, GS(MSG_FAILED_SEE_ABOVE_THEY_ARE_TRIED), (long)failed);
    } else {
        gr_phase(GS(MSG_STEP_1_OF_2_SENDING));
        s.comment = comment;
        ok = ss_publish(&s, &p);
        if (ok && t.blocks) ok = ss_block(&s);
        if (ok) { LONG cur = ms_current(s.master, &g->rep); if (cur >= 0) { ms_machine(s.master, m, (ULONG)cur, TRUE); g->known = cur; if (ground) g->ground = TRUE; } }
    }
out:
    if (g->stop) rep_msg(&g->rep, RL_INFO, GS(MSG_STOPPED));
    rv_free(c.rv);
    busy(g, FALSE, NULL);
    show_info(g);
    if (!called_off) finished(g, ok);
    return ok;
}

/* Settings and an interrupted update first, then the work. */
static void start(struct Gui *g, LONG what)
{
    if (!linked(g) && !settings(g)) return;
    if (what != W_CHECK && !clock_ok(g)) return;
    if (!settled(g)) return;
    if (what == W_STARTER) {
        LONG cur;
        busy(g, TRUE, GS(MSG_LOOKING_AT_THE_MASTER));
        g->known = cur = ms_current(g->m.master, &g->rep);
        busy(g, FALSE, NULL);
        if (cur < 0) { finished(g, FALSE); return; }
        if (!ui_ask(g->win, GS(MSG_THE_GROUND_INSTALL_IS_ALL_OF), g->sys, GS(MSG_GO_ON_CANCEL))) return;
        if (cur && !ui_ask(g->win, GS(MSG_THE_MASTER_IS_NOT_EMPTY_IT), g->sys, GS(MSG_START_OVER_CANCEL))) return;
    }
    work(g, what, g->sys, &g->m, what == W_STARTER, FALSE);
}

/* Go back to an old revision of the master, whoever installed what came since. */
typedef struct { char *name[200], *text[200]; LONG n, cur; } Revs;
static BOOL rev_fn(void *ud, LONG rev, const char *date, const char *machine, const char *comment)
{
    Revs *v = (Revs *)ud;
    char a[24], b[100], d[20];
    LONG i;
    if (rev >= v->cur) return FALSE;
    if (v->n == 200) { mem_free(v->name[199]); mem_free(v->text[199]); v->n--; }        /* the oldest goes */
    for (i = v->n; i > 0; i--) { v->name[i] = v->name[i - 1]; v->text[i] = v->text[i - 1]; }       /* the newest first */
    ab_strlcpy(d, date, 17);
    snprintf(a, sizeof(a), GS(MSG_REVISION), (long)rev);
    snprintf(b, sizeof(b), "%s  %s  %s", d, machine, comment);
    if (strlen(b) > 58) strcpy(b + 55, "...");
    v->name[0] = ab_strdup(a); v->text[0] = ab_strdup(b);
    v->n++;
    return v->name[0] && v->text[0];
}

static void roll_back(struct Gui *g)
{
    Revs *v;
    char pick[80];
    const char *p = pick;
    LONG to = 0;
    if (!linked(g)) { add_line(g, GS(MSG_PRESS_SETTINGS_FIRST_A_NAME_FOR)); return; }
    if (!clock_ok(g)) return;
    if (!settled(g)) return;
    v = (Revs *)mem_alloc(sizeof(Revs));
    if (!v) return;
    busy(g, TRUE, GS(MSG_READING_THE_MASTER));
    v->cur = web_refresh(g->m.master, TRUE, &g->rep) ? ms_current(g->m.master, &g->rep) : -1;
    busy(g, FALSE, NULL);
    if (v->cur < 0) { attach(g); mem_free(v); return; }
    ms_each(g->m.master, rev_fn, v, &g->rep);
    if (!v->n) ui_ask(g->win, GS(MSG_THERE_IS_NO_OLDER_REVISION_ON), "", GS(MSG_OK));
    else if (tree_choose(&g->e, GS(MSG_ROLL_BACK_MAKE_THIS_MACHINE_AS), GS(MSG_WHAT_CAME_LATER_GOES_ALSO_WHAT), GS(MSG_GO_ON_DOTS), v->name, v->text, v->n, pick, sizeof(pick))) {
        while (*p && (*p < '0' || *p > '9')) p++;
        to = (LONG)strtoul(p, NULL, 10);
        if (to < 1 || to >= v->cur) { ui_ask(g->win, GS(MSG_THERE_IS_NO_OLDER_REVISION), pick, GS(MSG_OK)); to = 0; }
    }
    drain(g);
    while (v->n) { v->n--; if (v->name[v->n]) mem_free(v->name[v->n]); if (v->text[v->n]) mem_free(v->text[v->n]); }
    mem_free(v);
    if (!to) return;
    g->target = to;
    work(g, W_ROLL, g->sys, &g->m, FALSE, FALSE);
    g->target = 0;
}

/* After a new machine: this system may only be there to make machines, the next one
 * from another master.  Not while an update waits to be finished: that needs the data. */
static void offer_wipe(struct Gui *g)
{
    char data[AB_PATHLEN], dir[AB_PATHLEN];
    LONG k;
    if (!g->have) return;                                /* nothing to wipe */
    data_dir(g, data);
    k = un_find(data, dir, sizeof(dir));
    if (k == UN_PLAN || k == UN_UNDOING) return;
    if (!ui_ask(g->win, GS(MSG_WIPE_THE_SETTINGS_OF), g->sys, GS(MSG_WIPE_KEEP))) return;
    if (!ss_wipe(data, &g->m)) {
        rep_msg(&g->rep, RL_ERROR, GS(MSG_CANNOT_WIPE), data);
        load_system(g);
        return;
    }
    ss_revvar(g->sys, data);                             /* never synced now */
    rep_msg(&g->rep, RL_INFO, GS(MSG_THE_SETTINGS_ARE_WIPED), g->sys);
    begin(g);
}

/* The small files of a package on the web go to the new disk. */
static void to_target(const char *target)
{
    char data[AB_PATHLEN];
    ss_datadir(target, data, sizeof(data));
    web_at(data);
}

static void new_machine(struct Gui *g)
{
    Machine *m = (Machine *)mem_alloc(sizeof(Machine));
    static char target[256];
    BOOL ok;
    if (!m) return;
    mc_init(m);
    target[0] = 0;
    ab_strlcpy(m->master, linked(g) ? g->m.master : g->from, sizeof(m->master));
    if (form(g, m, target, sizeof(target), FALSE)) {
        ab_strlcpy(g->from, m->master, sizeof(g->from));
        busy(g, TRUE, GS(MSG_LOOKING_AT_THE_PARTITION));
        if (!plat_exists(target)) { rep_msg(&g->rep, RL_ERROR, GS(MSG_CANNOT_FIND), target); ok = FALSE; }
        else ok = ss_empty(target, &g->rep);
        if (ok && web_is(m->master)) { to_target(target); ok = web_refresh(m->master, TRUE, &g->rep); }
        busy(g, FALSE, NULL);
        if (ok) {
            char id[ID_LEN];
            LONG cur = ms_current(m->master, &g->rep), all = 2;
            ok = cur >= 0 && ms_id(m->master, id, &g->rep);
            if (ok) mc_package(m);
            if (ok && id[0] && cur > 1 && !ms_package(m->master)) {
                char n[24];
                snprintf(n, sizeof(n), "%ld", (long)cur);
                all = ui_ask(g->win, GS(MSG_THE_MASTER_IS_AT_REVISION_CATCH), n, GS(MSG_CATCH_UP_ALL_GROUND_ONLY_CANCEL));
                if (!all) { rep_msg(&g->rep, RL_INFO, GS(MSG_CALLED_OFF_NOTHING_WAS_CHANGED)); mem_free(m); return; }
            }
            if (ok && work(g, W_DEPLOY, target, m, id[0] != 0, all == 1)) offer_wipe(g);
        }
        if (!ok) finished(g, FALSE);
    }
    mem_free(m);
}

/* The same from a disk package: it is always installed at its newest release, and this
 * system's own settings have nothing to do with it. */
static void deploy_package(struct Gui *g)
{
    Machine *m = (Machine *)mem_alloc(sizeof(Machine));
    static char target[256];
    static PkInfo pk;
    char id[ID_LEN];
    BOOL ok, web;
    if (!m) return;
    mc_init(m);
    target[0] = 0;
    if (g->package) ab_strlcpy(m->master, g->m.master, sizeof(m->master));
    if (form(g, m, target, sizeof(target), TRUE)) {
        web = web_is(m->master);
        busy(g, TRUE, GS(MSG_LOOKING_AT_THE_PARTITION));
        if (!plat_exists(target)) { rep_msg(&g->rep, RL_ERROR, GS(MSG_CANNOT_FIND), target); ok = FALSE; }
        else ok = ss_empty(target, &g->rep);
        if (ok) {
            to_target(target);
            ok = web_refresh(m->master, TRUE, &g->rep) && ms_package_info(m->master, &pk, NULL) > 0 && ms_id(m->master, id, &g->rep);
            if (ok && web && !mc_setname(m, pk.name)) mc_setname(m, "Package");
            if (ok) mc_package(m);
        }
        if (ok) rep_msg(&g->rep, RL_INFO, GS(MSG_RELEASE_OF_IS_INSTALLED), (long)ms_package(m->master), m->name, target);
        busy(g, FALSE, NULL);
        if (ok && !mc_noclock(m) && !clock_ok(g)) { show_info(g); mem_free(m); return; }
        if (!ok) finished(g, FALSE);
        else if (work(g, W_DEPLOY, target, m, id[0] != 0, FALSE) && !web && pk.address[0] &&
                 ui_ask(g->win, GS(MSG_WHERE_DO_UPDATES_COME_FROM), pk.address, GS(MSG_THE_WEB_THIS_DRAWER))) {
            char data[AB_PATHLEN];
            ss_datadir(target, data, sizeof(data));
            to_target(target);
            web_seed(m->master);
            ab_strlcpy(m->master, pk.address, sizeof(m->master));
            if (!mc_save(m, data)) rep_msg(&g->rep, RL_ERROR, GS(MSG_CANNOT_WRITE_TO), data);
        }
        show_info(g);
    }
    mem_free(m);
}

static void history(struct Gui *g)
{
    if (!g->m.master[0]) { add_line(g, GS(MSG_THERE_IS_NO_MASTER_YET_SEE)); return; }
    busy(g, TRUE, GS(MSG_READING_THE_MASTER));
    if (web_is(g->m.master)) web_refresh(g->m.master, FALSE, &g->rep);       /* without the net: as it was */
    g->known = ms_current(g->m.master, &g->rep);
    if (g->known == 0) rep_msg(&g->rep, RL_INFO, GS(MSG_THE_MASTER_IS_EMPTY));
    else if (g->known > 0) ms_history(g->m.master, &g->rep);
    busy(g, FALSE, NULL);
    show_info(g);
}

static void choose_system(struct Gui *g)
{
    char p[256], was[256];
    if (!tree_pick(&g->e, GS(MSG_WHICH_SYSTEM_TO_WORK_ON), g->sys, p, sizeof(p))) { drain(g); return; }
    drain(g);
    if (!plat_exists(p)) { ui_ask(g->win, GS(MSG_CANNOT_FIND_2), p, GS(MSG_OK)); return; }
    ab_strlcpy(was, g->sys, sizeof(was));
    ab_strlcpy(g->sys, p, sizeof(g->sys));
    begin(g);
    if (!linked(g)) {                                    /* not set up: back, System... is grey there */
        ab_strlcpy(g->sys, was, sizeof(g->sys));
        load_system(g);
    }
}

static void about(struct Gui *g)
{
    char s[400];
    snprintf(s, sizeof(s), GS(MSG_KEEPS_THE_INSTALLED_SOFTWARE),
             SETUPSYNC_VERTITLE, SetupSync_BuildStamp, SETUPSYNC_URL);
    ui_ask(g->win, "%s", s, GS(MSG_OK));
}

/* ---- the main window ---------------------------------------------------------------------------- */
/* What is on the master, to take files out of it or put them back. */
typedef struct { Review *rv; BOOL fail; } Fill;
static BOOL fill_fn(void *ud, const SRec *r)
{
    Fill *f = (Fill *)ud;
    BOOL out = (r->flags & SRF_OUT) != 0;
    if (!f->fail && !rv_add(f->rv, r->path, r->type, r->size, out ? GS(MSG_TAKEN_OUT) : (r->flags & SRF_STARTER) ? GS(MSG_NEW_MACHINES_ONLY) : "", out ? RK_ASK : RK_CHANGE, FALSE)) f->fail = TRUE;
    return out;
}
static BOOL chosen_fn(void *ud, const SRec *r) { return rv_choose(ud, r->path) < 0; }

static void master(struct Gui *g)
{
    static Sync s;
    static Pick p;
    static char comment[200];
    Fill f;
    ULONG n;
    BOOL ok, never;
    if (!g->m.name[0] || !g->m.master[0]) { add_line(g, GS(MSG_PRESS_SETTINGS_FIRST_A_NAME_FOR)); return; }
    memset(&f, 0, sizeof(f));
    busy(g, TRUE, GS(MSG_READING_THE_MASTER_S_LIST));
    ss_open(&s, &p, g->sys, NULL, &g->m, FALSE, &g->rep);
    f.rv = rv_new();
    ok = f.rv && ss_takeout(&s, fill_fn, &f, TRUE, &n);
    if (!f.rv || f.fail) { rep_msg(&g->rep, RL_ERROR, GS(MSG_NOT_ENOUGH_MEMORY_FOR_THE_LIST_4)); ok = FALSE; }
    if (ok) {
        set_status(g, GS(MSG_LOOK_THROUGH_THE_LIST));
        comment[0] = 0;
        rv_plain(f.rv, GS(MSG_UNTICKED_NO_MACHINE_GETS_IT));
        if (!rv_run(f.rv, &g->e, GS(MSG_THIS_IS_ON_THE_MASTER), GS(MSG_SAVE), comment, sizeof(comment), &g->m, &never)) {
            drain(g);
            rep_msg(&g->rep, RL_INFO, GS(MSG_CALLED_OFF_NOTHING_WAS_CHANGED));
            rv_free(f.rv);
            busy(g, FALSE, NULL);
            return;
        }
        drain(g);
        s.comment = comment;
        g->sum[0] = 0;
        ok = ss_takeout(&s, chosen_fn, f.rv, FALSE, &n);
        if (ok && n) g->known = s.cur + 1;
    }
    if (f.rv) rv_free(f.rv);
    busy(g, FALSE, NULL);
    show_info(g);
    finished(g, ok);
}

static BOOL build_main(struct Gui *g)
{
    static const UWORD label[NBUTTONS] = { MSG_CHECK, MSG_PUBLISH_2, MSG_UPDATE_2, MSG_ROLL_BACK, MSG_SETTINGS,
                                                 MSG_CREATE_DIFF, MSG_NEW_MACHINE, MSG_GROUND, MSG_MASTER_3,
                                                 MSG_SYSTEM_2, MSG_HISTORY, MSG_ABOUT, MSG_DEPLOY_DISK, MSG_STOP };
    const TreeEnv *e = &g->e;
    struct Gadget *prev;
    struct NewGadget ng;
    UWORD pad = 4, iw, y, i, x0 = e->bor_l + pad, need = 0;
    WORD logh;
    for (i = 0; i < NBUTTONS; i++) { UWORD w = textw(g, GS(label[i])); if (w > need) need = w; }
    g->win_w = (UWORD)(NCOLS * (need + 12 + pad) + pad + e->bor_l + e->bor_r);
    if (g->win_w < 620) g->win_w = 620;
    if (g->win_w > e->scr->Width) g->win_w = e->scr->Width;
    g->win_h = e->scr->Height - e->scr->BarHeight - 1;
    if (g->win_h > 400) g->win_h = 400;
    iw = g->win_w - e->bor_l - e->bor_r;
    memset(&ng, 0, sizeof(ng));
    ng.ng_VisualInfo = e->vi;
    ng.ng_TextAttr = e->scr->Font;
    prev = CreateContext(&g->glist);
    y = e->bor_t + pad;
    for (i = 0; i < NINFO; i++) {
        ng.ng_LeftEdge = x0; ng.ng_TopEdge = y; ng.ng_Width = iw - 2 * pad; ng.ng_Height = e->fh + 2;
        if (!i) {                                        /* the clock, to the right of the first one */
            UWORD cw = (UWORD)(textw(g, GS(MSG_CLOCK)) + textw(g, "0000-00-00 00:00") + textw(g, GS(MSG_CLOCK_WRONG)));
            ng.ng_Width -= cw + pad;
            ng.ng_LeftEdge += ng.ng_Width + pad; ng.ng_Width = cw;
            prev = g->g_clock = mk(prev, &ng, TEXT_KIND, NULL, GID_INFO, 0, GTTX_Text, (IPTR)g->clock, 0, 0);
            ng.ng_LeftEdge = x0; ng.ng_Width = iw - 3 * pad - cw;
        }
        prev = g->g_info[i] = mk(prev, &ng, TEXT_KIND, NULL, GID_INFO, 0, GTTX_Text, (IPTR)g->info[i], 0, 0);
        y += e->fh + 2;
    }
    y += pad;
    for (i = 0; i < NBUTTONS; i++) {
        UWORD n = NCOLS, k = i % NCOLS, bw = (UWORD)((iw - pad * (n + 1)) / n);
        ng.ng_LeftEdge = x0 + k * (bw + pad); ng.ng_TopEdge = y; ng.ng_Width = bw; ng.ng_Height = e->fh + 5;
        prev = g->g_btn[i] = mk(prev, &ng, BUTTON_KIND, GS(label[i]), (UWORD)(GID_CHECK + i), PLACETEXT_IN, GA_Disabled, i == NBUTTONS - 1, 0, 0);
        if (k == NCOLS - 1 || i == NBUTTONS - 1) y += e->fh + 5 + pad;
    }
    g->status_y = g->win_h - e->bor_b - pad - e->fh;
    g->bar_y = g->status_y - pad - BAR_H;
    logh = (WORD)(g->bar_y - pad - y);
    if (logh < 2 * (e->fh + 1) + 4) logh = 2 * (e->fh + 1) + 4;
    ng.ng_LeftEdge = x0; ng.ng_TopEdge = y; ng.ng_Width = iw - 2 * pad; ng.ng_Height = logh;
    prev = g->g_log = mk(prev, &ng, LISTVIEW_KIND, NULL, GID_LOG, 0, GTLV_Labels, (IPTR)&g->lines, GTLV_ReadOnly, TRUE);
    g->attached = TRUE;
    g->log_cols = (UWORD)((ng.ng_Width - 28) / e->cw);
    if (!prev) return FALSE;
    g->win = open_window(g, SETUPSYNC_VERTITLE, g->win_w, g->win_h, g->glist);
    return g->win != NULL;
}

int gui_run(const char *sys)
{
    struct Gui *g = (struct Gui *)mem_alloc(sizeof(*g));
    struct TextFont *tf;
    struct DrawInfo *dri = NULL;
    struct Screen *scr;
    int rc = 0;
    if (!g) return 20;
    gui = g;
    web_ask = gui_login;
    init_list(&g->lines);
    ab_strlcpy(g->sys, sys, sizeof(g->sys));
    g->home = sys;
    g->known = -1;
    scr = g->e.scr = LockPubScreen(NULL);
    if (!scr) { mem_free(g); return 20; }
    g->e.vi = GetVisualInfoA(scr, NULL);
    dri = GetScreenDrawInfo(scr);
    if (dri) g->pen = dri->dri_Pens;
    if (!g->e.vi || !dri) { rc = 20; goto done; }
    tf = scr->RastPort.Font;
    g->e.fh = scr->Font->ta_YSize;
    g->e.baseline = tf ? tf->tf_Baseline : g->e.fh - 2;
    g->e.cw = tf && tf->tf_XSize ? tf->tf_XSize : 8;
    g->e.bor_l = scr->WBorLeft;
    g->e.bor_t = (UWORD)(scr->WBorTop + g->e.fh + 1);
    g->e.bor_r = scr->WBorRight;
    g->e.bor_b = scr->WBorBottom;
    g->bar = -2;
    if (!build_main(g)) { rc = 20; goto done; }
    draw_bar(g);
    set_status(g, GS(MSG_READY));
    show_clock(g);
    { char t[24], data[AB_PATHLEN]; data_dir(g, data); if (mc_load(&g->m, data) < 0) mc_init(&g->m); if (!ss_clock(t) && !mc_noclock(&g->m)) ui_ask(g->win, GS(MSG_THE_CLOCK_IS_NOT_SET), t, GS(MSG_OK)); }
    begin(g);

    while (!g->quit) {
        struct IntuiMessage *m;
        if (g->go_new) { g->go_new = FALSE; if (clock_ok(g)) new_machine(g); continue; }
        if (g->go_package) { g->go_package = FALSE; deploy_package(g); continue; }
        WaitPort(g->win->UserPort);
        while (!g->quit && (m = GT_GetIMsg(g->win->UserPort)) != NULL) {
            ULONG cls = m->Class;
            struct Gadget *gad = (struct Gadget *)m->IAddress;
            GT_ReplyIMsg(m);
            if (cls == IDCMP_CLOSEWINDOW) g->quit = TRUE;
            else if (cls == IDCMP_INTUITICKS) show_clock(g);
            else if (cls == IDCMP_REFRESHWINDOW) { GT_BeginRefresh(g->win); draw_status(g); draw_bar(g); GT_EndRefresh(g->win, TRUE); }
            else if (cls == IDCMP_GADGETUP) switch (gad->GadgetID) {
                case GID_CHECK:    start(g, W_CHECK); break;
                case GID_PUBLISH:  start(g, W_PUBLISH); break;
                case GID_UPDATE:   start(g, W_UPDATE); break;
                case GID_STARTER:  start(g, W_STARTER); break;
                case GID_ROLL:     roll_back(g); break;
                case GID_SETTINGS: settings(g); break;
                case GID_SYSTEM:   choose_system(g); break;
                case GID_NEW:      if (clock_ok(g)) new_machine(g); break;
                case GID_PACKAGE:  deploy_package(g); break;
                case GID_HISTORY:  history(g); break;
                case GID_ABOUT:    about(g); break;
                case GID_MASTER:   if (clock_ok(g)) master(g); break;
                case GID_DIFF:     create_diff(g); break;
            }
        }
    }
done:
    if (g->win) {
        struct Node *n, *next;
        detach(g);
        for (n = g->lines.lh_Head; (next = n->ln_Succ) != NULL; n = next) FreeVec(n);
        CloseWindow(g->win);
    }
    if (g->glist) FreeGadgets(g->glist);
    if (dri) FreeScreenDrawInfo(scr, dri);
    if (g->e.vi) FreeVisualInfo(g->e.vi);
    UnlockPubScreen(NULL, scr);
    mem_free(g);
    return rc;
}
