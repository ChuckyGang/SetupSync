/*
 * web.c - a disk package on a web server.
 *
 * Its small files (Package, one catalog) are kept in "Web" in the system's own
 * data, laid out like a package: master.c reads them there.  The data volumes
 * are never stored: what is needed is asked for with ranges, and goes from the
 * connection into the files it is for.  A broken connection goes on where it
 * stopped.
 *
 * HTTP/1.0 with keep-alive: every server knows it, and none answers it in chunks.
 */
#include "ss.h"
#include "net.h"
#include "locale_support.h"

#define BUFSIZE 8192
#define GAP     16384UL            /* rather read over this much than ask again */
#define TRIES   8                  /* in a row, without a byte in between */
#define ALL     0xFFFFFFFFUL

typedef struct { ULONG rev, off, end; UWORD vol; } Run;

static struct {
    char   root[AB_PATHLEN];       /* the small files */
    char   host[128], base[256];   /* base ends with '/' */
    UWORD  port;
    char   user[WEB_LOGIN], pass[WEB_LOGIN];
    BOOL   save;                   /* they are not in this system's Login yet */
    BOOL   fresh;                  /* Package was fetched just now */
    BOOL   open, keep, worked, looked;
    UBYTE *buf;
    LONG   pos, len;               /* in buf */
    char   name[40];               /* the file that is read */
    ULONG  at, want;               /* its next byte; where to stop asking, ALL = its end */
    ULONG  left, total;            /* of the answer; of the file (0 = not known yet) */
    LONG   fails;
    Run   *run;
    LONG   nrun, maxrun;
} W;

BOOL web_is(const char *master)
{
    return master && (!ab_strnicmp(master, "http://", 7) || !ab_strnicmp(master, "https://", 8));
}

/* http://host[:port]/drawer/ -> W */
static BOOL address(const char *url, char *host, ULONG hsize, UWORD *port, char *base, ULONG bsize)
{
    const char *p;
    ULONG n = 0, v = 0;
    if (ab_strnicmp(url, "http://", 7)) return FALSE;
    for (p = url; *p; p++) if ((UBYTE)*p <= ' ' || (UBYTE)*p >= 127 || *p == '@' || *p == '#' || *p == '?') return FALSE;
    p = url + 7;
    while (*p && *p != ':' && *p != '/') { if (n + 1 >= hsize) return FALSE; host[n++] = *p++; }
    host[n] = 0;
    if (!n) return FALSE;
    if (*p == ':') {
        for (p++; *p >= '0' && *p <= '9'; p++) if ((v = v * 10 + (ULONG)(*p - '0')) > 65535) return FALSE;
        if (!v) return FALSE;
    } else v = 80;
    if (*p && *p != '/') return FALSE;
    *port = (UWORD)v;
    if (strlen(p) + 2 > bsize) return FALSE;
    ab_strlcpy(base, *p ? p : "/", bsize);
    if (base[strlen(base) - 1] != '/') ab_strlcat(base, "/", bsize);
    return TRUE;
}

BOOL web_good(const char *master)
{
    char h[128], b[256];
    UWORD p;
    return address(master, h, sizeof(h), &p, b, sizeof(b));
}

void web_at(const char *data)
{
    char p[AB_PATHLEN];
    ab_join(p, sizeof(p), data, "Web");
    if (strcmp(p, W.root)) {       /* every system has its own login */
        W.fresh = W.looked = W.save = FALSE;
        W.user[0] = W.pass[0] = 0;
    }
    ab_strlcpy(W.root, p, sizeof(W.root));
}

const char *web_root(const char *master) { return web_is(master) ? W.root : master; }

void web_close(void)
{
    net_close();
    W.open = FALSE;
    W.left = 0;
    W.pos = W.len = 0;
    W.name[0] = 0;
    if (W.buf) mem_free(W.buf);
    W.buf = NULL;
    if (W.run) mem_free(W.run);
    W.run = NULL;
    W.nrun = W.maxrun = 0;
}

/* ---- the login ------------------------------------------------------------- */
BOOL (*web_ask)(const char *host, char *user, char *pass, BOOL again, BOOL *keep);

static const char c64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static void to64(const char *in, char *t)                 /* t: 4 for every 3 begun, and the 0 */
{
    ULONG n = strlen(in), i;
    for (i = 0; i < n; i += 3) {
        ULONG v = (ULONG)(UBYTE)in[i] << 16;
        if (i + 1 < n) v |= (ULONG)(UBYTE)in[i + 1] << 8;
        if (i + 2 < n) v |= (UBYTE)in[i + 2];
        *t++ = c64[v >> 18]; *t++ = c64[(v >> 12) & 63];
        *t++ = i + 1 < n ? c64[(v >> 6) & 63] : '='; *t++ = i + 2 < n ? c64[v & 63] : '=';
    }
    *t = 0;
}

static void from64(const char *in, char *t, ULONG size)
{
    ULONG v = 0, bits = 0, n = 0;
    const char *p;
    for (; *in && (p = ab_strchr(c64, *in)) != NULL; in++) {
        v = (v << 6) | (ULONG)(p - c64);
        bits += 6;
        if (bits >= 8) { bits -= 8; if (n + 1 < size) t[n++] = (char)(v >> bits); v &= (1UL << bits) - 1; }
    }
    t[n] = 0;
}

static void login_path(char *p, ULONG size)               /* beside "Web" */
{
    ab_strlcpy(p, W.root, size);
    p[strlen(p) - 3] = 0;
    ab_strlcat(p, "Login", size);
}

/* Two logins on one server may be for two packages. */
static void login_for(char *t, ULONG size) { snprintf(t, size, "%s:%lu%s", W.host, (unsigned long)W.port, W.base); }

static void login_load(void)
{
    char p[AB_PATHLEN], want[420], *t, *l, *n;
    char user[WEB_LOGIN], pass[WEB_LOGIN];
    BOOL mine = FALSE;
    PFile *f;
    LONG k;
    W.looked = TRUE;
    login_path(p, sizeof(p));
    if (!plat_exists(p) || !(t = (char *)mem_alloc(1024))) return;
    f = pf_open(p, PF_READ);
    k = f ? pf_read(f, t, 1023) : -1;
    if (f) pf_close(f);
    user[0] = pass[0] = 0;
    login_for(want, sizeof(want));
    for (l = k > 0 ? t : NULL; l && *l; l = n) {
        if ((n = ab_strchr(l, '\n')) != NULL) *n++ = 0;
        if (!ab_strnicmp(l, "For=", 4)) mine = !strcmp(l + 4, want);
        else if (!ab_strnicmp(l, "User=", 5)) ab_strlcpy(user, l + 5, sizeof(user));
        else if (!ab_strnicmp(l, "Password=", 9)) ab_strlcpy(pass, l + 9, sizeof(pass));       /* written by hand */
        else if (!ab_strnicmp(l, "Scrambled=", 10)) from64(l + 10, pass, sizeof(pass));
    }
    mem_free(t);
    if (!mine || !user[0]) return;
    strcpy(W.user, user); strcpy(W.pass, pass);
    W.save = FALSE;
}

static BOOL login_save(void)
{
    char p[AB_PATHLEN], t[640], s[WEB_LOGIN * 4 / 3 + 8];
    PFile *f;
    BOOL ok;
    login_path(p, sizeof(p));
    pl_mkparent(p);
    to64(W.pass, s);                                         /* only so that nobody reads it in passing */
    snprintf(t, sizeof(t), "For=");
    login_for(t + 4, sizeof(t) - 4);
    snprintf(t + strlen(t), sizeof(t) - strlen(t), "\nUser=%s\nScrambled=%s\n", W.user, s);
    f = pf_open(p, PF_WRITE);
    ok = f && pf_write(f, t, (LONG)strlen(t)) == (LONG)strlen(t);
    if (f) pf_close(f);
    W.save = FALSE;
    return ok;
}

static void login_delete(void)
{
    char p[AB_PATHLEN];
    login_path(p, sizeof(p));
    if (plat_exists(p)) plat_delete(p);
}

static BOOL login_good(const char *user, const char *pass)
{
    const char *s;
    if (!user[0] || strlen(user) >= WEB_LOGIN || strlen(pass) >= WEB_LOGIN) return FALSE;
    for (s = user; *s; s++) if (*s == ':' || (UBYTE)*s < ' ') return FALSE;
    for (s = pass; *s; s++) if ((UBYTE)*s < ' ') return FALSE;
    return TRUE;
}

/* "Authorization: Basic ..." for the request. */
static void login_line(char *t, ULONG size)
{
    char in[2 * WEB_LOGIN + 2];
    ULONG l = strlen(t);
    snprintf(in, sizeof(in), "%s:%s", W.user, W.pass);
    if (l + 30 + (strlen(in) + 2) / 3 * 4 > size) return;
    strcpy(t + l, "Authorization: Basic ");
    to64(in, t + l + 21);
    ab_strlcat(t, "\r\n", size);
}

/* The server wants one, or another one. */
static BOOL login_ask(void)
{
    char user[WEB_LOGIN], pass[WEB_LOGIN];
    BOOL keep = TRUE;
    strcpy(user, W.user); strcpy(pass, W.pass);
    if (!web_ask || !web_ask(W.host, user, pass, W.user[0] != 0, &keep) || !login_good(user, pass)) return FALSE;
    strcpy(W.user, user); strcpy(W.pass, pass);
    W.save = keep;
    if (!keep) login_delete();                               /* the old one was refused */
    return TRUE;
}

/* ---- one request ----------------------------------------------------------- */
static LONG fill(Report *rep)
{
    LONG n = net_recv(W.buf, BUFSIZE, rep);
    W.pos = 0;
    W.len = n > 0 ? n : 0;
    return n;
}

static LONG line(char *t, LONG size, Report *rep)
{
    LONG n = 0, r;
    for (;;) {
        char c;
        if (W.pos >= W.len && (r = fill(rep)) < 0) return r;
        c = (char)W.buf[W.pos++];
        if (c == '\n') break;
        if (n + 1 < size) t[n++] = c;
    }
    while (n && t[n - 1] == '\r') n--;
    t[n] = 0;
    return NET_OK;
}

static const char *field(const char *l, const char *name)
{
    ULONG n = strlen(name);
    if (ab_strnicmp(l, name, n) || l[n] != ':') return NULL;
    for (l += n + 1; *l == ' '; l++) ;
    return l;
}

/* Asks for the file from W.at on.  Returns an HTTP code (200 = W.left is set) or NET_. */
static LONG ask(ULONG to, Report *rep)
{
    char t[1000], range[48];
    LONG r, code;
    BOOL again, length = FALSE;
    ULONG from = 0;
    if (!W.buf && !(W.buf = (UBYTE *)mem_alloc(BUFSIZE))) return NET_CLOSED;
    if (W.open && W.left) {                                 /* what is left of the answer before */
        if (W.left > GAP) { net_close(); W.open = FALSE; }
        while (W.open && W.left) {
            if (W.pos >= W.len && (r = fill(rep)) < 0) { net_close(); W.open = FALSE; if (r == NET_STOPPED) return r; break; }
            r = W.len - W.pos;
            if ((ULONG)r > W.left) r = (LONG)W.left;
            W.pos += r; W.left -= (ULONG)r;
        }
    }
    W.left = 0;
    if (W.open && !W.keep) { net_close(); W.open = FALSE; }
    range[0] = 0;
    if (to != ALL) snprintf(range, sizeof(range), "Range: bytes=%lu-%lu\r\n", (unsigned long)W.at, (unsigned long)(to - 1));
    else if (W.at) snprintf(range, sizeof(range), "Range: bytes=%lu-\r\n", (unsigned long)W.at);
    for (again = W.open; ; again = FALSE) {                 /* the server may have closed it meanwhile */
        if (!W.open) {
            if ((r = net_open(W.host, W.port, rep)) != NET_OK) return r;
            W.open = TRUE;
        }
        W.pos = W.len = 0;
        snprintf(t, sizeof(t), "GET %s%s HTTP/1.0\r\nHost: %s", W.base, W.name, W.host);
        if (W.port != 80) snprintf(t + strlen(t), 8, ":%lu", (unsigned long)W.port);
        ab_strlcat(t, "\r\nUser-Agent: SetupSync\r\nConnection: keep-alive\r\n", sizeof(t));
        if (W.name[0] == 'P') ab_strlcat(t, "Cache-Control: no-cache\r\nPragma: no-cache\r\n", sizeof(t));
        if (W.user[0]) login_line(t, sizeof(t));
        ab_strlcat(t, range, sizeof(t));
        ab_strlcat(t, "\r\n", sizeof(t));
        r = net_send(t, (LONG)strlen(t), rep);
        if (r == NET_OK) r = line(t, sizeof(t), rep);
        if (r == NET_OK) break;
        net_close(); W.open = FALSE;
        if (r == NET_STOPPED || !again) return r;
    }
    if (ab_strnicmp(t, "HTTP/1.", 7) || !t[7] || t[8] != ' ') { net_close(); W.open = FALSE; return 1; }
    code = (LONG)strtoul(t + 9, NULL, 10);
    W.keep = FALSE;
    for (;;) {
        const char *v;
        if ((r = line(t, sizeof(t), rep)) != NET_OK) { net_close(); W.open = FALSE; return r; }
        if (!t[0]) break;
        if ((v = field(t, "Content-Length")) != NULL) { W.left = strtoul(v, NULL, 10); length = TRUE; }
        else if ((v = field(t, "Connection")) != NULL) W.keep = !ab_strnicmp(v, "keep-alive", 10);
        else if ((v = field(t, "Content-Encoding")) != NULL || (v = field(t, "Transfer-Encoding")) != NULL) { if (ab_strnicmp(v, "identity", 8)) length = FALSE, W.keep = FALSE, code = 1; }
        else if ((v = field(t, "Content-Range")) != NULL && !ab_strnicmp(v, "bytes ", 6)) {
            from = strtoul(v + 6, NULL, 10);
            if ((v = ab_strchr(v, '/')) != NULL && v[1] != '*') W.total = strtoul(v + 1, NULL, 10);
        }
    }
    if (code == 206 && length && from == W.at && W.left) return 200;
    if (code == 200 && length) {                             /* all of it: a server without ranges */
        ULONG skip = W.at;
        W.total = W.left;
        if (skip > W.left) code = 1;
        while (code == 200 && skip) {
            if (W.pos >= W.len && (r = fill(rep)) < 0) { net_close(); W.open = FALSE; W.left = 0; return r; }
            r = W.len - W.pos;
            if ((ULONG)r > skip) r = (LONG)skip;
            W.pos += r; skip -= (ULONG)r; W.left -= (ULONG)r;
        }
        if (code == 200) return code;
    }
    if (code == 200 || code == 206) code = 1;
    net_close(); W.open = FALSE;
    W.left = 0;
    return code;
}

static void trouble(LONG r, Report *rep)
{
    char what[300];
    snprintf(what, sizeof(what), "http://%s%s%s", W.host, W.base, W.name);
    if (r == NET_NOSTACK)      rep_msg(rep, RL_ERROR, GS(MSG_THERE_IS_NO_TCP_IP_STACK));
    else if (r == NET_NOHOST)  rep_msg(rep, RL_ERROR, GS(MSG_THE_SERVER_IS_NOT_KNOWN), W.host);
    else if (r == NET_REFUSED) rep_msg(rep, RL_ERROR, GS(MSG_CANNOT_CONNECT_TO), W.host);
    else if (r == NET_CLOSED)  rep_msg(rep, RL_ERROR, GS(MSG_THE_CONNECTION_BROKE), W.host);
    else if (r == 401)         rep_msg(rep, RL_ERROR, GS(MSG_THE_SERVER_WANTS_A_LOGIN), what);
    else if (r == 404)         rep_msg(rep, RL_ERROR, GS(MSG_IS_NOT_THERE), what);
    else if (r >= 300 && r < 400) rep_msg(rep, RL_ERROR, GS(MSG_THE_SERVER_SENDS_US_ELSEWHERE), what);
    else if (r >= 100)         rep_msg(rep, RL_ERROR, GS(MSG_THE_SERVER_SAYS), (long)r, what);
    else                       rep_msg(rep, RL_ERROR, GS(MSG_THE_SERVER_ANSWERS_NONSENSE), what);
}

/* ---- reading a file as if the line never broke ------------------------------ */
/* 1 to max bytes; 0 = the end of the file (only with W.want ALL); below 0: failed, it was said. */
static LONG some(UBYTE *p, LONG max, Report *rep)
{
    LONG r;
    for (;;) {
        if (!W.left) {
            if (W.total && W.at >= W.total) return 0;
            r = ask(W.want, rep);
            if (r == 401 && login_ask()) continue;
            if (r != 200) goto failed;
            W.worked = TRUE;
            if (W.save) login_save();                        /* the server took it */
            if (!W.left) return 0;
        }
        if (W.pos >= W.len) {
            if (max >= BUFSIZE / 4) {                        /* straight to where it is needed */
                r = net_recv(p, (ULONG)max > W.left ? (LONG)W.left : max, rep);
                if (r > 0) { W.at += (ULONG)r; W.left -= (ULONG)r; W.fails = 0; return r; }
            } else r = fill(rep);
            if (r < 0) { net_close(); W.open = FALSE; W.left = 0; goto failed; }
        }
        r = W.len - W.pos;
        if (r > max) r = max;
        if ((ULONG)r > W.left) r = (LONG)W.left;
        memcpy(p, W.buf + W.pos, (ULONG)r);
        W.pos += r; W.at += (ULONG)r; W.left -= (ULONG)r; W.fails = 0;
        return r;
failed:
        if (r == NET_STOPPED) return -1;
        if (!W.worked || (r > 0 && r < 500) || r == NET_NOSTACK || ++W.fails >= TRIES) { trouble(r, rep); return -1; }
        for (r = 0; r < (W.fails < 5 ? (1L << W.fails) - 2 : 15) * 5; r++) {     /* at once, then 2, 6, 14, 15 ... seconds */
            if (rep_aborted(rep)) return -1;
            plat_delay(10);
        }
    }
}

static BOOL start(const char *master, Report *rep)
{
    char h[128], b[256];
    UWORD p;
    if (!address(master, h, sizeof(h), &p, b, sizeof(b))) { rep_msg(rep, RL_ERROR, GS(MSG_THIS_IS_NO_ADDRESS), master); return FALSE; }
    if (strcmp(h, W.host) || strcmp(b, W.base) || p != W.port) {
        web_close();
        W.fresh = W.worked = FALSE;
        ab_strlcpy(W.host, h, sizeof(W.host));
        ab_strlcpy(W.base, b, sizeof(W.base));
        W.port = p;
        W.user[0] = W.pass[0] = 0;                           /* never to another server */
        W.save = W.looked = FALSE;
    }
    if (!W.looked) login_load();
    return TRUE;
}

BOOL web_login(const char *master, const char *user, const char *pass)
{
    if (!web_is(master) || !login_good(user, pass) || !web_good(master) || !start(master, NULL)) return FALSE;
    strcpy(W.user, user); strcpy(W.pass, pass);
    return login_save();
}

BOOL web_login_get(const char *master, char *user, char *pass)
{
    user[0] = pass[0] = 0;
    if (!web_good(master) || !start(master, NULL)) return FALSE;
    strcpy(user, W.user); strcpy(pass, W.pass);
    return user[0] != 0;
}

void web_logout(const char *master)
{
    if (!web_good(master) || !start(master, NULL)) return;
    W.user[0] = W.pass[0] = 0;
    W.save = FALSE;
    login_delete();
}

/* A whole small file. */
static BOOL fetch(const char *name, const char *to, Report *rep)
{
    UBYTE *b = (UBYTE *)mem_alloc(BUFSIZE);
    PFile *f = b ? pf_open(to, PF_WRITE) : NULL;
    LONG n = -1;
    if (!f) rep_msg(rep, RL_ERROR, GS(MSG_CANNOT_WRITE_TO), to);
    else {
        if (W.left) { net_close(); W.open = FALSE; W.left = 0; }
        ab_strlcpy(W.name, name, sizeof(W.name));
        W.at = W.total = 0; W.want = ALL; W.fails = 0;
        while ((n = some(b, BUFSIZE, rep)) > 0) {
            if (pf_write(f, b, n) != n) { rep_msg(rep, RL_ERROR, GS(MSG_CANNOT_WRITE_TO), to); n = -1; break; }
            if (rep_aborted(rep)) { n = -1; break; }
        }
        pf_close(f);
    }
    if (b) mem_free(b);
    if (n < 0) plat_delete(to);
    return n == 0;
}

/* ---- the small files --------------------------------------------------------- */
static BOOL replace(const char *from, const char *to)
{
    return (!plat_exists(to) || plat_delete(to)) && plat_rename(from, to);
}

static BOOL ground(const char *id)
{
    char p[AB_PATHLEN], t[ID_LEN + 8];
    PFile *f;
    BOOL ok;
    ab_join(p, sizeof(p), W.root, "Revs/Ground");
    pl_mkparent(p);
    snprintf(t, sizeof(t), "Id=%s\n", id);
    f = pf_open(p, PF_WRITE);
    ok = f && pf_write(f, t, (LONG)strlen(t)) == (LONG)strlen(t);
    if (f) pf_close(f);
    return ok;
}

BOOL web_refresh(const char *master, BOOL keep, Report *rep)
{
    char dir[AB_PATHLEN], a[AB_PATHLEN], b[AB_PATHLEN];
    static PkInfo now, was;
    BOOL ok = FALSE;
    if (!web_is(master)) return TRUE;
    if (!start(master, rep)) return FALSE;
    if (W.fresh) { W.fresh = keep; return TRUE; }
    ab_join(dir, sizeof(dir), W.root, "New");
    ab_join(a, sizeof(a), dir, "Package");
    pl_mkparent(a);
    if (fetch("Package", a, rep)) {
        if (ms_package_info(dir, &now, NULL) <= 0 || !now.id[0]) rep_msg(rep, RL_ERROR, GS(MSG_THE_DISK_PACKAGE_IS_DAMAGED), master);
        else {
            LONG had = ms_package_info(W.root, &was, NULL);
            ab_join(b, sizeof(b), W.root, "Revs");
            if (plat_exists(b) && (had <= 0 || strcmp(now.id, was.id))) ss_rmtree(b);      /* of another one */
            ok = TRUE;
            ab_join(b, sizeof(b), W.root, "Master");
            if (had != now.last || strcmp(now.id, was.id) || !plat_exists(b)) {
                char m[AB_PATHLEN];
                ab_join(m, sizeof(m), dir, "Master");
                ok = fetch("Master", m, rep) && replace(m, b);
            }
            ab_join(b, sizeof(b), W.root, "Package");
            ok = ok && ground(now.id) && replace(a, b);
            if (!ok && !rep->stopped) rep_msg(rep, RL_ERROR, GS(MSG_CANNOT_WRITE_TO), W.root);
        }
    }
    ss_rmtree(dir);
    W.fresh = ok && keep;
    return ok;
}

/* Only the newest one asked for is kept. */
static BOOL cat_fn(void *ud, const PInfo *pi)
{
    if (pi->type != REC_FILE || !ab_stricmp(pi->name, "Ground")) return TRUE;
    ab_strlcpy((char *)ud, pi->name, AB_NAMELEN);
    return FALSE;
}

BOOL web_catalog(const char *master, ULONG rev, Report *rep)
{
    char to[AB_PATHLEN], tmp[AB_PATHLEN], dir[AB_PATHLEN], name[AB_NAMELEN];
    SCat *c;
    SRec *r;
    SHdr h;
    LONG rc = -1;
    if (!web_is(master)) return TRUE;
    ms_catpath(master, rev, to, sizeof(to));
    if (plat_exists(to)) return TRUE;
    if (!start(master, rep)) return FALSE;
    ab_join(dir, sizeof(dir), W.root, "Revs");
    while (name[0] = 0, plat_exists(dir) && !plat_scandir(dir, cat_fn, name) && name[0]) {
        ab_join(tmp, sizeof(tmp), dir, name);
        if (!plat_delete(tmp)) break;
    }
    ab_join(tmp, sizeof(tmp), W.root, "new.cat");
    pl_mkparent(to);
    snprintf(name, sizeof(name), "Revs/r%06lu.cat", (unsigned long)rev);
    if (!fetch(name, tmp, rep)) return FALSE;
    c = (SCat *)mem_alloc(sizeof(SCat));
    r = (SRec *)mem_alloc(sizeof(SRec));
    if (c && r && sc_open(c, tmp, &h)) {                     /* it has a checksum */
        if (h.rev == rev) while ((rc = sc_next(c, r)) == 1) ;
        sc_close(c);
    }
    if (c) mem_free(c);
    if (r) mem_free(r);
    if (!rc && replace(tmp, to)) return TRUE;
    plat_delete(tmp);
    rep_msg(rep, RL_ERROR, GS(MSG_THE_FILE_LIST_IS_DAMAGED), name);
    return FALSE;
}

void web_seed(const char *from)
{
    static PkInfo p;
    char a[AB_PATHLEN], b[AB_PATHLEN];
    LONG i;
    if (ms_package_info(from, &p, NULL) <= 0) return;
    for (i = 0; i < 2; i++) {
        ab_join(a, sizeof(a), from, i ? "Package" : "Master");
        ab_join(b, sizeof(b), W.root, i ? "Package" : "Master");
        pl_mkparent(b);
        if (plat_exists(a)) ss_copyfile(a, b);
    }
    ground(p.id);
}

/* ---- the data ---------------------------------------------------------------- */
/* The most an entry can take in its volume (docs/FORMAT.md): packed is never longer. */
static ULONG entry_size(const SRec *r)
{
    return 34 + strlen(r->path) + (r->size / AB_CHUNK + 1) * 8 + r->size + 8 + 12;
}

/* This file comes next.  Files that lie together are asked for together. */
void web_plan(const SRec *r)
{
    Run *l = W.nrun ? &W.run[W.nrun - 1] : NULL;
    ULONG end = r->off + entry_size(r);
    if (r->type != REC_FILE || !r->size) return;
    if (l && l->rev == r->rev && l->vol == r->vol && r->off >= l->off && r->off <= l->end + GAP) {
        if (end > l->end) l->end = end;
        return;
    }
    if (W.nrun == W.maxrun) {
        Run *n = (Run *)mem_alloc((ULONG)(W.maxrun + 64) * sizeof(Run));
        if (!n) return;                                      /* then it is asked for alone */
        if (W.run) { memcpy(n, W.run, (ULONG)W.nrun * sizeof(Run)); mem_free(W.run); }
        W.run = n; W.maxrun += 64;
    }
    l = &W.run[W.nrun++];
    l->rev = r->rev; l->vol = r->vol; l->off = r->off; l->end = end;
}

static BOOL get(void *to, ULONG n, Report *rep)
{
    UBYTE *p = (UBYTE *)to;
    while (n) {
        LONG k;
        if (!W.left && W.at >= W.want) W.want = W.at + n;    /* longer than thought */
        k = some(p, (LONG)n, rep);
        if (k <= 0) return FALSE;
        p += k; n -= (ULONG)k;
    }
    return TRUE;
}

static ULONG g16(const UBYTE *p) { return ((ULONG)p[0] << 8) | p[1]; }
static ULONG g32(const UBYTE *p) { return (g16(p) << 16) | g16(p + 2); }

/* As vr_extract, but from the connection. */
LONG web_extract(const char *master, VolReader *v, const SRec *r, PFile *dest, Report *rep)
{
    char name[40], path[AB_PATHLEN];
    UBYTE h[34];
    ULONG crc = 0, total = 0, l, k;
    LONG i;
#define NEED(p, n) if (!get(p, n, rep)) return rep_aborted(rep) || rep->stopped ? VR_STOPPED : WEB_FAILED
    if (!start(master, rep)) return WEB_FAILED;
    snprintf(name, sizeof(name), "Revs/r%06lu-F.%03lu", (unsigned long)r->rev, (unsigned long)r->vol);
    if (!strcmp(name, W.name) && r->off >= W.at && W.left && r->off - W.at <= GAP && r->off - W.at < W.left) {
        if (W.want < r->off + entry_size(r)) W.want = r->off + entry_size(r);
        while (W.at < r->off) { l = r->off - W.at; if (l > AB_CHUNK) l = AB_CHUNK; NEED(v->out, l); }
    } else {
        if (strcmp(name, W.name)) W.total = 0;
        ab_strlcpy(W.name, name, sizeof(W.name));
        if (W.left > GAP) { net_close(); W.open = FALSE; W.left = 0; }
        if (W.left) { UBYTE *skip = v->out; ULONG n = W.left; W.want = ALL; while (n) { LONG g = some(skip, (LONG)n, rep); if (g <= 0) break; n -= (ULONG)g; } }
        W.at = r->off;
        W.want = r->off + entry_size(r);
        for (i = 0; i < W.nrun; i++)
            if (W.run[i].rev == r->rev && W.run[i].vol == r->vol && r->off >= W.run[i].off && r->off < W.run[i].end) { if (W.run[i].end > W.want) W.want = W.run[i].end; break; }
    }
    W.fails = 0;
    NEED(h, 34);
    l = g16(h + 32);
    if (memcmp(h, "ABKE", 4) || h[4] != REC_FILE || l != strlen(r->path)) return VR_BADENTRY;
    NEED(path, l);
    if (memcmp(path, r->path, l)) return VR_BADENTRY;
    for (;;) {
        const UBYTE *data = v->in;
        ULONG raw;
        if (rep_aborted(rep)) return VR_STOPPED;
        NEED(h, 8);
        k = g32(h); raw = g32(h + 4); l = k & 0x7FFFFFFFUL;
        if (!k && !raw) break;
        if (l > AB_CHUNK + AB_CHUNK / 2 || raw > AB_CHUNK || !raw) return VR_DATA;
        NEED(v->in, l);
        if (k & 0x80000000UL) {
            ULONG olen = 0;
            LONG rc;
            if (!xpk_available()) return VR_NOXPK;
            rc = xpk_unpack(v->in, l, v->out, AB_CHUNK + AB_CHUNK / 2 + 1024, &olen);
            if (rc == -15 || rc == -18) return VR_NOXPK;
            if (rc || olen != raw) return VR_DATA;
            data = v->out;
        } else if (l != raw) return VR_DATA;
        crc = ab_crc32(crc, data, raw);
        total += raw;
        if (dest && pf_write(dest, data, (LONG)raw) != (LONG)raw) return VR_WRITE;
    }
    NEED(h, 12);
    return g32(h) != total || g32(h + 4) != crc || r->crc != crc || r->size != total ? VR_CRC : VR_OK;
}
