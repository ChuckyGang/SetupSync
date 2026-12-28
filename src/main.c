/*
 * main.c - SetupSync on the Amiga: with a command the Shell interface
 * (cli.c), without one or from Workbench the window (gui.c).
 */
#include <exec/types.h>
#include <exec/execbase.h>
#include <exec/memory.h>
#include <exec/tasks.h>
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <intuition/intuition.h>
#include <graphics/gfxbase.h>
#include <workbench/startup.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/gadtools.h>

#include "ss.h"
#include "cli.h"
#include "locale_support.h"
#include "gui.h"
#include "version.h"
#include "net.h"

const char setupsync_ver[] = SETUPSYNC_VERSTRING;

struct ExecBase   *SysBase;
struct DosLibrary *DOSBase = NULL;
struct IntuitionBase *IntuitionBase = NULL;
struct GfxBase    *GfxBase = NULL;
struct Library    *GadToolsBase = NULL;
/* Set by _start on a Workbench launch (support/gcc8_c_support.c). */
struct WBStartup  *SetupSync_WBStartup = NULL;

/* SetupSync runs on its own stack: the icon gives 4-8 KB, and the scan of
 * a deep tree needs more. */
#define OWN_STACK_SIZE (64UL * 1024UL)

static int setupsync_main(void);

/* support/gcc8_a_support.s: swap to the given stack, call fn, swap back. */
extern LONG RunOnStack(struct StackSwapStruct *sss, LONG (*fn)(void));
static LONG run_main(void) { return setupsync_main(); }

int main(void)
{
    struct StackSwapStruct sss;
    UBYTE *stk;
    int rc;

    SysBase = *((struct ExecBase **)4UL);
    stk = (UBYTE *)AllocMem(OWN_STACK_SIZE, MEMF_PUBLIC);
    if (!stk) return setupsync_main();
    sss.stk_Lower   = stk;
    sss.stk_Upper   = (ULONG)(stk + OWN_STACK_SIZE);
    sss.stk_Pointer = (APTR)sss.stk_Upper;
    rc = (int)RunOnStack(&sss, run_main);
    FreeMem(stk, OWN_STACK_SIZE);
    return rc;
}

static int setupsync_main(void)
{
    int result = 20;
    { const char *volatile keep = setupsync_ver; (void)*keep; }
    DOSBase = (struct DosLibrary *)OpenLibrary("dos.library", 37);
    if (!DOSBase) return result;
    LocaleOpen();
    if (((struct Process *)FindTask(NULL))->pr_CLI) result = (int)cli_run();
    else { result = CLI_NO_ARGS; ab_strlcpy(cli_sys, SS_DEFAULT_SYS, sizeof(cli_sys)); }
    if (result == CLI_NO_ARGS) {
        IntuitionBase = (struct IntuitionBase *)OpenLibrary("intuition.library", 37);
        GfxBase       = (struct GfxBase *)OpenLibrary("graphics.library", 37);
        GadToolsBase  = OpenLibrary("gadtools.library", 37);
        result = IntuitionBase && GfxBase && GadToolsBase ? gui_run(cli_sys) : 20;
        if (GadToolsBase)  CloseLibrary(GadToolsBase);
        if (GfxBase)       CloseLibrary((struct Library *)GfxBase);
        if (IntuitionBase) CloseLibrary((struct Library *)IntuitionBase);
    }
    net_end();
    LocaleClose();
    xpk_close();
    CloseLibrary((struct Library *)DOSBase);
    return result;
}
