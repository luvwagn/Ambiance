/*
 * Ambiance - a DVD's subpictures for the ZZ9000's own layer: see subcard.h
 * Copyright (c) 2026 Brian King, MIT licence
 */
#include <string.h>
#include <exec/memory.h>
#include <proto/exec.h>

#include "subcard.h"

#define SC_PACK 2048
#define SC_UNIT_MAX 65536
#define SC_JUMP 90000ULL                    /* a jump in the film's times: over a second */
#define SC_MASK 0x1FFFFFFFFULL

struct SubCard {
    LONG stream;
    BOOL changed;
    UBYTE *buf;                             /* the unit being gathered */
    ULONG have, size, seg;
    ScPts pts;
    BOOL pts_ok;
    struct ScUnit q[SC_QUEUE];              /* oldest first */
    int nq;
    ULONG run;                              /* the run of times now */
    BOOL v_known, chunk_ok;
    ScPts v_last, chunk_pts;
    ULONG units, dropped, bad;
};

struct SubCard *sc_new(void)
{
    struct SubCard *sc = AllocVec(sizeof(*sc), MEMF_ANY | MEMF_CLEAR);
    if (sc && !(sc->buf = AllocVec(SC_UNIT_MAX, MEMF_ANY))) {
        FreeVec(sc);
        return NULL;
    }
    if (sc)
        sc->stream = -1;
    return sc;
}

static void drop_first(struct SubCard *sc)
{
    int i;
    if (!sc->nq)
        return;
    FreeVec(sc->q[0].data);
    for (i = 1; i < sc->nq; i++)
        sc->q[i - 1] = sc->q[i];
    sc->nq--;
    memset(&sc->q[sc->nq], 0, sizeof(sc->q[0]));
}

void sc_free(struct SubCard *sc)
{
    if (!sc)
        return;
    while (sc->nq)
        drop_first(sc);
    FreeVec(sc->buf);
    FreeVec(sc);
}

void sc_stream(struct SubCard *sc, LONG stream)
{
    if (!sc || stream == sc->stream)
        return;
    sc->stream = stream;
    sc->have = sc->size = 0;
    while (sc->nq)
        drop_first(sc);
    sc->changed = TRUE;
}

BOOL sc_changed(struct SubCard *sc)
{
    BOOL c = sc && sc->changed;
    if (sc)
        sc->changed = FALSE;
    return c;
}

const struct ScUnit *sc_peek(struct SubCard *sc)
{
    return sc && sc->nq ? &sc->q[0] : NULL;
}

void sc_pop(struct SubCard *sc)
{
    if (sc)
        drop_first(sc);
}

ULONG sc_segment(struct SubCard *sc)
{
    return sc ? sc->run : 0;
}

BOOL sc_chunk_pts(struct SubCard *sc, ScPts *pts)
{
    if (!sc || !sc->chunk_ok)
        return FALSE;
    *pts = sc->chunk_pts;
    return TRUE;
}

void sc_counts(struct SubCard *sc, ULONG *units, ULONG *dropped, ULONG *bad)
{
    *units = sc ? sc->units : 0;
    *dropped = sc ? sc->dropped : 0;
    *bad = sc ? sc->bad : 0;
}

/* n bytes from the card's memory (a byte at a time: few, and in order) */
static void rd(const volatile UBYTE *p, UBYTE *d, ULONG n)
{
    while (n--)
        *d++ = *p++;
}

static ScPts pts_of(const UBYTE *p)
{
    return ((ScPts)((p[0] >> 1) & 7) << 30) | ((ScPts)p[1] << 22) | ((ScPts)(p[2] >> 1) << 15) |
           ((ScPts)p[3] << 7) | (p[4] >> 1);
}

/* A picture's time: a jump of over a second from the last starts a new
 * run (modulo 2^33: the clock wrapping is no jump). */
static void video_pts(struct SubCard *sc, ScPts pts)
{
    if (!sc->chunk_ok) {
        sc->chunk_ok = TRUE;
        sc->chunk_pts = pts;
    }
    if (sc->v_known) {
        ScPts d = (pts - sc->v_last) & SC_MASK;
        if (d > SC_MASK / 2)
            d = SC_MASK + 1 - d;
        if (d > SC_JUMP)
            sc->run++;
    }
    sc->v_known = TRUE;
    sc->v_last = pts;
}

static void unit_done(struct SubCard *sc)
{
    struct ScUnit *u;
    if (sc->nq == SC_QUEUE) {
        drop_first(sc);
        sc->dropped++;
    }
    u = &sc->q[sc->nq];
    if (!(u->data = AllocVec(sc->size, MEMF_ANY))) {
        sc->dropped++;
        return;
    }
    CopyMem(sc->buf, u->data, sc->size);
    u->len = sc->size;
    u->pts = sc->pts;
    u->has_pts = sc->pts_ok;
    u->seg = sc->seg;
    sc->nq++;
    sc->units++;
}

/* A packet's payload of the stream followed (after its substream byte),
 * gathered into units by their size words */
static void put(struct SubCard *sc, const volatile UBYTE *d, ULONG n, BOOL has_pts, ScPts pts)
{
    if (!sc->have) {
        sc->pts = pts;
        sc->pts_ok = has_pts;
        sc->seg = sc->run;
    }
    while (n) {
        ULONG k;
        if (sc->have < 2) {
            sc->buf[sc->have++] = *d++;
            n--;
            if (sc->have == 2) {
                sc->size = ((ULONG)sc->buf[0] << 8) | sc->buf[1];
                if (sc->size < 6) {          /* (not a unit's start: dropped) */
                    sc->have = sc->size = 0;
                    sc->bad++;
                }
            }
            continue;
        }
        k = sc->size - sc->have;
        if (k > n)
            k = n;
        rd(d, sc->buf + sc->have, k);
        sc->have += k;
        d += k;
        n -= k;
        if (sc->have >= sc->size) {
            unit_done(sc);
            sc->have = sc->size = 0;
            if (n) {                        /* (a packet's rest: the next unit's start) */
                sc->pts_ok = FALSE;
                sc->seg = sc->run;
            }
        }
    }
}

static void pack(struct SubCard *sc, const volatile UBYTE *p)
{
    UBYTE h[24];
    ULONG o;
    rd(p, h, 14);
    if (h[0] || h[1] || h[2] != 1 || h[3] != 0xBA || (h[4] & 0xC0) != 0x40)
        return;                             /* (an MPEG-2 pack's header, as a DVD's are) */
    o = 14 + (h[13] & 7);
    while (o + 6 <= SC_PACK) {
        ULONG len, hl, start;
        UBYTE id;
        rd(p + o, h, 6);
        if (h[0] || h[1] || h[2] != 1)
            return;
        id = h[3];
        len = ((ULONG)h[4] << 8) | h[5];
        start = o + 6;
        o = start + len;
        if (o > SC_PACK)
            return;
        if (id != 0xBD && (id & 0xF0) != 0xE0)
            continue;
        if (len < 4)
            continue;
        rd(p + start, h, 3 + 5 < len ? 3 + 5 : len);
        if ((h[0] & 0xC0) != 0x80)
            continue;                       /* (an MPEG-2 PES header) */
        hl = h[2];
        if (3 + hl >= len)
            continue;
        if (id != 0xBD) {
            if ((h[1] & 0x80) && hl >= 5)
                video_pts(sc, pts_of(h + 3));
            continue;
        }
        if (sc->stream < 0)
            continue;
        {
            UBYTE sub = p[start + 3 + hl];
            BOOL has = (h[1] & 0x80) && hl >= 5;
            if (sub != (UBYTE)(0x20 + sc->stream))
                continue;
            put(sc, p + start + 3 + hl + 1, len - 3 - hl - 1, has, has ? pts_of(h + 3) : 0);
        }
    }
}

void sc_tap(struct SubCard *sc, const volatile UBYTE *packs, ULONG n)
{
    ULONG o;
    if (!sc)
        return;
    sc->chunk_ok = FALSE;
    for (o = 0; o + SC_PACK <= n; o += SC_PACK)
        pack(sc, packs + o);
}
