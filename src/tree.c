/*
 * tree.c - the tree window (tree.h).
 *
 * Drawn here, as GadTools' listview has one text colour and no boxes; the
 * scroller and the buttons are GadTools gadgets.  Every line has a box:
 *
 *   [x] ticked, with everything in it     [ ] not
 *   [#] partly                            [?] changed on both sides
 *
 * A click on the box ticks the line and all below it, a click on +/- or a
 * double click opens a drawer.  Keys: cursor up/down (Shift: a page),
 * right opens, left closes or goes up, Space ticks, Return opens.
 *
 * A first sync has more than ten thousand lines: nodes and names come from
 * larger blocks, and all counting is one walk over the tree.
 */
#ifdef AMIBACKUP_HOST
#include "amiga_compat.h"
#endif
#include <exec/types.h>
#include <exec/memory.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <graphics/rastport.h>
#include <graphics/text.h>
#include <libraries/gadtools.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/gadtools.h>
#include "gt_compat.h"

#include "tree.h"
#include "version.h"
#include "locale_support.h"

#define TN_OPEN    0x01
#define TN_LOADED  0x02
#define TN_SELF    0x04           /* review: a change itself, not only the way to one */
#define TN_ON      0x08
#define TN_DELETE  0x10
#define TN_WHOLE   0x40           /* a kit: all in this drawer, now and later */
#define TN_NEVER   0x20           /* review: just added to "Never touch"   */

typedef struct TNode {
    struct TNode *parent, *child, *next;
    const char *name, *what;
    ULONG  size, nself, non;      /* changes in here with itself, ticked   */
    UBYTE  type, flags, depth, kind, answer, first, whole, canblock, block;
    WORD   id;                    /* a change in a startup file; -1 their file, -2 all of them, -3 a line of text */
} TNode;

typedef struct Block { struct Block *next; ULONG used; ULONG pad[2]; } Block;
#define BLOCKSIZE 16384UL
#define ALIGN(n) (((n) + sizeof(void *) - 1) & ~(ULONG)(sizeof(void *) - 1))

enum { TM_PICK, TM_NEVER, TM_REVIEW };
enum { TID_SCROLL = 400, TID_INFO, TID_OPEN, TID_ALL, TID_NONE, TID_CANCEL, TID_DONE, TID_PATH, TID_BOTH, TID_NEVER, TID_COMMENT, TID_EXTRA };

typedef struct {
    const TreeEnv *env;
    int            mode;
    struct Window *w;
    struct Gadget *gl, *g_scroll, *g_info, *g_text;
    const char    *title, *go, *sys;
    UWORD         *pen;
    UWORD          bx, by, bw, bh, lx, ly, lw, rowh, nvis, legend_y;
    Block         *blocks;
    TNode         *roots;
    TNode        **rows;
    LONG           nrows, maxrows, top, cur, synced, lrow;
    ULONG          lsec, lmic;
    Machine       *m;
    BOOL           clashes, nomem, plain, kit;
    const char    *legend;
    const char    *extra;           /* a button of the caller's */
    BOOL           washit;
    char          *back[64];                   /* unticked: out of the ignore pack */
    LONG           nback;
    char          *text;                       /* the string gadget's text */
    ULONG          textsize;
    char           info[160], path[AB_PATHLEN], full[AB_PATHLEN];
} Tree;

struct Review {
    Tree    t;
    TNode  *at[128];                           /* the last path added      */
    LONG    nat;
    TNode  *cur;                               /* rv_choose: reads along   */
    char    curpath[AB_PATHLEN], last[AB_PATHLEN];
    BOOL    began, never;
    TNode  *lines, *lfile;                     /* the startup files, and the last one */
};

LONG ui_ask(struct Window *w, const char *body, const char *arg, const char *buttons)
{
    struct EasyStruct es;
    IPTR a[1];
    a[0] = (IPTR)arg;
    es.es_StructSize   = sizeof(es);
    es.es_Flags        = 0;
    es.es_Title        = (UBYTE *)SETUPSYNC_VERTITLE;
    es.es_TextFormat   = (UBYTE *)body;
    es.es_GadgetFormat = (UBYTE *)buttons;
    return EasyRequestArgs(w, &es, NULL, (APTR)a);
}

/* ---- nodes ------------------------------------------------------------------ */
static void *take(Tree *t, ULONG size)
{
    Block *b = t->blocks;
    void *p;
    size = ALIGN(size);
    if (!b || b->used + size > BLOCKSIZE) {
        b = (Block *)mem_alloc(BLOCKSIZE);
        if (!b) { t->nomem = TRUE; return NULL; }
        b->used = ALIGN(sizeof(Block));
        b->next = t->blocks;
        t->blocks = b;
    }
    p = (char *)b + b->used;
    b->used += size;
    return p;
}

static TNode *node_new(Tree *t, TNode *parent, const char *name, ULONG len, UBYTE type)
{
    TNode *n = (TNode *)take(t, sizeof(TNode));
    char *s = n ? (char *)take(t, len + 1) : NULL;
    if (!s) return NULL;
    memcpy(s, name, len);
    s[len] = 0;
    n->name = s;
    n->parent = parent;
    n->type = type;
    n->depth = parent ? (UBYTE)(parent->depth + 1) : 0;
    return n;
}

static BOOL isdir(const TNode *n) { return n->type == REC_DIR; }

static void node_path(const TNode *n, char *buf, ULONG size)
{
    if (!n->parent) { ab_strlcpy(buf, n->name, size); return; }
    node_path(n->parent, buf, size);
    ab_join(buf, size, buf, n->name);
}

/* the next one in the order of the paths; within: stay below it */
static TNode *step(TNode *n, const TNode *within)
{
    if (n->child) return n->child;
    while (n && n != within) {
        if (n->next) return n->next;
        n = n->parent;
    }
    return NULL;
}

static BOOL before(const TNode *a, const TNode *b)
{
    if (isdir(a) != isdir(b)) return isdir(a);
    return ab_stricmp(a->name, b->name) <= 0;
}

static TNode *sorted(TNode *l)
{
    TNode *a = l, *b, *slow = l, *fast, *out = NULL, **tail = &out;
    if (!l || !l->next) return l;
    for (fast = l->next; fast && fast->next; fast = fast->next->next) slow = slow->next;
    b = slow->next; slow->next = NULL;
    a = sorted(a); b = sorted(b);
    while (a && b) {
        TNode **p = before(a, b) ? &a : &b;
        *tail = *p; tail = &(*p)->next; *p = (*p)->next;
    }
    *tail = a ? a : b;
    return out;
}

typedef struct { Tree *t; TNode *parent, *list; } Load;
static BOOL load_fn(void *ud, const PInfo *pi)
{
    Load *l = (Load *)ud;
    TNode *n;
    if (l->t->mode == TM_PICK && pi->type != REC_DIR) return TRUE;
    n = node_new(l->t, l->parent, pi->name, strlen(pi->name), pi->type);
    if (!n) return FALSE;
    n->size = pi->size;
    n->next = l->list; l->list = n;
    return TRUE;
}

static TNode *load(Tree *t, TNode *parent, const char *dir)
{
    Load l;
    l.t = t; l.parent = parent; l.list = NULL;
    plat_scandir(dir, load_fn, &l);
    return sorted(l.list);
}

static void open_node(Tree *t, TNode *n, BOOL open)
{
    if (!isdir(n)) return;
    if (!open) { n->flags &= (UBYTE)~TN_OPEN; return; }
    if (t->mode != TM_REVIEW && !(n->flags & TN_LOADED)) {
        node_path(n, t->path, sizeof(t->path));
        if (t->mode == TM_NEVER) ab_join(t->full, sizeof(t->full), t->sys, t->path);
        n->child = load(t, n, t->mode == TM_NEVER ? t->full : t->path);
        n->flags |= TN_LOADED;
    }
    n->flags |= TN_OPEN;
}

/* Open the drawers on the way to path. */
static void open_to(Tree *t, const char *path)
{
    TNode *n = t->roots;
    while (n) {
        ULONG l;
        node_path(n, t->full, sizeof(t->full));
        l = strlen(t->full);
        if (!ab_stricmp(t->full, path)) return;
        if (isdir(n) && !ab_strnicmp(t->full, path, l) && (path[l] == '/' || (l && t->full[l - 1] == ':'))) {
            open_node(t, n, TRUE);
            n = n->child;
        } else n = n->next;
    }
}

static void rebuild(Tree *t)
{
    TNode *n, *keep = t->cur < t->nrows && t->nrows ? t->rows[t->cur] : NULL;
    t->nrows = 0;
    for (n = t->roots; n; ) {
        if (t->nrows >= t->maxrows) {
            LONG max = t->maxrows ? t->maxrows * 2 : 256;
            TNode **r = (TNode **)mem_alloc((ULONG)max * sizeof(TNode *));
            if (!r) { t->nomem = TRUE; break; }
            if (t->rows) { memcpy(r, t->rows, (ULONG)t->nrows * sizeof(TNode *)); mem_free(t->rows); }
            t->rows = r; t->maxrows = max;
        }
        if (n == keep) t->cur = t->nrows;
        t->rows[t->nrows++] = n;
        if ((n->flags & TN_OPEN) && n->child) n = n->child;
        else {
            while (n && !n->next) n = n->parent;
            if (n) n = n->next;
        }
    }
    if (t->cur >= t->nrows) t->cur = t->nrows ? t->nrows - 1 : 0;
}

static void tree_free(Tree *t)
{
    while (t->blocks) { Block *b = t->blocks; t->blocks = b->next; mem_free(b); }
    if (t->rows) mem_free(t->rows);
    t->rows = NULL;
}

/* ---- ticks ------------------------------------------------------------------- */
#define ST_OFF  0
#define ST_ON   1
#define ST_PART 2
#define ST_BOTH 3                 /* the question mark                     */
#define ST_NONE 4                 /* no box                                */
#define ST_PLUS 5                 /* a kit: only what is ticked in it      */

/* a drawer of the disk in the list for a kit */
static BOOL kitdir(const Tree *t, const TNode *n) { return t->mode == TM_REVIEW && t->kit && isdir(n) && !n->id; }
static BOOL in_whole(const TNode *n) { for (; n; n = n->parent) if (n->flags & TN_WHOLE) return TRUE; return FALSE; }

/* one walk: how many changes and ticks each line holds */
static void count(Tree *t)
{
    TNode *n;
    for (n = t->roots; n; n = step(n, NULL)) n->nself = n->non = 0;
    for (n = t->roots; n; n = step(n, NULL)) {
        TNode *p;
        if (!(n->flags & TN_SELF) || n->kind > RK_ASK) continue;
        for (p = n; p; p = p->parent) { p->nself++; if (n->flags & TN_ON) p->non++; }
    }
}

/* "Never touch": 1 = on the list, 2 = in something that is, 3 = holds something that is */
static LONG never_state(Tree *t, const TNode *n)
{
    LONG i, r = 0;
    ULONG l;
    node_path(n, t->path, sizeof(t->path));
    l = strlen(t->path);
    for (i = 0; i < t->m->nnever; i++) {
        const char *v = t->m->never[i];
        ULONG k = strlen(v);
        if (pat_is_wild(v)) { if (pat_match(v, t->path)) return 2; continue; }
        if (!ab_stricmp(v, t->path)) return 1;
        if (!ab_strnicmp(v, t->path, k) && t->path[k] == '/') return 2;
        if (!ab_strnicmp(v, t->path, l) && v[l] == '/') r = 3;
    }
    return r;
}

/* In the ignore pack: -1 no, 0 not any more, 1 yes.  Leaves the path in t->path. */
static LONG ignored(Tree *t, const TNode *n)
{
    LONG k, i;
    node_path(n, t->path, sizeof(t->path));
    k = ss_in_kit(t->path);
    if (k < 0 || ab_stricmp(ss_kitname(k), SS_IGNORED)) return -1;
    for (i = 0; i < t->nback; i++) {
        ULONG l = strlen(t->back[i]);
        if (!ab_strnicmp(t->back[i], t->path, l) && (!t->path[l] || t->path[l] == '/')) return 0;
    }
    return 1;
}

static void unignore(Tree *t)                   /* the path in t->path */
{
    LONG i, on = ab_stricmp("", t->path);
    for (i = 0; i < t->nback; i++) if (!ab_stricmp(t->back[i], t->path)) { mem_free(t->back[i]); t->back[i] = t->back[--t->nback]; return; }
    if (!on) return;
    if (t->nback == 64 || !(t->back[t->nback] = ab_strdup(t->path))) { ui_ask(t->w, GS(MSG_TOO_MANY_AT_ONCE_PRESS_OK_FIRST), "", GS(MSG_OK)); return; }
    t->nback++;
}

static LONG state(Tree *t, const TNode *n)
{
    if (t->mode == TM_PICK) return ST_NONE;
    if (t->mode == TM_NEVER) {
        LONG s = ignored(t, n);
        if (s >= 0) return s ? ST_ON : ST_OFF;
        if (ss_mode(t->path) == MODE_NEVER) return ST_NONE;      /* of the fixed list */
        s = never_state(t, n);
        return s == 0 ? ST_OFF : s == 3 ? ST_PART : ST_ON;
    }
    if (n->flags & TN_NEVER) return ST_NONE;
    if ((n->flags & TN_SELF) && n->kind == RK_CLASH) return ST_BOTH;
    if (!n->nself) return ST_NONE;
    if (kitdir(t, n) && n->non && !in_whole(n) && (n->non != n->nself || !(n->flags & TN_SELF))) return ST_PLUS;
    return !n->non ? ST_OFF : n->non == n->nself ? ST_ON : ST_PART;
}

static void set_below(TNode *top, BOOL on)
{
    TNode *n;
    for (n = top; n; n = step(n, top)) {
        if (!(n->flags & TN_SELF) || n->kind > RK_ASK || (n->flags & TN_NEVER)) continue;
        if (on) n->flags |= TN_ON; else n->flags &= (UBYTE)~TN_ON;
    }
    if (on) return;
    for (n = top; n; n = step(n, top)) n->flags &= (UBYTE)~TN_WHOLE;
    for (n = top->parent; n; n = n->parent) n->flags &= (UBYTE)~TN_WHOLE;      /* something is left out */
}

/* A kit gets all of this drawer, also what is the same on the master and what comes later. */
static void set_whole(Tree *t, TNode *n)
{
    if (!n->parent && !ab_stricmp(n->name, "S")) {
        ui_ask(t->w, GS(MSG_HOLDS_THE_STARTUP_FILES_AND), n->name, GS(MSG_OK));
        set_below(n, TRUE);
    } else {
        set_below(n, TRUE);
        if (!(n->flags & TN_SELF)) n->flags |= TN_WHOLE;       /* else it is new itself: all of it anyway */
    }
    count(t);
}

static const UWORD answers[] = { MSG_CHANGED_ON_BOTH_LEFT_ALONE, MSG_CHANGED_ON_BOTH_MINE_STAYS, MSG_CHANGED_ON_BOTH_THE_MASTER_S, MSG_CHANGED_ON_BOTH_BOTH_ARE_KEPT };

static LONG clashes_in(TNode *top)
{
    TNode *n;
    LONG c = 0;
    for (n = top; n; n = step(n, top)) if ((n->flags & TN_SELF) && n->kind == RK_CLASH && !(n->flags & TN_NEVER)) c++;
    return c;
}

/* What to do with everything changed on both sides, here and below; top NULL = in the whole list. */
static void both(Tree *t, TNode *top)
{
    char s[120];
    TNode *n;
    LONG a, c = 0;
    if (top) c = clashes_in(top); else for (n = t->roots; n; n = n->next) c += clashes_in(n);
    if (!c) { ui_ask(t->w, GS(MSG_NOTHING_IS_LEFT_THAT_HAS), "", GS(MSG_OK)); return; }
    if (top && (top->flags & TN_SELF) && top->kind == RK_CLASH) snprintf(s, sizeof(s), GS(MSG_BOTH_ONE), top->name);
    else if (top) snprintf(s, sizeof(s), GS(MSG_IN_HAVE), (long)c, top->name);
    else snprintf(s, sizeof(s), GS(MSG_WHOLE_LIST_FILES_HAVE), (long)c);
    a = ui_ask(t->w, GS(MSG_CHANGED_ON_THIS_MACHINE_AND_ON),
               s, GS(MSG_LEAVE_ALONE_KEEP_MINE_TAKE_THE));
    if (!a) return;
    for (n = top ? top : t->roots; n; n = step(n, top)) if ((n->flags & TN_SELF) && n->kind == RK_CLASH && !(n->flags & TN_NEVER)) n->answer = (UBYTE)(a - 1);
}

/* The button: the whole list, or only the line's drawer. */
static void both_button(Tree *t, TNode *cur)
{
    LONG all = 0, here = cur ? clashes_in(cur) : 0, a = 1;
    TNode *n;
    for (n = t->roots; n; n = n->next) all += clashes_in(n);
    if (here && here < all) a = ui_ask(t->w, GS(MSG_ANSWER_FOR_THE_WHOLE_LIST_OR), cur->name, GS(MSG_WHOLE_LIST_ONLY_THIS_CANCEL));
    if (a) both(t, a == 1 ? NULL : cur);
}

static void toggle(Tree *t, TNode *n)
{
    LONG s = state(t, n);
    if (s == ST_NONE) return;
    if (t->mode == TM_REVIEW) {
        if (s == ST_BOTH) both(t, n);
        else { set_below(n, kitdir(t, n) ? s == ST_OFF : s != ST_ON); count(t); }
        return;
    }
    s = ignored(t, n);
    if (s >= 0) {
        LONG i;
        ULONG l;
        for (i = 0; !s && i < t->nback; i++) {       /* a drawer above it was unticked */
            l = strlen(t->back[i]);
            if (!ab_strnicmp(t->back[i], t->path, l) && t->path[l] == '/') { ui_ask(t->w, GS(MSG_TICK_THE_DRAWER_ABOVE_IT), t->path, GS(MSG_OK)); return; }
        }
        unignore(t);
        return;
    }
    s = never_state(t, n);                          /* leaves the path in t->path */
    ab_strlcpy(t->full, t->path, sizeof(t->full));
    if (s == 1) mc_allow(t->m, t->full);
    else if (s == 2) ui_ask(t->w, GS(MSG_IS_COVERED_BY_THE_DRAWER_IT_IS), t->full, GS(MSG_OK));
    else {
        LONG i;
        ULONG l = strlen(t->full);
        for (i = 0; i < t->m->nnever; )              /* what is in it is covered now */
            if (!ab_strnicmp(t->m->never[i], t->full, l) && t->m->never[i][l] == '/') {
                char v[160];
                ab_strlcpy(v, t->m->never[i], sizeof(v));
                mc_allow(t->m, v);
            } else i++;
        if (!mc_never(t->m, t->full)) ui_ask(t->w, GS(MSG_CANNOT_BE_ADDED_THE_LIST_IS), t->full, GS(MSG_OK));
    }
}

static BOOL drop(Tree *t, TNode *n, BOOL *never);

static void never_touch(Tree *t, TNode *n, BOOL *never)
{
    if (n->id == -3) n = n->parent;
    if (n->flags & TN_NEVER) return;
    node_path(n, t->full, sizeof(t->full));
    if (n->id > 0 && n->canblock) {
        LONG a = ui_ask(t->w, GS(MSG_NEVER_AGAIN_NOT_ASKED_ABOUT), n->name, GS(MSG_NEVER_AGAIN_BLOCK_THESE_LINES));
        if (!a) return;
        n->block = a == 2;
    } else if (n->id) {
        if (!ui_ask(t->w, n->id == -1 || n->whole ? GS(MSG_NEVER_SYNC_THE_LINES_OF_ON_THIS) : n->id == -2 ? GS(MSG_NEVER_ASK_AGAIN_ABOUT_ANY_OF) : GS(MSG_NEVER_ASK_AGAIN_ABOUT_THIS),
                    n->id == -2 ? "" : n->whole ? n->parent->name : n->name, GS(MSG_NEVER_AGAIN_CANCEL))) return;
    } else if (!ui_ask(t->w, isdir(n) ? GS(MSG_NEVER_SYNC_THE_DRAWER_AND_ALL)
                               : GS(MSG_NEVER_SYNC_ON_THIS_MACHINE), t->full, GS(MSG_NEVER_TOUCH_IT_CANCEL))) return;
    if (!drop(t, n, never)) { ui_ask(t->w, GS(MSG_CANNOT_BE_ADDED_THE_LIST_IS_2), t->full, GS(MSG_OK)); return; }
    count(t);
}

/* Put a line on the machine's list and out of this one. */
static BOOL drop(Tree *t, TNode *n, BOOL *never)
{
    TNode *k;
    node_path(n, t->full, sizeof(t->full));
    if (n->id) {
        if (n->id > 0 && n->whole) n = n->parent;
        if (n->id == -1) { if (!mc_never(t->m, n->name)) return FALSE; }
        *never = TRUE;
        goto out;
    }
    /* a name such as "x(1)" reads as a pattern, which may not match itself */
    if ((pat_is_wild(t->full) && !pat_match(t->full, t->full)) || !mc_never(t->m, t->full)) return FALSE;
    *never = TRUE;
out:
    set_below(n, FALSE);
    for (k = n; k; k = step(k, n)) { k->flags |= TN_NEVER; k->answer = CF_SKIP; }
    return TRUE;
}

#define UNTICKED(n) (((n)->flags & (TN_SELF | TN_ON | TN_NEVER)) == TN_SELF && (n)->kind == RK_CHANGE)

/* Differences in startup files from before the first sync that got no answer. */
static BOOL old_ones(Tree *t, BOOL *never)
{
    char s[24];
    TNode *n;
    ULONG c = 0;
    LONG a;
#define OLD(n) ((n)->id > 0 && (n)->first && !((n)->flags & (TN_NEVER | TN_ON)) && (n)->answer == CF_SKIP)
    for (n = t->roots; n; n = step(n, NULL)) if (OLD(n)) c++;
    if (!c) return TRUE;
    snprintf(s, sizeof(s), "%lu", (unsigned long)c);
    a = ui_ask(t->w, GS(MSG_OLD_DIFFERENCES_IN_THE_STARTUP), s, GS(MSG_MEANT_TO_BE_SO_ASK_AGAIN_BACK));
    if (!a) return FALSE;
    if (a == 1) for (n = t->roots; n; n = step(n, NULL)) if (OLD(n)) { n->flags |= TN_NEVER; *never = TRUE; }
    count(t);
    return TRUE;
}

/* Before it starts: is what was unticked left out now, or for good?  FALSE = back to the list. */
static BOOL unticked(Tree *t, BOOL *never)
{
    char s[24];
    TNode *n, *k;
    ULONG c = 0, on = 0, bad = 0;
    LONG a;
    for (n = t->roots; n; n = step(n, NULL)) { if (UNTICKED(n)) c++; if (n->flags & TN_ON) on++; }
    if (!on && t->text) return TRUE;                 /* nothing to publish: that is said later */
    if (!c) return old_ones(t, never);
    snprintf(s, sizeof(s), "%lu", (unsigned long)c);
    a = ui_ask(t->w, GS(MSG_YOU_UNTICKED_ONLY_THIS_TIME), s, GS(MSG_ONLY_THIS_TIME_NEVER_AGAIN_BACK));
    if (!a) return FALSE;
    if (a == 1) return old_ones(t, never);
    count(t);
    for (n = t->roots; n; n = step(n, NULL)) {
        if (!UNTICKED(n)) continue;
        /* a new drawer with nothing ticked in it: one line covers it all */
        if (isdir(n)) {
            for (k = n->child ? n : NULL; k; k = step(k, n)) if ((k->flags & TN_SELF) && !UNTICKED(k)) break;
            if (k) continue;
        }
        if (!drop(t, n, never)) bad++;
    }
    count(t);
    if (!bad) return old_ones(t, never);
    snprintf(s, sizeof(s), "%lu", (unsigned long)bad);
    return ui_ask(t->w, GS(MSG_CANNOT_BE_REMEMBERED_THE_LIST), s, GS(MSG_GO_ON_BACK_TO_THE_LIST)) != 0;
}

/* ---- the review's data ---------------------------------------------------------- */
Review *rv_new(void)
{
    Review *r = (Review *)mem_alloc(sizeof(Review));
    if (r) r->t.mode = TM_REVIEW;
    return r;
}

void rv_free(Review *r)
{
    if (!r) return;
    tree_free(&r->t);
    mem_free(r);
}

BOOL rv_add(Review *r, const char *path, UBYTE type, ULONG size, const char *what, UBYTE kind, BOOL deletes)
{
    LONG d = 0;
    const char *p = path;
    for (;;) {
        ULONG l = 0;
        BOOL last;
        TNode *n;
        while (p[l] && p[l] != '/') l++;
        last = !p[l];
        n = d < r->nat ? r->at[d] : NULL;
        if (last || !n || ab_strnicmp(n->name, p, l) || n->name[l]) {
            TNode *parent = d ? r->at[d - 1] : NULL, *nn;
            if (d >= 127) return FALSE;
            nn = node_new(&r->t, parent, p, l, last ? type : REC_DIR);
            if (!nn) return FALSE;
            if (n) n->next = nn;
            else if (parent) parent->child = nn;
            else r->t.roots = nn;
            r->at[d] = nn;
            r->nat = d + 1;
            if (last) {
                if (kind == RK_GONE) { kind = RK_CLASH; nn->answer = CF_MASTER; }
                nn->size = size; nn->what = what; nn->kind = kind;
                nn->flags = (UBYTE)(TN_SELF | (kind == RK_CHANGE ? TN_ON : 0) | (deletes ? TN_DELETE : 0));
                if (kind == RK_CLASH) r->t.clashes = TRUE;
                return TRUE;
            }
        }
        p += l + 1;
        d++;
    }
}

void rv_button(Review *r, const char *label) { r->t.extra = label; }
BOOL rv_extra(const Review *r) { return r->t.washit; }
void rv_plain(Review *r, const char *legend) { r->t.plain = TRUE; r->t.legend = legend; }
void rv_kit(Review *r)
{
    rv_plain(r, GS(MSG_ONLY_WHAT_IS_TICKED_IN_IT));
    r->t.kit = TRUE;
}

BOOL rv_lines(Review *r, LONG id, const LineInfo *f)
{
    TNode *n, *l, **tail;
    LONG i;
    if (!r->lines) {
        n = node_new(&r->t, NULL, GS(MSG_LINES_IN_STARTUP_FILES), strlen(GS(MSG_LINES_IN_STARTUP_FILES)), REC_DIR);
        if (!n) return FALSE;
        n->id = -2; n->flags = TN_OPEN;
        n->next = r->t.roots; r->t.roots = r->lines = n;
    }
    if (!r->lfile || ab_stricmp(r->lfile->name, f->file)) {
        n = node_new(&r->t, r->lines, f->file, strlen(f->file), REC_DIR);
        if (!n) return FALSE;
        n->id = -1; n->flags = TN_OPEN;
        if (r->lfile) r->lfile->next = n; else r->lines->child = n;
        r->lfile = n;
    }
    n = node_new(&r->t, r->lfile, f->label, strlen(f->label), REC_DIR);
    l = n ? (TNode *)take(&r->t, strlen(f->what) + 1) : NULL;
    if (!l) return FALSE;
    strcpy((char *)l, f->what);
    n->what = (const char *)l;
    n->id = (WORD)id; n->kind = f->kind; n->first = f->first; n->whole = f->whole; n->canblock = f->canblock;
    n->flags = (UBYTE)(TN_SELF | (f->kind == RK_CHANGE ? TN_ON : 0));
    if (r->t.kit && f->kind != RK_INFO) { n->kind = RK_CHANGE; n->flags = f->nold ? TN_SELF | TN_ON | TN_OPEN : TN_OPEN; }
    if (f->kind == RK_CLASH) r->t.clashes = TRUE;
    for (tail = &r->lfile->child; *tail; tail = &(*tail)->next) ;
    *tail = n;
    for (i = 0, tail = &n->child; i < f->nold + f->nnew; i++, tail = &(*tail)->next) {
        char s[120];
        snprintf(s, sizeof(s), "%s %.110s", i < f->nold ? "-" : "+", tx_line(id - 1, i));
        *tail = node_new(&r->t, n, s, strlen(s), REC_FILE);
        if (!*tail) return FALSE;
        (*tail)->id = -3;
        (*tail)->what = "";
        if (r->t.kit && !f->nold && f->kind != RK_INFO) (*tail)->flags = TN_SELF | TN_ON;
    }
    return TRUE;
}

BOOL rv_on(const Review *r, const char *top)
{
    const TNode *n;
    for (n = r->t.roots; n; n = n->next) if (!ab_stricmp(n->name, top)) return (n->flags & TN_ON) != 0;
    return FALSE;
}

BOOL rv_lineon(void *review, LONG i, LONG k)
{
    TNode *n = ((Review *)review)->lines, *top = n;
    for (; n; n = step(n, top)) {
        if (n->id != i + 1) continue;
        if (!(n->flags & TN_SELF)) for (n = n->child; n && k; k--) n = n->next;
        return n && n->kind == RK_CHANGE && (n->flags & TN_ON);
    }
    return FALSE;
}

LONG rv_line(void *review, LONG i)
{
    TNode *n = ((Review *)review)->lines;
    TNode *top = n;
    for (; n; n = step(n, top)) {
        if (n->id != i + 1) continue;
        if (n->flags & TN_NEVER) return n->block ? -3 : -2;
        if (n->kind == RK_CLASH) return n->answer;
        return n->flags & TN_ON ? CF_SKIP : -1;
    }
    return -1;
}

void rv_totals(Review *r, RvTotals *t)
{
    static const char *const sysdirs[] = { "C", "Classes", "Devs", "L", "Libs", "S", "System" };
    TNode *n;
    memset(t, 0, sizeof(*t));
    for (n = r->t.roots; n; n = step(n, NULL)) {
        const TNode *top = n;
        ULONG i;
        if (n->block) t->blocks++;
        if (!(n->flags & TN_SELF) || (n->flags & TN_NEVER) || n->kind == RK_INFO) continue;
        if (n->kind == RK_CLASH) { t->clashes++; if (n->answer != CF_SKIP) t->answered++; if (n->answer < CF_MASTER) continue; }
        else {
            t->changes++;
            if (!(n->flags & TN_ON)) continue;
            t->ticked++;
        }
        if (n->flags & TN_DELETE) t->deletes++; else t->bytes += n->size;
        while (top->parent) top = top->parent;
        for (i = 0; i < sizeof(sysdirs) / sizeof(sysdirs[0]); i++) if (n->type == REC_FILE && !ab_stricmp(top->name, sysdirs[i])) t->system++;
    }
}

/* The engine asks in the order of the paths, so this reads along. */
LONG rv_wholes(void *review, const char **to, LONG max)
{
    Tree *t = &((Review *)review)->t;
    TNode *n;
    LONG c = 0;
    char *p;
    for (n = t->roots; n; n = step(n, NULL)) {
        if (!(n->flags & TN_WHOLE) || in_whole(n->parent)) continue;
        node_path(n, t->path, sizeof(t->path));
        if (c == max || !(p = (char *)take(t, strlen(t->path) + 1))) return -1;
        strcpy(p, t->path);
        to[c++] = p;
    }
    return c;
}

LONG rv_choose(void *review, const char *path)
{
    Review *r = (Review *)review;
    int c = 1;
    if (!r->began || ss_pathcmp(path, r->last) < 0) {
        r->began = TRUE;
        r->cur = r->lines ? r->lines->next : r->t.roots;
        if (r->cur) node_path(r->cur, r->curpath, sizeof(r->curpath));
    }
    ab_strlcpy(r->last, path, sizeof(r->last));
    while (r->cur && (c = ss_pathcmp(r->curpath, path)) < 0) {
        r->cur = step(r->cur, NULL);
        if (r->cur) node_path(r->cur, r->curpath, sizeof(r->curpath));
    }
    if (!r->cur || c || !(r->cur->flags & TN_SELF)) return CF_SKIP;      /* not a change: nothing to leave out */
    if (r->cur->flags & TN_NEVER) return -1;
    if (r->cur->kind == RK_CLASH) return r->cur->answer;
    return r->cur->flags & TN_ON ? CF_SKIP : -1;
}

/* ---- drawing ------------------------------------------------------------------------ */
static UWORD textw(struct RastPort *rp, const char *s) { return (UWORD)TextLength(rp, (CONST_STRPTR)s, strlen(s)); }

static void set_text(struct Gadget *g, struct Window *w, ULONG tag, const char *s)
{
    struct TagItem tg[2];
    tg[0].ti_Tag = tag;      tg[0].ti_Data = (IPTR)s;
    tg[1].ti_Tag = TAG_DONE; tg[1].ti_Data = 0;
    GT_SetGadgetAttrsA(g, w, NULL, tg);
}

static void update_info(Tree *t)
{
    if (t->mode == TM_REVIEW) {
        RvTotals v;
        char size[24];
        rv_totals((Review *)t, &v);                  /* t is its first member */
        ab_sizestr(v.bytes, size, sizeof(size));
        snprintf(t->info, sizeof(t->info), GS(MSG_OF_TICKED), (unsigned long)v.ticked, (unsigned long)v.changes, size);
        if (v.deletes) snprintf(t->info + strlen(t->info), sizeof(t->info) - strlen(t->info), GS(MSG_DELETED_2), (unsigned long)v.deletes);
        if (v.clashes) snprintf(t->info + strlen(t->info), sizeof(t->info) - strlen(t->info), GS(MSG_CHANGED_ON_BOTH_SIDES), (unsigned long)v.clashes);
    } else if (t->mode == TM_NEVER)
        snprintf(t->info, sizeof(t->info), GS(MSG_ON_THE_LIST), (long)t->m->nnever);
    else return;
    if (t->nomem) ab_strlcpy(t->info, GS(MSG_NOT_ENOUGH_MEMORY_TO_SHOW), sizeof(t->info));
    set_text(t->g_info, t->w, GTTX_Text, t->info);
}

static void update_scroller(Tree *t)
{
    struct TagItem tg[4];
    tg[0].ti_Tag = GTSC_Top;     tg[0].ti_Data = (ULONG)t->top;
    tg[1].ti_Tag = GTSC_Total;   tg[1].ti_Data = (ULONG)t->nrows;
    tg[2].ti_Tag = GTSC_Visible; tg[2].ti_Data = t->nvis;
    tg[3].ti_Tag = TAG_DONE;     tg[3].ti_Data = 0;
    GT_SetGadgetAttrsA(t->g_scroll, t->w, NULL, tg);
}

static void frame(struct RastPort *rp, LONG x0, LONG y0, LONG x1, LONG y1)
{
    Move(rp, x0, y0); Draw(rp, x1, y0); Draw(rp, x1, y1); Draw(rp, x0, y1); Draw(rp, x0, y0);
}

static void bevel(Tree *t)
{
    struct RastPort *rp = t->w->RPort;
    LONG x0 = t->bx, y0 = t->by, x1 = t->bx + t->bw - 1, y1 = t->by + t->bh - 1;
    SetAPen(rp, t->pen[SHADOWPEN]);
    Move(rp, x0, y1); Draw(rp, x0, y0); Draw(rp, x1 - 1, y0);
    Move(rp, x0 + 1, y1 - 1); Draw(rp, x0 + 1, y0 + 1);
    SetAPen(rp, t->pen[SHINEPEN]);
    Move(rp, x1, y0); Draw(rp, x1, y1); Draw(rp, x0 + 1, y1);
    Move(rp, x1 - 1, y0 + 1); Draw(rp, x1 - 1, y1 - 1);
}

static void row_geom(Tree *t, const TNode *n, LONG *ex, LONG *cx, LONG *nx)
{
    *ex = t->lx + 2 + (LONG)n->depth * t->rowh;
    *cx = *ex + t->rowh;
    *nx = t->mode == TM_PICK ? *cx + 2 : *cx + t->rowh + 6;
}

static void right_text(Tree *t, const TNode *n, char *b, ULONG size)
{
    char s[24];
    b[0] = 0;
    if (t->mode == TM_PICK) { if (n->what) ab_strlcpy(b, n->what, size); return; }
    if (t->mode == TM_NEVER) {
        LONG m;
        node_path(n, t->path, sizeof(t->path));
        m = ss_in_kit(t->path);
        if (m >= 0) {
            if (!ab_stricmp(ss_kitname(m), SS_IGNORED)) ab_strlcpy(b, ignored(t, n) ? GS(MSG_IN_THE_IGNORE_PACK) : GS(MSG_SYNCED_AGAIN), size);
            else snprintf(b, size, GS(MSG_INSTALL_PACK_3), ss_kitname(m));
            return;
        }
        if (isdir(n) && ss_kit_below(t->path)) { ab_strlcpy(b, GS(MSG_SOMETHING_IN_IT_IS_IGNORED), size); return; }
        m = ss_mode(t->path);
        if (m == MODE_NEVER) ab_strlcpy(b, GS(MSG_NEVER_SYNCED_ON_ANY_MACHINE), size);
        else if (m == MODE_LOCAL) ab_strlcpy(b, GS(MSG_NOT_SYNCED_SEE_THE_SETTINGS), size);
        else if (m == MODE_ASK) ab_strlcpy(b, GS(MSG_ASKED_ABOUT), size);
        return;
    }
    if (n->block) { ab_strlcpy(b, GS(MSG_BLOCKED_WITH_NOSYNC), size); return; }
    if (n->flags & TN_NEVER) { ab_strlcpy(b, GS(MSG_NEVER_TOUCHED_FROM_NOW_ON), size); return; }
    if (n->flags & TN_WHOLE) { ab_strlcpy(b, GS(MSG_ALL_FILES_IN_IT_ALSO_LATER_ONES), size); return; }
    if (!(n->flags & TN_SELF)) return;
    if (n->kind == RK_CLASH && !(n->first && n->answer == CF_SKIP)) { ab_strlcpy(b, (n->flags & TN_DELETE) && n->answer == CF_MASTER ? GS(MSG_CHANGED_ON_BOTH_DELETED) : GS(answers[n->answer]), size); return; }
    ab_strlcpy(b, n->what, size);
    if (n->type == REC_FILE && !n->id && !(n->flags & TN_DELETE)) {
        ab_sizestr((ABQ)n->size, s, sizeof(s));
        ab_strlcat(b, "  ", size);
        ab_strlcat(b, s, size);
    }
}

static void draw_row(Tree *t, LONG vis)
{
    struct RastPort *rp = t->w->RPort;
    LONG i = t->top + vis, y = t->ly + vis * t->rowh, ex, cx, nx, rx = t->lx + t->lw - 3, ty, bs, st;
    UWORD bg = t->pen[BACKGROUNDPEN], fg;     /* the pair every palette can show */
    TNode *n;
    char right[80];
    ULONG len;

    n = i < t->nrows ? t->rows[i] : NULL;
    if (n && i == t->cur) bg = t->pen[FILLPEN];
    SetAPen(rp, bg);
    RectFill(rp, t->lx, y, t->lx + t->lw - 1, y + t->rowh - 1);
    if (!n) return;
    st = state(t, n);
    fg = i == t->cur ? t->pen[FILLTEXTPEN] : t->pen[TEXTPEN];
    row_geom(t, n, &ex, &cx, &nx);
    ty = y + (t->rowh - t->env->fh) / 2 + t->env->baseline;
    SetDrMd(rp, JAM1);

    bs = t->rowh - 5;                                  /* + / - */
    if (isdir(n) && (n->child || (t->mode != TM_REVIEW && !(n->flags & TN_LOADED))) && ex + bs < rx) {
        LONG bx = ex + 1, by = y + 2, mid = by + bs / 2;
        SetAPen(rp, t->pen[TEXTPEN]);
        frame(rp, bx, by, bx + bs, by + bs);
        Move(rp, bx + 2, mid); Draw(rp, bx + bs - 2, mid);
        if (!(n->flags & TN_OPEN)) { Move(rp, bx + bs / 2, by + 2); Draw(rp, bx + bs / 2, by + bs - 2); }
    }
    if (st != ST_NONE && cx + t->rowh < rx) {          /* the tick box */
        LONG x0 = cx, y0 = y + 1, x1 = cx + t->rowh, y1 = y + t->rowh - 2;
        SetAPen(rp, t->pen[BACKGROUNDPEN]);
        RectFill(rp, x0 + 1, y0 + 1, x1 - 1, y1 - 1);
        SetAPen(rp, t->pen[TEXTPEN]);
        frame(rp, x0, y0, x1, y1);
        if (st == ST_ON) {
            LONG k;
            for (k = 0; k < 2; k++) {
                Move(rp, x0 + 2 + k, y0 + (y1 - y0) / 2);
                Draw(rp, x0 + (x1 - x0) / 3 + 1 + k, y1 - 2);
                Draw(rp, x1 - 3 + k, y0 + 2);
            }
        } else if (st == ST_PLUS) {
            LONG mx = (x0 + x1) / 2, my = (y0 + y1) / 2;
            Move(rp, x0 + 3, my); Draw(rp, x1 - 3, my);
            Move(rp, mx, y0 + 3); Draw(rp, mx, y1 - 3);
        } else if (st == ST_PART) {
            SetAPen(rp, t->pen[FILLPEN]);
            RectFill(rp, x0 + 3, y0 + 3, x1 - 3, y1 - 3);
        } else if (st == ST_BOTH) {
            const char *q = n->answer == CF_MINE ? "M" : n->answer == CF_MASTER ? "T" : n->answer == CF_BOTH ? "B" : "?";
            Move(rp, x0 + (x1 - x0 + 1 - textw(rp, q)) / 2, ty);
            Text(rp, (CONST_STRPTR)q, 1);
        }
    }
    right_text(t, n, right, sizeof(right));
    SetAPen(rp, fg);
    if (right[0]) {
        LONG w = textw(rp, right);
        if (rx - w > nx + 40) {
            Move(rp, rx - w, ty);
            Text(rp, (CONST_STRPTR)right, strlen(right));
            rx -= w + 12;
        }
    }
    len = strlen(n->name);
    while (len && nx + TextLength(rp, (CONST_STRPTR)n->name, len) > rx) len--;
    if (len) { Move(rp, nx, ty); Text(rp, (CONST_STRPTR)n->name, len); }
}

static void draw_list(Tree *t)
{
    LONG v;
    for (v = 0; v < t->nvis; v++) draw_row(t, v);
}

static void draw_legend(Tree *t)
{
    struct RastPort *rp = t->w->RPort;
    const char *s = t->mode == TM_PICK ? t->legend ? t->legend : GS(MSG_CHOOSE_A_DRAWER_OR_TYPE_ITS)
                  : t->mode == TM_NEVER ? GS(MSG_TICKED_NEVER_SENT_REPLACED_OR)
                  : t->plain ? t->legend
                  : t->text ? GS(MSG_COMMENT_ABOVE_UNTICKED_LEFT_OUT)
                  : t->clashes ? GS(MSG_UNTICKED_LEFT_OUT_CHANGED_ON)
                  : GS(MSG_UNTICKED_LEFT_OUT_NOW_OR_FOR);
    ULONG len = strlen(s);
    LONG max = t->w->Width - t->env->bor_r - t->bx - 4;
    while (len && TextLength(rp, (CONST_STRPTR)s, len) > max) len--;
    SetAPen(rp, t->pen[TEXTPEN]);
    SetDrMd(rp, JAM1);
    Move(rp, t->bx, t->legend_y + t->env->baseline);
    Text(rp, (CONST_STRPTR)s, len);
}

static void clamp_top(Tree *t)
{
    if (t->top > t->nrows - t->nvis) t->top = t->nrows - t->nvis;
    if (t->top < 0) t->top = 0;
}

static void show_cur(Tree *t)
{
    if (t->cur < t->top) t->top = t->cur;
    if (t->cur >= t->top + t->nvis) t->top = t->cur - t->nvis + 1;
    clamp_top(t);
}

static void refresh(Tree *t, BOOL rows_changed)
{
    if (rows_changed) rebuild(t);
    clamp_top(t);
    draw_list(t);
    update_scroller(t);
    update_info(t);
}

/* ---- mouse and keys --------------------------------------------------------------------- */
static void click(Tree *t, WORD mx, WORD my, ULONG sec, ULONG mic)
{
    LONG i, ex, cx, nx;
    TNode *n;
    if (mx < t->lx || mx >= t->lx + t->lw || my < t->ly || my >= t->ly + t->nvis * t->rowh) return;
    i = t->top + (my - t->ly) / t->rowh;
    if (i >= t->nrows) return;
    n = t->rows[i];
    row_geom(t, n, &ex, &cx, &nx);
    t->cur = i;
    if (isdir(n) && mx >= ex && mx < cx) {
        open_node(t, n, !(n->flags & TN_OPEN));
        refresh(t, TRUE);
        t->lrow = -1;
    } else if (t->mode != TM_PICK && mx >= cx && mx < cx + t->rowh + 4) {
        if (t->lrow == -2 - i && DoubleClick(t->lsec, t->lmic, sec, mic)) { set_whole(t, n); t->lrow = -1; }
        else { toggle(t, n); t->lrow = kitdir(t, n) ? -2 - i : -1; t->lsec = sec; t->lmic = mic; }
        refresh(t, FALSE);
    } else if (t->lrow == i && DoubleClick(t->lsec, t->lmic, sec, mic)) {
        if (isdir(n)) { open_node(t, n, !(n->flags & TN_OPEN)); refresh(t, TRUE); }
        else { toggle(t, n); refresh(t, FALSE); }
        t->lrow = -1;
    } else {
        t->lrow = i; t->lsec = sec; t->lmic = mic;
        draw_list(t);
    }
}

static void key(Tree *t, UWORD raw, UWORD qual)
{
    TNode *n = t->cur < t->nrows ? t->rows[t->cur] : NULL;
    LONG pg = (qual & 0x0003) ? t->nvis - 1 : 1, r;
    switch (raw) {
    case 0x4C: t->cur -= pg; if (t->cur < 0) t->cur = 0; break;
    case 0x4D: t->cur += pg; if (t->cur >= t->nrows) t->cur = t->nrows ? t->nrows - 1 : 0; break;
    case 0x4E:
        if (n && isdir(n)) {
            if (!(n->flags & TN_OPEN)) { open_node(t, n, TRUE); rebuild(t); }
            else if (n->child) t->cur++;
        }
        break;
    case 0x4F:
        if (n && (n->flags & TN_OPEN)) { open_node(t, n, FALSE); rebuild(t); }
        else if (n && n->parent) for (r = t->cur; r >= 0; r--) if (t->rows[r] == n->parent) { t->cur = r; break; }
        break;
    case 0x7A: t->top -= 3; refresh(t, FALSE); return;             /* wheel */
    case 0x7B: t->top += 3; refresh(t, FALSE); return;
    default: return;
    }
    show_cur(t);
    refresh(t, FALSE);
}

static void vkey(Tree *t, UWORD c)
{
    TNode *n = t->cur < t->nrows ? t->rows[t->cur] : NULL;
    if (!n) return;
    if (c == ' ') { if (state(t, n) == ST_PLUS) set_whole(t, n); else toggle(t, n); refresh(t, FALSE); }
    else if (c == 13) { open_node(t, n, !(n->flags & TN_OPEN)); refresh(t, TRUE); }
}

/* ---- the window ----------------------------------------------------------------------------- */
static struct Gadget *mk(struct Gadget *prev, struct NewGadget *ng, ULONG kind, const char *label, UWORD id,
                         ULONG t1, IPTR d1, ULONG t2, IPTR d2)
{
    struct TagItem tg[3];
    tg[0].ti_Tag = t1 ? t1 : TAG_IGNORE; tg[0].ti_Data = d1;
    tg[1].ti_Tag = t2 ? t2 : TAG_IGNORE; tg[1].ti_Data = d2;
    tg[2].ti_Tag = TAG_DONE;             tg[2].ti_Data = 0;
    ng->ng_GadgetText = (UBYTE *)label;
    ng->ng_GadgetID = id;
    ng->ng_Flags = label ? PLACETEXT_IN : 0;
    return prev ? CreateGadgetA(kind, prev, ng, tg) : NULL;
}

static BOOL run(Tree *t, BOOL *never)
{
    const TreeEnv *e = t->env;
    struct NewGadget ng;
    struct Gadget *prev;
    struct DrawInfo *dri;
    const char *bl[8];
    UWORD bid[8], pad = 4, ww, wh, iw, sw = 18, bh = e->fh + 4, y, nb = 0, bw, i;
    BOOL done = FALSE, ok = FALSE;
    LONG fixed, fit, bar = e->scr->BarHeight + 1;       /* stay below the screen's title */

    if (t->mode == TM_REVIEW) {
        bl[nb] = GS(MSG_OPEN_ALL); bid[nb++] = TID_OPEN;
        bl[nb] = GS(MSG_ALL);      bid[nb++] = TID_ALL;
        bl[nb] = GS(MSG_NONE);     bid[nb++] = TID_NONE;
        if (t->clashes) { bl[nb] = GS(MSG_BOTH); bid[nb++] = TID_BOTH; }
        if (!t->plain) { bl[nb] = GS(MSG_NEVER); bid[nb++] = TID_NEVER; }
        if (t->extra) { bl[nb] = t->extra; bid[nb++] = TID_EXTRA; }
    }
    t->washit = FALSE;
    bl[nb] = GS(MSG_CANCEL); bid[nb++] = TID_CANCEL;
    bl[nb] = t->go;    bid[nb++] = TID_DONE;

    dri = GetScreenDrawInfo(e->scr);
    if (!dri) return FALSE;
    t->pen = dri->dri_Pens;
    t->rowh = (UWORD)(e->fh + 3 < 10 ? 10 : e->fh + 3);
    ww = 620;
    for (i = 0; i < nb; i++) {                       /* a large font needs more */
        UWORD need = (UWORD)(nb * (textw(&e->scr->RastPort, bl[i]) + 12 + pad) + pad + e->bor_l + e->bor_r);
        if (need > ww) ww = need;
    }
    if (ww > e->scr->Width) ww = e->scr->Width;
    iw = ww - e->bor_l - e->bor_r;
    fixed = e->bor_t + pad + 4 + pad + (e->fh + 6) + pad + e->fh + pad + bh + pad + e->bor_b;
    if (t->mode == TM_REVIEW && t->text) fixed += e->fh + 6 + pad;
    fit = (e->scr->Height - bar - fixed) / t->rowh;
    t->nvis = (UWORD)(fit > 30 ? 30 : fit < 4 ? 4 : fit);
    t->bx = e->bor_l + pad; t->by = e->bor_t + pad;
    t->bw = iw - 2 * pad - sw; t->bh = (UWORD)(t->nvis * t->rowh + 4);
    t->lx = t->bx + 2; t->ly = t->by + 2; t->lw = t->bw - 4;

    t->gl = NULL;
    prev = CreateContext(&t->gl);
    memset(&ng, 0, sizeof(ng));
    ng.ng_VisualInfo = e->vi;
    ng.ng_TextAttr = e->scr->Font;
    ng.ng_LeftEdge = t->bx + t->bw; ng.ng_TopEdge = t->by; ng.ng_Width = sw; ng.ng_Height = t->bh;
    ng.ng_GadgetID = TID_SCROLL;
    if (prev) {
        struct TagItem tg[5];
        tg[0].ti_Tag = PGA_Freedom;  tg[0].ti_Data = LORIENT_VERT;
        tg[1].ti_Tag = GTSC_Arrows;  tg[1].ti_Data = 8;
        tg[2].ti_Tag = GA_RelVerify; tg[2].ti_Data = TRUE;
        tg[3].ti_Tag = GA_Immediate; tg[3].ti_Data = TRUE;
        tg[4].ti_Tag = TAG_DONE;     tg[4].ti_Data = 0;
        prev = t->g_scroll = CreateGadgetA(SCROLLER_KIND, prev, &ng, tg);
    }
    y = t->by + t->bh + pad;
    ng.ng_LeftEdge = t->bx; ng.ng_Width = iw - 2 * pad; ng.ng_Height = e->fh + 6;
    if (t->mode != TM_PICK) {
        ng.ng_TopEdge = y;
        prev = t->g_info = mk(prev, &ng, TEXT_KIND, NULL, TID_INFO, GTTX_Border, TRUE, 0, 0);
        y += ng.ng_Height + pad;
    }
    if (t->text) {
        ng.ng_TopEdge = y;
        prev = t->g_text = mk(prev, &ng, STRING_KIND, NULL, t->mode == TM_PICK ? TID_PATH : TID_COMMENT,
                              GTST_String, (IPTR)t->text, GTST_MaxChars, t->textsize - 1);
        y += ng.ng_Height + pad;
    }
    t->legend_y = y;
    y += e->fh + pad;
    bw = (UWORD)((iw - pad * (nb + 1)) / nb);
    ng.ng_TopEdge = y; ng.ng_Height = bh; ng.ng_Width = bw;
    for (i = 0; i < nb; i++) {
        ng.ng_LeftEdge = (WORD)(t->bx + i * (bw + pad));
        prev = mk(prev, &ng, BUTTON_KIND, bl[i], bid[i], 0, 0, 0, 0);
    }
    wh = (UWORD)(y + bh + pad + e->bor_b);
    if (prev) {
        struct TagItem wt[11];
        LONG k = 0;
        wt[k].ti_Tag = WA_Left;      wt[k++].ti_Data = (ULONG)((e->scr->Width - ww) / 2);
        wt[k].ti_Tag = WA_Top;       wt[k++].ti_Data = (ULONG)(e->scr->Height >= wh + bar ? bar + (e->scr->Height - bar - wh) / 2 : e->scr->Height > wh ? e->scr->Height - wh : 0);
        wt[k].ti_Tag = WA_Width;     wt[k++].ti_Data = ww;
        wt[k].ti_Tag = WA_Height;    wt[k++].ti_Data = wh;
        wt[k].ti_Tag = WA_Title;     wt[k++].ti_Data = (IPTR)t->title;
        wt[k].ti_Tag = WA_Gadgets;   wt[k++].ti_Data = (IPTR)t->gl;
        wt[k].ti_Tag = WA_PubScreen; wt[k++].ti_Data = (IPTR)e->scr;
        wt[k].ti_Tag = WA_IDCMP;     wt[k++].ti_Data = IDCMP_CLOSEWINDOW | IDCMP_GADGETUP | IDCMP_GADGETDOWN | IDCMP_MOUSEMOVE |
                                                       IDCMP_MOUSEBUTTONS | IDCMP_RAWKEY | IDCMP_VANILLAKEY | IDCMP_REFRESHWINDOW |
                                                       IDCMP_INTUITICKS;             /* the arrows repeat with these */
        wt[k].ti_Tag = WA_Flags;     wt[k++].ti_Data = WFLG_DRAGBAR | WFLG_DEPTHGADGET | WFLG_CLOSEGADGET |
                                                       WFLG_ACTIVATE | WFLG_SMART_REFRESH | WFLG_RMBTRAP;
        wt[k].ti_Tag = TAG_DONE;     wt[k].ti_Data = 0;
        t->w = OpenWindowTagList(NULL, wt);
    }
    if (!prev || !t->w) { FreeGadgets(t->gl); FreeScreenDrawInfo(e->scr, dri); return FALSE; }
    SetFont(t->w->RPort, e->scr->RastPort.Font);       /* a window starts with the system font */
    GT_RefreshWindow(t->w, NULL);
    bevel(t);
    draw_legend(t);
    t->lrow = -1;
    if (t->mode == TM_REVIEW) count(t);
    refresh(t, TRUE);

    while (!done) {
        struct IntuiMessage *m;
        WaitPort(t->w->UserPort);
        while (!done && (m = GT_GetIMsg(t->w->UserPort)) != NULL) {
            ULONG cls = m->Class, sec = m->Seconds, mic = m->Micros;
            UWORD code = m->Code, qual = m->Qualifier;
            WORD mx = m->MouseX, my = m->MouseY;
            struct Gadget *gad = (struct Gadget *)m->IAddress;
            TNode *n = t->cur < t->nrows ? t->rows[t->cur] : NULL, *k;
            GT_ReplyIMsg(m);
            switch (cls) {
            case IDCMP_CLOSEWINDOW: done = TRUE; break;
            case IDCMP_REFRESHWINDOW:
                GT_BeginRefresh(t->w);
                bevel(t); draw_legend(t); draw_list(t);
                GT_EndRefresh(t->w, TRUE);
                break;
            case IDCMP_MOUSEBUTTONS: if (code == SELECTDOWN) click(t, mx, my, sec, mic); break;
            case IDCMP_RAWKEY: key(t, code, qual); break;
            case IDCMP_VANILLAKEY: if (code == 27) done = TRUE; else vkey(t, code); break;
            case IDCMP_GADGETDOWN:
            case IDCMP_MOUSEMOVE: if (gad == t->g_scroll) { t->top = code; clamp_top(t); draw_list(t); } break;
            case IDCMP_GADGETUP:
                switch (gad->GadgetID) {
                case TID_SCROLL: t->top = code; clamp_top(t); draw_list(t); break;
                case TID_OPEN: {
                    BOOL open = FALSE;               /* all are open: close them */
                    for (k = t->roots; k; k = step(k, NULL)) if (k->child && !(k->flags & TN_OPEN)) open = TRUE;
                    for (k = t->roots; k; k = step(k, NULL)) if (k->child) open_node(t, k, open);
                    if (!open) { t->cur = 0; t->top = 0; }
                    refresh(t, TRUE);
                    if (open) { show_cur(t); refresh(t, FALSE); }
                    break; }
                case TID_ALL: case TID_NONE:
                    for (k = t->roots; k; k = k->next) set_below(k, gad->GadgetID == TID_ALL);
                    count(t);
                    refresh(t, FALSE);
                    break;
                case TID_BOTH:  both_button(t, n); refresh(t, FALSE); break;
                case TID_NEVER: if (n) { never_touch(t, n, never); refresh(t, FALSE); } break;
                case TID_CANCEL: done = TRUE; break;
                case TID_EXTRA:  t->washit = ok = done = TRUE; break;
                case TID_DONE:
                    if (t->text) {
                        ab_strlcpy(t->text, (const char *)((struct StringInfo *)t->g_text->SpecialInfo)->Buffer, t->textsize);
                        ab_trim(t->text);
                        if (t->mode == TM_PICK && !t->text[0]) break;
                    }
                    if (t->mode == TM_REVIEW && !t->plain && !unticked(t, never)) { refresh(t, FALSE); break; }
                    ok = done = TRUE;
                    break;
                }
                break;
            }
            if (t->mode == TM_PICK && !done && t->cur != t->synced && t->cur < t->nrows) {
                t->synced = t->cur;                  /* the field follows the line */
                node_path(t->rows[t->cur], t->path, sizeof(t->path));
                set_text(t->g_text, t->w, GTST_String, t->path);
            }
        }
    }
    CloseWindow(t->w);
    t->w = NULL;
    FreeGadgets(t->gl);
    FreeScreenDrawInfo(e->scr, dri);
    return ok;
}

BOOL rv_run(Review *r, const TreeEnv *e, const char *title, const char *go, char *comment, ULONG size, Machine *m, BOOL *never)
{
    Tree *t = &r->t;
    TNode *n;
    LONG lines = 0;
    t->env = e; t->title = title; t->go = go; t->text = comment; t->textsize = size; t->m = m;
    for (n = t->roots; n; n = step(n, NULL)) if (n->id != -3) lines++;
    if (lines <= 60) for (n = t->roots; n; n = step(n, NULL)) if (n->child && n->id <= 0) n->flags |= TN_OPEN;
    if (!run(t, never)) return FALSE;
    if (t->plain) for (n = t->roots; n; n = step(n, NULL)) {     /* what is in needs its drawers */
        TNode *k;
        if (n->flags & TN_ON) for (k = n->parent; k; k = k->parent) k->flags |= TN_ON;
    }
    return TRUE;
}

BOOL tree_choose(const TreeEnv *e, const char *title, const char *legend, const char *go, char **names, char **texts, LONG n, char *out, ULONG size)
{
    Tree *t = (Tree *)mem_alloc(sizeof(Tree));
    BOOL ok = FALSE, dummy;
    char text[80];
    LONG i;
    if (!t) return FALSE;
    t->env = e; t->mode = TM_PICK; t->title = title; t->legend = legend; t->go = go; t->text = text; t->textsize = sizeof(text);
    for (i = n; i-- > 0; ) {
        TNode *v = node_new(t, NULL, names[i], strlen(names[i]), REC_FILE);
        if (!v) break;
        v->what = texts[i];
        v->next = t->roots; t->roots = v;
    }
    ab_strlcpy(text, n ? names[0] : "", sizeof(text));
    ok = run(t, &dummy);
    if (ok) ab_strlcpy(out, text, size);
    tree_free(t);
    mem_free(t);
    return ok;
}

BOOL tree_never(const TreeEnv *e, const char *sys, Machine *m, Report *rep)
{
    Tree *t = (Tree *)mem_alloc(sizeof(Tree));
    Machine *work = (Machine *)mem_alloc(sizeof(Machine)), *rules = (Machine *)mem_alloc(sizeof(Machine));
    BOOL ok = FALSE, dummy;
    LONG i;
    if (t && work && rules) {
        *work = *m;
        *rules = *m;
        rules->nnever = 0;
        ss_rules(rules, FALSE);                      /* what is so without the list */
        ss_datadir(sys, t->full, sizeof(t->full));
        ss_kits_load(t->full);                       /* what is ignored is shown too */
        t->env = e; t->mode = TM_NEVER; t->title = GS(MSG_NEVER_TOUCH_THESE); t->go = GS(MSG_OK); t->sys = sys; t->m = work;
        t->roots = load(t, NULL, sys);
        for (i = 0; i < work->nnever; i++) if (!pat_is_wild(work->never[i])) open_to(t, work->never[i]);
        ok = run(t, &dummy);
        if (ok) *m = *work;
        if (ok && t->nback && ui_ask(NULL, GS(MSG_WHAT_YOU_UNTICKED_IS_NOT), "", GS(MSG_GO_ON_LEAVE_IT_IGNORED))) {
            ss_datadir(sys, t->full, sizeof(t->full));
            if (!ss_unignore(t->full, t->back, t->nback, rep)) ui_ask(NULL, GS(MSG_THE_IGNORE_PACK_COULD_NOT_BE), "", GS(MSG_OK));
        }
        while (t->nback) mem_free(t->back[--t->nback]);
        tree_free(t);
    }
    if (t) mem_free(t);
    if (work) mem_free(work);
    if (rules) mem_free(rules);
    return ok;
}

BOOL tree_pick(const TreeEnv *e, const char *title, const char *initial, char *out, ULONG size)
{
    Tree *t = (Tree *)mem_alloc(sizeof(Tree));
    char (*names)[64] = (char (*)[64])mem_alloc(64 * 64);
    char (*devs)[32] = (char (*)[32])mem_alloc(64 * 32);
    char *text = (char *)mem_alloc(256);
    BOOL ok = FALSE, dummy;
    LONG n, i;
    if (t && names && devs && text) {
        t->env = e; t->mode = TM_PICK; t->title = title; t->go = GS(MSG_OK); t->text = text; t->textsize = 256;
        n = plat_volumes(names, devs, 64);
        for (i = 0; i < n; i++) {
            TNode *v = node_new(t, NULL, names[i], strlen(names[i]), REC_DIR);
            if (!v) break;
            v->what = devs[i];
            v->next = t->roots; t->roots = v;
        }
        t->roots = sorted(t->roots);
        ab_strlcpy(text, initial, 256);
        if (text[0]) {
            open_to(t, text);
            rebuild(t);
            for (i = 0; i < t->nrows; i++) { node_path(t->rows[i], t->path, sizeof(t->path)); if (!ab_stricmp(t->path, text)) t->cur = i; }
            t->top = t->cur > 3 ? t->cur - 3 : 0;
        }
        t->synced = t->cur;
        ok = run(t, &dummy);
        if (ok) ab_strlcpy(out, text, size);
        tree_free(t);
    }
    if (t) mem_free(t);
    if (names) mem_free(names);
    if (devs) mem_free(devs);
    if (text) mem_free(text);
    return ok;
}
