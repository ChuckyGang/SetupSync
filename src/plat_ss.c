/* plat_ss.c - the console question on the Amiga. */
#include <exec/types.h>
#include <dos/dos.h>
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
