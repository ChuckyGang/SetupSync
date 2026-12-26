/*
 * sscat.c - SetupSync catalogs (docs/FORMAT.md).
 */
#include "ss.h"

#define CAT_BUF 16384

int ss_pathcmp(const char *a, const char *b)
{
    const UBYTE *x = (const UBYTE *)a, *y = (const UBYTE *)b;
    for (;; x++, y++) {
        UWORD cx, cy;
        if (!*x || !*y) return *x ? 1 : *y ? -1 : 0;
        cx = (*x == '/') ? 0 : (UWORD)(ab_upper(*x) + 1);
        cy = (*y == '/') ? 0 : (UWORD)(ab_upper(*y) + 1);
        if (cx != cy) return cx < cy ? -1 : 1;
    }
}

BOOL sc_create(SCat *c, const char *path, const SHdr *h)
{
    memset(c, 0, sizeof(*c));
    if (!bf_open(&c->bf, path, PF_WRITE, CAT_BUF)) return FALSE;
    c->open = TRUE;
    bf_put(&c->bf, "SSKC", 4);
    bf_u16(&c->bf, 1);
    bf_u8(&c->bf, h->kind);
    bf_u8(&c->bf, 0);
    bf_u32(&c->bf, h->rev);
    bf_date(&c->bf, &h->date);
    bf_str(&c->bf, h->machine);
    return !c->bf.err;
}

void sc_wrec(BFile *b, const SRec *r)
{
    bf_u8(b, r->type);
    bf_u8(b, r->flags);
    bf_str(b, r->path);
    bf_u32(b, r->size);
    bf_u32(b, r->prot);
    bf_date(b, &r->date);
    bf_u32(b, r->crc);
    bf_str(b, r->comment);
    bf_str(b, r->link);
    bf_u32(b, r->rev);
    bf_u16(b, r->vol);
    bf_u32(b, r->off);
}

BOOL sc_put(SCat *c, const SRec *r)
{
    BFile *b = &c->bf;
    if (c->count && ss_pathcmp(c->last, r->path) >= 0) { b->err = TRUE; return FALSE; }
    ab_strlcpy(c->last, r->path, sizeof(c->last));
    sc_wrec(b, r);
    c->count++;
    return !b->err;
}

BOOL sc_finish(SCat *c)
{
    ULONG crc;
    bf_put(&c->bf, "SSKZ", 4);
    bf_u32(&c->bf, c->count);
    crc = c->bf.crc;
    bf_u32(&c->bf, crc);
    c->open = FALSE;
    return bf_close(&c->bf);
}

void sc_close(SCat *c)
{
    if (c->open) bf_close(&c->bf);
    c->open = FALSE;
}

BOOL sc_open(SCat *c, const char *path, SHdr *h)
{
    char m[4];
    memset(c, 0, sizeof(*c));
    memset(h, 0, sizeof(*h));
    if (!bf_open(&c->bf, path, PF_READ, CAT_BUF)) return FALSE;
    c->open = TRUE;
    memset(m, 0, sizeof(m));
    bf_get(&c->bf, m, 4);
    if (!memcmp(m, "SSKC", 4) && bf_g16(&c->bf) == 1) {
        h->kind = (UBYTE)bf_g8(&c->bf);
        bf_g8(&c->bf);
        h->rev = bf_g32(&c->bf);
        bf_gdate(&c->bf, &h->date);
        bf_gstr(&c->bf, h->machine, sizeof(h->machine));
        if (!c->bf.err && (h->kind == SC_MASTER || h->kind == SC_LOCAL)) return TRUE;
    }
    sc_close(c);
    return FALSE;
}

BOOL sc_rrec(BFile *b, SRec *r)
{
    r->flags = (UBYTE)bf_g8(b);
    bf_gstr(b, r->path, sizeof(r->path));
    r->size = bf_g32(b);
    r->prot = bf_g32(b);
    bf_gdate(b, &r->date);
    r->crc = bf_g32(b);
    bf_gstr(b, r->comment, sizeof(r->comment));
    bf_gstr(b, r->link, sizeof(r->link));
    r->rev = bf_g32(b);
    r->vol = (UWORD)bf_g16(b);
    r->off = bf_g32(b);
    return !b->err && r->path[0];
}

LONG sc_next(SCat *c, SRec *r)
{
    BFile *b = &c->bf;
    UBYTE t;
    if (c->done) return 0;
    t = (UBYTE)bf_g8(b);
    if (b->err) return -1;
    if (t == 'S') {                               /* "SSKZ" trailer */
        char m[3];
        ULONG count, want, crc;
        bf_get(b, m, 3);
        if (b->err || memcmp(m, "SKZ", 3)) return -1;
        count = bf_g32(b);
        want = b->crc;
        crc = bf_g32(b);
        if (b->err || count != c->count || crc != want) return -1;
        c->done = TRUE;
        return 0;
    }
    if (t < REC_FILE || t > REC_HARDDIR) return -1;
    r->type = t;
    if (!sc_rrec(b, r)) return -1;
    if (c->count && ss_pathcmp(c->last, r->path) >= 0) return -1;
    ab_strlcpy(c->last, r->path, sizeof(c->last));
    c->count++;
    return 1;
}
