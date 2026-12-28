/*
 * net.h - one TCP connection.  src/net_amiga.c has it with bsdsocket.library,
 * host/net_host.c with POSIX.  Waiting never blocks Stop and Ctrl-C, only the
 * lookup of a name does.
 */
#ifndef NET_H
#define NET_H
#include "ab.h"

#define NET_OK       0
#define NET_CLOSED  -1       /* broken, closed or silent for NET_TIMEOUT */
#define NET_STOPPED -2       /* rep_aborted() */
#define NET_NOSTACK -3
#define NET_NOHOST  -4
#define NET_REFUSED -5
#define NET_TIMEOUT 30       /* seconds */

LONG net_open(const char *host, UWORD port, Report *rep);
LONG net_send(const void *buf, LONG len, Report *rep);       /* all of it */
LONG net_recv(void *buf, LONG max, Report *rep);             /* > 0 = bytes, never 0 */
void net_close(void);
void net_end(void);                                          /* the program ends */
#endif
