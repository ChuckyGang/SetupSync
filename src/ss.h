/*
 * ss.h - the SetupSync engine: catalogs, scanning SYS:, comparing with the
 * master.  Portable: only plat.h touches the operating system.
 *
 * src/common/ holds files kept identical with AmiBackup (test/sharedtest.py
 * checks it): never edit them only here.  docs/FORMAT.md describes the
 * files written, docs/DESIGN.md the reasons.
 */
#ifndef SS_H
#define SS_H

#include "ab.h"

/* ---- records and catalogs (sscat.c) ----------------------------------- */
typedef struct {
    UBYTE  type;                  /* REC_FILE, REC_DIR, ...             */
    UBYTE  flags;                 /* SRF_...                            */
    char   path[AB_PATHLEN];      /* relative to SYS:                   */
    ULONG  size, prot;
    ABDate date;
    ULONG  crc;
    char   comment[AB_COMMENTLEN];
    char   link[AB_PATHLEN];
    ULONG  rev;                   /* revision holding the data, 0 = none */
    UWORD  vol;
    ULONG  off;
} SRec;

#define SRF_UNREADABLE 1          /* scan only: exists, cannot be read  */
#define SRF_STARTER    2          /* only for a new, empty partition    */

#define SRF_OUT        4          /* taken out of the master: no machine gets, sends or deletes it */

/* The protection bits that count.  A is only the archive flag, and what is above
 * H (group and other) is for multiuser systems: not every filesystem keeps it. */
#define SS_PROT        0xEFUL

#define SC_MASTER 'M'             /* a revision on the master           */
#define SC_LOCAL  'L'             /* files as they are on this machine  */

typedef struct {
    UBYTE  kind;
    ULONG  rev;
    ABDate date;
    char   machine[32];
} SHdr;

typedef struct {
    BFile  bf;
    ULONG  count;
    BOOL   open, done;
    char   last[AB_PATHLEN];      /* the order is checked both ways     */
} SCat;

/* Order of paths; names that differ only in case are EQUAL here (they are
 * the same object on an Amiga), unlike ab_pathcmp(). */
int   ss_pathcmp(const char *a, const char *b);

BOOL  sc_create(SCat *c, const char *path, const SHdr *h);
BOOL  sc_put(SCat *c, const SRec *r);
BOOL  sc_finish(SCat *c);
BOOL  sc_open(SCat *c, const char *path, SHdr *h);
void  sc_wrec(BFile *b, const SRec *r);
BOOL  sc_rrec(BFile *b, SRec *r);  /* everything after the type byte */
LONG  sc_next(SCat *c, SRec *r);  /* 1 = a record, 0 = clean end, -1 = damaged */
void  sc_close(SCat *c);

/* ---- rules (rules.c) ---------------------------------------------------- */
#define MODE_SYNC  0
#define MODE_LOCAL 1
#define MODE_ONCE  2
#define MODE_ASK   3
#define MODE_NEVER 4              /* as LOCAL, and not a starter file either */
LONG  ss_mode(const char *path);

typedef struct { const char *name, *about, *label; const char *const *paths; } Group;   /* label: in the window */
extern const Group ss_groups[];   /* ends with name NULL */
#define SS_GROUP_STARTUP 6
#define SS_GROUP_ICONS 10
#define MAXNEVER 200
typedef struct {
    char  name[32], desc[80], id[12], master[256];
    ULONG share;                  /* bit per group: 1 = synced */
    UBYTE clock;                  /* CK_..., only for a system from a disk package */
    BOOL  today;                  /* files written here get today's date, not their original one */
    LONG  nnever;
    char  never[MAXNEVER][160];
} Machine;
#define CK_PACKAGE 0              /* as the package says */
#define CK_IGNORE  1
#define CK_ASK     2
BOOL  ss_from_package(void);                  /* this system only fetches */
void  ss_rules_package(const char *master);    /* read its ignore list again */
void  mc_init(Machine *m);
void  mc_package(Machine *m);                  /* a new disk from m->master: what it syncs is the package's choice */
BOOL  mc_noclock(const Machine *m);           /* a wrong clock is nothing to ask about */
BOOL  mc_setname(Machine *m, const char *name);    /* FALSE = not a valid name */
LONG  mc_group(const char *name);              /* -1 = no such group */
BOOL  mc_never(Machine *m, const char *path);
BOOL  mc_allow(Machine *m, const char *path);
LONG  mc_load(Machine *m, const char *data);   /* 1 = read, 0 = none, -1 = bad */
BOOL  mc_save(Machine *m, const char *data);
/* The rules in force.  all: everything but MODE_NEVER of rule 1 (deploy). */
void  ss_rules(const Machine *m, BOOL all);
void  ss_rules_ground(void);       /* all files go along: Never counts as not synced */
BOOL  ss_rules_all(void);
void  ss_rules_kit(void);          /* Create ignore: what is ignored counts as not synced */
/* The lists of what this machine ignores: the ignore pack, and what V0.2 left as
 * "install packs".  What is in one is never synced. */
#define SS_IGNORED "Ignore pack"   /* the list Create ignore writes      */
#define SS_KITDIR "Kits"           /* in S/SetupSync                   */
#define KIT_LEN  27                /* a name with .cat has 30 characters  */
#define MAXKITS  32
BOOL  ss_kits_load(const char *data);
void  ss_kits_free(void);
LONG  ss_kits(void);
const char *ss_kitname(LONG i);
LONG  ss_in_kit(const char *path);           /* its number, or -1 */
/* Not ignored any more: these paths, with all in them. */
BOOL  ss_unignore(const char *data, char **paths, LONG n, Report *rep);
BOOL  ss_is_never(const char *path);           /* on the machine's own list */
BOOL  ss_kit_below(const char *path);          /* is something in this drawer in one? */
LONG  ss_in_this_kit(const char *path, LONG kit);     /* kit -1 = any */
LONG  ss_osversion(const char *sys, LONG *minor);

/* ---- scan.c -------------------------------------------------------------- */
typedef struct {
    ULONG files, dirs, links, unreadable, reread;
    ABQ   bytes;
} ScanStats;

/* Write the state of sys to the catalog out.  known: the state at the last
 * sync (or NULL / not existing): files with the size and date they had
 * there keep its checksum and are not read, unless full.  own: also the files
 * in mode LOCAL, marked SRF_STARTER.  FALSE: the scan
 * is not complete and must not be used.
 * doubt: n paths, in order: these are read even if they look the same. */
BOOL  ss_scan(const char *sys, const char *known, const char *out,
              const char *machine, BOOL full, BOOL own, char *const *doubt, LONG n, Report *rep, ScanStats *st);

/* ---- compare.c ----------------------------------------------------------- */
#define CH_NONE     0
#define CH_NEW      1
#define CH_CHANGED  2
#define CH_ATTR     3             /* only protection bits or comment     */
#define CH_DELETED  4

#define DIR_NONE       0          /* equal, or nothing to do             */
#define DIR_OUT        1          /* goes to the master with Publish     */
#define DIR_IN         2          /* comes here with Update              */
#define DIR_CONFLICT   3          /* changed on both sides               */
#define DIR_DIFFERS    4          /* on both sides, never synced before  */
#define DIR_UNREADABLE 5          /* cannot be read here: left alone     */

typedef struct {
    const char *path;
    LONG  dir;                    /* DIR_...                             */
    LONG  here, there;            /* CH_...: change since the last sync  */
    LONG  mode;                   /* MODE_...                            */
    const SRec *scan, *local, *base, *master;    /* NULL = not in it     */
    const SRec *out;              /* on the master, taken out: nothing else is filled in then */
    const SRec *own, *starter;    /* marked SRF_STARTER: here, on the master */
} Diff;

/* Same object?  Everything but the date, the A bit and upper/lower case
 * in the name.  Both may be NULL. */
BOOL  ss_same(const SRec *a, const SRec *b);

typedef BOOL (*DiffFn)(void *ud, const Diff *d);       /* FALSE = stop   */

/* Read the four catalogs side by side.
 *   scan    this machine now
 *   local   this machine at the last sync
 *   base    the master at the last sync
 *   master  the master now
 * A NULL path is an empty list.  FALSE: something could not be read and
 * the result must not be used. */
/* deploy: starter files count as any other. */
BOOL  ss_compare(const char *scan, const char *local, const char *base,
                 const char *master, BOOL deploy, DiffFn fn, void *ud, Report *rep);

/* ---- master.c ------------------------------------------------------------ */
void  ms_catpath(const char *master, ULONG rev, char *buf, ULONG size);
/* The current revision, 0 = none yet, -1 = cannot be read. */
LONG  ms_current(const char *master, Report *rep);
/* A disk package, from which one only fetches: its last release.  0 = no, a master;
 * -1 = damaged. */
LONG  ms_package(const char *master);
#define PK_LINE    300
#define PK_PATH    160
#define PK_IGNORES 64
typedef struct { LONG last; char name[32], id[12], address[256]; BOOL noclock, link, groups; ULONG share; } PkInfo;   /* link: only says where the package is */
LONG  ms_package_info(const char *master, PkInfo *p, void (*ignore)(const char *path));
/* Read all data of a revision and check it. */
BOOL  ms_verify(const char *master, ULONG rev, Report *rep);

/* One file's data out of the master.  0 or a VR_ code (vr_errtext). */
typedef struct {
    VolReader v;
    CatHdr   *ch;
    CatRec   *cr;
    const char *web;              /* the address, or NULL */
} MReader;
BOOL  mr_init(MReader *m, const char *master);
void  mr_free(MReader *m);
LONG  mr_extract(MReader *m, const SRec *r, PFile *dest, Report *rep);

/* What `who` may do alone: only one machine at a time publishes. */
BOOL  ms_lock(const char *master, const char *machine, Report *rep);
void  ms_unlock(const char *master);
/* A ground install starts the master over: Revs is put aside first, and
 * comes back if it fails.  ms_id: which ground install, "" = made without one.
 * State of another one says nothing about this master. */
#define ID_LEN 12
/* The text of a failed mr_extract. */
#define WEB_FAILED 99
const char *mr_errtext(LONG code);
/* path is a drawer that only says where the package is: becomes that address. */
void  ms_resolve(char *path, ULONG size);
void  ms_find(char *path, ULONG size);       /* the same for DEPLOY: it may be in the one drawer below, too */

/* ---- web.c: a package on a web server ---- */
BOOL  web_is(const char *master);             /* http:... */
BOOL  web_good(const char *master);           /* and one that can be used */
void  web_at(const char *data);               /* the small files are in "Web" below this */
const char *web_root(const char *master);     /* where its small files are; else master itself */
BOOL  web_refresh(const char *master, BOOL keep, Report *rep);       /* keep: the next one need not ask again.  Not on the web: TRUE */
BOOL  web_catalog(const char *master, ULONG rev, Report *rep);
void  web_seed(const char *from);             /* the small files from the package in from */
void  web_plan(const SRec *r);                /* its data is needed next, in this order */
LONG  web_extract(const char *master, VolReader *v, const SRec *r, PFile *dest, Report *rep);
void  web_close(void);
/* A login, if the server wants one.  It is kept in "Login" in the system's own data, with the
 * address it is for, and never goes anywhere else. */
#define WEB_LOGIN 64
BOOL  web_login(const char *master, const char *user, const char *pass);     /* from now on, and saved */
BOOL  web_login_get(const char *master, char *user, char *pass);             /* the one in use; FALSE: none */
void  web_logout(const char *master);
/* Asks for one; again: the server refused what is in user and pass.  FALSE: called off.
 * keep: save it if the server takes it, else it is gone when the program ends. */
extern BOOL (*web_ask)(const char *host, char *user, char *pass, BOOL again, BOOL *keep);
BOOL  ms_id(const char *master, char *id, Report *rep);
BOOL  ms_ground_begin(const char *master, char *id, Report *rep);
BOOL  ms_ground_end(const char *master, BOOL good, Report *rep);
void  ms_recover(const char *master, Report *rep);     /* with the lock, or UNLOCK */
BOOL  ms_lock_mine(const char *master);         /* still ours?           */
void  ms_clean(const char *master, ULONG rev);  /* what an interrupted publish left */
BOOL  ms_note(const char *master, ULONG rev, const char *machine, const char *comment);
BOOL  ms_check(const char *master, const char *cat, ULONG only, Report *rep, ULONG *files);
/* The Workbench version this master is for (0 = not known), and to set it. */
LONG  ms_os(const char *master);
BOOL  ms_setos(const char *master, LONG os);
/* Note this machine on the master; FALSE = the name is another machine's. */
void  ms_forget(const char *master, const Machine *m);   /* its name is free again */
BOOL  ms_machine(const char *master, const Machine *m, ULONG rev, BOOL write);
void  ms_history(const char *master, Report *rep);
typedef BOOL (*RevFn)(void *ud, LONG rev, const char *date, const char *machine, const char *comment);
BOOL  ms_each(const char *master, RevFn fn, void *ud, Report *rep);      /* the oldest first */

/* ---- hold.c: drawers that must exist once something in them does -------- */
typedef struct { SRec **r; LONG n, max; } Hold;
BOOL  hold_push(Hold *h, const SRec *r);
void  hold_upto(Hold *h, const char *path);   /* forget those path is not in */
void  hold_free(Hold *h);

/* ---- state.c: this machine's state at the last sync --------------------- */
#define SS_SCANFILE  "Scan.cat"
#define SS_STATEDIR  "State"
#define SS_UNDODIR   "Undo"
#define SS_DATADIR   "S/SetupSync"      /* below SYS: */
#define SS_OLDDATA   "SetupSync-Data"   /* where it was until 26.12.2026, and the drawer inside a master */
/* The revision of a system, as a variable that scripts can read. */
#define SS_VARDIR    "Prefs/Env-Archive"
#define SS_REVVAR    "SetupSyncRevision"
void  ss_revvar(const char *sys, const char *data);      /* make it what the state says */
/* 1 = found (paths filled in), 0 = never synced, -1 = damaged */
LONG  st_find(const char *data, char *base, char *local, ULONG size, Report *rep);
/* Make copies of these two the state; NULL, NULL = never synced. */
/* text: the startup files (lines.c), may be NULL or missing. */
BOOL  st_install(const char *data, const char *base, const char *local, const char *text, Report *rep);
void  st_textof(const char *base, char *buf, ULONG size);     /* NNNNNN.base -> NNNNNN.text */
BOOL  ss_copyfile(const char *from, const char *to);
void  ss_rmtree(const char *dir);              /* only for our own data */
BOOL  ss_wipe(const char *data, const Machine *m);   /* the settings and all that is known of a system */
BOOL  ss_revof(const char *cat, ULONG *rev, char *id);     /* id: ms_id() of its master, may be NULL */

/* ---- sync.c -------------------------------------------------------------- */
#define CF_SKIP   0
#define CF_MINE   1
#define CF_MASTER 2
#define CF_BOTH   3
#define MAXPICK   100

typedef struct {
    const char *skip[MAXPICK]; LONG nskip;     /* unticked: paths or patterns */
    const char *only[MAXPICK]; LONG nonly;     /* if any: only these          */
    LONG  conflict;                            /* CF_...                      */
    BOOL  oldffs;                              /* SYS: takes 30 characters    */
    /* The window: every path has its own tick, skip/only/conflict are not
     * used.  -1 = unticked, else ticked, with CF_... for a conflict. */
    LONG  (*choose)(void *ud, const char *path);
    void  *ud;
    LONG  (*line)(void *ud, LONG i);           /* the same for change i of a startup file; -2 = never again, -3 = block my lines */
    BOOL  starters;                            /* new "ask" files go as starter files only */
    const char *whole[MAXPICK]; LONG nwhole;   /* Create ignore: these drawers with ALL that is in them, now and later */
    BOOL   back;                  /* rolling back: settings and what was changed since too */
} Pick;

#define ACT_NO     0          /* nothing, or not this time              */
#define ACT_TAKE   1
#define ACT_MINE   2          /* keep mine: it goes out next time       */
#define ACT_BOTH   3          /* take theirs, mine gets another name    */
#define ACT_LONG   4          /* name too long for this filesystem      */
BOOL  ss_is_starter(const Pick *p, const Diff *d);   /* PUBLISH STARTER takes it as one */
BOOL  ss_toolong(const Pick *p, const Diff *d);
#define MANY_DELETES 50
BOOL  ss_mass(ULONG deleted, ULONG files);            /* suspiciously many */
LONG  ss_act_publish(const Pick *p, const Diff *d);
LONG  ss_act_update(const Pick *p, const Diff *d);

typedef struct {
    char  *sys, *data, *master, *machine, *xpk, *comment;
    char  *scan, *local, *base, *cat;          /* filled by ss_prepare   */
    ULONG  splitmb, rev;                       /* rev: this machine's    */
    LONG   cur;                                /* the master's           */
    BOOL   have_state;
    BOOL   kit;                                /* finding what only this machine has */
    BOOL   starter;                            /* publish: renew the starter files */
    BOOL   today;                              /* update: what is written gets the date `now` */
    ABDate now;
    BOOL   deploy;                             /* update: onto an empty partition  */
    BOOL   ground;                             /* publish: a new master with all files;
                                                * deploy: that one, not the current revision */
    LONG   latest;                             /* deploy of a ground install, and target: the current revision */
    LONG   target;                             /* update: roll back to this revision, 0 = the current one */
    char   id[ID_LEN];
    Pick  *pick;                               /* ss_prepare finds out its oldffs */
    LONG   os;                                 /* Workbench version of sys, 0 = ?  */
    Report *rep;
    void   (*phase)(const char *what);         /* the window: what begins now, or NULL */
} Sync;
/* Fill in s and p for the installation in sys; data NULL = the usual place.
 * m must stay.  The paths are in one static buffer: one Sync at a time. */
void  ss_open(Sync *s, Pick *p, const char *sys, const char *data, Machine *m, BOOL deploy, Report *rep);
void  ss_datadir(const char *sys, char *buf, ULONG size);
BOOL  ss_walk(Sync *s, DiffFn fn, void *ud);         /* compare the four lists */
/* May DEPLOY fill it?  Says why not. */
BOOL  ss_empty(const char *sys, Report *rep);
/* Find the state and the current revision, and scan.  FALSE = stop. */
BOOL  ss_prepare(Sync *s, BOOL full, ScanStats *st);
BOOL  ss_publish(Sync *s, const Pick *p);
/* After the deploy of a ground install: everything that came later, unasked. */
BOOL  ss_catchup(Sync *s, Pick *p, const char *sys, const char *data, Machine *m, Report *rep, void (*phase)(const char *), LONG *failed);
BOOL  ss_update(Sync *s, const Pick *p, LONG *failed);
/* A new revision in which other files are taken out (SRF_OUT), or put back.
 * fn: TRUE = this one is out.  Their data stays, so they can come back.
 * *n = how many change; look: only count and list. */
typedef BOOL (*OutFn)(void *ud, const SRec *r);
BOOL  ss_revert(Sync *s);                      /* after ss_prepare() with target: a new revision like that one */
BOOL  ss_takeout(Sync *s, OutFn fn, void *ud, BOOL look, ULONG *n);
BOOL  ss_picked(const char *const *list, LONG n, const char *path);
/* After ss_publish(): put ;NOSYNC around the lines that were blocked in the list. */
BOOL  ss_block(Sync *s);

/* The clock as "YYYY-MM-DD HH:MM", in 24 characters.  FALSE: it is not set, it says a
 * year before this program was made (no battery: 1978). */
BOOL  ss_clock(char *text);

/* ---- Create ignore (sync.c) ----------------------------------------------- */
/* Is it something only this machine has?  0 = no, 1 = yes, 2 = perhaps: the
 * master has another one.  After a walk (which shows the startup files). */
LONG  ss_own_found(const Diff *d);
typedef BOOL (*LineSel)(void *ud, LONG i, LONG k);     /* line k of change i of the startup files */
/* This machine keeps for itself what p takes and sel says; adds to what it ignores. */
BOOL  ss_ignore(Sync *s, const Pick *p, LineSel sel);

/* ---- lines.c: the startup files, line by line --------------------------- */
#define TX_DIR "SetupSync-Data/Startup/"       /* on the master: before S/...        */
#define LK_CHANGE 0           /* as RK_... in tree.h                    */
#define LK_ASK    1           /* an old difference: only if asked for   */
#define LK_CLASH  2
#define LK_INFO   3           /* no place found for it                  */
typedef struct {
    const char *file, *label, *what;
    UBYTE kind, whole, first, canblock;
    LONG  nold, nnew;
} LineInfo;
BOOL  tx_is(const char *path);                 /* synced line by line on this machine */
void  tx_free(void);
void  tx_see(const SRec *r);
BOOL  tx_plan(Sync *s, BOOL update);           /* after ss_walk() */
LONG  tx_count(void);
BOOL  tx_info(LONG i, LineInfo *f);            /* FALSE = settled, not to be shown */
const char *tx_line(LONG i, LONG n);
LONG  tx_how(const Pick *p, LONG i);           /* 0 = nothing is done with it */
BOOL  tx_commit(Sync *s, const Pick *p, const char *statefile, ULONG *n);
const char *tx_out(LONG *i);
BOOL  tx_write(const char *path, LONG i);
/* For Create ignore: only the changes sel (or p) says, down to single lines; they
 * get ;NOSYNC here with tx_commit() and tx_blocks(). */
BOOL  tx_keep(const Pick *p, LineSel sel, void *ud);
BOOL  tx_onmaster(const char *path);
const char *tx_kept(LONG *i);
BOOL  tx_blocks(void);                         /* tx_out() then has the files to mark */

/* ---- apply.c: the journal, doing it and undoing it ----------------------- */
typedef struct {
    UBYTE hasold, hasnew;
    UBYTE lines;                  /* a startup file with lines put in    */
    UBYTE meta;                   /* only protection bits, comment, date */
    char  keep[AB_PATHLEN];       /* the old file stays, with this name  */
    SRec  o, n;
} Op;
typedef struct {
    BFile  bf;
    char   dir[AB_PATHLEN];       /* Undo/NNNNNN                         */
    char   sys[AB_PATHLEN];
    ULONG *at;                    /* offset of every op                  */
    ULONG  n, max;
    BOOL   open;
} Plan;
BOOL  pl_create(Plan *p, const char *dir);
BOOL  pl_add(Plan *p, const Op *o);
BOOL  pl_finish(Plan *p);
void  pl_close(Plan *p);
void  pl_stage(const Plan *p, ULONG i, char *buf, ULONG size);
void  pl_mkparent(const char *path);

#define UN_NONE    0
#define UN_PLAN    1              /* an update that was interrupted      */
#define UN_DONE    2
#define UN_UNDOING 3              /* an undo that was interrupted        */
/* The newest update kept: what state it is in, and its directory. */
LONG  un_find(const char *data, char *dir, ULONG size);
/* What Undo would take back. */
typedef struct {
    ULONG  rev, back;             /* this machine's revision, now and then */
    ULONG  added, changed, removed, startup;     /* files */
    char   pack[KIT_LEN];         /* a list is part of it: its name, or "" */
    BOOL   more;                  /* that list was there before */
    BOOL   whole;                 /* a new machine: all of it would go   */
    ABDate date;
} UnInfo;
BOOL  un_revs(const char *dir, ULONG *rev, ULONG *back);
BOOL  un_info(const char *sys, const char *dir, UnInfo *u, Report *rep);
void  un_text(const UnInfo *u, char *buf, ULONG size);           /* several lines */
void  un_done(const UnInfo *u, Report *rep);
ULONG un_next(const char *data, char *dir, ULONG size);
BOOL  un_run(const char *sys, const char *data, const char *dir, Report *rep, LONG *failed);
BOOL  un_undo(const char *sys, const char *data, const char *dir, BOOL force, Report *rep);

/* ---- plat_ss: what plat.h does not have ----------------------------------- */
/* Sets a variable in ENV: too, if sys is the system that is running; text NULL = removes it. */
void  plat_envvar(const char *sys, const char *name, const char *text);
/* Ask on the console; FALSE when there is nobody to ask. */
BOOL  plat_ask(const char *prompt, char *buf, LONG size);

#endif
