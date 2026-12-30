/* plat_ss.c - the console question on the Amiga. */
#include <exec/types.h>
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <dos/var.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include "ss.h"

BOOL plat_ask(const char *prompt, char *buf, LONG size)
{
    BPTR in = Input();
    if (!in || !IsInteractive(in)) return FALSE;
    plat_puts(prompt);
    Flush(Output());
    if (!FGets(in, (STRPTR)buf, (ULONG)size)) return FALSE;
    ab_trim(buf);
    return TRUE;
}

void plat_envvar(const char *sys, const char *name, const char *text)
{
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR win = me->pr_WindowPtr;
    BPTR a, b;
    me->pr_WindowPtr = (APTR)-1;                        /* ENV: may not be there: no requester */
    a = Lock((STRPTR)sys, ACCESS_READ);
    b = Lock((STRPTR)"SYS:", ACCESS_READ);
    if (a && b && SameLock(a, b) == LOCK_SAME) {
        if (text) SetVar((STRPTR)name, (STRPTR)text, -1, GVF_GLOBAL_ONLY);
        else DeleteVar((STRPTR)name, GVF_GLOBAL_ONLY);
    }
    if (a) UnLock(a);
    if (b) UnLock(b);
    me->pr_WindowPtr = win;
}
