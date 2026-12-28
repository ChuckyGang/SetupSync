/* net_host.c - net.h on Linux. */
#include <errno.h>
#include <netdb.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include "net.h"

static int sock = -1;

static LONG ready(int what, Report *rep)
{
    LONG i, max = getenv("SS_NET_TIMEOUT") ? atoi(getenv("SS_NET_TIMEOUT")) : NET_TIMEOUT;
    for (i = 0; i < max * 4; i++) {
        struct pollfd p = { sock, (short)what, 0 };
        if (poll(&p, 1, 250) > 0) return NET_OK;
        if (rep_aborted(rep)) return NET_STOPPED;
    }
    return NET_CLOSED;
}

LONG net_open(const char *host, UWORD port, Report *rep)
{
    struct addrinfo h, *a = NULL;
    char n[8];
    (void)rep;
    net_close();
    memset(&h, 0, sizeof(h));
    h.ai_family = AF_INET; h.ai_socktype = SOCK_STREAM;
    snprintf(n, sizeof(n), "%u", (unsigned)port);
    if (getaddrinfo(host, n, &h, &a) || !a) return NET_NOHOST;
    sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0 || connect(sock, a->ai_addr, a->ai_addrlen)) net_close();
    freeaddrinfo(a);
    return sock < 0 ? NET_REFUSED : NET_OK;
}

LONG net_send(const void *buf, LONG len, Report *rep)
{
    const char *p = buf;
    (void)rep;
    while (len) {
        ssize_t n = sock < 0 ? -1 : send(sock, p, (size_t)len, MSG_NOSIGNAL);
        if (n <= 0) return NET_CLOSED;
        p += n; len -= (LONG)n;
    }
    return NET_OK;
}

LONG net_recv(void *buf, LONG max, Report *rep)
{
    LONG r;
    ssize_t n;
    if (sock < 0) return NET_CLOSED;
    if ((r = ready(POLLIN, rep)) != NET_OK) return r;
    n = recv(sock, buf, (size_t)max, 0);
    return n > 0 ? (LONG)n : NET_CLOSED;
}

void net_close(void) { if (sock >= 0) close(sock); sock = -1; }
void net_end(void) { net_close(); }
