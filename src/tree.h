#ifndef TREE_H
#define TREE_H
/*
 * tree.c - one window with a tree of drawers and files, used three ways:
 * the review before anything is sent or fetched, "Never touch", and
 * choosing a drawer.
 */
#include "ss.h"

typedef struct {
    struct Screen *scr;
    APTR           vi;
    UWORD          fh, cw, baseline, bor_l, bor_t, bor_r, bor_b;
} TreeEnv;

/* A requester; %s in body is arg.  Buttons count 1, 2, ... and 0 for the last. */
LONG  ui_ask(struct Window *w, const char *body, const char *arg, const char *buttons);

/* Choose a drawer.  TRUE: out holds its path. */
BOOL  tree_pick(const TreeEnv *e, const char *title, const char *initial, char *out, ULONG size);
/* Choose a line: names in the order they are shown.  TRUE: out holds it. */
BOOL  tree_choose(const TreeEnv *e, const char *title, const char *legend, const char *go, char **names, char **texts, LONG n, char *out, ULONG size);
/* Tick what this machine never syncs (m->never), untick what is in the ignore pack. */
BOOL  tree_never(const TreeEnv *e, const char *sys, Machine *m, Report *rep);

/* ---- the review ---- */
#define RK_CHANGE  0              /* starts ticked                        */
#define RK_ASK     1              /* starts unticked                      */
#define RK_CLASH   2              /* no tick: one of the CF_ answers      */
#define RK_INFO    3              /* only shown                           */
#define RK_GONE    4              /* RK_CLASH that starts as "the master's" */
typedef struct Review Review;
typedef struct {
    ULONG blocks;                 /* lines that get ;NOSYNC              */
    ULONG changes, ticked, deletes, clashes, answered, system;   /* system: ticked in Libs, Devs, C ... */
    ABQ   bytes;
} RvTotals;
Review *rv_new(void);
void    rv_free(Review *r);
/* Paths must come in the order of ss_walk().  what: a fixed text. */
BOOL    rv_add(Review *r, const char *path, UBYTE type, ULONG size, const char *what, UBYTE kind, BOOL deletes);
/* A change in a startup file.  id: from 1; first: an old difference, never asked about before.
 * After everything of rv_add(). */
BOOL    rv_lines(Review *r, LONG id, const LineInfo *f);
LONG    rv_line(void *review, LONG i);         /* for Pick.line */
void    rv_totals(Review *r, RvTotals *t);
/* go: the button that starts it.  comment: a field for it, or NULL.  m gets
 * what "Never touch" adds; *never is set then. */
/* What the master holds: ticked = in it.  Then only All, None and the ticks. */
void    rv_plain(Review *r, const char *legend);
/* One more button; rv_run() is TRUE for it too, then rv_extra() tells. */
void    rv_button(Review *r, const char *label);
BOOL    rv_extra(const Review *r);
/* What goes into a kit: as rv_plain(), and new startup lines have a tick each.  Before rv_lines(). */
void    rv_kit(Review *r);
BOOL    rv_on(const Review *r, const char *top);     /* is this line of the first level ticked? */
BOOL    rv_lineon(void *review, LONG i, LONG k);     /* a LineSel */
BOOL    rv_run(Review *r, const TreeEnv *e, const char *title, const char *go, char *comment, ULONG size,
               Machine *m, BOOL *never);
LONG    rv_wholes(void *review, const char **to, LONG max);      /* after rv_run(), a kit: the whole drawers; -1 = too many.  They live as long as the review */
LONG    rv_choose(void *review, const char *path);   /* for Pick.choose */
#endif
