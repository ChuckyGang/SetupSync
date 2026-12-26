/* host_main.c - the Linux command line, the same as on the Amiga; with
 * SETUPSYNC_GUI also the window, on AmiBackup's Intuition layer over SDL2. */
#include "amiga_compat.h"
#include "cli.h"
#ifdef SETUPSYNC_GUI
#include "host_gui.h"
#include "gui.h"
extern int    host_argc;           /* in its host_req.c */
extern char **host_argv;
#else
int    host_argc;
char **host_argv;
#endif
int main(int argc, char **argv)
{
    LONG rc;
    host_argc = argc; host_argv = argv;
    rc = cli_run();
    if (rc != CLI_NO_ARGS) return (int)rc;
#ifdef SETUPSYNC_GUI
    if (cli_sys[0]) {
        if (!hostgui_init()) return 20;
        rc = gui_run(cli_sys);
        hostgui_quit();
        return (int)rc;
    }
#endif
    cli_usage();
    return 5;
}
