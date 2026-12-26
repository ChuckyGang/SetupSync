#ifndef CLI_H
#define CLI_H
#ifdef AMIBACKUP_HOST
#define SS_DEFAULT_SYS ""          /* must be given: never guess on Linux */
#else
#define SS_DEFAULT_SYS "SYS:"
#endif
#define CLI_NO_ARGS (-1)           /* open the window, for the system in cli_sys */
extern char cli_sys[256];
LONG cli_run(void);
void cli_usage(void);
#endif
