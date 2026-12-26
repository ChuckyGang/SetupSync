#define _GNU_SOURCE
/* host_locale.c - src/locale_support.c for Linux: always the built-in English.
 * SS_PSEUDO=1 marks each text with # so that a test sees what was forgotten. */
#include <stdio.h>
#include <stdlib.h>
#include "amiga_compat.h"
#define DPSTRINGS_DEFINE_TABLE
#include "setupsync_strings.h"

void LocaleOpen(void)  {}
void LocaleClose(void) {}

CONST_STRPTR GetDPString(LONG id)
{
    static char *marked[MSG_COUNT];
    if (id < 0 || id >= MSG_COUNT) return (CONST_STRPTR)"";
    if (!getenv("SS_PSEUDO")) return (CONST_STRPTR)DPStringDefaults[id];
    if (!marked[id] && asprintf(&marked[id], "#%s", (const char *)DPStringDefaults[id]) < 0) return (CONST_STRPTR)"";
    return (CONST_STRPTR)marked[id];
}
