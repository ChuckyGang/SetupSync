/* net_amiga.c - net.h with bsdsocket.library (AmiTCP, Miami, Roadshow, emulators). */
#include <exec/types.h>
#include <proto/exec.h>
#include <inline/macros.h>
#include "net.h"

/* The SDK's network headers want a C library, so only what is used here. */
struct sockaddr_in { UBYTE len, family; UWORD port; ULONG addr; UBYTE zero[8]; };
struct hostent { char *name; char **aliases; LONG addrtype, length; char **list; };
struct bsdtime { ULONG sec, usec; };
typedef struct { ULONG bits[2]; } FdSet;               /* 64 sockets */
#define E_INTR       4
#define E_WOULDBLOCK 35
#define E_INPROGRESS 36
#define F_NONBLOCK   0x8004667eUL                       /* FIONBIO */

static struct Library *SocketBase;
static LONG sock = -1;

#define b_socket(d, t, p)     LP3(30, LONG, b_socket, LONG, (d), d0, LONG, (t), d1, LONG, (p), d2, , SocketBase)
#define b_connect(s, a, l)    LP3(54, LONG, b_connect, LONG, (s), d0, struct sockaddr_in *, (a), a0, LONG, (l), d1, , SocketBase)
#define b_send(s, b, l, f)    LP4(66, LONG, b_send, LONG, (s), d0, const UBYTE *, (b), a0, LONG, (l), d1, LONG, (f), d2, , SocketBase)
#define b_recv(s, b, l, f)    LP4(78, LONG, b_recv, LONG, (s), d0, UBYTE *, (b), a0, LONG, (l), d1, LONG, (f), d2, , SocketBase)
#define b_getopt(s, l, n, v, z) LP5(96, LONG, b_getopt, LONG, (s), d0, LONG, (l), d1, LONG, (n), d2, void *, (v), a0, LONG *, (z), a1, , SocketBase)
#define b_ioctl(s, r, a)      LP3(114, LONG, b_ioctl, LONG, (s), d0, ULONG, (r), d1, char *, (a), a0, , SocketBase)
#define b_close(s)            LP1(120, LONG, b_close, LONG, (s), d0, , SocketBase)
#define b_select(n, r, w, e, t, m) LP6(126, LONG, b_select, LONG, (n), d0, FdSet *, (r), a0, FdSet *, (w), a1, FdSet *, (e), a2, struct bsdtime *, (t), a3, ULONG *, (m), d1, , SocketBase)
#define b_errno()             LP0(162, LONG, b_errno, , SocketBase)
#define b_inetaddr(c)         LP1(180, ULONG, b_inetaddr, const char *, (c), a0, , SocketBase)
#define b_gethost(n)          LP1(210, struct hostent *, b_gethost, const char *, (n), a0, , SocketBase)
#define b_taglist(t)          LP1(294, LONG, b_taglist, ULONG *, (t), a0, , SocketBase)

/* Ready to read or write?  Looks at Stop four times a second. */
static LONG ready(BOOL wr, Report *rep)
{
    LONG i, r;
    for (i = 0; i < NET_TIMEOUT * 4; i++) {
        FdSet f;
        struct bsdtime t;
        ULONG sigs = 0;
        f.bits[0] = f.bits[1] = 0;
        f.bits[sock >> 5] = 1UL << (sock & 31);
        t.sec = 0; t.usec = 250000;
        r = b_select(sock + 1, wr ? NULL : &f, wr ? &f : NULL, NULL, &t, &sigs);
        if (r > 0) return NET_OK;
        if (r < 0 && b_errno() != E_INTR) return NET_CLOSED;
        if (rep_aborted(rep)) return NET_STOPPED;
    }
    return NET_CLOSED;
}

LONG net_open(const char *host, UWORD port, Report *rep)
{
    struct sockaddr_in a;
    LONG one = 1, err = 0, len = sizeof(err), r;
    net_close();
    if (!SocketBase) {
        ULONG tags[3];
        SocketBase = OpenLibrary((STRPTR)"bsdsocket.library", 3);
        if (!SocketBase) return NET_NOSTACK;
        tags[0] = 0x80000003UL; tags[1] = 0; tags[2] = 0;       /* SBTC_BREAKMASK: Ctrl-C is ours */
        b_taglist(tags);
    }
    memset(&a, 0, sizeof(a));
    a.len = sizeof(a); a.family = 2; a.port = port;
    a.addr = b_inetaddr(host);
    if (a.addr == 0xFFFFFFFFUL) {
        struct hostent *h = b_gethost(host);
        if (!h || !h->list || !h->list[0]) return NET_NOHOST;
        memcpy(&a.addr, h->list[0], 4);
    }
    sock = b_socket(2, 1, 0);
    if (sock < 0 || sock > 63) { net_close(); return NET_REFUSED; }
    b_ioctl(sock, F_NONBLOCK, (char *)&one);
    if (b_connect(sock, &a, sizeof(a)) < 0) {
        r = b_errno() == E_INPROGRESS ? ready(TRUE, rep) : NET_REFUSED;
        if (r == NET_OK && (b_getopt(sock, 0xFFFF, 0x1007, &err, &len) < 0 || err)) r = NET_REFUSED;
        if (r != NET_OK) { net_close(); return r == NET_STOPPED ? r : NET_REFUSED; }
    }
    return NET_OK;
}

LONG net_send(const void *buf, LONG len, Report *rep)
{
    const UBYTE *p = (const UBYTE *)buf;
    if (sock < 0) return NET_CLOSED;
    while (len) {
        LONG n = b_send(sock, p, len, 0), r;
        if (n < 0) {
            r = b_errno();
            if (r != E_WOULDBLOCK && r != E_INTR) return NET_CLOSED;
            if ((r = ready(TRUE, rep)) != NET_OK) return r;
            continue;
        }
        p += n; len -= n;
    }
    return NET_OK;
}

LONG net_recv(void *buf, LONG max, Report *rep)
{
    if (sock < 0) return NET_CLOSED;
    for (;;) {
        LONG n = b_recv(sock, (UBYTE *)buf, max, 0), r;
        if (n > 0) return n;
        if (!n) return NET_CLOSED;
        r = b_errno();
        if (r != E_WOULDBLOCK && r != E_INTR) return NET_CLOSED;
        if ((r = ready(FALSE, rep)) != NET_OK) return r;
    }
}

void net_close(void)
{
    if (sock >= 0) b_close(sock);
    sock = -1;
}

void net_end(void)
{
    if (!SocketBase) return;
    net_close();
    CloseLibrary(SocketBase);
    SocketBase = NULL;
}
