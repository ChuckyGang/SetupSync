/* Linked around the calls that change the disk (ld --wrap), for the tests.
 *   SS_CRASH=n  the program dies instead of making change number n
 *   SS_FAIL=n   change number n fails, the program goes on
 *   SS_BUSY=x   renaming anything with x in its path fails ("in use")
 *   SS_COUNT=f  the number of changes made is written to the file f */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include "ss.h"
static long n;
static void count(void) { FILE *f = fopen(getenv("SS_COUNT"), "w"); if (f) { fprintf(f, "%ld", n); fclose(f); } }
static int stop(void)
{
    const char *c = getenv("SS_CRASH"), *f = getenv("SS_FAIL");
    if (!n && getenv("SS_COUNT")) atexit(count);
    n++;
    if (c && n == atol(c)) _exit(99);
    return f && n == atol(f);
}
#define W(ret, name, args, call, bad) ret __real_##name args; ret __wrap_##name args { if (stop()) return bad; return __real_##name call; }
W(LONG, pf_write, (PFile *f, const void *b, LONG l), (f, b, l), -1)
W(BOOL, plat_mkdir, (const char *p), (p), FALSE)
W(BOOL, plat_delete, (const char *p), (p), FALSE)
W(BOOL, plat_setmeta, (const char *p, ULONG a, const char *c, const ABDate *d, UWORD u, UWORD g), (p, a, c, d, u, g), FALSE)
W(BOOL, plat_makelink, (const char *p, const char *t, BOOL s), (p, t, s), FALSE)
PFile *__real_pf_open(const char *p, int m);
PFile *__wrap_pf_open(const char *p, int m) { if (m != PF_READ && stop()) return NULL; return __real_pf_open(p, m); }
BOOL __real_plat_rename(const char *a, const char *b);
BOOL __wrap_plat_rename(const char *a, const char *b)
{
    const char *x = getenv("SS_BUSY");
    if (stop() || (x && strstr(a, x) && !strstr(a, "SetupSync-Data"))) return FALSE;
    return __real_plat_rename(a, b);
}
