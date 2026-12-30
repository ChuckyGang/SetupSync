/* plat_ss_host.c - the console question on Linux (SS_ASK: also from a pipe). */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "ss.h"
BOOL plat_ask(const char *prompt, char *buf, LONG size)
{
    if (!isatty(0) && !getenv("SS_ASK")) return FALSE;
    plat_puts(prompt);
    if (!fgets(buf, (int)size, stdin)) return FALSE;
    ab_trim(buf);
    return TRUE;
}
void plat_envvar(const char *sys, const char *name, const char *text) { (void)sys; (void)name; (void)text; }
