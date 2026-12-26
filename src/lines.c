/*
 * lines.c - the startup files, S/#?Startup#?, are not synced as files but
 * line by line: every machine keeps its own file, and only what was added,
 * changed or removed in it since the last sync travels (docs/DESIGN.md 5b).
 *
 * The master keeps one text per file, SetupSync-Data/Startup/<path>, which
 * no machine ever installs as it is.  This machine keeps two in its state:
 * the master's (mb) and its own (lb) at the last sync, less what is still
 * waiting for an answer.
 *
 *   Update    the changes mb -> m are put into l
 *   Publish   the changes lb -> l are put into m
 *
 * A change that was taken, or shall never be asked about again, goes into
 * the old text as well; so what is left is again only the difference.
 */
#include "ss.h"
#include "locale_support.h"

#define MAXTEXT  65536L
#define MAXLINES 8000L

typedef struct Mem { struct Mem *next; ULONG pad; } Mem;
typedef struct { const char **l; LONG n; BOOL have; } Text;
typedef struct {
    LONG   a, an, b, bn;          /* lines [a, a+an) of the old text become [b, b+bn) of the new */
    LONG   pos, del;              /* where in the target                 */
    LONG   file;
    UBYTE  kind, already, whole, how, block, force;    /* force: 1 = left, 2 = into the kit */
    char   label[100], what[40];
} Hunk;
typedef struct {
    char   path[108];             /* S/User-Startup                      */
    BOOL   onmaster, state;
    UBYTE  first;                 /* FI_...                              */
    SRec   rec;                   /* on the master                       */
    Text   m, lf, l, mb, lb;      /* lf: the file here; l: without what is blocked in it */
    LONG  *pos;                   /* line of l -> line of lf             */
    Text   out;                   /* the target's new text               */
    BOOL   changed;               /* out is to be written                */
    Text   kit;                   /* its lines in the kit so far         */
} File;
#define FI_IN  1                  /* never compared before: old differences, not news */
#define FI_OUT 2

#define H_LEFT   0
#define H_TAKE   1
#define H_SETTLE 2
#define H_BOTH   3
#define H_BLOCK  5               /* ;NOSYNC around my lines */
#define H_MINE   4               /* the other one is known now, mine stays and goes out */

static Mem  *mems;
static File *files;
static LONG  nfiles, maxfiles;
static Hunk *hunks;
static LONG  nhunks, maxhunks;
static BOOL  planned, upd, nomem;

static void *get(ULONG size)
{
    Mem *m = (Mem *)mem_alloc(sizeof(Mem) + size);
    if (!m) { nomem = TRUE; return NULL; }
    m->next = mems; mems = m;
    return m + 1;
}

void tx_free(void)
{
    while (mems) { Mem *m = mems; mems = m->next; mem_free(m); }
    if (files) mem_free(files);
    if (hunks) mem_free(hunks);
    files = NULL; hunks = NULL;
    nfiles = maxfiles = nhunks = maxhunks = 0;
    planned = nomem = FALSE;
}

/* ---- texts --------------------------------------------------------------- */
static ULONG llen(const char *s)
{
    ULONG l = strlen(s);
    while (l && (s[l - 1] == ' ' || s[l - 1] == '\t' || s[l - 1] == '\r')) l--;
    return l;
}
static BOOL eq(const char *a, const char *b) { ULONG l = llen(a); return l == llen(b) && !memcmp(a, b, l); }

/* buf gets cut up.  FALSE: not a text. */
static BOOL cut(char *buf, LONG len, Text *t)
{
    LONG i, n = 0;
    memset(t, 0, sizeof(*t));
    for (i = 0; i < len; i++) { if (!buf[i]) return FALSE; if (buf[i] == '\n') n++; }
    if (len && buf[len - 1] != '\n') n++;
    if (n > MAXLINES) return FALSE;
    t->l = (const char **)get((ULONG)(n + 1) * sizeof(char *));
    if (!t->l) return FALSE;
    for (i = 0; i < len; ) {
        t->l[t->n++] = buf + i;
        while (i < len && buf[i] != '\n') i++;
        buf[i++] = 0;                                   /* one byte more than len is there */
    }
    t->have = TRUE;
    return TRUE;
}

static BOOL read_text(const char *path, Text *t)
{
    PFile *f = pf_open(path, PF_READ);
    LONG n = f ? pf_size(f) : -1;
    char *b = n >= 0 && n <= MAXTEXT ? (char *)get((ULONG)n + 1) : NULL;
    BOOL ok = b && (!n || pf_read(f, b, n) == n);
    if (f) pf_close(f);
    return ok && cut(b, n, t);
}

BOOL tx_write(const char *path, LONG i)
{
    const Text *t = &files[i].out;
    BFile *b = (BFile *)mem_alloc(sizeof(BFile));
    BOOL ok = b && bf_open(b, path, PF_WRITE, 4096);
    LONG k;
    if (ok) {
        for (k = 0; k < t->n; k++) { bf_put(b, t->l[k], strlen(t->l[k])); bf_put(b, "\n", 1); }
        ok = !b->err;
        ok = bf_close(b) && ok;
    }
    if (b) mem_free(b);
    return ok;
}

/* ---- the difference (Myers) ------------------------------------------------- */
/* map[i] = the line of b that line i of a is, or -1 */
static BOOL match(const Text *a, const Text *b, LONG *map)
{
    LONG i, s = 0, e = 0, n, m, max, d, k, x, y, found = -1;
    LONG *v = NULL;
    WORD **tr = NULL;
    BOOL ok = FALSE;
    for (i = 0; i < a->n; i++) map[i] = -1;
    while (s < a->n && s < b->n && eq(a->l[s], b->l[s])) { map[s] = s; s++; }
    while (e < a->n - s && e < b->n - s && eq(a->l[a->n - 1 - e], b->l[b->n - 1 - e])) { map[a->n - 1 - e] = b->n - 1 - e; e++; }
    n = a->n - s - e; m = b->n - s - e; max = n + m;
    if (!n || !m) return TRUE;
    v = (LONG *)mem_alloc((ULONG)(2 * max + 3) * sizeof(LONG));
    tr = (WORD **)mem_alloc((ULONG)(max + 1) * sizeof(WORD *));
    if (!v || !tr) goto out;
    memset(tr, 0, (ULONG)(max + 1) * sizeof(WORD *));
    v += max + 1;
    v[1] = 0;
    for (d = 0; d <= max && found < 0; d++) {
        tr[d] = (WORD *)mem_alloc((ULONG)(d + 1) * sizeof(WORD));
        if (!tr[d]) { v -= max + 1; goto out; }
        for (k = -d; k <= d; k += 2) {
            x = k == -d || (k != d && v[k - 1] < v[k + 1]) ? v[k + 1] : v[k - 1] + 1;
            y = x - k;
            while (x < n && y < m && x >= 0 && y >= 0 && eq(a->l[s + x], b->l[s + y])) { x++; y++; }
            v[k] = x;
            tr[d][(k + d) / 2] = (WORD)x;
            if (x >= n && y >= m) { found = d; break; }
        }
    }
    v -= max + 1;
    x = n; y = m;
    for (d = found; d >= 0; d--) {
        LONG px = 0, py = 0;
        if (d) {
            const WORD *t = tr[d - 1];
            k = x - y;
#define AT(q) t[((q) + d - 1) / 2]
            k = k == -d || (k != d && AT(k - 1) < AT(k + 1)) ? k + 1 : k - 1;
            px = AT(k); py = px - k;
        }
        while (x > px && y > py) { x--; y--; map[s + x] = s + y; }
        x = px; y = py;
    }
    ok = TRUE;
out:
    if (tr) { for (d = 0; d <= max; d++) if (tr[d]) mem_free(tr[d]); mem_free(tr); }
    if (v) mem_free(v);
    if (!ok) nomem = TRUE;
    return ok;
}

/* ---- what the lines mean -------------------------------------------------------- */
static const char *skipsp(const char *s) { while (*s == ' ' || *s == '\t') s++; return s; }
static BOOL word(const char *s, const char *w)
{
    ULONG l = strlen(w);
    s = skipsp(s);
    return !ab_strnicmp(s, w, l) && (!s[l] || s[l] == ' ' || s[l] == '\t' || s[l] == '\r');
}
static BOOL begins(const char *s) { return word(s, ";BEGIN"); }

/* A line found in many places says nothing about where one is. */
static BOOL weak(const char *s)
{
    s = skipsp(s);
    return !llen(s) || (*s == ';' && llen(s) < 4) || word(s, "EndIf") || word(s, "Else") || word(s, "EndSkip");
}

static LONG depth(const Text *t, LONG from, LONG n)       /* If without EndIf, BEGIN without END */
{
    LONG d = 0;
    for (; n-- > 0; from++) {
        const char *s = t->l[from];
        if (word(s, "If")) d++;
        else if (word(s, "EndIf")) d--;
        else if (begins(s)) d += 1000;
        else if (word(s, ";END")) d -= 1000;
    }
    return d;
}

static LONG block_end(const Text *t, LONG i)               /* the line after ;END, or -1 */
{
    for (i++; i < t->n; i++) { if (word(t->l[i], ";END")) return i + 1; if (begins(t->l[i])) return -1; }
    return -1;
}

static BOOL same_at(const Text *t, LONG at, const Text *s, LONG b, LONG n)
{
    LONG i;
    if (at < 0 || at + n > t->n) return FALSE;
    for (i = 0; i < n; i++) if (!eq(t->l[at + i], s->l[b + i])) return FALSE;
    return TRUE;
}

/* These lines, one after another, anywhere in t?  Only when they say enough. */
static BOOL contains(const Text *t, const Text *s, LONG b, LONG n)
{
    LONG i, k;
    BOOL tells = FALSE;
    for (k = 0; k < n; k++) { const char *p = skipsp(s->l[b + k]); if (!weak(p) && llen(p) > 5) tells = TRUE; }
    if (!tells) return FALSE;
    while (n > 1 && !llen(s->l[b])) { b++; n--; }           /* empty lines around it do not matter */
    while (n > 1 && !llen(s->l[b + n - 1])) n--;
    for (i = 0; i + n <= t->n; i++) if (same_at(t, i, s, b, n)) return TRUE;
    return FALSE;
}

/* ---- ;NOSYNC ... ;ENDNOSYNC: lines that stay on this machine ------------------------ */
/* where[i] = TRUE: line i is blocked, the markers too.  Without an end: all that follows. */
static BOOL blocked(const Text *t, UBYTE *where)
{
    LONG i;
    BOOL in = FALSE;
    for (i = 0; i < t->n; i++) {
        if (word(t->l[i], ";NOSYNC")) in = TRUE;
        where[i] = (UBYTE)in;
        if (word(t->l[i], ";ENDNOSYNC")) { where[i] = TRUE; in = FALSE; }
    }
    return !in;
}

/* t without what is blocked, and where its lines are in t. */
static BOOL view(const Text *t, Text *v, LONG **pos)
{
    UBYTE *w = (UBYTE *)get((ULONG)t->n + 1);
    LONG i;
    BOOL closed;
    *v = *t;
    *pos = (LONG *)get((ULONG)(t->n + 1) * sizeof(LONG));
    v->l = (const char **)get((ULONG)(t->n + 1) * sizeof(char *));
    if (!w || !*pos || !v->l) return TRUE;
    closed = blocked(t, w);
    for (v->n = i = 0; i < t->n; i++) if (!w[i]) { (*pos)[v->n] = i; v->l[v->n++] = t->l[i]; }
    (*pos)[v->n] = t->n;
    return closed;
}

/* Which lines of an old text are the ones blocked here now?  Those found
 * there, and those whose place is taken by blocked lines. */
static UBYTE *mine(const Text *old, const Text *full)
{
    UBYTE *w = (UBYTE *)get((ULONG)full->n + 1), *f = (UBYTE *)get((ULONG)old->n + 1);
    LONG *map = (LONG *)get((ULONG)(old->n + 1) * sizeof(LONG)), i, k, e, from, to;
    if (!w || !f || !map || !match(old, full, map)) { nomem = TRUE; return NULL; }
    blocked(full, w);
    memset(f, 0, (ULONG)old->n + 1);
    for (i = 0; i < old->n; i = e) {
        BOOL all = TRUE;
        e = i + 1;
        if (map[i] >= 0) { f[i] = w[map[i]]; continue; }
        while (e < old->n && map[e] < 0) e++;
        from = i ? map[i - 1] + 1 : 0;
        to = e < old->n ? map[e] : full->n;
        for (k = from; k < to; k++) if (!w[k]) all = FALSE;
        if (from == to) all = i && e < old->n && w[from - 1] && w[to];
        if (all) memset(f + i, 1, (ULONG)(e - i));
    }
    return f;
}

static void strip(Text *t, const Text *full)
{
    UBYTE *f = mine(t, full);
    const char **l = (const char **)get((ULONG)(t->n + 1) * sizeof(char *));
    LONG i, n = 0;
    if (!f || !l) return;
    for (i = 0; i < t->n; i++) if (!f[i]) l[n++] = t->l[i];
    t->l = l; t->n = n;
}

/* ---- where a change goes ------------------------------------------------------------ */
/* How old's change h fits into t (map: old -> t).  Gives pos, del, already and kind. */
static void place(const Text *old, const Text *neu, const Text *t, const LONG *map, Hunk *h)
{
    LONG i, prev = h->a - 1, next = h->a + h->an, lo, hi;
    h->already = FALSE;
    h->kind = LK_CHANGE;
    h->pos = h->del = 0;
    if (h->an) {
        for (i = 0; i < h->an && map[h->a + i] >= 0 && map[h->a + i] == map[h->a] + i; i++) ;
        if (i == h->an) { h->pos = map[h->a]; h->del = h->an; return; }
        lo = prev < 0 ? 0 : map[prev] >= 0 ? map[prev] + 1 : -1;
        hi = next >= old->n ? t->n : map[next];
        /* one neighbour is not here: go by the other, but never take more lines than were meant */
        if (lo >= 0 && hi < 0) { for (i = next; i < old->n && map[i] < 0; i++) ; hi = i < old->n ? map[i] : t->n; if (hi - lo > h->an) hi = -1; }
        else if (hi >= 0 && lo < 0) { for (i = prev; i >= 0 && map[i] < 0; i--) ; lo = i >= 0 ? map[i] + 1 : 0; if (hi - lo > h->an) lo = -1; }
        if (lo < 0 || hi < lo) { h->kind = LK_INFO; h->already = h->bn && contains(t, neu, h->b, h->bn); return; }
        h->pos = lo; h->del = hi - lo;
        h->kind = LK_CLASH;
        if (h->del == h->bn && same_at(t, lo, neu, h->b, h->bn)) h->already = TRUE;
        return;
    }
    if (contains(t, neu, h->b, h->bn)) { h->already = TRUE; return; }
    if (begins(neu->l[h->b]))                              /* the same block with other lines */
        for (i = 0; i < t->n; i++)
            if (eq(t->l[i], neu->l[h->b])) {
                hi = block_end(t, i);
                h->kind = hi < 0 ? LK_INFO : LK_CLASH;
                h->pos = i; h->del = hi - i;
                return;
            }
    lo = prev < 0 ? 0 : map[prev] >= 0 ? map[prev] + 1 : -1;
    hi = next >= old->n ? t->n : map[next];
    if (hi >= 0 && (lo == hi || next >= old->n || !weak(old->l[next]))) h->pos = hi;
    else if (lo >= 0 && (prev < 0 || !weak(old->l[prev]))) h->pos = lo;
    else if (lo >= 0 && hi >= lo) h->pos = hi;
    else h->kind = LK_INFO;
    if (h->kind == LK_CHANGE && same_at(t, h->pos, neu, h->b, h->bn)) h->already = TRUE;
    if (h->kind == LK_CHANGE && h->pos >= h->bn && same_at(t, h->pos - h->bn, neu, h->b, h->bn)) h->already = TRUE;
}

static Hunk *add(const Hunk *h)
{
    if (nhunks == maxhunks) {
        LONG nm = maxhunks ? maxhunks * 2 : 32;
        Hunk *n = (Hunk *)mem_alloc((ULONG)nm * sizeof(Hunk));
        if (!n) { nomem = TRUE; return NULL; }
        if (hunks) { memcpy(n, hunks, (ULONG)nhunks * sizeof(Hunk)); mem_free(hunks); }
        hunks = n; maxhunks = nm;
    }
    hunks[nhunks] = *h;
    return &hunks[nhunks++];
}

/* Equal lines around it: start at a ;BEGIN, or after an empty line. */
static void slide(const Text *t, LONG *at, LONG n, LONG room, LONG *other)
{
    LONG up = 0, best = 0, score = -1, k;
    while (up < room && up < *at && eq(t->l[*at - 1 - up], t->l[*at + n - 1 - up])) up++;
    for (k = 0; k <= up; k++) {
        LONG i = *at - k, s = begins(t->l[i]) ? 3 : word(t->l[i], "If") ? 2 : i && !llen(t->l[i - 1]) ? 1 : 0;
        if (s > score) { score = s; best = k; }
    }
    *at -= best; *other -= best;
}

/* Next to each other, or one line apart, and not in two different blocks. */
static BOOL near(const Text *old, const Hunk *p, const Hunk *q)
{
    LONG end = p->a + p->an;
    if (q->a - end > 1 || (!p->an && !q->an)) return FALSE;
    return q->a == end || (!begins(old->l[end]) && !word(old->l[end], ";END"));
}

static void find(LONG fi, const Text *old, const Text *neu)
{
    LONG *map = (LONG *)mem_alloc((ULONG)(old->n + 1) * sizeof(LONG));
    LONG i = 0, k = 0, from = nhunks, w, r, end;
    Hunk h;
    memset(&h, 0, sizeof(h));
    if (!map || !match(old, neu, map)) { nomem = TRUE; if (map) mem_free(map); return; }
    h.file = fi;
    for (end = 0; i < old->n || k < neu->n; ) {
        if (i < old->n && map[i] == k) { i++; k++; continue; }
        h.a = i; h.b = k;
        while (i < old->n && map[i] < 0) i++;
        k = i < old->n ? map[i] : neu->n;
        h.an = i - h.a; h.bn = k - h.b;
        if (!h.an) slide(neu, &h.b, h.bn, h.a - end, &h.a);
        else if (!h.bn) slide(old, &h.a, h.an, h.a - end, &h.b);
        end = h.a + h.an;
        if (!add(&h)) break;
    }
    mem_free(map);
    /* one change: what hangs together, or is hardly apart */
    for (r = from, w = from - 1; r < nhunks; r++) {
        Hunk *p = w >= from ? &hunks[w] : NULL, *q = &hunks[r];
        if (p && (depth(neu, p->b, p->bn) != depth(old, p->a, p->an) || near(old, p, q))) {
            p->an = q->a + q->an - p->a;
            p->bn = q->b + q->bn - p->b;
        } else hunks[++w] = *q;
    }
    nhunks = w + 1;
    /* new blocks one by one */
    for (r = from; r < nhunks; r++) {
        LONG b = hunks[r].b, e = b + hunks[r].bn, cutat = -1;
        if (hunks[r].an) continue;
        if (begins(neu->l[b])) { LONG x = block_end(neu, b); if (x > 0 && x < e) cutat = x; }
        else for (i = b + 1; i < e; i++) if (begins(neu->l[i]) && !depth(neu, b, i - b)) { cutat = i; break; }
        if (cutat < 0) continue;
        h = hunks[r];
        if (!add(&h)) return;
        for (i = nhunks - 1; i > r; i--) hunks[i] = hunks[i - 1];
        hunks[r].bn = cutat - b;
        hunks[r + 1].b = cutat; hunks[r + 1].bn = e - cutat;
    }
}

static void describe(Hunk *h, const Text *old, const Text *neu)
{
    const Text *t = h->bn ? neu : old;
    LONG from = h->bn ? h->b : h->a, n = h->bn ? h->bn : h->an, i;
    const char *s = "";
    for (i = 0; i < n; i++) if (!weak(t->l[from + i])) { s = skipsp(t->l[from + i]); break; }
    if (h->whole) snprintf(h->label, sizeof(h->label), GS(MSG_THE_WHOLE_FILE));
    else snprintf(h->label, sizeof(h->label), "%.98s", s);
    h->label[llen(h->label)] = 0;
    if (h->kind == LK_INFO) snprintf(h->what, sizeof(h->what), upd ? GS(MSG_NO_PLACE_FOUND_DO_IT_BY_HAND) : GS(MSG_CHANGED_ON_THE_MASTER_TOO));
    else if (h->an && h->bn) snprintf(h->what, sizeof(h->what), GS(MSG_LINES), h->kind == LK_CLASH ? GS(MSG_DIFFERS) : GS(MSG_CHANGED), (long)h->an, (long)h->bn);
    else snprintf(h->what, sizeof(h->what), GS(MSG_LINES_2), (long)n, h->bn ? h->kind == LK_CLASH ? GS(MSG_DIFFER) : GS(MSG_NEW) : GS(MSG_REMOVED));
}

/* ---- gathering ------------------------------------------------------------------------ */
static BOOL slash(const char *s) { while (*s && *s != '/') s++; return *s != 0; }
BOOL tx_is(const char *path) { return pat_match("S/#?Startup#?", path) && !slash(path + 2) && (ss_mode(path) == MODE_LOCAL || ss_rules_all()); }

static File *file(const char *path)
{
    LONG i;
    if (strlen(path) >= sizeof(files[0].path)) return NULL;
    for (i = 0; i < nfiles; i++) if (!ab_stricmp(files[i].path, path)) return &files[i];
    if (nfiles == maxfiles) {
        LONG nm = maxfiles ? maxfiles * 2 : 8;
        File *n = (File *)mem_alloc((ULONG)nm * sizeof(File));
        if (!n) { nomem = TRUE; return NULL; }
        memset(n, 0, (ULONG)nm * sizeof(File));
        if (files) { memcpy(n, files, (ULONG)nfiles * sizeof(File)); mem_free(files); }
        files = n; maxfiles = nm;
    }
    ab_strlcpy(files[nfiles].path, path, sizeof(files[0].path));
    return &files[nfiles++];
}

/* Every record of the master passes here once. */
void tx_see(const SRec *r)
{
    ULONG l = sizeof(TX_DIR) - 1;
    File *f;
    if (planned || r->type != REC_FILE || ab_strnicmp(r->path, TX_DIR, l) || !tx_is(r->path + l)) return;
    f = file(r->path + l);
    if (f) { f->onmaster = TRUE; f->rec = *r; }
}

static BOOL here_fn(void *ud, const PInfo *pi)
{
    char p[AB_PATHLEN];
    (void)ud;
    if (pi->type != REC_FILE || strlen(pi->name) > 100) return TRUE;
    snprintf(p, sizeof(p), "S/%s", pi->name);
    if (tx_is(p)) file(p);
    return TRUE;
}

/* The texts at the last sync, State/NNNNNN.text */
static BOOL rd_text(BFile *b, Text *t)
{
    ULONG have = bf_g8(b), n = bf_g32(b);
    char *p;
    if (b->err || n > (ULONG)MAXTEXT * 2 || !(p = (char *)get(n + 1))) return FALSE;
    if (n) bf_get(b, p, n);
    if (b->err || !cut(p, (LONG)n, t)) return FALSE;
    t->have = have != 0;
    return TRUE;
}

static BOOL rd_state(const char *path)
{
    BFile *b = (BFile *)mem_alloc(sizeof(BFile));
    char m[4], p[AB_PATHLEN];
    BOOL ok = FALSE;
    if (b && bf_open(b, path, PF_READ, 4096)) {
        bf_get(b, m, 4);
        if (!memcmp(m, "SSTX", 4) && bf_g16(b) == 1)
            for (;;) {
                ULONG t = bf_g8(b), first;
                Text mb, lb;
                File *f;
                if (b->err || t > 1) break;
                if (!t) { ULONG want = b->crc; ok = bf_g32(b) == want && !b->err; break; }
                bf_gstr(b, p, sizeof(p));
                first = bf_g8(b);
                if (b->err || !rd_text(b, &mb) || !rd_text(b, &lb)) break;
                if (!tx_is(p) || !(f = file(p))) continue;
                f->state = TRUE; f->first = (UBYTE)first; f->mb = mb; f->lb = lb;
            }
        bf_close(b);
    }
    if (b) mem_free(b);
    return ok;
}

static void wr_text(BFile *b, const Text *t)
{
    LONG i;
    ULONG n = 0;
    for (i = 0; i < t->n; i++) n += strlen(t->l[i]) + 1;
    bf_u8(b, t->have);
    bf_u32(b, n);
    for (i = 0; i < t->n; i++) { bf_put(b, t->l[i], strlen(t->l[i])); bf_put(b, "\n", 1); }
}

static BOOL wr_state(const char *path)
{
    BFile *b = (BFile *)mem_alloc(sizeof(BFile));
    BOOL ok = b && bf_open(b, path, PF_WRITE, 4096);
    LONG i;
    if (ok) {
        ULONG crc;
        bf_put(b, "SSTX", 4);
        bf_u16(b, 1);
        for (i = 0; i < nfiles; i++) {
            if (!files[i].state) continue;
            bf_u8(b, 1);
            bf_str(b, files[i].path);
            bf_u8(b, files[i].first);
            wr_text(b, &files[i].mb);
            wr_text(b, &files[i].lb);
        }
        bf_u8(b, 0);
        crc = b->crc;
        bf_u32(b, crc);
        ok = !b->err;
        ok = bf_close(b) && ok;
    }
    if (b) mem_free(b);
    return ok;
}

static int fcmp(const File *a, const File *b) { return ss_pathcmp(a->path, b->path); }

/* Find the changes, one way.  After ss_walk(), which shows the master's files. */
BOOL tx_plan(Sync *s, BOOL update)
{
    char p[AB_PATHLEN];
    LONG i, k;
    upd = update;
    if (s->deploy && !s->ground) { planned = TRUE; return TRUE; }
    if (!planned) {
        MReader mr;
        BOOL have;
        ab_join(p, sizeof(p), s->sys, "S");
        if (!s->deploy && plat_exists(p)) plat_scandir(p, here_fn, NULL);
        if (s->have_state) {
            st_textof(s->base, p, sizeof(p));
            if (plat_exists(p) && !rd_state(p)) rep_msg(s->rep, RL_WARN, GS(MSG_IS_DAMAGED_THE_STARTUP_FILES), p);
        }
        have = mr_init(&mr, s->master);
        for (i = 0; i < nfiles; i++) {
            File *f = &files[i];
            ab_join(p, sizeof(p), s->sys, f->path);
            if (plat_exists(p) && !read_text(p, &f->lf)) { rep_msg(s->rep, RL_WARN, GS(MSG_IS_NOT_A_TEXT_AND_IS_LEFT_ALONE), f->path); f->lf.have = FALSE; f->onmaster = f->state = FALSE; }
            else if (f->onmaster) {
                PFile *o;
                LONG e;
                ab_join(p, sizeof(p), s->data, "lines.tmp");
                o = have ? pf_open(p, PF_WRITE) : NULL;
                e = o ? mr_extract(&mr, &f->rec, o, s->rep) : VR_WRITE;
                if (o) pf_close(o);
                if (e || !read_text(p, &f->m)) {
                    rep_msg(s->rep, RL_ERROR, "%s: %s", f->rec.path, e ? vr_errtext(e) : GS(MSG_NOT_A_TEXT));
                    plat_delete(p);
                    mr_free(&mr);
                    return FALSE;
                }
                plat_delete(p);
            }
            if (f->lf.have && !view(&f->lf, &f->l, &f->pos))
                rep_msg(s->rep, RL_WARN, GS(MSG_NOSYNC_WITHOUT_ENDNOSYNC), f->path);
            if (f->lf.have && f->state) strip(&f->lb, &f->lf);
        }
        mr_free(&mr);
        for (i = 1; i < nfiles; i++)                       /* the order of the paths */
            for (k = i; k && fcmp(&files[k], &files[k - 1]) < 0; k--) { File t = files[k]; files[k] = files[k - 1]; files[k - 1] = t; }
        planned = TRUE;
    }
    nhunks = 0;
    if (s->deploy) return !nomem;
    for (i = 0; i < nfiles && !nomem; i++) {
        File *f = &files[i];
        const Text *old, *neu, *to;
        LONG *map, from = nhunks, w;
        UBYTE *own;
        UBYTE first = f->first;
        Hunk h;
        if (!f->l.have && (f->state || !update)) continue;       /* it was removed here: that stays here */
        if (!f->onmaster || (!f->state && !f->l.have)) {
            if (f->onmaster != update) continue;
            memset(&h, 0, sizeof(h));                      /* the first text on the master, or here */
            h.file = i; h.whole = TRUE;
            h.bn = update ? f->m.n : f->l.n;
            h.kind = update ? LK_ASK : LK_CHANGE;
            if (h.bn) { describe(&h, NULL, update ? &f->m : &f->l); add(&h); }
            continue;
        }
        if (!f->state) { if (!update) continue; first = FI_IN; }
        old = !update ? &f->lb : f->state ? &f->mb : &f->l;
        neu = update ? &f->m : &f->l;
        to = update ? &f->l : &f->m;
        find(i, old, neu);
        own = update ? mine(old, &f->lf) : NULL;
        map = (LONG *)mem_alloc((ULONG)(old->n + 1) * sizeof(LONG));
        if (nomem || !map || !match(old, to, map)) { nomem = TRUE; if (map) mem_free(map); break; }
        for (k = w = from; k < nhunks; k++) {
            Hunk *q = &hunks[k];
            place(old, neu, to, map, q);
            if (own && f->state) {                         /* it changes what is blocked here */
                LONG x;
                for (x = 0; x < q->an && own[q->a + x]; x++) ;
                if (q->an ? x == q->an && q->bn <= q->an : q->a && q->a < old->n && own[q->a - 1] && own[q->a]) q->already = TRUE;
            }
            if (update && !q->an && contains(&f->lf, neu, q->b, q->bn)) q->already = TRUE;
            if (first & (update ? FI_IN : FI_OUT)) {       /* old differences: nobody took anything away */
                if (!q->bn) q->already = TRUE;
                else if (q->kind != LK_INFO) q->kind = update && q->an ? LK_CLASH : LK_ASK;
            } else if (!update && q->kind == LK_CLASH) q->kind = LK_INFO;
            describe(q, old, neu);
            hunks[w++] = *q;                               /* the "already" ones too: they are settled */
        }
        nhunks = w;
        mem_free(map);
    }
    if (nomem) rep_msg(s->rep, RL_ERROR, GS(MSG_OUT_OF_MEMORY));
    return !nomem;
}

/* ---- for the list ---------------------------------------------------------------------- */
LONG tx_count(void) { return nhunks; }

/* FALSE: nothing to show about this one. */
BOOL tx_info(LONG i, LineInfo *f)
{
    const Hunk *h = &hunks[i];
    f->file = files[h->file].path;
    f->label = h->label; f->what = h->what;
    f->kind = h->kind; f->whole = h->whole;
    f->first = h->whole ? upd : !files[h->file].state || (files[h->file].first & (upd ? FI_IN : FI_OUT));
    f->nold = h->whole ? 0 : h->an; f->nnew = h->bn;
    f->canblock = !h->whole && h->kind != LK_INFO && (upd ? h->del : h->bn) > 0;
    return !h->already;
}

const char *tx_line(LONG i, LONG n)                        /* first the old lines, then the new */
{
    const Hunk *h = &hunks[i];
    const File *f = &files[h->file];
    if (n < h->an) return (upd ? f->state ? &f->mb : &f->l : &f->lb)->l[h->a + n];
    return (upd ? &f->m : &f->l)->l[h->b + n - h->an];
}

/* ---- doing it ---------------------------------------------------------------------------- */
/* t with the changes q put in; what does not fit is left (how = H_LEFT).
 * pos (or NULL): the places are lines of a view of t, see view().
 * A change with how = H_BLOCK gets the markers around the lines it has here. */
static void splice(const Text *t, const LONG *pos, const Text *neu, Hunk **q, LONG n, BOOL mark, Text *out)
{
    static const char *const marks[] = { ";NOSYNC", ";ENDNOSYNC" };
    LONG i, k, at = 0, end = 0, room = t->n + 1;
#define FULL(x) (pos ? pos[x] : (x))
#define COPY(to) while (at < (to)) out->l[out->n++] = t->l[at++]
    for (i = 0; i < n; i++) room += q[i]->bn + 2;
    for (i = 1; i < n; i++)
        for (k = i; k && q[k]->pos < q[k - 1]->pos; k--) { Hunk *x = q[k]; q[k] = q[k - 1]; q[k - 1] = x; }
    memset(out, 0, sizeof(*out));
    out->l = (const char **)get((ULONG)room * sizeof(char *));
    if (!out->l) return;
    out->have = TRUE;
    for (i = 0; i < n; i++) {
        Hunk *h = q[i];
        LONG last = h->del ? FULL(h->pos + h->del - 1) : 0;
        if (h->pos < end || (h->how == H_BLOCK && (!h->del || last - FULL(h->pos) != h->del - 1))) { if (mark) h->how = H_LEFT; continue; }
        COPY(FULL(h->pos));
        if (h->how == H_BLOCK) {
            out->l[out->n++] = marks[0];
            COPY(last + 1);
            out->l[out->n++] = marks[1];
        } else {
            for (k = 0; k < h->bn; k++) out->l[out->n++] = neu->l[h->b + k];
            for (k = 0; k < h->del; k++) { COPY(FULL(h->pos + k)); at++; }       /* blocked lines in between stay */
        }
        end = h->pos + h->del;
    }
    COPY(t->n);
}

static BOOL is_in(const char *const *list, LONG n, const char *path)
{
    LONG i;
    for (i = 0; i < n; i++) {
        ULONG l = strlen(list[i]);
        if (pat_is_wild(list[i]) ? pat_match(list[i], path) || pat_match(list[i], ab_basename(path))
                                 : !ab_strnicmp(list[i], path, l) && (!path[l] || path[l] == '/')) return TRUE;
    }
    return FALSE;
}

/* What will be done with it: H_... */
LONG tx_how(const Pick *p, LONG i)
{
    const Hunk *h = &hunks[i];
    LONG c;
    if (h->already) return H_SETTLE;
    if (h->force) return h->force == 1 ? H_LEFT : h->bn ? H_BLOCK : H_SETTLE;
    if (p->line) c = p->line(p->ud, i);
    else {
        const char *path = files[h->file].path;
        c = is_in(p->skip, p->nskip, path) || ((p->nonly || h->kind == LK_ASK) && !is_in(p->only, p->nonly, path)) ? -1
          : h->kind == LK_CLASH ? p->conflict : CF_SKIP;
    }
    if (c == -3) return H_BLOCK;
    if (c == -2) return H_SETTLE;
    if (c < 0 || h->kind == LK_INFO) return H_LEFT;
    if (h->kind != LK_CLASH) return H_TAKE;
    return c == CF_MASTER ? H_TAKE : c == CF_BOTH ? H_BOTH : c == CF_MINE ? H_MINE : H_LEFT;
}

/* Put in what was chosen and write the next state.  *n counts the changes;
 * then tx_out() has the files to write. */
BOOL tx_commit(Sync *s, const Pick *p, const char *statefile, ULONG *n)
{
    LONG i, k, c, from = 0, to;
    if ((s->deploy && !s->ground) || !planned) return TRUE;
    if (s->deploy) {                                       /* the files come whole; both know the same lines */
        for (i = 0; i < nfiles; i++) if (files[i].onmaster) { files[i].mb = files[i].lb = files[i].m; files[i].state = TRUE; files[i].first = 0; }
        nhunks = 0;
    }
    for (i = 0; i < nhunks; i++) hunks[i].how = (UBYTE)tx_how(p, i);
    for (i = 0; i < nfiles && !nomem; i++, from = to) {
        File *f = &files[i];
        BOOL whole = FALSE;
        Text old, neu, target, tbase, next;
        LONG *map, left = 0;
        Hunk **q;
        f->changed = FALSE;
        for (to = from; to < nhunks && hunks[to].file == i; to++) if (hunks[to].whole) whole = TRUE;
        if (whole) {
            Hunk *h = &hunks[from];
            if (h->how == H_LEFT) continue;
            if (h->how == H_TAKE) { f->out = upd ? f->m : f->l; f->changed = TRUE; (*n)++; }
            else if (!upd) continue;
            f->mb = f->lb = upd ? f->m : f->l;
            f->state = TRUE; f->first = 0;
            continue;
        }
        if (!f->onmaster || !f->l.have || (!f->state && !upd)) continue;
        if (!f->state) { f->mb = f->l; f->lb = f->m; f->first = FI_IN | FI_OUT; f->state = TRUE; }
        old = upd ? f->mb : f->lb;     neu = upd ? f->m : f->l;
        target = upd ? f->l : f->m;    tbase = upd ? f->lb : f->mb;
        q = (Hunk **)get((ULONG)(to - from + 1) * sizeof(Hunk *));
        map = (LONG *)get((ULONG)(old.n + 1) * sizeof(LONG));
        if (!q || !map) break;
        for (k = from, c = 0; k < to; k++) {
            Hunk *h = &hunks[k];
            if (h->how != H_TAKE && h->how != H_BOTH && !(upd && h->how == H_BLOCK)) continue;
            if (h->how == H_BOTH) { h->pos += h->del; h->del = 0; }
            q[c++] = h;
        }
        if (c) {
            splice(upd ? &f->lf : &target, upd ? f->pos : NULL, &neu, q, c, TRUE, &f->out);
            for (k = 0; k < c; k++) if (q[k]->how != H_LEFT) { (*n)++; f->changed = TRUE; }
        }
        /* the same in what the target was */
        if (!match(&old, &tbase, map)) break;
        for (k = from, c = 0; k < to; k++) {
            Hunk *h = &hunks[k];
            if (h->how == H_LEFT || h->how == H_SETTLE || h->how == H_BLOCK) continue;
            place(&old, &neu, &tbase, map, h);
            if (h->already || h->kind == LK_INFO) continue;   /* not found: it settles itself next time */
            q[c++] = h;
        }
        next = tbase;
        if (c) splice(&tbase, NULL, &neu, q, c, FALSE, &next);
        if (upd) f->lb = next; else f->mb = next;
        /* and what is not left goes into the old text */
        for (k = from, c = 0; k < to; k++) {
            Hunk *h = &hunks[k];
            if (h->how == H_LEFT) { left++; continue; }
            h->pos = h->a; h->del = h->an;
            if (h->how == H_BLOCK) { h->how = H_SETTLE; h->block = !upd; }
            q[c++] = h;
        }
        next = old;
        if (c) splice(&old, NULL, &neu, q, c, FALSE, &next);
        if (upd) f->mb = next; else f->lb = next;
        if (!left) f->first &= (UBYTE)~(upd ? FI_IN : FI_OUT);
        if (f->first & FI_OUT) {                           /* nothing old to ask about */
            Text v = f->l;
            const Text *l = &v;
            LONG *dummy;
            if (upd && f->changed) view(&f->out, &v, &dummy);
            if (l->n == f->lb.n && same_at(l, 0, &f->lb, 0, l->n)) f->first &= (UBYTE)~FI_OUT;
        }
    }
    if (nomem) { rep_msg(s->rep, RL_ERROR, GS(MSG_OUT_OF_MEMORY)); return FALSE; }
    if (wr_state(statefile)) return TRUE;
    rep_msg(s->rep, RL_ERROR, GS(MSG_CANNOT_WRITE), statefile);
    return FALSE;
}

/* The next file to write, from *i on; its path, or NULL. */
const char *tx_out(LONG *i)
{
    for (; planned && *i < nfiles; (*i)++) if (files[*i].changed) return files[*i].path;
    return NULL;
}

/* After a Publish: the files here with ;NOSYNC around what was blocked. */
BOOL tx_blocks(void)
{
    LONG i, k, c;
    BOOL any = FALSE;
    if (!planned || upd) return FALSE;
    for (i = 0; i < nfiles; i++) {
        File *f = &files[i];
        Hunk **q = (Hunk **)get((ULONG)(nhunks + 1) * sizeof(Hunk *));
        f->changed = FALSE;
        if (!q) return FALSE;
        for (k = c = 0; k < nhunks; k++) {
            Hunk *h = &hunks[k];
            if (h->file != i || !h->block) continue;
            h->pos = h->b; h->del = h->bn; h->how = H_BLOCK;
            q[c++] = h;
        }
        if (!c) continue;
        splice(&f->lf, f->pos, &f->l, q, c, TRUE, &f->out);
        for (k = 0; k < c; k++) if (q[k]->how == H_BLOCK) any = f->changed = TRUE;
    }
    return any && !nomem;
}

/* ---- kits ------------------------------------------------------------------------------- */
/* In a kit a startup file is a list of changes, each with its place:
 *   ;CHANGE
 *   ;END                 at the end of the file, or
 *   ;BEFORE <line>       or
 *   ;AFTER <n> <line>    n lines that say nothing are in between
 *   -<line>              these go
 *   +<line>              these come */
BOOL tx_onmaster(const char *path)
{
    LONG i;
    for (i = 0; i < nfiles; i++) if (files[i].onmaster && !ab_stricmp(files[i].path, path)) return TRUE;
    return FALSE;
}

BOOL tx_keep(const Pick *p, LineSel sel, void *ud)
{
    Hunk *was = hunks;
    LONG n = nhunks, i, k, e;
    hunks = NULL; nhunks = maxhunks = 0;
    for (i = 0; i < n && !nomem; i++) {
        Hunk h = was[i];
        if (h.already) { add(&h); continue; }
        if (h.whole || h.kind == LK_INFO) { h.force = 1; add(&h); continue; }
        if (h.an || !sel) {
            const char *path = files[h.file].path;
            BOOL on = sel ? sel(ud, i, 0) : !is_in(p->skip, p->nskip, path) && (!p->nonly || is_in(p->only, p->nonly, path));
            h.force = on ? 2 : 1;
            add(&h);
            continue;
        }
        for (k = 0; k < h.bn; k = e) {                       /* runs of lines that go the same way */
            Hunk x = h;
            BOOL on = sel(ud, i, k);
            for (e = k + 1; e < h.bn && sel(ud, i, e) == on; e++) ;
            x.b = h.b + k; x.bn = e - k;
            x.force = on ? 2 : 1;
            add(&x);
        }
    }
    if (was) mem_free(was);
    return !nomem;
}

BOOL tx_kit_had(const char *path, const char *kitfile)
{
    File *f = file(path);
    return f && read_text(kitfile, &f->kit) && !nomem;
}

const char *tx_kit_next(LONG *i)
{
    for (; *i < nfiles; (*i)++) {
        LONG k;
        if (files[*i].kit.have) return files[*i].path;
        for (k = 0; k < nhunks; k++) if (hunks[k].file == *i && hunks[k].force == 2 && !hunks[k].already) return files[*i].path;
    }
    return NULL;
}

static BOOL ln(BFile *b, const char *a, const char *s)
{
    bf_put(b, a, strlen(a)); bf_put(b, s, strlen(s)); bf_put(b, "\n", 1);
    return !b->err;
}

BOOL tx_kit_write(const char *path, LONG i)
{
    File *f = &files[i];
    BFile b;
    BOOL ok;
    LONG k, x;
    if (!bf_open(&b, path, PF_WRITE, 2048)) return FALSE;
    ok = TRUE;
    for (k = 0; ok && f->kit.have && k < f->kit.n; k++) ok = ln(&b, "", f->kit.l[k]);
    for (k = 0; ok && k < nhunks; k++) {
        const Hunk *h = &hunks[k];
        LONG prev = h->b - 1, next = h->b + h->bn;
        char s[24];
        if (h->file != i || h->force != 2 || h->already) continue;
        ok = ln(&b, ";CHANGE", "");
        for (x = next; x < f->l.n && !llen(f->l.l[x]); x++) ;
        while (prev >= 0 && weak(f->l.l[prev])) prev--;
        if (x >= f->l.n) ok = ok && ln(&b, ";END", "");
        else if (!weak(f->l.l[next])) ok = ok && ln(&b, ";BEFORE ", f->l.l[next]);
        else if (prev >= 0) { snprintf(s, sizeof(s), ";AFTER %ld ", (long)(h->b - 1 - prev)); ok = ok && ln(&b, s, f->l.l[prev]); }
        else ok = ok && ln(&b, ";END", "");
        for (x = 0; ok && x < h->an; x++) ok = ln(&b, "-", f->lb.l[h->a + x]);
        for (x = 0; ok && x < h->bn; x++) ok = ln(&b, "+", f->l.l[h->b + x]);
    }
    return bf_close(&b) && ok;
}

/* The next change of a kit's list, from line *at on. */
typedef struct { Text old, neu; const char *place; } KitChange;
static BOOL next_change(const Text *k, LONG *at, KitChange *c)
{
    LONG i = *at, e;
    memset(c, 0, sizeof(*c));
    while (i < k->n && !word(k->l[i], ";CHANGE")) i++;
    if (i >= k->n) return FALSE;
    for (e = ++i; e < k->n && !word(k->l[e], ";CHANGE"); e++) ;
    c->old.l = (const char **)get((ULONG)(e - i + 1) * sizeof(char *));
    c->neu.l = (const char **)get((ULONG)(e - i + 1) * sizeof(char *));
    if (!c->old.l || !c->neu.l) return FALSE;
    for (; i < e; i++) {
        const char *s = k->l[i];
        if (*s == '-') c->old.l[c->old.n++] = s + 1;
        else if (*s == '+') c->neu.l[c->neu.n++] = s + 1;
        else if (*s == ';') c->place = s;
    }
    *at = e;
    return TRUE;
}

static LONG find_line(const Text *t, const char *s)            /* the last one like it */
{
    LONG i;
    for (i = t->n; i-- > 0; ) if (eq(t->l[i], s)) return i;
    return -1;
}

BOOL tx_kit_put(const char *kitfile, const char *target, const char *out, BOOL *changed)
{
    Text k, t, n;
    KitChange c;
    LONG at = 0, i, x, pos, del;
    BFile b;
    BOOL ok;
    *changed = FALSE;
    memset(&t, 0, sizeof(t));
    if (!read_text(kitfile, &k) || (plat_exists(target) && !read_text(target, &t))) return FALSE;
    while (next_change(&k, &at, &c)) {
        UBYTE *w = (UBYTE *)get((ULONG)t.n + 1);
        BOOL there = FALSE;
        if (!w) return FALSE;
        blocked(&t, w);
        pos = -1; del = 0;
        for (i = 0; c.neu.n && i + c.neu.n <= t.n && !there; i++)
            if (same_at(&t, i, &c.neu, 0, c.neu.n)) {
                for (x = 0; x < c.neu.n && w[i + x]; x++) ;
                if (x == c.neu.n) there = TRUE;
                else if (pos < 0 && !x) { pos = i; del = c.neu.n; }   /* there, but for all machines: blocked now */
            }
        if (there) { pos = -1; del = 0; }
        if (pos < 0)
        for (i = 0; c.old.n && i + c.old.n <= t.n && pos < 0; i++) if (same_at(&t, i, &c.old, 0, c.old.n)) { pos = i; del = c.old.n; }
        if (there ? !del : !c.neu.n && !del) continue;         /* it is as the kit wants it */
        if (pos < 0 && c.place && word(c.place, ";BEFORE")) pos = find_line(&t, c.place + 8);
        if (pos < 0 && c.place && word(c.place, ";AFTER")) {
            char *e;
            LONG skip = (LONG)strtoul(c.place + 7, &e, 10);
            pos = *e ? find_line(&t, e + 1) : -1;
            if (pos >= 0) for (pos++; skip-- > 0 && pos < t.n && weak(t.l[pos]); pos++) ;
        }
        if (pos < 0) {
            for (pos = t.n; pos && (!llen(t.l[pos - 1]) || word(t.l[pos - 1], "EndCLI") || word(t.l[pos - 1], "EndShell")); pos--) ;
            if (pos < t.n && !llen(t.l[pos])) pos = t.n;       /* only empty lines after it */
        }
        n.l = (const char **)get((ULONG)(t.n + c.neu.n + 3) * sizeof(char *));
        if (!n.l) return FALSE;
        if (!del) while (pos && pos < t.n && w[pos] && w[pos - 1] && !word(t.l[pos - 1], ";ENDNOSYNC")) pos++;     /* not into another blocked part */
        n.have = TRUE; n.n = 0;
        for (i = 0; i < pos; i++) n.l[n.n++] = t.l[i];
        if (c.neu.n && !there) {
            n.l[n.n++] = ";NOSYNC";
            for (x = 0; x < c.neu.n; x++) n.l[n.n++] = c.neu.l[x];
            n.l[n.n++] = ";ENDNOSYNC";
        }
        for (i = pos + del; i < t.n; i++) n.l[n.n++] = t.l[i];
        t = n;
        *changed = TRUE;
    }
    if (nomem) return FALSE;
    if (!*changed) return TRUE;
    if (!bf_open(&b, out, PF_WRITE, 2048)) return FALSE;
    for (ok = TRUE, i = 0; ok && i < t.n; i++) ok = ln(&b, "", t.l[i]);
    return bf_close(&b) && ok;
}

BOOL tx_kit_state(const char *state, const char *path, const char *kitfile)
{
    Text k;
    KitChange c;
    File *f = NULL;
    LONG at = 0, i, x;
    BOOL any = FALSE;
    if (!plat_exists(state)) return TRUE;
    tx_free();
    if (!read_text(kitfile, &k)) return FALSE;
    if (!rd_state(state)) return TRUE;                         /* damaged: that is said when it is used */
    for (i = 0; i < nfiles; i++) if (!ab_stricmp(files[i].path, path) && files[i].state) f = &files[i];
    while (f && next_change(&k, &at, &c)) {
        if (!c.old.n) continue;
        for (i = 0; i + c.old.n <= f->lb.n; i++) {
            if (!same_at(&f->lb, i, &c.old, 0, c.old.n)) continue;
            for (x = i; x + c.old.n < f->lb.n; x++) f->lb.l[x] = f->lb.l[x + c.old.n];
            f->lb.n -= c.old.n;
            any = TRUE;
            break;
        }
    }
    return !nomem && (!any || wr_state(state));
}
