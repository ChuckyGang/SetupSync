/* Every combination of the four lists and modes, against the rules of
 * docs/DESIGN.md written down independently.  Contents are 0 (absent), 1, 2, 3. */
#include <stdio.h>
#include "ss.h"
static LONG mode;
LONG ss_mode(const char *p) { (void)p; return mode; }
static LONG got;
static BOOL fn(void *ud, const Diff *d) { (void)ud; got = d->dir; return TRUE; }
static void mk(const char *n, int v)
{
    static SCat c; static SRec r; SHdr h;
    memset(&h, 0, sizeof(h)); memset(&r, 0, sizeof(r));
    h.kind = SC_LOCAL; sc_create(&c, n, &h);
    r.type = REC_FILE; strcpy(r.path, "x"); r.size = 1; r.crc = v;
    if (v) sc_put(&c, &r);
    sc_finish(&c);
}
static LONG want(int s, int l, int b, int m)
{
    BOOL here = s != l, there = m != b;
    if (mode == MODE_LOCAL || mode == MODE_NEVER || s == m) return DIR_NONE;
    if (mode == MODE_ONCE) {
        if (s && l && s != l) return DIR_NONE;                  /* my change stays mine  */
        if (m && b && m != b) return DIR_NONE;                  /* theirs is not wanted  */
        if (s && !l && !b && !m) return DIR_OUT;                /* new here              */
        if (m && !b && !l && !s) return DIR_IN;                 /* new there             */
        if (l && !s && !there) return DIR_OUT;                  /* deleted here          */
        if (b && !m && !here) return DIR_IN;                    /* deleted there         */
        return DIR_NONE;
    }
    if (here && there) return l || b ? DIR_CONFLICT : DIR_DIFFERS;
    return here ? DIR_OUT : there ? DIR_IN : DIR_NONE;
}
int main(void)
{
    static const char *const n[4] = { "s.cat", "l.cat", "b.cat", "m.cat" };
    int v[4], bad = 0, cnt = 0, i, k;
    Report rep; rep_console(&rep);
    for (mode = 0; mode <= 4; mode++)
        for (i = 1; i < 256; i++) {
            for (k = 0; k < 4; k++) { v[k] = (i >> (2 * k)) & 3; mk(n[k], v[k]); }
            got = -1;
            if (!ss_compare(n[0], n[1], n[2], n[3], FALSE, fn, NULL, &rep) || got != want(v[0], v[1], v[2], v[3])) {
                printf("mode %d scan %d local %d base %d master %d: got %d want %d\n", (int)mode, v[0], v[1], v[2], v[3], (int)got, (int)want(v[0], v[1], v[2], v[3]));
                bad++;
            }
            cnt++;
        }
    printf("%d combinations, %d wrong\n", cnt, bad);
    return bad != 0;
}
